#pragma once
#include "model.h"
#include <QMainWindow>
#include <QFutureWatcher>
#include <QMap>
#include <QSet>
#include <QStringList>

class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QComboBox;
class QSpinBox;
class QPushButton;
class QLabel;
class QLineEdit;
class QSystemTrayIcon;
class QProgressBar;

class Window final : public QMainWindow {
public:
    Window();
    void addFiles(const QStringList &paths);
    void switchToPage(int index);
protected:
    void closeEvent(QCloseEvent *event) override;
private:
    QWidget *buildPrintPage();
    QWidget *buildSettingsPage();
    QWidget *buildAboutPage();
    void loadAppSettings();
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
    void requestExit();
    void showWindow();

    QStackedWidget *pages;
    QPushButton *navPrint, *navSettings, *navAbout;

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

    // Settings page widgets
    QComboBox *prefCloseAction, *prefDefaultOrder, *prefPdfPaper;
    QLineEdit *prefWpsPath;
    QLabel *prefWpsStatus;

    QStringList physicalPrinters;
    QMap<QString, Capabilities> capsCache;
    QMap<QString, QString> capsErrors;
    QSet<QString> capsLoading;
    QMap<QString, QMap<QString, QString>> printerDefaults;
    QMap<QString, QComboBox *> controls;
    QFutureWatcher<QString> work;
    QString wpsPkgVersion;
    bool closeToTray = true;
    bool busy = false, exiting = false;
    int refreshGen = 0;
};
