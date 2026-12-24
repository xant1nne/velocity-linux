#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "appearance.h"
#include "backend.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

QString fakeSteam(const QString &directory, const QString &log) {
    const QString command = directory + "/fake-steam";
    write(command, "#!/bin/bash\nprintf '%s\\n' \"$*\" > '" + log.toUtf8() + "'\nexit 0\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

} // namespace

class velocityTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void backendFindsLibraryAndLaunchesThroughSteam() {
        QTemporaryDir dir;
        QDir base(dir.path());
        QVERIFY(base.mkpath("home"));
        QVERIFY(base.mkpath("project/bin/release"));
        QVERIFY(base.mkpath("project/bin/development"));
        QVERIFY(base.mkpath("steam/steamapps/common/Counter-Strike Global Offensive/game"));
        const QString release = dir.path() + "/project/bin/release/libvelocity.so";
        const QString development = dir.path() + "/project/bin/development/libvelocity.so";
        QVERIFY(write(release, "release"));
        QVERIFY(write(development, "development"));
        const QString script = dir.path() + "/steam/steamapps/common/Counter-Strike Global Offensive/game/cs2.sh";
        QVERIFY(write(script, "#!/bin/bash\nSTATUS=42\n"));
        QVERIFY(QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        const QString log = dir.path() + "/steam.log";
        const QString steam = fakeSteam(dir.path(), log);

        bool game = false;
        Backend::Options options;
        options.home = dir.path() + "/home";
        options.steamRoot = dir.path() + "/steam";
        options.projectDir = dir.path() + "/project";
        options.steamExecutable = steam;
        options.processRunning = [&game](const QString &comm) { return comm == "cs2" && game; };

        Backend backend(options);
        QVERIFY(backend.libraryAvailable());
        QCOMPARE(backend.libraryChannel(), QString("release"));
        QCOMPARE(backend.state(), QString("ready"));

        QFile::remove(release);
        backend.refresh();
        QCOMPARE(backend.libraryChannel(), QString("development"));
        QCOMPARE(backend.libraryPath(), development);

        backend.launch();
        QCOMPARE(backend.state(), QString("starting-steam"));
        QVERIFY(QFileInfo(backend.preloadPath()).isSymLink());
        QCOMPARE(QFileInfo(backend.preloadPath()).canonicalFilePath(), QFileInfo(development).canonicalFilePath());
        QTRY_VERIFY(QFileInfo::exists(log));
        QFile logFile(log);
        QVERIFY(logFile.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(logFile.readAll()).trimmed(), QString("-applaunch 730"));

        QFile scriptFile(script);
        QVERIFY(scriptFile.open(QIODevice::ReadOnly));
        const QString patched = QString::fromUtf8(scriptFile.readAll());
        QCOMPARE(patched.count("# velocity-loader: preload"), qsizetype(1));
        QVERIFY(patched.contains("export LD_PRELOAD="));
        QVERIFY(QFileInfo(script).isExecutable());

        game = true;
        backend.refresh();
        QCOMPARE(backend.state(), QString("running"));
        QVERIFY(!backend.busy());
        QVERIFY(!backend.patched());
        {
            QFile cleaned(script);
            QVERIFY(cleaned.open(QIODevice::ReadOnly));
            QCOMPARE(QString::fromUtf8(cleaned.readAll()).count("# velocity-loader: preload"), qsizetype(0));
            QVERIFY(QFileInfo(script).isExecutable());
        }

        game = false;
        backend.refresh();
        QCOMPARE(backend.state(), QString("ready"));
        backend.launch();
        QFile repatched(script);
        QVERIFY(repatched.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(repatched.readAll()).count("# velocity-loader: preload"), qsizetype(1));
    }

    void backendRefusesASecondInstance() {
        QTemporaryDir dir;
        QDir base(dir.path());
        QVERIFY(base.mkpath("home"));
        QVERIFY(base.mkpath("project/bin/release"));
        QVERIFY(base.mkpath("steam/steamapps/common/Counter-Strike Global Offensive/game"));
        QVERIFY(write(dir.path() + "/project/bin/release/libvelocity.so", "release"));
        const QString script = dir.path() + "/steam/steamapps/common/Counter-Strike Global Offensive/game/cs2.sh";
        QVERIFY(write(script, "#!/bin/bash\nSTATUS=42\n"));
        const QString log = dir.path() + "/steam.log";

        Backend::Options options;
        options.home = dir.path() + "/home";
        options.steamRoot = dir.path() + "/steam";
        options.projectDir = dir.path() + "/project";
        options.steamExecutable = fakeSteam(dir.path(), log);
        options.processRunning = [](const QString &comm) { return comm == "cs2"; };

        Backend backend(options);
        QVERIFY(backend.gameRunning());
        QCOMPARE(backend.state(), QString("running"));
        backend.launch();
        QCOMPARE(backend.state(), QString("running"));
        QVERIFY(!QFileInfo::exists(log));
        QVERIFY(!QFileInfo(backend.preloadPath()).exists());
    }

    void appearanceDefaultsAndClamps() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/ui.json";
        Appearance appearance(path);
        QCOMPARE(appearance.surfaceStyle(), 0);
        QCOMPARE(appearance.accentTheme(), 0);
        QCOMPARE(appearance.accent(), QColor("#adc0ff"));
        QVERIFY(appearance.blur());
        QCOMPARE(appearance.surfaceName(0), QString("Glass"));
        QCOMPARE(appearance.accentName(0), QString("Velocity Blue"));

        QSignalSpy changed(&appearance, &Appearance::changed);
        appearance.setSurfaceStyle(1);
        QCOMPARE(appearance.surfaceStyle(), 1);
        QVERIFY(!appearance.blur());
        QCOMPARE(appearance.background(), QColor("#0b0c10"));
        QCOMPARE(changed.count(), 1);
        appearance.setSurfaceStyle(1);
        QCOMPARE(changed.count(), 1);

        appearance.setSurfaceStyle(99);
        QCOMPARE(appearance.surfaceStyle(), 2);
        QVERIFY(appearance.blur());
        appearance.setAccentTheme(99);
        QCOMPARE(appearance.accentTheme(), 4);
        QCOMPARE(appearance.accent(), QColor("#d2d6e0"));
        QCOMPARE(appearance.accentName(4), QString("Silver"));
        QCOMPARE(changed.count(), 3);
        appearance.setAccentTheme(-5);
        QCOMPARE(appearance.accentTheme(), 0);
        QCOMPARE(changed.count(), 4);
    }

    void appearancePersistsAndClampsLoadedValues() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/ui.json";
        {
            Appearance appearance(path);
            appearance.setSurfaceStyle(2);
            appearance.setAccentTheme(3);
        }
        QVERIFY(QFileInfo::exists(path));
        {
            Appearance loaded(path);
            QCOMPARE(loaded.surfaceStyle(), 2);
            QCOMPARE(loaded.accentTheme(), 3);
            QCOMPARE(loaded.surfaceName(2), QString("Liquid Glass"));
            QCOMPARE(loaded.accentName(3), QString("Amber"));
            QCOMPARE(loaded.accent(), QColor("#ffab70"));
        }
        QVERIFY(write(path, "{\"surface\":99,\"accent\":-3}"));
        Appearance clamped(path);
        QCOMPARE(clamped.surfaceStyle(), 2);
        QCOMPARE(clamped.accentTheme(), 0);
    }

    void backendReportsAMissingLibrary() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("home"));
        QVERIFY(QDir(dir.path()).mkpath("steam"));

        Backend::Options options;
        options.home = dir.path() + "/home";
        options.steamRoot = dir.path() + "/steam";
        options.projectDir = dir.path() + "/project";
        options.steamExecutable = "/bin/false";
        options.processRunning = [](const QString &) { return false; };

        Backend backend(options);
        QVERIFY(!backend.libraryAvailable());
        backend.launch();
        QCOMPARE(backend.state(), QString("error"));
        QCOMPARE(backend.errorCode(), QString("no-library"));
        QVERIFY(!QFileInfo(backend.preloadPath()).exists());
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndLaunchesThroughSteam() {
        // A temp language, theme, project, and Steam, so the test never depends on the desktop's.
        QTemporaryDir dir;
        QDir base(dir.path());
        QVERIFY(base.mkpath("home"));
        QVERIFY(base.mkpath("project/bin/development"));
        QVERIFY(base.mkpath("steam/steamapps/common/Counter-Strike Global Offensive/game"));
        QVERIFY(write(dir.path() + "/project/bin/development/libvelocity.so", "lib"));
        const QString script = dir.path() + "/steam/steamapps/common/Counter-Strike Global Offensive/game/cs2.sh";
        QVERIFY(write(script, "#!/bin/bash\nSTATUS=42\n"));
        QVERIFY(QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        const QString log = dir.path() + "/steam.log";

        Backend::Options options;
        options.home = dir.path() + "/home";
        options.steamRoot = dir.path() + "/steam";
        options.projectDir = dir.path() + "/project";
        options.steamExecutable = fakeSteam(dir.path(), log);
        options.processRunning = [](const QString &) { return false; };

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(options);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *status = item(window->contentItem(), "statusText");
        QVERIFY(status);
        QCOMPARE(status->property("text").toString(), QString("Ready to launch"));

        // The caption carries the Velocity accent.
        auto *launchButton = item(window->contentItem(), "launchButton");
        QVERIFY(launchButton);
        QVERIFY(launchButton->property("enabled").toBool());
        QCOMPARE(launchButton->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 QColor("#adc0ff"));

        QTest::keyClick(window, Qt::Key_Space);
        QTRY_COMPARE(backend.state(), QString("starting-steam"));
        QTRY_VERIFY(QFileInfo::exists(log));
        QTRY_COMPARE(status->property("text").toString(), QString("Starting Steam…"));

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(velocityTests)
#include "velocity-loader_tests.moc"
