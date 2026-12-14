#include "core/converter.h"
#include "core/singleinstance.h"
#include "ui/window.h"
#include <QApplication>
#include <QFile>
#include <QIcon>

#ifndef PRINT_KIT_VERSION
#define PRINT_KIT_VERSION "0.1.0"
#endif

int main(int argc, char **argv) {
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QApplication app(argc, argv);
    app.setOrganizationName("print-kit");
    app.setApplicationName("print-kit");
    app.setApplicationDisplayName("打印清单");
    app.setApplicationVersion(PRINT_KIT_VERSION);
#ifdef Q_OS_LINUX
    app.setDesktopFileName("print-kit");
#endif

    const LaunchCommand cmd = SingleInstance::parseArguments(app.arguments());

    SingleInstance instance;
    if (!instance.startPrimary()) {
        if (instance.sendToPrimary(cmd)) return 0;
        // Previous primary may have just exited; retry claiming ownership once.
        if (!instance.startPrimary()) {
            if (instance.sendToPrimary(cmd)) return 0;
        }
    }

    app.setStyle("Fusion");
    app.setWindowIcon(QIcon(":/icons/app-icon.png"));

    QFile style(":/styles/fluent.qss");
    if (style.open(QIODevice::ReadOnly))
        app.setStyleSheet(QString::fromUtf8(style.readAll()));

    const bool standaloneQuick = (cmd.action == "quick-print");
    Window window(standaloneQuick);

    QObject::connect(&instance, &SingleInstance::commandReceived, &window,
                     [&window](const LaunchCommand &incoming) {
                         window.handleCommand(incoming);
                     });

    QObject::connect(&app, &QCoreApplication::aboutToQuit, [] {
        WpsConverter::shutdownResident();
    });

    window.handleCommand(cmd);
    return app.exec();
}
