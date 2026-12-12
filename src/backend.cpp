#include "backend.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSharedPointer>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>

#include <atomic>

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

QString defaultOutput() {
    const QString documents = QDir::homePath() + "/Documents";
    const QString directory = QDir(documents).exists() ? documents : QDir::homePath();
    return directory + "/Kindle book.pdf";
}

bool looksLikeMetric(const QString &output) {
    static const QRegularExpression pattern(
        R"(^\s*[0-9]*\.?[0-9]+(?:[eE][-+]?[0-9]+)?(?:\s*\(\s*[0-9]*\.?[0-9]+(?:[eE][-+]?[0-9]+)?\s*\))?\s*$)");
    return pattern.match(output.trimmed()).hasMatch();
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
            // Never type into whatever happens to be focused: re-focus first.
            if (!focusTarget(target.address, &error)) {
                failed = true;
                break;
            }

            const QString image =
                QString("%1/capture-%2.png").arg(session).arg(pages + 1, 4, 10, QChar('0'));
            if (!captureStable(image, &error)) {
                failed = true;
                break;
            }

            if (!previous.isEmpty()) {
                double difference = 1.0;
                if (!imageDifference(previous, image, &difference, &error)) {
                    failed = true;
                    break;
                }
                if (difference < 0.002) {
                    stopNote = tr("The last page was reached.");
                    break;
                }
            }

            const QString base =
                QString("%1/page-%2").arg(session).arg(pages + 1, 4, 10, QChar('0'));
            QString text;
            if (!ocr(image, base, &text, &error)) {
                failed = true;
                break;
            }
            if (bookcap::looksLikeEndOfBook(text)) {
                stopNote = tr("The end of the book was reached.");
                break;
            }

            ++pages;
            pdfs << base + ".pdf";
            texts << text;
            // No desktop notifications while capturing: a popup over the
            // reader would otherwise land in the next page.
            emit progress(pages);

            previous = image;

            if (pages >= m_config.maxPages)
                continue;
            if (!sendRight(&error)) {
                failed = true;
                break;
            }
            // Give the reader a moment to start rendering the next page; the
            // stability check then waits for the animation to stop.
            QThread::msleep(900);
        }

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
            *error = tr("The selected page area is not inside the reader window. "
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
        while (difference >= 0.002 && timer.elapsed() < 9000) {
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

        if (difference >= 0.02) {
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

    bool ocr(const QString &image, const QString &base, QString *text, QString *error) {
        const QImage page(image);
        if (m_dpi == 0) {
            // Aim for a six-inch-wide PDF page; the reader's own layout is
            // portrait, so the height follows naturally.
            m_dpi = page.isNull() ? 300 : qBound(150, qRound(page.width() / 6.0), 450);
        }

        if (bookcap::looksLikeDarkPage(page)) {
            const QString lightened = image + ".light.png";
            const RunResult result = execute("magick", {image, "-negate", lightened}, 20000);
            if (result.exitCode == 0) {
                QFile::remove(image);
                QFile::rename(lightened, image);
            } else {
                QFile::remove(lightened);
            }
        }

        QStringList arguments{image, base, "-l", m_config.language, "--dpi",
                              QString::number(m_dpi), "pdf", "txt"};
        const RunResult result = execute("tesseract", arguments, 180000);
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

    bool sendRight(QString *error) {
        const RunResult result = execute("wtype", {"-k", "Right"}, 5000);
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

Backend::Backend(QObject *parent) : QObject(parent) {
    m_tick.setInterval(1000);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        if (!m_running)
            return;
        const int seconds = int(m_clock.elapsed() / 1000);
        if (seconds != m_seconds) {
            m_seconds = seconds;
            emit progressChanged();
        }
    });

    loadConfig();
    refreshProblems();
    // The window is not mapped yet, so the preview shows the reader, not us.
    if (m_area.valid())
        capturePreview();
}

Backend::~Backend() {
    stopWorker();
    if (m_thread) {
        m_thread->quit();
        if (!m_thread->wait(20000)) {
            m_thread->terminate();
            m_thread->wait(2000);
        }
    }
}

void Backend::loadConfig() {
    m_output = defaultOutput();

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

void Backend::setRunning(bool running) {
    if (running == m_running)
        return;
    m_running = running;
    emit runningChanged();
}

void Backend::setStatus(const QString &status, const QString &detail) {
    bool changed = false;
    if (status != m_status) {
        m_status = status;
        emit statusChanged();
        changed = true;
    }
    if (detail != m_detail) {
        m_detail = detail;
        emit detailChanged();
        changed = true;
    }
    Q_UNUSED(changed);
}

void Backend::setProblems(const QStringList &problems) {
    if (problems == m_problems)
        return;
    m_problems = problems;
    emit problemsChanged();
}

void Backend::refreshProblems() {
    QStringList problems;
    const QStringList required{"grim", "slurp", "wtype", "tesseract", "pdfunite", "magick"};
    for (const auto &tool : required)
        if (QStandardPaths::findExecutable(tool).isEmpty())
            problems << tr("Missing %1.").arg(tool);

    if (QStandardPaths::findExecutable("hyprctl").isEmpty())
        problems << tr("Missing hyprctl; it is needed to focus the reader window.");
    if (qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE"))
        problems << tr("This does not look like a Hyprland session, so the reader "
                       "window cannot be focused.");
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

void Backend::selectArea() {
    // Key repeat while the selector is open must not stack overlays.
    if (m_running || m_selecting)
        return;
    m_selecting = true;

    setStatus(tr("Selecting the page area…"), tr("Drag a box around the page text only."));
    emit minimizeRequested();

    QTimer::singleShot(700, this, [this] {
        auto *process = new QProcess(this);
        auto done = QSharedPointer<bool>::create(false);

        auto finish = [this, process, done](bool ok, const QString &output) {
            if (*done)
                return;
            *done = true;
            m_selecting = false;
            process->deleteLater();

            bookcap::Area area;
            if (ok)
                area = bookcap::parseArea(output);

            if (!area.valid()) {
                emit restoreRequested();
                setStatus(tr("Area selection cancelled."));
                return;
            }

            m_area = area;
            ++m_previewRevision;
            saveConfig();
            emit areaChanged();
            // Capture the preview before the window comes back, otherwise the
            // window would be in its own screenshot.
            capturePreview();
            emit restoreRequested();
            setStatus(tr("Page area selected."),
                      tr("Open the book at page one, then start the scan."));
        };

        connect(process, &QProcess::errorOccurred, this,
                [finish](QProcess::ProcessError) { finish(false, {}); });
        connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [finish, process](int code, QProcess::ExitStatus status) {
                    finish(status == QProcess::NormalExit && code == 0,
                           QString::fromUtf8(process->readAllStandardOutput()));
                });
        process->start("slurp", {"-d", "-f", "%x %y %w %h"});
    });
}

void Backend::capturePreview() {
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

void Backend::startScan() {
    if (m_running)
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

    QString output = bookcap::expandHome(m_output.trimmed());
    if (output.isEmpty())
        output = defaultOutput();
    if (output.endsWith('/'))
        output += "book.pdf";
    if (QFileInfo(output).suffix().compare("pdf", Qt::CaseInsensitive) != 0)
        output += ".pdf";
    QDir().mkpath(QFileInfo(output).absolutePath());
    output = bookcap::uniqueFilePath(output);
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
    setRunning(true);
    setStatus(tr("Scanning…"), tr("The window minimizes so it does not cover the page."));
    emit minimizeRequested();

    // Let the compositor finish minimizing before the first screenshot.
    QTimer::singleShot(800, this, &Backend::launchWorker);
}

void Backend::launchWorker() {
    if (!m_running)
        return;

    ScanConfig config;
    config.area = m_area;
    config.output = m_output;
    config.language = m_language.trimmed().isEmpty() ? "eng" : m_language.trimmed();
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
    setRunning(false);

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

void Backend::cancelScan() {
    if (!m_running || !m_worker)
        return;
    setStatus(tr("Stopping…"), tr("Finishing the page that is being captured."));
    stopWorker();
}

void Backend::stopWorker() {
    if (m_worker)
        m_worker->requestStop();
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
