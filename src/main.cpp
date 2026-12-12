#include "ui/window.h"
#include <QApplication>
#include <QFile>
#include <QIcon>

int main(int argc, char **argv) {
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QApplication app(argc, argv);
    app.setOrganizationName("print-kit");
    app.setApplicationName("print-kit");
    app.setApplicationDisplayName("打印清单");
    app.setApplicationVersion("0.1.0");
#ifdef Q_OS_LINUX
    app.setDesktopFileName("print-kit");
#endif
    app.setStyle("Fusion");
    app.setWindowIcon(QIcon(":/icons/app-icon.png"));

    QFile style(":/styles/fluent.qss");
    if (style.open(QIODevice::ReadOnly))
        app.setStyleSheet(QString::fromUtf8(style.readAll()));

    Window window;
    QStringList files;
    for (const QString &arg : app.arguments().mid(1)) {
        if (arg == "--settings") window.switchToPage(1);
        else if (arg == "--about") window.switchToPage(2);
        else files << arg;
    }
    window.show();
    if (!files.isEmpty()) window.addFiles(files);
    return app.exec();
}
