#include "window.h"
#include <QApplication>
#include <QFile>
#include <QStyle>
int main(int argc,char **argv) {
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QApplication app(argc,argv);
    app.setApplicationName("print-kit");
    app.setApplicationDisplayName("打印清单");
#ifdef Q_OS_LINUX
    app.setDesktopFileName("print-kit");
#endif
    app.setStyle("Fusion");
    app.setWindowIcon(app.style()->standardIcon(QStyle::SP_FileDialogDetailedView));
    QFile style(":/fluent.qss");
    if (style.open(QIODevice::ReadOnly)) app.setStyleSheet(QString::fromUtf8(style.readAll()));
    Window window;
    window.show();
    window.addFiles(app.arguments().mid(1));
    return app.exec();
}
