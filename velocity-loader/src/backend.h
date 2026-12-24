#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <QList>

#include <functional>

// The loader's state and work: finding the built library, keeping the preload
// symlink and CS2 launch script ready, and starting the game through Steam so
// Steam's own single-instance handling stays intact.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString errorCode READ errorCode NOTIFY changed)
    Q_PROPERTY(QString detail READ detail NOTIFY changed)
    Q_PROPERTY(bool libraryAvailable READ libraryAvailable NOTIFY changed)
    Q_PROPERTY(QString libraryChannel READ libraryChannel NOTIFY changed)
    Q_PROPERTY(QString libraryPath READ libraryPath NOTIFY changed)
    Q_PROPERTY(QString preloadPath READ preloadPath NOTIFY changed)
    Q_PROPERTY(QString projectDir READ projectDir NOTIFY changed)
    Q_PROPERTY(bool steamRunning READ steamRunning NOTIFY changed)
    Q_PROPERTY(bool gameRunning READ gameRunning NOTIFY changed)
    Q_PROPERTY(bool cs2Found READ cs2Found NOTIFY changed)
    Q_PROPERTY(bool patched READ patched NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)

public:
    struct Options {
        QString home;
        QString steamRoot;
        QString projectDir;
        QString steamExecutable;
        std::function<bool(const QString &)> processRunning;
    };

    explicit Backend(QObject *parent = nullptr);
    explicit Backend(const Options &options, QObject *parent = nullptr);
    ~Backend() override;

    QString state() const { return m_state; }
    QString errorCode() const { return m_errorCode; }
    QString detail() const { return m_detail; }
    bool libraryAvailable() const { return m_libraryAvailable; }
    QString libraryChannel() const { return m_libraryChannel; }
    QString libraryPath() const { return m_libraryPath; }
    QString preloadPath() const { return m_preloadPath; }
    QString projectDir() const { return m_projectDir; }
    bool steamRunning() const { return m_steamRunning; }
    bool gameRunning() const { return m_gameRunning; }
    bool cs2Found() const { return m_cs2Found; }
    bool patched() const { return m_patched; }
    double progress() const { return m_progress; }
    bool busy() const { return m_launchPending; }

    Q_INVOKABLE void launch();
    Q_INVOKABLE void stopGame();
    Q_INVOKABLE void setActive(bool active);
    Q_INVOKABLE void refresh();

signals:
    void changed();

private:
    void discoverLibrary();
    bool scriptPatched() const;
    bool preparePreloadLink();
    bool patchCs2Script();
    bool unpatchCs2Script();
    void startSteamLaunch();
    void poll();
    void updateTimer();
    void setError(const QString &code, const QString &detail = {});
    bool processIsRunning(const QString &comm) const;
    bool defaultProcessRunning(const QString &comm) const;
    QList<qint64> matchingPids(const QString &comm) const;

    QString m_home;
    QString m_steamRoot;
    QString m_projectDir;
    QString m_steamExecutable;
    QString m_preloadDir;
    QString m_preloadPath;
    QString m_armPath;
    QString m_cs2Script;
    QString m_libraryPath;
    QString m_libraryChannel;
    std::function<bool(const QString &)> m_processRunning;

    QString m_state = "ready";
    QString m_errorCode;
    QString m_detail;
    bool m_libraryAvailable = false;
    bool m_steamRunning = false;
    bool m_gameRunning = false;
    bool m_cs2Found = false;
    bool m_patched = false;
    double m_progress = 0.0;
    bool m_active = true;
    bool m_launchPending = false;
    QElapsedTimer m_launchClock;
    QTimer m_timer;
};
