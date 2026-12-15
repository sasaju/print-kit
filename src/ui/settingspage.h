#pragma once
#include "core/model.h"
#include <QMap>
#include <QPointer>
#include <QStringList>
#include <QWidget>
#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class ProcessMonitorDialog;

class SettingsPage final : public QWidget {
public:
    explicit SettingsPage(QWidget *parent = nullptr);

    void reload();
    void setWpsStatusText(const QString &text);
    void setPrinters(const QStringList &printers);
    void setPrinterCapabilities(const QString &printerName, const Capabilities &caps, const QString &error = {});
    void refreshPrinterControls();
    void openProcessMonitor();

    bool closeToTray() const;
    int defaultOrder() const;
    QString defaultPdfPaper() const;
    int historyRetentionDays() const;

    std::function<void(bool)> onCloseToTrayChanged;
    std::function<void(int)> onDefaultOrderChanged;
    std::function<void(const QString &)> onDefaultPdfPaperChanged;
    std::function<void(int)> onHistoryRetentionChanged;
    std::function<void()> onWpsConfigChanged;
    std::function<void()> onRefreshPrintersRequested;
    std::function<void(const QString &)> onEnsurePrinterCapsRequested;
    std::function<void(const QString &)> onDefaultPrinterChanged;
    std::function<void(const QString &)> onPrinterOptionsChanged;

private:
    QWidget *buildGeneralTab();
    QWidget *buildPrinterTab();
    QWidget *buildAdvancedTab();
    void rebuildPrinterOptions();

    QStackedWidget *categoryStack = nullptr;

    QComboBox *closeActionCombo = nullptr;
    QComboBox *defaultOrderCombo = nullptr;
    QComboBox *pdfPaperCombo = nullptr;
    QComboBox *historyDaysCombo = nullptr;

    QComboBox *defaultPrinterCombo = nullptr;
    QComboBox *configPrinterCombo = nullptr;
    QPushButton *resetPrinterBtn = nullptr;
    QLabel *printerParamsHint = nullptr;
    QWidget *printerOptionsBox = nullptr;
    QPushButton *printerAdvBtn = nullptr;
    QWidget *printerAdvBox = nullptr;

    QLineEdit *wpsPathEdit = nullptr;
    QLabel *wpsStatusLabel = nullptr;
    QComboBox *wpsModeCombo = nullptr;
    QComboBox *multiDocCombo = nullptr;
    QPointer<ProcessMonitorDialog> processMonitorDlg;

    QStringList knownPrinters;
    QMap<QString, Capabilities> capsCache;
    QMap<QString, QString> capsErrors;
};
