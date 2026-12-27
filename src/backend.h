// Owns the window's state and runs the capture jobs. A screen-book scan turns
// pages of any on-screen reader into one searchable PDF; an audiobook session
// records the computer's audio and transcribes it to text. The heavy lifting
// (grim, tesseract, wtype, virtual-pointer clicks, pdfunite, parec, ffmpeg,
// voxtype) happens on worker threads so the window keeps painting.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPoint>
#include <QStringList>
#include <QTimer>

#include "util.h"

class QThread;
class ScanWorker;
class AudioWorker;
class Selector;
class Theme;

struct ScanConfig {
    bookcap::Area area;
    QString output;
    QString language = "eng";
    QString turnMode = "key";  // "key" or "click"
    QString turnKey = "Right";
    QPoint clickPoint;
    int maxPages = 1500;
    QString stateDir;
};

struct AudioConfig {
    QString output;
    QString source;
    QString stateDir;
};

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString activity READ activity NOTIFY activityChanged)
    Q_PROPERTY(QString mode READ mode NOTIFY modeChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString detail READ detail NOTIFY detailChanged)
    Q_PROPERTY(bool areaValid READ areaValid NOTIFY areaChanged)
    Q_PROPERTY(QString areaText READ areaText NOTIFY areaChanged)
    Q_PROPERTY(QString previewUrl READ previewUrl NOTIFY previewChanged)
    Q_PROPERTY(QString turnMode READ turnMode WRITE setTurnMode NOTIFY turnModeChanged)
    Q_PROPERTY(QString turnKey READ turnKey WRITE setTurnKey NOTIFY turnKeyChanged)
    Q_PROPERTY(bool clickPointValid READ clickPointValid NOTIFY clickPointChanged)
    Q_PROPERTY(QString clickPointText READ clickPointText NOTIFY clickPointChanged)
    Q_PROPERTY(int pages READ pages NOTIFY progressChanged)
    Q_PROPERTY(int seconds READ seconds NOTIFY progressChanged)
    Q_PROPERTY(QString output READ output WRITE setOutput NOTIFY outputChanged)
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
    Q_PROPERTY(QString audioOutput READ audioOutput WRITE setAudioOutput NOTIFY audioOutputChanged)
    Q_PROPERTY(QString audioSource READ audioSource WRITE setAudioSource NOTIFY audioSourceChanged)
    Q_PROPERTY(QStringList audioSources READ audioSources NOTIFY audioSourcesChanged)
    Q_PROPERTY(QStringList problems READ problems NOTIFY problemsChanged)
    Q_PROPERTY(bool hasResult READ hasResult NOTIFY resultChanged)
    Q_PROPERTY(QString resultPath READ resultPath NOTIFY resultChanged)
    Q_PROPERTY(QString sessionDir READ sessionDir NOTIFY resultChanged)

public:
    explicit Backend(Theme *theme, QObject *parent = nullptr);
    ~Backend() override;

    bool running() const { return m_activity != "idle"; }
    QString activity() const { return m_activity; }
    QString mode() const { return m_mode; }
    QString status() const { return m_status; }
    QString detail() const { return m_detail; }
    bool areaValid() const { return m_area.valid(); }
    QString areaText() const { return m_area.valid() ? m_area.display() : QString(); }
    QString previewUrl() const { return m_previewUrl; }
    QString turnMode() const { return m_turnMode; }
    void setTurnMode(const QString &turnMode);
    QString turnKey() const { return m_turnKey; }
    void setTurnKey(const QString &turnKey);
    bool clickPointValid() const { return m_clickPointValid; }
    QString clickPointText() const;
    int pages() const { return m_pages; }
    int seconds() const { return m_seconds; }
    QString output() const { return m_output; }
    void setOutput(const QString &output);
    QString language() const { return m_language; }
    void setLanguage(const QString &language);
    QString audioOutput() const { return m_audioOutput; }
    void setAudioOutput(const QString &audioOutput);
    QString audioSource() const { return m_audioSource; }
    void setAudioSource(const QString &audioSource);
    QStringList audioSources() const { return m_audioSources; }
    QStringList problems() const { return m_problems; }
    bool hasResult() const { return !m_resultPath.isEmpty(); }
    QString resultPath() const { return m_resultPath; }
    QString sessionDir() const { return m_sessionDir; }

    Q_INVOKABLE void refreshProblems();
    Q_INVOKABLE void placeWindow();
    Q_INVOKABLE void chooseMode(const QString &mode);
    Q_INVOKABLE void showChooser();
    Q_INVOKABLE void selectArea();
    Q_INVOKABLE void selectNextButton();
    Q_INVOKABLE void startScan();
    Q_INVOKABLE void startRecording();
    Q_INVOKABLE void stopWork();
    Q_INVOKABLE void openResult();
    Q_INVOKABLE void openSession();

signals:
    void runningChanged();
    void activityChanged();
    void modeChanged();
    void statusChanged();
    void detailChanged();
    void areaChanged();
    void previewChanged();
    void turnModeChanged();
    void turnKeyChanged();
    void clickPointChanged();
    void progressChanged();
    void outputChanged();
    void languageChanged();
    void audioOutputChanged();
    void audioSourceChanged();
    void audioSourcesChanged();
    void problemsChanged();
    void resultChanged();

    // The window gets out of the way so it never covers the captured region.
    void minimizeRequested();
    void restoreRequested();

    void failed(const QString &message);
    void finished(const QString &path);

private:
    void recheckArea();
    void refreshAudioSources();
    void loadConfig();
    void saveConfig();
    void setActivity(const QString &activity);
    void setStatus(const QString &status, const QString &detail = {});
    void setProblems(const QStringList &problems);
    void launchWorker();
    void launchAudioWorker();
    void onWorkerProgress(int pages);
    void onWorkerFinished(const QString &path, int pages, bool ok, const QString &note,
                          const QString &session);
    void onAudioPhase(const QString &phase);
    void onAudioProgress(int segments);
    void onAudioFinished(const QString &path, int segments, bool ok, const QString &note,
                         const QString &session);
    void capturePreview();
    void stopWorker();
    void clearResult();
    void startSelection(bool pointMode);

    Theme *m_theme = nullptr;
    Selector *m_selector = nullptr;

    bookcap::Area m_area;
    QString m_mode;  // "" while the start screen asks what to capture
    QString m_output;
    QString m_language = "eng";
    QString m_turnMode = "key";
    QString m_turnKey = "Right";
    QPoint m_clickPoint;
    bool m_clickPointValid = false;
    QString m_audioOutput;
    QString m_audioSource;
    QStringList m_audioSources;
    QString m_previewUrl;
    QString m_status = tr("Ready");
    QString m_detail;
    QStringList m_problems;

    QString m_activity = "idle";
    bool m_selecting = false;
    bool m_selectionIsPoint = false;
    int m_pages = 0;
    int m_seconds = 0;
    QString m_resultPath;
    QString m_sessionDir;

    ScanWorker *m_worker = nullptr;
    AudioWorker *m_audioWorker = nullptr;
    QThread *m_thread = nullptr;
    QThread *m_audioThread = nullptr;
    QTimer m_tick;
    QElapsedTimer m_clock;
    int m_previewRevision = 0;
};
