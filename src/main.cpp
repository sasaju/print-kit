#include "core/converter.h"
#include "core/singleinstance.h"
#include "ui/window.h"
#include <QApplication>
#include <QFile>
#include <QIcon>
#include <QSettings>
#include <QMessageBox>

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
            QMessageBox::warning(nullptr, "打印清单", "已有实例无响应，请稍后重试。");
            return 1;
        }
    }

#ifdef Q_OS_LINUX
    QSettings current;
    if (current.allKeys().isEmpty()) {
        QSettings previous(isUosStore ? "print-kit" : "cn.lifly.printkit", "print-kit");
        if (!previous.allKeys().isEmpty() && QMessageBox::question(nullptr, "导入设置",
            "发现另一版本的设置，导入打印机偏好和应用设置？打印记录和队列将保持独立。") == QMessageBox::Yes) {
            for (const QString &key : previous.allKeys())
                if (key != "migrationChecked") current.setValue(key, previous.value(key));
        }
        current.setValue("migrationChecked", true);
    }
#endif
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
