// bookcap — turns the pages of a web book reader into one searchable PDF.

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrl>

#include "backend.h"
#include "theme.h"
#include "translator.h"
#include "util.h"

namespace {

QStringList pagePdfs(const QString &directory) {
    QDir dir(directory);
    QStringList names = dir.entryList({"page-*.pdf"}, QDir::Files, QDir::Name);
    // page-0002.pdf sorts before page-0010.pdf because of the zero padding.
    QStringList paths;
    for (const auto &name : names)
        paths << dir.filePath(name);
    return paths;
}

int assemble(const QStringList &arguments) {
    const bool json = arguments.contains("--json");
    QStringList positional;
    for (const auto &argument : arguments)
        if (argument != "--json")
            positional << argument;

    if (positional.size() < 2) {
        if (json)
            QTextStream(stdout) << R"({"ok":false,"error":"usage: bookcap assemble <session-dir> <output.pdf>"})" << '\n';
        else
            QTextStream(stderr) << "usage: bookcap assemble <session-dir> <output.pdf> [--json]\n";
        return 1;
    }

    const QString directory = bookcap::expandHome(positional.at(0));
    const QString output = bookcap::expandHome(positional.at(1));
    const QStringList pdfs = pagePdfs(directory);

    if (pdfs.isEmpty()) {
        if (json)
            QTextStream(stdout) << R"({"ok":false,"error":"no page PDFs found"})" << '\n';
        else
            QTextStream(stderr) << "No page-*.pdf files in " << directory << '\n';
        return 1;
    }

    QDir().mkpath(QFileInfo(output).absolutePath());
    const QString temporary = output + ".part";
    QFile::remove(temporary);

    bool ok = false;
    if (pdfs.size() == 1) {
        ok = QFile::copy(pdfs.first(), temporary);
    } else {
        QStringList args = pdfs;
        args << temporary;
        QProcess process;
        process.start("pdfunite", args);
        ok = process.waitForStarted(5000) && process.waitForFinished(300000) &&
             process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    }

    if (ok) {
        QFile::remove(output);
        ok = QFile::rename(temporary, output);
    }
    QFile::remove(temporary);

    if (json) {
        QJsonObject object;
        object["ok"] = ok;
        object["pages"] = pdfs.size();
        object["output"] = output;
        if (!ok)
            object["error"] = "pdfunite failed";
        QTextStream(stdout) << QJsonDocument(object).toJson(QJsonDocument::Compact) << '\n';
    } else if (ok) {
        QTextStream(stdout) << "Wrote " << output << " (" << pdfs.size() << " pages)\n";
    } else {
        QTextStream(stderr) << "Could not assemble " << output << '\n';
    }
    return ok ? 0 : 1;
}

int check(const QStringList &arguments) {
    const bool json = arguments.contains("--json");
    const QStringList required{"grim", "slurp", "wtype", "tesseract", "pdfunite", "magick",
                               "hyprctl"};
    QStringList missing;
    for (const auto &tool : required)
        if (QStandardPaths::findExecutable(tool).isEmpty())
            missing << tool;

    const bool hyprland = !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE");
    const bool ok = missing.isEmpty() && hyprland;

    if (json) {
        QJsonObject object;
        object["ok"] = ok;
        object["hyprland"] = hyprland;
        object["missing"] = QJsonArray::fromStringList(missing);
        QTextStream(stdout) << QJsonDocument(object).toJson(QJsonDocument::Compact) << '\n';
    } else {
        if (missing.isEmpty())
            QTextStream(stdout) << "All tools are installed.\n";
        else
            QTextStream(stdout) << "Missing: " << missing.join(", ") << '\n';
        if (!hyprland)
            QTextStream(stdout) << "Not running under Hyprland.\n";
    }
    return ok ? 0 : 1;
}

int stopScan() {
    QDir().mkpath(bookcap::stateDirectory());
    QFile file(bookcap::stopFile());
    if (!file.open(QIODevice::WriteOnly)) {
        QTextStream(stderr) << "Could not write " << bookcap::stopFile() << '\n';
        return 1;
    }
    file.close();
    QTextStream(stdout) << "Asked the running scan to stop.\n";
    return 0;
}

int runConsole(const QStringList &arguments) {
    const QString command = arguments.value(0);
    const QStringList rest = arguments.mid(1);
    if (command == "assemble")
        return assemble(rest);
    if (command == "check")
        return check(rest);
    if (command == "stop")
        return stopScan();
    if (command == "version" || command == "--version") {
        QTextStream(stdout) << "bookcap 0.1.0\n";
        return 0;
    }
    QTextStream(stdout)
        << "bookcap — turn book pages into a searchable PDF\n\n"
           "  bookcap                 open the window\n"
           "  bookcap check [--json]  verify the tools the scanner needs\n"
           "  bookcap stop            stop a running scan\n"
           "  bookcap assemble <session-dir> <output.pdf> [--json]\n"
           "                          rebuild a PDF from captured pages\n";
    return command == "help" || command == "--help" ? 0 : 1;
}

bool isConsoleCommand(const QString &argument) {
    return argument == "assemble" || argument == "check" || argument == "stop" ||
           argument == "help" || argument == "--help" || argument == "version" ||
           argument == "--version";
}

}  // namespace

int main(int argc, char *argv[]) {
    QStringList arguments;
    for (int i = 1; i < argc; ++i)
        arguments << QString::fromLocal8Bit(argv[i]);

    if (!arguments.isEmpty() && isConsoleCommand(arguments.first())) {
        QCoreApplication app(argc, argv);
        app.setApplicationName("bookcap");
        app.setApplicationVersion("0.1.0");
        return runConsole(arguments);
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName("bookcap");
    app.setApplicationVersion("0.1.0");
    app.setApplicationDisplayName("bookcap");
    app.setDesktopFileName("bookcap");
    app.setWindowIcon(QIcon::fromTheme("bookcap"));

    // Two instances would each turn pages of the same book, so only one may
    // run; a second launch just brings the open window forward.
    QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty())
        runtime = QDir::tempPath();
    QLockFile lock(runtime + "/bookcap.lock");
    if (!lock.tryLock(200)) {
        // Hyprland 0.56 uses Lua dispatchers; older releases take the
        // keybind-style one.
        if (QProcess::execute("hyprctl",
                              {"dispatch",
                               "hl.dsp.focus({ window = \"class:bookcap\" })"}) != 0)
            QProcess::execute("hyprctl", {"dispatch", "focuswindow", "class:bookcap"});
        QTextStream(stderr) << "bookcap is already running.\n";
        return 0;
    }

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    return app.exec();
}
