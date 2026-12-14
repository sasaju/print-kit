#pragma once
#include "core/history.h"
#include "core/model.h"
#include <QDialog>
#include <QFutureWatcher>
#include <QMap>
#include <QSet>
#include <QStringList>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QSpinBox;

class QuickPrintDialog final : public QDialog {
    Q_OBJECT
public:
    QuickPrintDialog(const QStringList &paths,
                     bool printersKnown,
                     const QStringList &cachedPrinters,
                     const QString &preferredPrinter,
                     const QMap<QString, Capabilities> &cachedCaps,
                     int defaultOrder,
                     const QString &defaultPdfPaper,
                     QWidget *parent = nullptr);

signals:
    void openInMainWindowRequested(const QStringList &paths);
    void printCompleted(const QString &summary);
    void historyUpdated();

protected:
    void closeEvent(QCloseEvent *event) override;
    void reject() override;

private:
    void setFiles(const QStringList &paths);
    bool isMergePdfMode() const;
    QString currentPrinter() const;
    void populatePrinters(const QStringList &found, const QString &preferred);
    void refreshPrinters();
    void ensureCapabilities(const QString &printerName);
    void rebuildDriverOptions(const QString &printerName);
    void updateUiState();
    void startPrint();
    void launch(Batch &batch);

    QStringList validFiles;
    QStringList skippedNotes;

    QLabel *summaryLabel = nullptr;
    QPushButton *toggleFilesBtn = nullptr;
    QPushButton *pickFilesBtn = nullptr;
    QListWidget *fileListWidget = nullptr;
    QLabel *skippedLabel = nullptr;

    QComboBox *devices = nullptr;
    QPushButton *refreshBtn = nullptr;

    QWidget *printBox = nullptr;
    QSpinBox *copiesSpin = nullptr;
    QComboBox *orderCombo = nullptr;
    QLabel *mediaLabel = nullptr;
    QComboBox *mediaCombo = nullptr;
    QLabel *colorLabel = nullptr;
    QComboBox *colorCombo = nullptr;
    QLabel *sidesLabel = nullptr;
    QComboBox *sidesCombo = nullptr;

    QWidget *pdfBox = nullptr;
    QComboBox *pdfPaperCombo = nullptr;

    QLineEdit *rangeEdit = nullptr;
    QLabel *noticeLabel = nullptr;
    QLabel *statusLabel = nullptr;
    QProgressBar *progressBar = nullptr;

    QPushButton *openMainBtn = nullptr;
    QPushButton *cancelBtn = nullptr;
    QPushButton *printBtn = nullptr;

    QStringList physicalPrinters;
    QMap<QString, Capabilities> capsCache;
    QMap<QString, QString> capsErrors;
    QSet<QString> capsLoading;
    QFutureWatcher<QString> work;
    HistoryRecord pendingRecord;
    Batch previous;
    bool retrying = false;
    bool busy = false;
    bool refreshingPrinters = false;
    int refreshGen = 0;
};
