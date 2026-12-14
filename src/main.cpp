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
#ifdef Q_OS_LINUX
    const bool isUosStore = QCoreApplication::applicationDirPath().contains("/opt/apps/cn.lifly.printkit/");
    app.setOrganizationName(isUosStore ? "cn.lifly.printkit" : "print-kit");
    app.setApplicationName("print-kit");
    app.setDesktopFileName(isUosStore ? "cn.lifly.printkit" : "print-kit");
#else
    app.setOrganizationName("print-kit");
    app.setApplicationName("print-kit");
#endif
    app.setApplicationDisplayName("打印清单");
    app.setApplicationVersion(PRINT_KIT_VERSION);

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
