#include "backend.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPageLayout>
#include <QPageSize>
#include <QPdfWriter>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextDocument>
#include <QTextOption>
#include <QThread>
#include <QUrl>

#include <atomic>

#include "pointer.h"
#include "selector.h"
#include "theme.h"

namespace {

struct RunResult {
    bool started = false;
    bool finished = false;
    int exitCode = -1;
    QByteArray out;
    QByteArray err;
};

RunResult execute(const QString &program, const QStringList &arguments, int timeoutMs = 30000) {
    RunResult result;
    QProcess process;
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start(program, arguments);
    result.started = process.waitForStarted(5000);
    if (!result.started) {
        result.err = process.errorString().toUtf8();
        return result;
    }
    result.finished = process.waitForFinished(timeoutMs);
    if (!result.finished) {
        process.kill();
        process.waitForFinished(1000);
        result.err = "timed out";
    }
    result.out = process.readAllStandardOutput();
    result.err += process.readAllStandardError();
    if (process.exitStatus() == QProcess::NormalExit)
        result.exitCode = process.exitCode();
    return result;
}

QString configPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
           "/bookcap/config.json";
}

QString documentsDirectory() {
    const QString documents = QDir::homePath() + "/Documents";
    return QDir(documents).exists() ? documents : QDir::homePath();
}

QString defaultOutput() {
    return documentsDirectory() + "/book.pdf";
}

QString defaultAudioOutput() {
    return documentsDirectory() + "/Audiobook transcript.pdf";
}

bool looksLikeMetric(const QString &output) {
    static const QRegularExpression pattern(
        R"(^\s*[0-9]*\.?[0-9]+(?:[eE][-+]?[0-9]+)?(?:\s*\(\s*[0-9]*\.?[0-9]+(?:[eE][-+]?[0-9]+)?\s*\))?\s*$)");
    return pattern.match(output.trimmed()).hasMatch();
}

// Normalized RMSE between two frames. Frames below kSameFrame are the same
// picture; above kPageChanged the visible page has actually changed.
constexpr double kSameFrame = 0.002;
constexpr double kPageChanged = 0.005;
constexpr int kTurnTimeoutMs = 12000;
constexpr int kSettleTimeoutMs = 15000;

// Typesets a plain-text transcript as a PDF with a real, searchable text layer.
bool writeTranscriptPdf(const QString &path, const QString &text, QString *error) {
    QPdfWriter writer(path);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageMargins(QMarginsF(18, 18, 18, 18), QPageLayout::Millimeter);
    writer.setTitle(QStringLiteral("Audiobook transcript"));
    writer.setCreator(QStringLiteral("bookcap"));

    QTextDocument document;
    QFont font(QStringLiteral("Sans Serif"));
    font.setPointSize(11);
    document.setDefaultFont(font);
    QTextOption option = document.defaultTextOption();
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    document.setDefaultTextOption(option);
    document.setPlainText(text);
    document.print(&writer);

    if (!QFileInfo::exists(path) || QFileInfo(path).size() == 0) {
        *error = QObject::tr("Could not write the transcript PDF.");
        return false;
    }
    return true;
}

}  // namespace

// Runs the capture/OCR loop off the UI thread. Every external tool is called
// synchronously here; the window only hears about page counts and the result.
class ScanWorker : public QObject {
    Q_OBJECT

public:
    explicit ScanWorker(const ScanConfig &config) : m_config(config) {}

    void requestStop() { m_stop.store(true); }

    void run() {
        QDir().mkpath(m_config.stateDir);
        QFile::remove(bookcap::stopFile());

        QString error;
        bookcap::WindowTarget target;
        if (!locateTarget(&target, &error)) {
            emit finished({}, 0, false, error, {});
            return;
        }
        if (!focusTarget(target.address, &error)) {
            emit finished({}, 0, false, error, {});
            return;
        }

        // Let the compositor settle after focus before measuring the window,
        // then work out which part of the reader the page area covers.
        QThread::msleep(300);
        m_target = target;
        if (!prepareCrop(&error)) {
            emit finished({}, 0, false, error, {});
            return;
        }

        const bool clicking = m_config.turnMode == QLatin1String("click");
        QPoint originalCursor;
        const bool haveOriginalCursor = clicking && bookcap::cursorPosition(&originalCursor);

        const QString session =
            m_config.stateDir + "/" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
        QDir().mkpath(session);

        QStringList pdfs;
        QStringList texts;
        QString previous;
        QString stopNote;
        bool failed = false;
        int pages = 0;

        while (true) {
            if (stopRequested()) {
                stopNote = tr("Stopped.");
                break;
            }
            if (pages >= m_config.maxPages) {
                stopNote = tr("Reached the limit of %1 pages.").arg(m_config.maxPages);
                break;
            }

            const QString image =
                QString("%1/capture-%2.png").arg(session).arg(pages + 1, 4, 10, QChar('0'));
            if (pages == 0) {
                // The first page may still be rendering; wait for it to settle.
                if (!captureStable(image, &error)) {
                    if (stopRequested())
                        stopNote = tr("Stopped.");
                    else
                        failed = true;
                    break;
                }
            } else {
                // A page turn is only finished once the page is visibly a
                // different page and has stopped changing. This copes with slow
                // readers and prevents saving the previous page again.
                const TurnResult turn = turnPage(previous, image, &error);
                if (turn == TurnResult::Stopped) {
                    stopNote = tr("Stopped.");
                    break;
                }
                if (turn == TurnResult::LastPage) {
                    stopNote = tr("The last page was reached.");
                    break;
                }
                if (turn == TurnResult::Failed) {
                    failed = true;
                    break;
                }
            }

            const QString base =
                QString("%1/page-%2").arg(session).arg(pages + 1, 4, 10, QChar('0'));
            QString text;
            if (!ocr(image, base, &text, &error)) {
                if (stopRequested()) {
                    stopNote = tr("Stopped.");
                    break;
                }
                failed = true;
                break;
            }
            if (bookcap::looksLikeEndOfBook(text)) {
                // The end card is not a book page; keep its capture for
                // inspection but do not leave it in the page list.
                QFile::remove(base + ".pdf");
                QFile::remove(base + ".txt");
                stopNote = tr("The end of the book was reached.");
                break;
            }

            ++pages;
            pdfs << base + ".pdf";
            texts << text;
            // No desktop notifications while capturing: a popup over the
            // reader would otherwise land in the next page.
            emit progress(pages);

            // Raw captures stay untouched by OCR so the next page is compared
            // against the same kind of image it is (including dark themes).
            previous = image;
        }

        // Leave the pointer where the user had it if clicks were driving the
        // page turns.
        if (haveOriginalCursor)
            bookcap::moveCursorTo(originalCursor);

        // A plain-text copy makes it easy to spot a page the OCR got wrong.
        QFile textFile(session + "/book.txt");
        if (textFile.open(QIODevice::WriteOnly | QIODevice::Text))
            textFile.write(texts.join("\n\n\f\n\n").toUtf8());

        QString result;
        if (!pdfs.isEmpty()) {
            const QString temporary = m_config.output + ".part";
            QFile::remove(temporary);
            if (merge(pdfs, temporary, &error)) {
                QFile::remove(m_config.output);
                if (QFile::rename(temporary, m_config.output))
                    result = m_config.output;
                else
                    error = tr("Could not move the finished PDF into place.");
            } else {
                error = error.isEmpty() ? tr("Could not assemble the PDF.") : error;
            }
        }

        QString note;
        if (!result.isEmpty()) {
            note = tr("Saved %n page(s).", "", pages);
            if (!stopNote.isEmpty())
                note += " " + stopNote;
        } else {
            note = !error.isEmpty() ? error : stopNote;
            if (note.isEmpty())
                note = tr("No pages were captured.");
        }

        notify(result.isEmpty() ? tr("Scan ended") : tr("Saved %1 pages").arg(pages));
        emit finished(result, pages, !failed, note, session);
    }

signals:
    void progress(int pages);
    void finished(const QString &path, int pages, bool ok, const QString &note,
                  const QString &session);

private:
    bool stopRequested() const {
        return m_stop.load() || QFileInfo::exists(bookcap::stopFile());
    }

    bool locateTarget(bookcap::WindowTarget *target, QString *error) {
        const RunResult clients = execute("hyprctl", {"clients", "-j"}, 10000);
        if (!clients.started) {
            *error = tr("hyprctl is not available, so the reader window cannot be found.");
            return false;
        }
        *target = bookcap::findTargetWindow(clients.out, m_config.area, "bookcap");
        if (!target->found) {
            *error = tr("No window covers the selected page area. "
                        "Select the page area over your open book.");
            return false;
        }
        return true;
    }

    QString activeAddress() {
        const RunResult result = execute("hyprctl", {"activewindow", "-j"}, 5000);
        if (result.exitCode != 0)
            return {};
        return QJsonDocument::fromJson(result.out).object().value("address").toString();
    }

    bool waitForFocus(const QString &address) {
        for (int attempt = 0; attempt < 8; ++attempt) {
            if (activeAddress() == address)
                return true;
            QThread::msleep(120);
        }
        return false;
    }

    bool focusTarget(const QString &address, QString *error) {
        if (activeAddress() == address)
            return true;

        // Older Hyprland takes the keybind-style dispatcher.
        execute("hyprctl", {"dispatch", "focuswindow", "address:" + address}, 5000);
        if (waitForFocus(address))
            return true;

        // Hyprland 0.56 moved dispatch to Lua; the same action is
        // hl.dsp.focus(). Both are tried because Omarchy ships across both.
        const QString lua =
            QString("hl.dsp.focus({ window = \"address:%1\" })").arg(address);
        execute("hyprctl", {"dispatch", lua}, 5000);
        if (waitForFocus(address))
            return true;

        *error = tr("Could not focus the reader window. "
                    "Keep it on a visible workspace while scanning.");
        return false;
    }

    bool prepareCrop(QString *error) {
        const QRect window = m_target.rect;
        const QRect area = m_config.area.rect();
        const QRect overlap = window.intersected(area);
        const double wanted = double(area.width()) * area.height();
        const double covered = double(overlap.width()) * overlap.height();
        if (!overlap.isValid() || wanted <= 0 || covered / wanted < 0.9) {
            *error = tr("The selected page area is not inside one window. "
                        "Select the area again over the book page.");
            return false;
        }
        m_cropOffset = overlap.topLeft() - window.topLeft();
        m_cropSize = overlap.size();
        return true;
    }

    bool capture(const QString &path, QString *error) {
        const QString raw = m_config.stateDir + "/.toplevel.png";

        // Capture the reader's own buffer: notifications, the app window, or
        // anything else on screen cannot end up in the page. Fall back to the
        // screen region when the compositor lacks foreign-toplevel capture.
        RunResult result;
        if (!m_target.stableId.isEmpty())
            result = execute("grim", {"-T", m_target.stableId, "-t", "png", raw}, 15000);
        if (m_target.stableId.isEmpty() || result.exitCode != 0 || !QFileInfo::exists(raw)) {
            result = execute("grim", {"-g", m_config.area.grimGeometry(), "-t", "png", path},
                             15000);
            if (result.exitCode != 0 || !QFileInfo::exists(path)) {
                *error = tr("Could not capture the page area: %1")
                             .arg(QString::fromUtf8(result.err).trimmed());
                return false;
            }
            return true;
        }

        const QImage window(raw);
        if (window.isNull()) {
            *error = tr("Could not read the captured page.");
            return false;
        }

        const double scaleX = double(window.width()) / m_target.rect.width();
        const double scaleY = double(window.height()) / m_target.rect.height();
        QRect crop(qRound(m_cropOffset.x() * scaleX), qRound(m_cropOffset.y() * scaleY),
                   qRound(m_cropSize.width() * scaleX), qRound(m_cropSize.height() * scaleY));
        crop = crop.intersected(window.rect());
        if (crop.isEmpty()) {
            *error = tr("The captured page area was empty.");
            return false;
        }

        const QImage page = window.copy(crop);
        if (!page.save(path, "PNG")) {
            *error = tr("Could not save the page image.");
            return false;
        }
        return true;
    }

    // Two identical frames mean the page transition has finished. Without this
    // an OCR pass can land on a half-drawn page.
    bool captureStable(const QString &path, QString *error) {
        const QString a = m_config.stateDir + "/.stability-a.png";
        const QString b = m_config.stateDir + "/.stability-b.png";
        if (!capture(a, error))
            return false;
        QThread::msleep(400);
        if (!capture(b, error))
            return false;

        double difference = 0;
        if (!imageDifference(a, b, &difference, error))
            return false;

        QElapsedTimer timer;
        timer.start();
        while (difference >= kSameFrame && timer.elapsed() < 9000) {
            if (m_stop.load())
                break;
            QThread::msleep(400);
            QFile::remove(a);
            if (!QFile::rename(b, a) && !capture(a, error))
                return false;
            if (!capture(b, error))
                return false;
            if (!imageDifference(a, b, &difference, error))
                return false;
        }

        if (difference >= kPageChanged * 4) {
            *error = tr("The page kept changing. Is the reader still loading?");
            return false;
        }

        QFile::remove(path);
        if (!QFile::copy(b, path)) {
            *error = tr("Could not save the page image.");
            return false;
        }
        return true;
    }

    bool imageDifference(const QString &a, const QString &b, double *difference, QString *error) {
        const RunResult result =
            execute("magick", {"compare", "-metric", "RMSE", a, b, "null:"}, 30000);
        const QString metric = QString::fromUtf8(result.err).trimmed();
        if (!looksLikeMetric(metric)) {
            *error = tr("Could not compare page images: %1").arg(metric);
            return false;
        }
        *difference = bookcap::parseRmse(metric);
        return true;
    }

    enum class TurnResult { Turned, LastPage, Stopped, Failed };

    // Presses the configured page-turn key (or clicks the chosen Next button)
    // and waits for the page to actually change and settle. Returns LastPage
    // when the reader does not move.
    TurnResult turnPage(const QString &previous, const QString &outPath, QString *error) {
        const QString a = m_config.stateDir + "/.turn-a.png";
        const QString b = m_config.stateDir + "/.turn-b.png";

        if (!focusForTurn(error))
            return TurnResult::Failed;
        if (!sendTurn(error))
            return TurnResult::Failed;

        QElapsedTimer wait;
        wait.start();
        QElapsedTimer settle;
        bool changed = false;
        int stableFrames = 0;
        bool retriedAfterFocusLoss = false;
        const bool clicking = m_config.turnMode == QLatin1String("click");

        while (true) {
            if (stopRequested())
                return TurnResult::Stopped;
            QThread::msleep(300);
            if (!capture(b, error))
                return TurnResult::Failed;

            if (!changed) {
                double difference = 1.0;
                if (!imageDifference(previous, b, &difference, error))
                    return TurnResult::Failed;
                if (difference >= kPageChanged) {
                    changed = true;
                    stableFrames = 0;
                    settle.start();
                    QFile::remove(a);
                    if (!QFile::copy(b, a)) {
                        *error = tr("Could not save the page image.");
                        return TurnResult::Failed;
                    }
                    continue;
                }
                if (wait.elapsed() < kTurnTimeoutMs)
                    continue;

                // Nothing happened. If focus moved elsewhere (a click, a
                // notification, another window opening), the key went to the
                // wrong window: refocus the reader and try exactly once more.
                // Clicks cannot go astray the same way.
                if (!retriedAfterFocusLoss && !clicking && activeAddress() != m_target.address) {
                    retriedAfterFocusLoss = true;
                    if (!focusForTurn(error))
                        return TurnResult::Failed;
                    if (!sendTurn(error))
                        return TurnResult::Failed;
                    wait.restart();
                    continue;
                }
                return TurnResult::LastPage;
            }

            double difference = 1.0;
            if (!imageDifference(a, b, &difference, error))
                return TurnResult::Failed;
            if (difference < kSameFrame) {
                // Require several matching frames in a row so a static loading
                // placeholder is not mistaken for the finished page.
                if (++stableFrames < 3) {
                    QFile::remove(a);
                    if (!QFile::copy(b, a)) {
                        *error = tr("Could not save the page image.");
                        return TurnResult::Failed;
                    }
                    continue;
                }
                // The page has settled. Make sure the turn did not land back
                // on the page we started from.
                double fromPrevious = 1.0;
                if (!imageDifference(previous, b, &fromPrevious, error))
                    return TurnResult::Failed;
                if (fromPrevious >= kPageChanged) {
                    QFile::remove(outPath);
                    if (!QFile::copy(b, outPath)) {
                        *error = tr("Could not save the page image.");
                        return TurnResult::Failed;
                    }
                    return TurnResult::Turned;
                }
                changed = false;
                stableFrames = 0;
                wait.restart();
                continue;
            }
            stableFrames = 0;
            if (settle.elapsed() >= kSettleTimeoutMs) {
                *error = tr("The page kept changing. Is the reader still loading?");
                return TurnResult::Failed;
            }
            QFile::remove(a);
            if (!QFile::copy(b, a)) {
                *error = tr("Could not save the page image.");
                return TurnResult::Failed;
            }
        }
    }

    bool focusForTurn(QString *error) {
        if (!focusTarget(m_target.address, error))
            return false;
        // Give Hyprland a moment to hand keyboard focus over before typing.
        QThread::msleep(150);
        if (activeAddress() != m_target.address && !focusTarget(m_target.address, error))
            return false;
        return true;
    }

    bool ocr(const QString &image, const QString &base, QString *text, QString *error) {
        const QImage page(image);
        if (m_dpi == 0) {
            // Aim for a six-inch-wide PDF page; the reader's own layout is
            // portrait, so the height follows naturally.
            m_dpi = page.isNull() ? 300 : qBound(150, qRound(page.width() / 6.0), 450);
        }

        // Dark themes are lightened on a separate copy; the saved capture must
        // stay raw so the next page turn is compared against the same kind of
        // image (and dark pages still detect duplicates correctly).
        QString source = image;
        const QString lightened = image + ".light.png";
        if (bookcap::looksLikeDarkPage(page)) {
            const RunResult result = execute("magick", {image, "-negate", lightened}, 20000);
            if (result.exitCode == 0 && QFileInfo::exists(lightened))
                source = lightened;
            else
                QFile::remove(lightened);
        }

        QStringList arguments{source, base, "-l", m_config.language, "--dpi",
                              QString::number(m_dpi), "pdf", "txt"};
        const RunResult result = execute("tesseract", arguments, 180000);
        if (source != image)
            QFile::remove(lightened);
        if (result.exitCode != 0) {
            *error = tr("Text recognition failed: %1")
                         .arg(QString::fromUtf8(result.err).trimmed());
            return false;
        }

        QFile file(base + ".txt");
        if (!file.open(QIODevice::ReadOnly)) {
            *error = tr("Text recognition produced no text.");
            return false;
        }
        *text = QString::fromUtf8(file.readAll());
        return true;
    }

    bool sendTurn(QString *error) {
        if (m_config.turnMode == QLatin1String("click") && !m_config.clickPoint.isNull())
            return bookcap::clickAt(m_config.clickPoint, error);
        const QString key = m_config.turnKey.isEmpty() ? QStringLiteral("Right")
                                                       : m_config.turnKey;
        const RunResult result = execute("wtype", {"-k", key}, 5000);
        if (result.exitCode != 0) {
            *error = tr("Could not send the next-page key: %1")
                         .arg(QString::fromUtf8(result.err).trimmed());
            return false;
        }
        return true;
    }

    bool merge(const QStringList &pdfs, const QString &output, QString *error) {
        if (pdfs.size() == 1)
            return QFile::copy(pdfs.first(), output);

        QStringList arguments = pdfs;
        arguments << output;
        const RunResult result = execute("pdfunite", arguments, 300000);
        if (result.exitCode != 0 || !QFileInfo::exists(output)) {
            *error = tr("Could not merge the pages: %1")
                         .arg(QString::fromUtf8(result.err).trimmed());
            return false;
        }
        return true;
    }

    static void notify(const QString &text) {
        execute("notify-send", {"-a", "bookcap", "-r", "4317", "-t", "3000", "bookcap", text},
                5000);
    }

    ScanConfig m_config;
    bookcap::WindowTarget m_target;
    QPoint m_cropOffset;
    QSize m_cropSize;
    std::atomic_bool m_stop{false};
    int m_dpi = 0;
};

// Records the computer's audio (the monitor of the default output, so it
// captures an audiobook playing in a browser) and transcribes it locally in
// chunks with voxtype.
class AudioWorker : public QObject {
    Q_OBJECT

public:
    explicit AudioWorker(const AudioConfig &config) : m_config(config) {}

    void requestStop() { m_stop.store(true); }

    void run() {
        QDir().mkpath(m_config.stateDir);
        QFile::remove(bookcap::stopFile());

        const QString session =
            m_config.stateDir + "/" +
            QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + "-audio";
        QDir().mkpath(session);

        const QString raw = session + "/audio.raw";
        QString source = m_config.source.trimmed();
        if (source.isEmpty())
            source = QStringLiteral("@DEFAULT_MONITOR@");

        QProcess recorder;
        recorder.setStandardOutputFile(raw);
        recorder.setStandardErrorFile(session + "/recorder.log");
        recorder.start("parec", {"--device=" + source, "--format=s16le", "--rate=16000",
                                 "--channels=1", "--raw"});
        if (!recorder.waitForStarted(5000)) {
            emit finished({}, 0, false,
                          tr("Could not start audio capture: %1").arg(recorder.errorString()),
                          session);
            return;
        }

        emit phaseChanged(QStringLiteral("recording"));
        while (!stopRequested() && recorder.state() != QProcess::NotRunning)
            QThread::msleep(100);
        if (recorder.state() != QProcess::NotRunning) {
            recorder.terminate();
            if (!recorder.waitForFinished(1500)) {
                recorder.kill();
                recorder.waitForFinished(500);
            }
        }

        if (QFileInfo(raw).size() < 32000) {
            emit finished({}, 0, false, tr("Nothing was recorded."), session);
            return;
        }

        // Pressing stop ends the recording; it must not also stop transcription.
        m_stop.store(false);
        QFile::remove(bookcap::stopFile());
        emit phaseChanged(QStringLiteral("transcribing"));

        // Cut the recording into a few minutes per file: whisper-style models
        // take a while per chunk and this keeps progress moving and memory low.
        const RunResult split = execute(
            "ffmpeg",
            {"-y", "-hide_banner", "-loglevel", "error", "-f", "s16le", "-ar", "16000", "-ac",
             "1", "-i", raw, "-f", "segment", "-segment_time", "120", "-c:a", "pcm_s16le",
             session + "/chunk-%03d.wav"},
            120000);
        if (split.exitCode != 0) {
            emit finished({}, 0, false,
                          tr("Could not prepare the recording: %1")
                              .arg(QString::fromUtf8(split.err).trimmed()),
                          session);
            return;
        }

        const QStringList chunks =
            QDir(session).entryList({"chunk-*.wav"}, QDir::Files, QDir::Name);
        if (chunks.isEmpty()) {
            emit finished({}, 0, false, tr("Nothing was recorded."), session);
            return;
        }

        QStringList parts;
        QString error;
        bool stopped = false;
        int done = 0;

        for (const QString &chunk : chunks) {
            if (stopRequested()) {
                stopped = true;
                break;
            }
            QProcess transcribe;
            transcribe.start("voxtype", {"transcribe", session + "/" + chunk});
            if (!transcribe.waitForStarted(5000)) {
                error = tr("Could not start voxtype: %1").arg(transcribe.errorString());
                break;
            }
            QElapsedTimer timer;
            timer.start();
            bool cancelled = false;
            while (transcribe.state() != QProcess::NotRunning) {
                if (stopRequested()) {
                    transcribe.terminate();
                    if (!transcribe.waitForFinished(2000)) {
                        transcribe.kill();
                        transcribe.waitForFinished(1000);
                    }
                    cancelled = true;
                    break;
                }
                if (timer.elapsed() > 900000) {
                    transcribe.kill();
                    transcribe.waitForFinished(1000);
                    error = tr("Transcription timed out.");
                    break;
                }
                transcribe.waitForFinished(100);
            }
            if (cancelled) {
                stopped = true;
                break;
            }
            if (!error.isEmpty())
                break;
            if (transcribe.exitStatus() != QProcess::NormalExit || transcribe.exitCode() != 0) {
                error = tr("Transcription failed: %1")
                            .arg(QString::fromUtf8(transcribe.readAllStandardError()).trimmed());
                break;
            }
            const QString part = bookcap::cleanTranscriptionOutput(
                QString::fromUtf8(transcribe.readAllStandardOutput()));
            if (!part.isEmpty())
                parts << part;
            ++done;
            emit progress(done);
        }

        const QString text = parts.join("\n\n").trimmed();
        if (!text.isEmpty()) {
            QFile textFile(session + "/transcript.txt");
            if (textFile.open(QIODevice::WriteOnly | QIODevice::Text))
                textFile.write(text.toUtf8());
        }

        if (!error.isEmpty()) {
            emit finished({}, done, false, error, session);
            return;
        }
        if (text.isEmpty()) {
            emit finished({}, done, false, tr("No speech was recognised."), session);
            return;
        }

        const QString temporary = m_config.output + ".part";
        QFile::remove(temporary);
        if (!writeTranscriptPdf(temporary, text, &error)) {
            emit finished({}, done, false, error, session);
            return;
        }
        QFile::remove(m_config.output);
        if (!QFile::rename(temporary, m_config.output)) {
            QFile::remove(temporary);
            emit finished({}, done, false, tr("Could not move the transcript PDF into place."),
                          session);
            return;
        }

        QString note = tr("Saved %n paragraph(s).", "", parts.size());
        if (stopped)
            note += " " + tr("Stopped.");
        emit finished(m_config.output, done, true, note, session);
    }

signals:
    void phaseChanged(const QString &phase);
    void progress(int segments);
    void finished(const QString &path, int segments, bool ok, const QString &note,
                  const QString &session);

private:
    bool stopRequested() const {
        return m_stop.load() || QFileInfo::exists(bookcap::stopFile());
    }

    AudioConfig m_config;
    std::atomic_bool m_stop{false};
};

Backend::Backend(Theme *theme, QObject *parent) : QObject(parent), m_theme(theme) {
    m_tick.setInterval(1000);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        if (!running())
            return;
        const int seconds = int(m_clock.elapsed() / 1000);
        if (seconds != m_seconds) {
            m_seconds = seconds;
            emit progressChanged();
        }
    });

    loadConfig();

    m_selector = new Selector(m_theme, this);
    connect(m_selector, &Selector::areaPicked, this, [this](const QRect &rect) {
        m_selecting = false;
        bookcap::Area area;
        area.x = rect.x();
        area.y = rect.y();
        area.w = rect.width();
        area.h = rect.height();
        m_area = area;
        ++m_previewRevision;
        saveConfig();
        emit areaChanged();
        // Let the overlay disappear before grabbing the preview; the main
        // window is still hidden so neither window lands in the picture.
        QTimer::singleShot(220, this, [this] {
            capturePreview();
            emit restoreRequested();
            setStatus(tr("Page area selected."),
                      tr("Open the book at page one, then start the scan."));
        });
    });
    connect(m_selector, &Selector::pointPicked, this, [this](const QPoint &point) {
        m_selecting = false;
        m_clickPoint = point;
        m_clickPointValid = true;
        m_turnMode = QStringLiteral("click");
        saveConfig();
        emit turnModeChanged();
        emit clickPointChanged();
        emit restoreRequested();
        setStatus(tr("Next-page button set."),
                  tr("BookCap will click it after every page."));
    });
    connect(m_selector, &Selector::cancelled, this, [this] {
        m_selecting = false;
        emit restoreRequested();
        setStatus(tr("Selection cancelled."));
    });
    connect(m_selector, &Selector::failed, this, [this](const QString &message) {
        m_selecting = false;
        emit restoreRequested();
        setStatus(tr("Selection failed."), message);
        emit failed(message);
    });

    refreshProblems();
    // The window is not mapped yet, so the preview shows the reader, not us.
    if (m_area.valid())
        capturePreview();
}

Backend::~Backend() {
    stopWorker();
    const QList<QThread *> threads{m_thread, m_audioThread};
    for (QThread *thread : threads) {
        if (!thread)
            continue;
        thread->quit();
        if (!thread->wait(25000)) {
            thread->terminate();
            thread->wait(2000);
        }
    }
}

void Backend::loadConfig() {
    m_output = defaultOutput();
    m_audioOutput = defaultAudioOutput();

    QFile file(configPath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();

    const QJsonObject area = object.value("area").toObject();
    bookcap::Area parsed;
    parsed.x = area.value("x").toInt();
    parsed.y = area.value("y").toInt();
    parsed.w = area.value("w").toInt();
    parsed.h = area.value("h").toInt();
    if (parsed.valid())
        m_area = parsed;

    const QString output = object.value("output").toString();
    if (!output.isEmpty())
        m_output = output;

    const QString language = object.value("language").toString();
    if (!language.isEmpty())
        m_language = language;

    const QString turnKey = object.value("turnKey").toString();
    if (!turnKey.isEmpty())
        m_turnKey = turnKey;

    const QString turnMode = object.value("turnMode").toString();
    if (turnMode == QLatin1String("click") || turnMode == QLatin1String("key"))
        m_turnMode = turnMode;

    const QJsonObject click = object.value("clickPoint").toObject();
    if (click.contains("x") && click.contains("y")) {
        m_clickPoint = QPoint(click.value("x").toInt(), click.value("y").toInt());
        m_clickPointValid = true;
    }

    const QString audioOutput = object.value("audioOutput").toString();
    if (!audioOutput.isEmpty())
        m_audioOutput = audioOutput;

    const QString audioSource = object.value("audioSource").toString();
    if (!audioSource.isEmpty())
        m_audioSource = audioSource;
}

void Backend::saveConfig() {
    QJsonObject object;
    if (m_area.valid()) {
        QJsonObject area;
        area["x"] = m_area.x;
        area["y"] = m_area.y;
        area["w"] = m_area.w;
        area["h"] = m_area.h;
        object["area"] = area;
    }
    object["output"] = m_output;
    object["language"] = m_language;
    object["turnKey"] = m_turnKey;
    object["turnMode"] = m_turnMode;
    if (m_clickPointValid) {
        QJsonObject click;
        click["x"] = m_clickPoint.x();
        click["y"] = m_clickPoint.y();
        object["clickPoint"] = click;
    }
    object["audioOutput"] = m_audioOutput;
    if (!m_audioSource.isEmpty())
        object["audioSource"] = m_audioSource;

    QDir().mkpath(QFileInfo(configPath()).absolutePath());
    QSaveFile file(configPath());
    if (file.open(QIODevice::WriteOnly))
        file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
    file.commit();
}

void Backend::setOutput(const QString &output) {
    if (output == m_output)
        return;
    m_output = output;
    saveConfig();
    emit outputChanged();
}

void Backend::setLanguage(const QString &language) {
    if (language == m_language)
        return;
    m_language = language;
    saveConfig();
    emit languageChanged();
}

void Backend::setTurnKey(const QString &turnKey) {
    const QString key = turnKey.trimmed().isEmpty() ? QStringLiteral("Right") : turnKey;
    if (key == m_turnKey)
        return;
    m_turnKey = key;
    saveConfig();
    emit turnKeyChanged();
}

void Backend::setTurnMode(const QString &turnMode) {
    if (turnMode != QLatin1String("key") && turnMode != QLatin1String("click"))
        return;
    if (turnMode == m_turnMode)
        return;
    m_turnMode = turnMode;
    saveConfig();
    emit turnModeChanged();
}

QString Backend::clickPointText() const {
    if (!m_clickPointValid)
        return {};
    return tr("%1, %2").arg(m_clickPoint.x()).arg(m_clickPoint.y());
}

void Backend::setAudioOutput(const QString &audioOutput) {
    if (audioOutput == m_audioOutput)
        return;
    m_audioOutput = audioOutput;
    saveConfig();
    emit audioOutputChanged();
}

void Backend::setAudioSource(const QString &audioSource) {
    if (audioSource == m_audioSource)
        return;
    m_audioSource = audioSource;
    saveConfig();
    emit audioSourceChanged();
}

void Backend::setActivity(const QString &activity) {
    if (activity == m_activity)
        return;
    const bool wasRunning = running();
    m_activity = activity;
    emit activityChanged();
    if (wasRunning != running())
        emit runningChanged();
}

void Backend::setStatus(const QString &status, const QString &detail) {
    if (status != m_status) {
        m_status = status;
        emit statusChanged();
    }
    if (detail != m_detail) {
        m_detail = detail;
        emit detailChanged();
    }
}

void Backend::setProblems(const QStringList &problems) {
    if (problems == m_problems)
        return;
    m_problems = problems;
    emit problemsChanged();
}

void Backend::clearResult() {
    const bool had = hasResult() || !m_sessionDir.isEmpty();
    m_resultPath.clear();
    m_sessionDir.clear();
    m_pages = 0;
    m_seconds = 0;
    emit progressChanged();
    if (had)
        emit resultChanged();
}

void Backend::refreshAudioSources() {
    QStringList sources;
    const RunResult list = execute("pactl", {"list", "short", "sources"}, 5000);
    if (list.exitCode == 0) {
        const QStringList lines = QString::fromUtf8(list.out).split('\n', Qt::SkipEmptyParts);
        for (const QString &line : lines) {
            const QStringList fields = line.split('\t');
            if (fields.size() < 2)
                continue;
            const QString name = fields.at(1).trimmed();
            if (name.endsWith(".monitor"))
                sources << name;
        }
    }
    if (sources != m_audioSources) {
        m_audioSources = sources;
        emit audioSourcesChanged();
    }
    if (!sources.isEmpty() && !sources.contains(m_audioSource)) {
        const RunResult sink = execute("pactl", {"get-default-sink"}, 5000);
        const QString defaultSink = QString::fromUtf8(sink.out).trimmed();
        QString preferred = defaultSink.isEmpty() ? QString() : defaultSink + ".monitor";
        if (!sources.contains(preferred))
            preferred = sources.value(0);
        if (!preferred.isEmpty() && preferred != m_audioSource) {
            m_audioSource = preferred;
            saveConfig();
            emit audioSourceChanged();
        }
    }
}

// A saved selection belongs to the monitor layout it was drawn on. When a
// monitor is unplugged or the layout changes (for example moving between a
// multi-monitor desk and a single-screen setup), forget the stale area instead
// of trying to capture coordinates that are no longer on any screen.
void Backend::recheckArea() {
    if (running() || m_selecting || !m_area.valid())
        return;

    const RunResult monitors = execute("hyprctl", {"monitors", "-j"}, 5000);
    if (!monitors.started || monitors.exitCode != 0 || monitors.out.trimmed().isEmpty())
        return;
    if (bookcap::areaOnScreen(m_area, monitors.out))
        return;

    m_area = {};
    ++m_previewRevision;
    m_previewUrl.clear();
    saveConfig();
    emit previewChanged();
    emit areaChanged();
    if (m_mode == QLatin1String("screen"))
        setStatus(tr("Page area is off the current screens."),
                  tr("Press A to select the page area again on this display layout."));
}

void Backend::refreshProblems() {
    if (m_mode == QLatin1String("screen"))
        recheckArea();

    QStringList problems;
    const auto missing = [&problems](const QStringList &tools) {
        for (const auto &tool : tools)
            if (QStandardPaths::findExecutable(tool).isEmpty())
                problems << tr("Missing %1.").arg(tool);
    };

    if (m_mode == QLatin1String("audio")) {
        missing({"parec", "ffmpeg", "voxtype"});
        if (QStandardPaths::findExecutable("voxtype").isEmpty() == false) {
            const QString models = QDir::homePath() + "/.local/share/voxtype/models";
            if (QDir(models).entryList({"*.bin"}, QDir::Files).isEmpty())
                problems << tr("No voxtype speech model is installed in %1.").arg(models);
        }
        refreshAudioSources();
    } else if (m_mode == QLatin1String("screen")) {
        missing({"grim", "wtype", "tesseract", "pdfunite", "magick"});
        if (QStandardPaths::findExecutable("hyprctl").isEmpty())
            problems << tr("Missing hyprctl; it is needed to focus the reader window.");
        if (qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE"))
            problems << tr("This does not look like a Hyprland session, so the reader "
                           "window cannot be focused.");
    } else {
        if (QStandardPaths::findExecutable("hyprctl").isEmpty())
            problems << tr("Missing hyprctl; it is needed to focus the reader window.");
        if (qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE"))
            problems << tr("This does not look like a Hyprland session, so the reader "
                           "window cannot be focused.");
    }
    setProblems(problems);
}

// Hyprland tiles new windows, so a helper opened next to the book steals width
// from the reader: the page area moves and the saved selection goes stale.
// Keeping our own window floating means the reader never changes size.
void Backend::placeWindow() {
    const auto ownWindow = [] {
        const RunResult clients = execute("hyprctl", {"clients", "-j"}, 5000);
        const QJsonArray list = QJsonDocument::fromJson(clients.out).array();
        for (const QJsonValue &value : list) {
            const QJsonObject client = value.toObject();
            if (client.value("class").toString() == QStringLiteral("bookcap"))
                return client;
        }
        return QJsonObject();
    };

    QJsonObject client = ownWindow();
    if (client.isEmpty())
        return;

    const QString selector = QStringLiteral("class:bookcap");
    if (!client.value("floating").toBool()) {
        // Hyprland 0.56 dispatches through Lua; older releases take the
        // keybind-style dispatcher.
        execute("hyprctl",
                {"dispatch",
                 QString("hl.dsp.window.float({ window = \"%1\", toggle = true })")
                     .arg(selector)},
                5000);
        client = ownWindow();
        if (!client.isEmpty() && !client.value("floating").toBool())
            execute("hyprctl", {"dispatch", "togglefloating", selector}, 5000);
        client = ownWindow();
        if (client.isEmpty() || !client.value("floating").toBool())
            return;
    }

    // A floating window keeps whatever size it was tiled at, so ask for the
    // size the window was designed with and put it in the middle.
    const QSize size = client.value("size").toArray().size() == 2
                           ? QSize(client.value("size").toArray().at(0).toInt(),
                                   client.value("size").toArray().at(1).toInt())
                           : QSize();
    if (size != QSize(780, 760)) {
        execute("hyprctl",
                {"dispatch",
                 QString("hl.dsp.window.resize({ window = \"%1\", x = 780, y = 760 })")
                     .arg(selector)},
                5000);
    }
    execute("hyprctl",
            {"dispatch",
             QString("hl.dsp.window.center({ window = \"%1\" })").arg(selector)},
            5000);
}

void Backend::chooseMode(const QString &mode) {
    if (running() || m_selecting)
        return;
    if (mode != QLatin1String("screen") && mode != QLatin1String("audio"))
        return;
    const bool changed = mode != m_mode;
    m_mode = mode;
    clearResult();
    emit modeChanged();
    refreshProblems();
    if (mode == QLatin1String("screen")) {
        recheckArea();
        setStatus(tr("Ready"), tr("Open the book at page one, then start the scan."));
    } else {
        setStatus(tr("Ready"), tr("Play the audiobook on this computer, then start recording."));
    }
    Q_UNUSED(changed);
}

void Backend::showChooser() {
    if (running() || m_selecting || m_mode.isEmpty())
        return;
    m_mode.clear();
    clearResult();
    emit modeChanged();
    refreshProblems();
    setStatus(tr("Ready"));
}

void Backend::startSelection(bool pointMode) {
    // Key repeat while the selector is open must not stack overlays.
    if (running() || m_selecting || m_mode != QLatin1String("screen"))
        return;
    m_selecting = true;
    m_selectionIsPoint = pointMode;

    if (pointMode)
        setStatus(tr("Selecting the next-page button…"),
                  tr("Click the reader's Next page button."));
    else
        setStatus(tr("Selecting the page area…"),
                  tr("Drag a box around the page on the screen."));
    emit minimizeRequested();

    // Give the compositor time to unmap our window so it is not in the frozen
    // screenshots the selector shows.
    QTimer::singleShot(380, this, [this] {
        if (!m_selector->start(m_selectionIsPoint ? Selector::Mode::Point
                                                  : Selector::Mode::Area))
            m_selecting = false;
    });
}

void Backend::selectArea() {
    startSelection(false);
}

void Backend::selectNextButton() {
    startSelection(true);
}

void Backend::capturePreview() {
    if (!m_area.valid()) {
        m_previewUrl.clear();
        emit previewChanged();
        return;
    }
    const QString directory = QDir::homePath() + "/.cache/bookcap";
    QDir().mkpath(directory);
    const QString path = directory + "/preview.png";
    const RunResult result =
        execute("grim", {"-g", m_area.grimGeometry(), "-t", "png", path}, 15000);
    if (result.exitCode != 0)
        return;

    // Show the page as it will appear in the PDF, not as it appears in the
    // reader's dark theme.
    const QImage page(path);
    if (!page.isNull() && bookcap::looksLikeDarkPage(page)) {
        const RunResult invert =
            execute("magick", {path, "-negate", path + ".light.png"}, 20000);
        if (invert.exitCode == 0) {
            QFile::remove(path);
            QFile::rename(path + ".light.png", path);
        } else {
            QFile::remove(path + ".light.png");
        }
    }

    m_previewUrl =
        QUrl::fromLocalFile(path).toString() + "?v=" + QString::number(m_previewRevision);
    emit previewChanged();
}

namespace {

// Resolves the output path, creating missing directories and never clobbering
// an existing file.
QString prepareOutputPath(const QString &configured, const QString &fallback,
                          const QString &defaultName) {
    QString output = bookcap::expandHome(configured.trimmed());
    if (output.isEmpty())
        output = fallback;
    if (output.endsWith('/'))
        output += defaultName;
    if (QFileInfo(output).suffix().compare("pdf", Qt::CaseInsensitive) != 0)
        output += ".pdf";
    QDir().mkpath(QFileInfo(output).absolutePath());
    return bookcap::uniqueFilePath(output);
}

}  // namespace

void Backend::startScan() {
    if (running() || m_mode != QLatin1String("screen"))
        return;

    refreshProblems();
    if (!m_problems.isEmpty()) {
        setStatus(tr("Cannot scan yet."), m_problems.first());
        emit failed(m_problems.first());
        return;
    }
    if (!m_area.valid()) {
        const QString message = tr("Select the page area first.");
        setStatus(tr("Cannot scan yet."), message);
        emit failed(message);
        return;
    }
    if (m_turnMode == QLatin1String("click") && !m_clickPointValid) {
        const QString message = tr("Pick the on-screen Next button, or choose a keyboard key.");
        setStatus(tr("Cannot scan yet."), message);
        emit failed(message);
        return;
    }

    const QString output = prepareOutputPath(m_output, defaultOutput(), "book.pdf");
    if (output != m_output) {
        m_output = output;
        emit outputChanged();
    }
    saveConfig();

    m_pages = 0;
    m_seconds = 0;
    m_resultPath.clear();
    m_sessionDir.clear();
    emit progressChanged();
    emit resultChanged();

    m_clock.start();
    m_tick.start();
    setActivity(QStringLiteral("scanning"));
    setStatus(tr("Scanning…"), tr("The window hides so it does not cover the page."));
    emit minimizeRequested();

    // Let the compositor finish hiding the window before the first screenshot.
    QTimer::singleShot(800, this, &Backend::launchWorker);
}

void Backend::launchWorker() {
    if (m_activity != QLatin1String("scanning"))
        return;

    ScanConfig config;
    config.area = m_area;
    config.output = m_output;
    config.language = m_language.trimmed().isEmpty() ? "eng" : m_language.trimmed();
    config.turnMode = m_turnMode == QLatin1String("click") ? "click" : "key";
    config.turnKey = m_turnKey.trimmed().isEmpty() ? "Right" : m_turnKey.trimmed();
    config.clickPoint = m_clickPoint;
    config.stateDir = bookcap::stateDirectory();

    m_worker = new ScanWorker(config);
    m_thread = new QThread(this);
    m_worker->moveToThread(m_thread);

    connect(m_thread, &QThread::started, m_worker, &ScanWorker::run);
    connect(m_worker, &ScanWorker::progress, this, &Backend::onWorkerProgress);
    connect(m_worker, &ScanWorker::finished, this, &Backend::onWorkerFinished);
    connect(m_worker, &ScanWorker::finished, m_thread, &QThread::quit);
    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_thread, &QThread::finished, this, [this] {
        m_thread = nullptr;
        m_worker = nullptr;
    });

    m_thread->start();
}

void Backend::onWorkerProgress(int pages) {
    m_pages = pages;
    emit progressChanged();
}

void Backend::onWorkerFinished(const QString &path, int pages, bool ok, const QString &note,
                               const QString &session) {
    m_tick.stop();
    setActivity(QStringLiteral("idle"));

    m_pages = pages;
    m_sessionDir = session;
    if (!path.isEmpty())
        m_resultPath = path;
    emit progressChanged();
    emit resultChanged();

    emit restoreRequested();
    setStatus(ok && !path.isEmpty() ? tr("Scan complete.") : tr("Scan stopped."), note);

    if (!path.isEmpty())
        emit finished(path);
    else if (!ok)
        emit failed(note);
    else
        emit finished(QString());
}

void Backend::startRecording() {
    if (running() || m_mode != QLatin1String("audio"))
        return;

    refreshProblems();
    if (!m_problems.isEmpty()) {
        setStatus(tr("Cannot record yet."), m_problems.first());
        emit failed(m_problems.first());
        return;
    }

    const QString output = prepareOutputPath(m_audioOutput, defaultAudioOutput(),
                                             "Audiobook transcript.pdf");
    if (output != m_audioOutput) {
        m_audioOutput = output;
        emit audioOutputChanged();
    }
    saveConfig();

    m_pages = 0;
    m_seconds = 0;
    m_resultPath.clear();
    m_sessionDir.clear();
    emit progressChanged();
    emit resultChanged();

    m_clock.start();
    m_tick.start();
    setActivity(QStringLiteral("recording"));
    setStatus(tr("Recording…"),
              tr("Play the audiobook on this computer. Press Space when it ends."));
    launchAudioWorker();
}

void Backend::launchAudioWorker() {
    AudioConfig config;
    config.output = m_audioOutput;
    config.source = m_audioSource;
    config.stateDir = bookcap::stateDirectory();

    m_audioWorker = new AudioWorker(config);
    m_audioThread = new QThread(this);
    m_audioWorker->moveToThread(m_audioThread);

    connect(m_audioThread, &QThread::started, m_audioWorker, &AudioWorker::run);
    connect(m_audioWorker, &AudioWorker::phaseChanged, this, &Backend::onAudioPhase);
    connect(m_audioWorker, &AudioWorker::progress, this, &Backend::onAudioProgress);
    connect(m_audioWorker, &AudioWorker::finished, this, &Backend::onAudioFinished);
    connect(m_audioWorker, &AudioWorker::finished, m_audioThread, &QThread::quit);
    connect(m_audioThread, &QThread::finished, m_audioWorker, &QObject::deleteLater);
    connect(m_audioThread, &QThread::finished, this, [this] {
        m_audioThread = nullptr;
        m_audioWorker = nullptr;
    });

    m_audioThread->start();
}

void Backend::onAudioPhase(const QString &phase) {
    if (phase == QLatin1String("recording")) {
        setActivity(QStringLiteral("recording"));
        setStatus(tr("Recording…"),
                  tr("Play the audiobook on this computer. Press Space when it ends."));
    } else if (phase == QLatin1String("transcribing")) {
        setActivity(QStringLiteral("transcribing"));
        setStatus(tr("Transcribing…"),
                  tr("Turning the recording into text on this computer."));
    }
}

void Backend::onAudioProgress(int segments) {
    m_pages = segments;
    emit progressChanged();
}

void Backend::onAudioFinished(const QString &path, int segments, bool ok, const QString &note,
                              const QString &session) {
    m_tick.stop();
    setActivity(QStringLiteral("idle"));

    m_pages = segments;
    m_sessionDir = session;
    if (!path.isEmpty())
        m_resultPath = path;
    emit progressChanged();
    emit resultChanged();

    setStatus(ok && !path.isEmpty() ? tr("Transcript ready.") : tr("Transcription stopped."),
              note);

    if (!path.isEmpty())
        emit finished(path);
    else if (!ok)
        emit failed(note);
    else
        emit finished(QString());
}

void Backend::stopWork() {
    if (!running())
        return;
    if (m_activity == QLatin1String("recording") || m_activity == QLatin1String("transcribing")) {
        setStatus(tr("Stopping…"), tr("Finishing the current step."));
        stopWorker();
        return;
    }
    setStatus(tr("Stopping…"), tr("Finishing the page that is being captured."));
    stopWorker();
}

void Backend::stopWorker() {
    if (m_worker)
        m_worker->requestStop();
    if (m_audioWorker)
        m_audioWorker->requestStop();
    QDir().mkpath(bookcap::stateDirectory());
    QFile file(bookcap::stopFile());
    if (file.open(QIODevice::WriteOnly))
        file.close();
}

void Backend::openResult() {
    if (m_resultPath.isEmpty())
        return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_resultPath));
}

void Backend::openSession() {
    if (m_sessionDir.isEmpty())
        m_sessionDir = bookcap::stateDirectory();
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_sessionDir));
}

#include "backend.moc"
