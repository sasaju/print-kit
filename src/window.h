#pragma once
#include "model.h"
#include <QMainWindow>
#include <QFutureWatcher>
class QTreeWidget;
class QComboBox;
class QSpinBox;
class QPushButton;
class QLabel;
class QFormLayout;
class QLineEdit;
class QSystemTrayIcon;
class QProgressBar;
class Window final : public QMainWindow {
public:
    Window();
    void addFiles(const QStringList &paths);
protected:
    void closeEvent(QCloseEvent *event) override;
private:
    void refreshPrinters();
    void loadOptions();
    void updateActions();
    void start(bool save);
    void requestExit();
    void showWindow();
    QTreeWidget *queue;
    QComboBox *devices,*order;
    QSpinBox *copies;
    QWidget *settings,*optionBox,*advancedBox;
    QPushButton *add,*remove,*clear,*print,*save,*refresh,*advanced;
    QLabel *notice,*count,*rpcState;
    QLineEdit *range;
    QProgressBar *progress;
    QSystemTrayIcon *tray;
    Capabilities caps;
    QMap<QString,QComboBox *> controls;
    QFutureWatcher<QString> work;
    bool busy=false, ready=false, exiting=false;
    int discovery=0;
};
