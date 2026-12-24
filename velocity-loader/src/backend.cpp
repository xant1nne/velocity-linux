#include "backend.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <sys/types.h>
#include <unistd.h>

namespace {

bool fileExists(const QString &path) {
    return QFileInfo(path).isFile();
}

QString firstExisting(const QStringList &paths) {
    for (const QString &path : paths)
        if (QFileInfo::exists(path))
            return path;
    return {};
}

} // namespace

Backend::Backend(QObject *parent) : Backend(Options{}, parent) {}

Backend::Backend(const Options &options, QObject *parent) : QObject(parent) {
    m_home = options.home.isEmpty() ? QDir::homePath() : options.home;
    m_processRunning = options.processRunning;

    if (!options.steamRoot.isEmpty()) {
        m_steamRoot = options.steamRoot;
    } else {
        const QString envSteam = qEnvironmentVariable("STEAM_ROOT");
        m_steamRoot = !envSteam.isEmpty()
                          ? envSteam
                          : firstExisting({m_home + "/.local/share/Steam", m_home + "/.steam/steam"});
        if (m_steamRoot.isEmpty())
            m_steamRoot = m_home + "/.local/share/Steam";
    }

    m_preloadDir = m_home + "/.local/lib/velocity";
    m_preloadPath = m_preloadDir + "/libvelocity.so";
    m_armPath = m_preloadDir + "/.arm_once";
    m_cs2Script = m_steamRoot + "/steamapps/common/Counter-Strike Global Offensive/game/cs2.sh";
    m_steamExecutable = options.steamExecutable;
    if (m_steamExecutable.isEmpty())
        m_steamExecutable = QStandardPaths::findExecutable("steam");

    const QString envProject = options.projectDir.isEmpty() ? qEnvironmentVariable("VELOCITY_ROOT") : QString();
    m_projectDir = !options.projectDir.isEmpty() ? options.projectDir : envProject;
    if (m_projectDir.isEmpty()) {
        m_projectDir = firstExisting({m_home + "/Projects/velocity-linux",
                                      m_home + "/velocity-cs2",
                                      m_home + "/Work/velocity-cs2",
                                      m_home + "/Downloads/Telegram Desktop/velocity-linux",
                                      m_home + "/velocity-linux", m_home + "/Work/velocity-linux"});
    }
    if (m_projectDir.isEmpty()) {
        // A previous run's symlink still points at the library, so its project
        // directory can be recovered without hard-coding a download folder.
        const QString target = QFileInfo(m_preloadPath).canonicalFilePath();
        if (!target.isEmpty()) {
            QDir dir = QFileInfo(target).dir();
            if (dir.cdUp() && dir.cdUp())
                m_projectDir = dir.absolutePath();
        }
    }

    // Clean up any stale patch left behind by a previous crashed run so normal
    // Steam launches never preload libvelocity.so on their own.
    if (scriptPatched())
        unpatchCs2Script();

    m_timer.setInterval(700);
    connect(&m_timer, &QTimer::timeout, this, &Backend::poll);
    refresh();
}

Backend::~Backend() {
    if (scriptPatched() || QFileInfo::exists(m_armPath))
        unpatchCs2Script();
}

bool Backend::scriptPatched() const {
    QFile file(m_cs2Script);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    return file.readAll().contains("# velocity-loader: preload");
}

void Backend::discoverLibrary() {
    QString release = m_projectDir + "/bin/release/libvelocity.so";
    QString development = m_projectDir + "/bin/development/libvelocity.so";
    if (fileExists(release)) {
        m_libraryPath = release;
        m_libraryChannel = "release";
        m_libraryAvailable = true;
    } else if (fileExists(development)) {
        m_libraryPath = development;
        m_libraryChannel = "development";
        m_libraryAvailable = true;
    } else {
        m_libraryPath.clear();
        m_libraryChannel.clear();
        m_libraryAvailable = false;
    }
}

void Backend::refresh() {
    const bool hadLibrary = m_libraryAvailable;
    const QString oldPath = m_libraryPath;
    const QString oldChannel = m_libraryChannel;
    discoverLibrary();
    const bool steam = processIsRunning("steam");
    const bool game = processIsRunning("cs2");
    const bool cs2Found = fileExists(m_cs2Script);
    const bool patched = scriptPatched();
    bool changedFlag = steam != m_steamRunning || game != m_gameRunning || hadLibrary != m_libraryAvailable
                       || oldPath != m_libraryPath || oldChannel != m_libraryChannel
                       || cs2Found != m_cs2Found || patched != m_patched;
    m_steamRunning = steam;
    m_gameRunning = game;
    m_cs2Found = cs2Found;
    m_patched = patched;
    if (game) m_progress = 1.0;
    else if (!m_launchPending && m_state != "error") m_progress = 0.0;

    if (m_launchPending) {
        if (game) {
            m_launchPending = false;
            unpatchCs2Script();
            m_patched = scriptPatched();
            m_state = "running";
            m_progress = 1.0;
            m_errorCode.clear();
            m_detail.clear();
            changedFlag = true;
            updateTimer();
        }
    } else if (game) {
        if (m_state != "running") {
            m_state = "running";
            m_progress = 1.0;
            changedFlag = true;
        }
    } else if (m_state == "running") {
        m_state = "ready";
        m_progress = 0.0;
        changedFlag = true;
    } else if (m_state == "error" && m_errorCode == "no-library" && m_libraryAvailable) {
        m_state = "ready";
        m_errorCode.clear();
        m_detail.clear();
        changedFlag = true;
    }
    if (changedFlag)
        emit changed();
}

void Backend::setActive(bool active) {
    if (m_active == active)
        return;
    m_active = active;
    if (active)
        refresh();
    updateTimer();
}

void Backend::updateTimer() {
    if (m_active || m_launchPending) {
        if (!m_timer.isActive())
            m_timer.start();
    } else {
        m_timer.stop();
    }
}

void Backend::setError(const QString &code, const QString &detail) {
    m_state = "error";
    m_errorCode = code;
    m_detail = detail;
    emit changed();
}

bool Backend::preparePreloadLink() {
    if (!QDir().mkpath(m_preloadDir))
        return false;
    // LD_PRELOAD splits on spaces and the project often lives under a folder
    // with spaces, so the fixed, space-free symlink is what gets preloaded.
    QFile::remove(m_preloadPath);
    if (!QFile::link(m_libraryPath, m_preloadPath))
        return false;
    return QFileInfo(m_preloadPath).exists();
}

bool Backend::unpatchCs2Script() {
    QFile::remove(m_armPath);
    QFile file(m_cs2Script);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QByteArray content = file.readAll();
    const QFileDevice::Permissions perms = file.permissions();
    file.close();

    const QByteArray original = content;
    for (const QByteArray &id : {QByteArray("yandere-loader"), QByteArray("velocity-loader")}) {
        const QByteArray marker = "# " + id + ": preload";
        for (;;) {
            const qsizetype markerAt = content.indexOf(marker);
            if (markerAt < 0)
                break;
            qsizetype start = markerAt;
            if (start > 0 && content.at(start - 1) == '\n')
                --start;
            const qsizetype fiAt = content.indexOf("\nfi", markerAt);
            if (fiAt < 0)
                break;
            qsizetype end = fiAt + 3;
            if (end < content.size() && content.at(end) == '\n')
                ++end;
            if (end < content.size() && content.at(end) == '\n')
                ++end;
            content.remove(start, end - start);
        }
    }
    content.replace("\n\n\n", "\n\n");
    if (content == original)
        return true;

    QSaveFile output(m_cs2Script);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly))
        return false;
    if (output.write(content) != content.size()) {
        output.cancelWriting();
        return false;
    }
    if (!output.commit())
        return false;
    QFile::setPermissions(m_cs2Script, perms);
    return true;
}

bool Backend::patchCs2Script() {
    QFile file(m_cs2Script);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QByteArray content = file.readAll();
    const QFileDevice::Permissions perms = file.permissions();
    file.close();

    // Remove any earlier loader block (including the old Yandere/velocity
    // markers) so the script can never preload two libraries at once.
    for (const QByteArray &id : {QByteArray("yandere-loader"), QByteArray("velocity-loader")}) {
        const QByteArray marker = "# " + id + ": preload";
        for (;;) {
            const qsizetype markerAt = content.indexOf(marker);
            if (markerAt < 0)
                break;
            qsizetype start = markerAt;
            if (start > 0 && content.at(start - 1) == '\n')
                --start;
            const qsizetype fiAt = content.indexOf("\nfi", markerAt);
            if (fiAt < 0)
                break;
            qsizetype end = fiAt + 3;
            if (end < content.size() && content.at(end) == '\n')
                ++end;
            if (end < content.size() && content.at(end) == '\n')
                ++end;
            content.remove(start, end - start);
        }
    }
    content.replace("\n\n\n", "\n\n");

    const QByteArray anchor = "STATUS=42";
    const qsizetype at = content.indexOf(anchor);
    if (at < 0)
        return false;

    // Create one-shot arm file so even if the loader is killed before restoring
    // cs2.sh, cs2.sh disarms itself on first launch and normal Steam starts stay clean.
    {
        QFile arm(m_armPath);
        if (!arm.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        arm.write("1\n");
        arm.close();
    }

    const QByteArray path = m_preloadPath.toUtf8();
    const QByteArray armPath = m_armPath.toUtf8();
    QByteArray block;
    block += "\n";
    block += "# velocity-loader: preload the internal library into cs2 only\n";
    block += "if [ \"$UNAME\" == \"Linux\" ] && [ \"$DEDICATED_SERVER\" == \"0\" ] && [ -f \"" + armPath + "\" ] && [ -f \"" + path + "\" ]; then\n";
    block += "    rm -f \"" + armPath + "\"\n";
    block += "    export LD_PRELOAD=\"" + path + "${LD_PRELOAD:+:$LD_PRELOAD}\"\n";
    block += "fi\n\n";
    content.insert(at, block);

    QSaveFile output(m_cs2Script);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly))
        return false;
    if (output.write(content) != content.size()) {
        output.cancelWriting();
        return false;
    }
    if (!output.commit())
        return false;
    QFile::setPermissions(m_cs2Script, perms);
    return true;
}

void Backend::launch() {
    if (m_launchPending)
        return;

    discoverLibrary();
    if (!m_libraryAvailable) {
        setError("no-library", m_projectDir.isEmpty() ? m_home : m_projectDir);
        return;
    }
    if (processIsRunning("cs2")) {
        m_gameRunning = true;
        m_launchPending = false;
        m_state = "running";
        m_errorCode.clear();
        m_detail.clear();
        emit changed();
        return;
    }
    if (!preparePreloadLink()) {
        setError("preload-link", m_preloadPath);
        return;
    }
    if (!patchCs2Script()) {
        setError("patch-failed", m_cs2Script);
        return;
    }
    m_patched = true;

    m_errorCode.clear();
    m_detail.clear();
    m_launchPending = true;
    m_progress = 0.35;
    m_launchClock.restart();
    m_state = processIsRunning("steam") ? "launching" : "starting-steam";
    emit changed();
    updateTimer();
    startSteamLaunch();
}

void Backend::startSteamLaunch() {
    if (m_steamExecutable.isEmpty() || !QProcess::startDetached(m_steamExecutable, {"-applaunch", "730"})) {
        m_launchPending = false;
        unpatchCs2Script();
        m_patched = scriptPatched();
        setError("steam-failed");
        updateTimer();
    }
}

void Backend::poll() {
    const bool steam = processIsRunning("steam");
    const bool game = processIsRunning("cs2");
    const bool cs2Found = fileExists(m_cs2Script);
    const bool patched = scriptPatched();
    bool changedFlag = steam != m_steamRunning || game != m_gameRunning
                       || cs2Found != m_cs2Found || patched != m_patched;
    m_steamRunning = steam;
    m_gameRunning = game;
    m_cs2Found = cs2Found;
    m_patched = patched;

    if (m_launchPending) {
        if (game) {
            m_launchPending = false;
            unpatchCs2Script();
            m_patched = scriptPatched();
            m_state = "running";
            m_progress = 1.0;
            m_errorCode.clear();
            m_detail.clear();
            changedFlag = true;
            updateTimer();
        } else if (m_launchClock.elapsed() > 90000) {
            m_launchPending = false;
            unpatchCs2Script();
            m_patched = scriptPatched();
            setError("launch-timeout");
            updateTimer();
            return;
        } else {
            const double next = std::min(0.9, m_progress + 0.06);
            if (next != m_progress) {
                m_progress = next;
                changedFlag = true;
            }
        }
    } else if (m_state == "running" && !game) {
        m_state = "ready";
        m_progress = 0.0;
        changedFlag = true;
    }
    if (changedFlag)
        emit changed();
}

QList<qint64> Backend::matchingPids(const QString &comm) const {
    QList<qint64> pids;
    const QString uid = QString::number(static_cast<qulonglong>(::getuid()));
    const QDir proc("/proc");
    for (const QString &entry : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool numeric = false;
        const qint64 pid = entry.toLongLong(&numeric);
        if (!numeric)
            continue;
        QFile commFile("/proc/" + entry + "/comm");
        if (!commFile.open(QIODevice::ReadOnly))
            continue;
        if (QString::fromLatin1(commFile.readAll()).trimmed() != comm)
            continue;
        QFile statusFile("/proc/" + entry + "/status");
        if (!statusFile.open(QIODevice::ReadOnly))
            continue;
        bool sameUser = false, zombie = false;
        const QList<QByteArray> lines = statusFile.readAll().split('\n');
        for (const QByteArray &raw : lines) {
            const QString line = QString::fromLatin1(raw);
            if (line.startsWith("Uid:")) {
                const QStringList fields = line.mid(4).simplified().split(' ', Qt::SkipEmptyParts);
                sameUser = !fields.isEmpty() && fields.first() == uid;
            } else if (line.startsWith("State:")) {
                zombie = line.contains('Z');
            }
        }
        if (sameUser && !zombie)
            pids << pid;
    }
    return pids;
}

bool Backend::defaultProcessRunning(const QString &comm) const {
    return !matchingPids(comm).isEmpty();
}

bool Backend::processIsRunning(const QString &comm) const {
    if (m_processRunning)
        return m_processRunning(comm);
    return defaultProcessRunning(comm);
}

void Backend::stopGame() {
    if (m_processRunning)
        return;
    const QList<qint64> pids = matchingPids("cs2");
    if (pids.isEmpty())
        return;
    for (qint64 pid : pids)
        ::kill(static_cast<pid_t>(pid), SIGTERM);
    QTimer::singleShot(1500, this, [this] {
        for (qint64 pid : matchingPids("cs2"))
            ::kill(static_cast<pid_t>(pid), SIGKILL);
        refresh();
    });
}
