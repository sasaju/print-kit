#pragma once
#include "core/history.h"
#include "core/model.h"
#include "core/singleinstance.h"
#include <QFutureWatcher>
#include <QMainWindow>
#include <QMap>
#include <QSet>
#include <QStringList>

class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QSystemTrayIcon;
class QTreeWidget;
class QTreeWidgetItem;
class HistoryPage;
class SettingsPage;

class Window final : public QMainWindow {
public:
    explicit Window(bool standaloneQuick = false);
    void addFiles(const QStringList &paths);
    void switchToPage(int index);
    void handleCommand(const LaunchCommand &cmd);
    void openQuickPrint(const QStringList &paths);
    void enterMainMode();
protected:
    void closeEvent(QCloseEvent *event) override;
private:
    QWidget *buildPrintPage();
    void updateWpsStatus();
    bool isMergePdfMode() const;
    QString defaultPrinter() const;
    QString effectivePrinter(const QTreeWidgetItem *item) const;
    QString effectivePdfPaper(const QTreeWidgetItem *item) const;
    QMap<QString, QString> defaultOptionsFor(const QString &printerName) const;
    QMap<QString, QString> resolvedOptionsFor(const QTreeWidgetItem *item) const;
    QString validateItem(const QTreeWidgetItem *item) const;
    void refreshPrinters();
    void loadDefaultPrinterOptions();
    void ensureCapabilities(const QString &printerName);
    void rebuildOptionControls(const QString &printerName);
    void updateItemSummary(QTreeWidgetItem *item);
    void refreshQueueSummaries();
    void syncSelectionControls();
    void applySelectionPrinter();
    void applySelectionRoleOverride(const QString &role, QComboBox *combo);
    void resetSelectionOverrides();
    void updateActions();
    void start();
    HistoryRecord queueRecord() const;
    void persistQueue();
    void restoreQueue();
    bool draftChecked = false, draftFailed = false, uncertain = false;
    std::shared_ptr<RunState> task;
    QPushButton *stopButton;
    void loadFromHistory(const HistoryRecord &record);
    void requestExit();
    void showWindow();

    QStackedWidget *pages;
    QPushButton *navPrint, *navHistory, *navSettings, *navAbout;
    HistoryPage *historyPage;
    SettingsPage *settingsPage;

    // Print page widgets
    QTreeWidget *queue;
    QComboBox *devices, *order, *pdfPaperSize;
    QSpinBox *copies;
    QWidget *settings, *printControlsBox, *pdfOptionsBox, *optionBox, *advancedBox, *overrideRow;
    QWidget *itemPrinterCol, *itemColorCol, *itemSidesCol;
    QPushButton *add, *remove, *clear, *actionButton, *refresh, *advanced, *resetOverrides;
    QLabel *notice, *count, *rpcState, *selectionHint, *itemMediaLabel;
    QLineEdit *range;
    QComboBox *itemPrinter, *itemMedia, *itemColor, *itemSides;
    QProgressBar *progress;
    QSystemTrayIcon *tray;

    QStringList physicalPrinters;
    QMap<QString, Capabilities> capsCache;
    QMap<QString, QString> capsErrors;
    QSet<QString> capsLoading;
    QMap<QString, QMap<QString, QString>> printerDefaults;
    QMap<QString, QComboBox *> controls;
    QFutureWatcher<QString> work;
    HistoryRecord pendingRecord;
    QString wpsPkgVersion;
    bool closeToTray = true;
    bool standaloneQuickMode = false;
    bool printersLoaded = false;
    bool busy = false, exiting = false;
    int activeQuickDialogs = 0;
    int refreshGen = 0;
};
