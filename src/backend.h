// Owns the window's state and runs the scan. The heavy lifting (grim,
// tesseract, wtype, pdfunite) happens in a worker thread so the window keeps
// painting while a page is captured and recognised.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include "util.h"

class QThread;
class ScanWorker;

struct ScanConfig {
    bookcap::Area area;
    QString output;
    QString language = "eng";
    int maxPages = 1500;
    QString stateDir;
};

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString detail READ detail NOTIFY detailChanged)
    Q_PROPERTY(bool areaValid READ areaValid NOTIFY areaChanged)
    Q_PROPERTY(QString areaText READ areaText NOTIFY areaChanged)
    Q_PROPERTY(QString previewUrl READ previewUrl NOTIFY previewChanged)
    Q_PROPERTY(int pages READ pages NOTIFY progressChanged)
    Q_PROPERTY(int seconds READ seconds NOTIFY progressChanged)
    Q_PROPERTY(QString output READ output WRITE setOutput NOTIFY outputChanged)
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
    Q_PROPERTY(QStringList problems READ problems NOTIFY problemsChanged)
    Q_PROPERTY(bool hasResult READ hasResult NOTIFY resultChanged)
    Q_PROPERTY(QString resultPath READ resultPath NOTIFY resultChanged)
    Q_PROPERTY(QString sessionDir READ sessionDir NOTIFY resultChanged)

public:
    explicit Backend(QObject *parent = nullptr);
    ~Backend() override;

    bool running() const { return m_running; }
    QString status() const { return m_status; }
    QString detail() const { return m_detail; }
    bool areaValid() const { return m_area.valid(); }
    QString areaText() const { return m_area.valid() ? m_area.display() : QString(); }
    QString previewUrl() const { return m_previewUrl; }
    int pages() const { return m_pages; }
    int seconds() const { return m_seconds; }
    QString output() const { return m_output; }
    void setOutput(const QString &output);
    QString language() const { return m_language; }
    void setLanguage(const QString &language);
    QStringList problems() const { return m_problems; }
    bool hasResult() const { return !m_resultPath.isEmpty(); }
    QString resultPath() const { return m_resultPath; }
    QString sessionDir() const { return m_sessionDir; }

    Q_INVOKABLE void refreshProblems();
    Q_INVOKABLE void placeWindow();
    Q_INVOKABLE void selectArea();
    Q_INVOKABLE void startScan();
    Q_INVOKABLE void cancelScan();
    Q_INVOKABLE void openResult();
    Q_INVOKABLE void openSession();

signals:
    void runningChanged();
    void statusChanged();
    void detailChanged();
    void areaChanged();
    void previewChanged();
    void progressChanged();
    void outputChanged();
    void languageChanged();
    void problemsChanged();
    void resultChanged();

    // The window gets out of the way so it never covers the captured region.
    void minimizeRequested();
    void restoreRequested();

    void failed(const QString &message);
    void finished(const QString &path);

private:
    void loadConfig();
    void saveConfig();
    void setRunning(bool running);
    void setStatus(const QString &status, const QString &detail = {});
    void setProblems(const QStringList &problems);
    void launchWorker();
    void onWorkerProgress(int pages);
    void onWorkerFinished(const QString &path, int pages, bool ok, const QString &note,
                          const QString &session);
    void capturePreview();
    void stopWorker();

    bookcap::Area m_area;
    QString m_output;
    QString m_language = "eng";
    QString m_previewUrl;
    QString m_status = tr("Ready");
    QString m_detail;
    QStringList m_problems;

    bool m_running = false;
    bool m_selecting = false;
    int m_pages = 0;
    int m_seconds = 0;
    QString m_resultPath;
    QString m_sessionDir;

    ScanWorker *m_worker = nullptr;
    QThread *m_thread = nullptr;
    QTimer m_tick;
    QElapsedTimer m_clock;
    int m_previewRevision = 0;
};
