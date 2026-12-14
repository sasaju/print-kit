#include "ui/task.h"
#include "ui/quickprintdialog.h"
#include "core/printerprefs.h"
#include "ui/widgets.h"
#include <QCloseEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace {
constexpr const char *kQuickMergePdf = "__PRINT_KIT_MERGE_PDF__";

const Option *findRoleOption(const Capabilities &caps, const QString &role) {
    for (const auto &o : caps.options)
        if (o.role == role) return &o;
    return nullptr;
}

QString optionChoiceLabel(const Option &o, const QString &value) {
    for (const auto &ch : o.choices)
        if (ch.first == value) return ch.second;
    return {};
}

template<class Fn, class Done>
void runAsync(QObject *owner, Fn fn, Done done) {
    using T = decltype(fn());
    auto *w = new QFutureWatcher<T>(owner);
    QObject::connect(w, &QFutureWatcher<T>::finished, owner, [w, done] {
        done(w->result());
        w->deleteLater();
    });
    w->setFuture(QtConcurrent::run(fn));
}
} // namespace

QuickPrintDialog::QuickPrintDialog(const QStringList &paths,
                                   bool printersKnown,
                                   const QStringList &cachedPrinters,
                                   const QString &preferredPrinter,
                                   const QMap<QString, Capabilities> &cachedCaps,
                                   int defaultOrder,
                                   const QString &defaultPdfPaper,
                                   QWidget *parent)
    : QDialog(parent), capsCache(cachedCaps) {
    setAttribute(Qt::WA_DeleteOnClose);
    // Use Qt::Window (not Qt::Dialog) so Linux/UOS taskbar registers an entry with minimize/restore/close.
    setWindowFlags(Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
                   Qt::WindowMinimizeButtonHint | Qt::WindowCloseButtonHint);
    setWindowTitle("快速打印");
    setWindowIcon(QIcon(":/icons/app-icon.png"));
    setMinimumWidth(450);
    resize(470, 0);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(12);

    // Top compact file summary card
    auto *fileCard = ui::makeCard("subcard");
    auto *fileLayout = new QVBoxLayout(fileCard);
    fileLayout->setContentsMargins(12, 10, 12, 10);
    fileLayout->setSpacing(6);

    auto *summaryRow = new QHBoxLayout;
    summaryRow->setSpacing(8);
    summaryLabel = new ui::ElidedLabel;
    summaryLabel->setObjectName("section");
    toggleFilesBtn = new QPushButton;
    toggleFilesBtn->setObjectName("subtle");
    toggleFilesBtn->setCheckable(true);
    toggleFilesBtn->setCursor(Qt::PointingHandCursor);
    pickFilesBtn = new QPushButton("选择文件");
    pickFilesBtn->setObjectName("subtle");
    pickFilesBtn->setCursor(Qt::PointingHandCursor);
    summaryRow->addWidget(summaryLabel, 1);
    summaryRow->addWidget(toggleFilesBtn, 0);
    summaryRow->addWidget(pickFilesBtn, 0);
    fileLayout->addLayout(summaryRow);

    fileListWidget = new QListWidget;
    fileListWidget->setObjectName("quickFileList");
    fileListWidget->setMaximumHeight(112);
    fileListWidget->setSelectionMode(QAbstractItemView::NoSelection);
    fileListWidget->hide();
    fileLayout->addWidget(fileListWidget);

    skippedLabel = ui::makeLabel("", "notice");
    skippedLabel->setWordWrap(true);
    skippedLabel->hide();
    fileLayout->addWidget(skippedLabel);
    root->addWidget(fileCard);

    // Main print settings card
    auto *settingsCard = ui::makeCard();
    auto *settingsLayout = new QVBoxLayout(settingsCard);
    settingsLayout->setContentsMargins(15, 14, 15, 14);
    settingsLayout->setSpacing(10);

    auto makeRowLabel = [](const QString &text) {
        auto *lbl = new QLabel(text);
        lbl->setFixedWidth(58);
        return lbl;
    };

    auto *printerForm = new QFormLayout;
    printerForm->setContentsMargins(0, 0, 0, 0);
    printerForm->setHorizontalSpacing(12);
    printerForm->setVerticalSpacing(8);

    auto *printerRow = new QHBoxLayout;
    printerRow->setSpacing(8);
    devices = new ui::NoWheelComboBox;
    devices->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    devices->setMinimumContentsLength(12);
    refreshBtn = new QPushButton("刷新");
    refreshBtn->setCursor(Qt::PointingHandCursor);
    printerRow->addWidget(devices, 1);
    printerRow->addWidget(refreshBtn, 0);
    printerForm->addRow(makeRowLabel("打印机"), printerRow);
    settingsLayout->addLayout(printerForm);

    // Physical printer options container
    printBox = new QWidget;
    auto *printForm = new QFormLayout(printBox);
    printForm->setContentsMargins(0, 0, 0, 0);
    printForm->setHorizontalSpacing(12);
    printForm->setVerticalSpacing(8);

    auto *copiesRow = new QHBoxLayout;
    copiesRow->setSpacing(8);
    copiesSpin = new ui::NoWheelSpinBox;
    copiesSpin->setRange(1, 999);
    copiesSpin->setValue(1);
    copiesSpin->setMinimumWidth(86);
    orderCombo = new ui::NoWheelComboBox;
    orderCombo->addItems({"按整套", "按文件"});
    orderCombo->setCurrentIndex(defaultOrder == 1 ? 1 : 0);
    copiesRow->addWidget(copiesSpin, 0);
    copiesRow->addWidget(orderCombo, 1);
    printForm->addRow(makeRowLabel("份数"), copiesRow);

    mediaLabel = makeRowLabel("纸张");
    mediaCombo = new ui::NoWheelComboBox;
    mediaCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    printForm->addRow(mediaLabel, mediaCombo);

    colorLabel = makeRowLabel("色彩");
    colorCombo = new ui::NoWheelComboBox;
    colorCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    printForm->addRow(colorLabel, colorCombo);

    sidesLabel = makeRowLabel("单双面");
    sidesCombo = new ui::NoWheelComboBox;
    sidesCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    printForm->addRow(sidesLabel, sidesCombo);

    settingsLayout->addWidget(printBox);

    // Merge PDF options container
    pdfBox = new QWidget;
    auto *pdfForm = new QFormLayout(pdfBox);
    pdfForm->setContentsMargins(0, 0, 0, 0);
    pdfForm->setHorizontalSpacing(12);
    pdfForm->setVerticalSpacing(8);
    pdfPaperCombo = new ui::NoWheelComboBox;
    pdfPaperCombo->addItem("原文档大小", "");
    for (const auto &ch : ui::pdfPaperChoices())
        pdfPaperCombo->addItem(ch.second, ch.first);
    const int defPaperIdx = pdfPaperCombo->findData(defaultPdfPaper);
    if (defPaperIdx >= 0) pdfPaperCombo->setCurrentIndex(defPaperIdx);
    pdfForm->addRow(makeRowLabel("页面大小"), pdfPaperCombo);
    settingsLayout->addWidget(pdfBox);
    pdfBox->hide();

    // Shared page range row
    auto *rangeForm = new QFormLayout;
    rangeForm->setContentsMargins(0, 0, 0, 0);
    rangeForm->setHorizontalSpacing(12);
    rangeEdit = new QLineEdit;
    rangeForm->addRow(makeRowLabel("页码"), rangeEdit);
    settingsLayout->addLayout(rangeForm);

    noticeLabel = ui::makeLabel("", "notice");
    noticeLabel->setWordWrap(true);
    noticeLabel->hide();
    settingsLayout->addWidget(noticeLabel);

    statusLabel = ui::makeLabel("", "muted");
    statusLabel->setWordWrap(true);
    statusLabel->hide();
    settingsLayout->addWidget(statusLabel);

    progressBar = new QProgressBar;
    progressBar->setFixedHeight(5);
    progressBar->setTextVisible(false);
    progressBar->hide();
    settingsLayout->addWidget(progressBar);

    root->addWidget(settingsCard);

    // Bottom action row
    auto *actions = new QHBoxLayout;
    actions->setSpacing(8);
    openMainBtn = new QPushButton("在主窗口中打开");
    openMainBtn->setObjectName("link");
    openMainBtn->setCursor(Qt::PointingHandCursor);
    cancelBtn = new QPushButton("取消");
    cancelBtn->setCursor(Qt::PointingHandCursor);
    printBtn = new QPushButton("立即打印");
    printBtn->setObjectName("primary");
    printBtn->setDefault(true);
    printBtn->setMinimumWidth(118);
    printBtn->setCursor(Qt::PointingHandCursor);

    actions->addWidget(openMainBtn);
    actions->addStretch();
    actions->addWidget(cancelBtn);
    actions->addWidget(printBtn);
    root->addLayout(actions);

    connect(toggleFilesBtn, &QPushButton::toggled, this, [this](bool checked) {
        fileListWidget->setVisible(checked);
        adjustSize();
    });
    connect(pickFilesBtn, &QPushButton::clicked, this, [this] {
        const QStringList chosen = QFileDialog::getOpenFileNames(this, "选择文件", {}, ui::supportedFileFilter());
        if (!chosen.isEmpty()) setFiles(chosen);
    });
    connect(refreshBtn, &QPushButton::clicked, this, [this] { refreshPrinters(); });
    connect(devices, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        const bool mergeMode = isMergePdfMode();
        printBox->setVisible(!mergeMode);
        pdfBox->setVisible(mergeMode);
        if (!mergeMode) {
            const QString p = currentPrinter();
            if (!p.isEmpty()) {
                if (capsCache.contains(p)) rebuildDriverOptions(p);
                else ensureCapabilities(p);
            }
        }
        updateUiState();
        adjustSize();
    });
    connect(openMainBtn, &QPushButton::clicked, this, [this] {
        if (busy) return;
        const QStringList transfer = validFiles;
        emit openInMainWindowRequested(transfer);
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, [this] {
        if (!busy) { reject(); return; }
        previous.state->stop.store(true);
        cancelBtn->setEnabled(false);
        statusLabel->setText("正在取消，等待当前操作结束…");
    });
    connect(printBtn, &QPushButton::clicked, this, [this] { startPrint(); });

    connect(&work, &QFutureWatcher<QString>::finished, this, [this] {
        busy = false;
        progressBar->hide();
        const QString error = work.result();
        pendingRecord.finish(*previous.state, error);
        retrying = pendingRecord.partial() || pendingRecord.uncertain;
        bool saved = false;
        HistoryStore::append(pendingRecord, &saved);
        emit historyUpdated();
        if (!saved) ui::warnHistory(this);

        if (error.isEmpty()) {
            const QString summary = isMergePdfMode()
                ? QString("已合并保存 %1 个文件").arg(validFiles.size())
                : QString("已提交 %1 个文件到 %2").arg(validFiles.size()).arg(currentPrinter());
            statusLabel->setText("已完成：" + summary);
            statusLabel->show();
            emit printCompleted(summary);
            QTimer::singleShot(700, this, &QDialog::accept);
        } else {
            statusLabel->setText("任务中止：" + error);
            statusLabel->show();
            updateUiState();
            QMessageBox::warning(this, "任务中止", error + (retrying ?
                "\n请先核对系统打印队列。重试将跳过已确认提交的份数。" : ""));
        }
    });

    setFiles(paths);

    if (printersKnown) {
        populatePrinters(cachedPrinters, preferredPrinter);
    } else {
        refreshPrinters();
    }
    printBtn->setFocus();
    adjustSize();
}

void QuickPrintDialog::setFiles(const QStringList &paths) {
    validFiles.clear();
    skippedNotes.clear();
    fileListWidget->clear();

    QSet<QString> seen;
    const QStringList &supported = ui::supportedExtensions();
    for (const QString &p : paths) {
        QFileInfo f(p);
        const QString ext = f.suffix().toLower();
        if (!f.isFile() || !supported.contains(ext)) {
            if (f.isDir())
                skippedNotes << (f.fileName() + "：文件夹已跳过");
            else if (ext == "ofd")
                skippedNotes << (f.fileName() + "：请先在数科 OFD 中另存为 PDF 后再打印");
            else
                skippedNotes << (f.fileName() + "：不支持此文件格式");
            continue;
        }
        if (seen.contains(f.canonicalFilePath())) {
            skippedNotes << (f.fileName() + "：重复文件已跳过");
            continue;
        }
        seen.insert(f.canonicalFilePath());
        validFiles << f.absoluteFilePath();
        auto *item = new QListWidgetItem(f.fileName(), fileListWidget);
        item->setToolTip(f.absoluteFilePath());
    }

    const int n = validFiles.size();
    if (n == 0) {
        summaryLabel->setText("未选择可打印文件");
        summaryLabel->setToolTip({});
        toggleFilesBtn->hide();
        pickFilesBtn->show();
        fileListWidget->hide();
    } else if (n == 1) {
        const QFileInfo f(validFiles.first());
        summaryLabel->setText(f.fileName());
        summaryLabel->setToolTip(f.absoluteFilePath());
        toggleFilesBtn->hide();
        pickFilesBtn->hide();
        fileListWidget->hide();
    } else {
        const QString firstName = QFileInfo(validFiles.first()).fileName();
        summaryLabel->setText(QString("共 %1 个文件：%2 等").arg(n).arg(firstName));
        QStringList names;
        for (int i = 0; i < qMin(n, 15); ++i) names << QFileInfo(validFiles[i]).fileName();
        if (n > 15) names << QString("… 共 %1 个文件").arg(n);
        summaryLabel->setToolTip(names.join("\n"));
        toggleFilesBtn->setText(QString("查看列表 (%1)").arg(n));
        toggleFilesBtn->setChecked(false);
        toggleFilesBtn->show();
        pickFilesBtn->hide();
        fileListWidget->hide();
    }

    orderCombo->setVisible(n > 1);
    rangeEdit->setPlaceholderText(n > 1 ? "全部页（留空打印全部，如 1-3）" : "全部页，或输入 1-3,5");

    if (!skippedNotes.isEmpty()) {
        skippedLabel->setText(QString("已忽略 %1 个不支持的项目").arg(skippedNotes.size()));
        skippedLabel->setToolTip(skippedNotes.join("\n"));
        skippedLabel->show();
    } else {
        skippedLabel->hide();
    }
    updateUiState();
}

bool QuickPrintDialog::isMergePdfMode() const {
    return devices->currentData().toString() == kQuickMergePdf;
}

QString QuickPrintDialog::currentPrinter() const {
    const QString d = devices->currentData().toString();
    return d == kQuickMergePdf ? QString() : d;
}

void QuickPrintDialog::populatePrinters(const QStringList &found, const QString &preferred) {
    physicalPrinters = found;
    devices->blockSignals(true);
    devices->clear();
    int selected = -1;
    for (const QString &name : found) {
        devices->addItem(name, name);
        if (!preferred.isEmpty() && name == preferred) selected = devices->count() - 1;
    }
    devices->addItem("合并另存为 PDF", kQuickMergePdf);
    if (preferred == kQuickMergePdf || found.isEmpty()) selected = devices->count() - 1;
    else if (selected < 0) selected = 0;
    devices->setCurrentIndex(selected);
    devices->blockSignals(false);

    const bool mergeMode = isMergePdfMode();
    printBox->setVisible(!mergeMode);
    pdfBox->setVisible(mergeMode);
    if (!mergeMode) {
        const QString p = currentPrinter();
        if (!p.isEmpty()) {
            if (capsCache.contains(p)) rebuildDriverOptions(p);
            else ensureCapabilities(p);
        }
    }
    updateUiState();
}

void QuickPrintDialog::refreshPrinters() {
    const QString prev = devices->currentData().toString();
    const int gen = ++refreshGen;
    refreshingPrinters = true;
    capsCache.clear();
    capsErrors.clear();
    capsLoading.clear();
    noticeLabel->setText("正在查找打印机…");
    noticeLabel->show();
    updateUiState();

    runAsync(this, [] { return printers(); }, [this, prev, gen](QVector<Printer> found) {
        if (gen != refreshGen) return;
        refreshingPrinters = false;
        QStringList names;
        QString defName;
        for (const auto &p : found) {
            names << p.name;
            if (p.isDefault && defName.isEmpty()) defName = p.name;
        }
        const QString savedDef = PrinterPrefs::defaultPrinter();
        const QString preferred = !prev.isEmpty() ? prev : (!savedDef.isEmpty() ? savedDef : defName);
        populatePrinters(names, preferred);
        adjustSize();
    });
}

void QuickPrintDialog::ensureCapabilities(const QString &printerName) {
    if (printerName.isEmpty() || printerName == kQuickMergePdf) return;
    if (capsCache.contains(printerName) || capsErrors.contains(printerName) || capsLoading.contains(printerName))
        return;
    capsLoading.insert(printerName);
    rebuildDriverOptions({});
    updateUiState();

    const int gen = refreshGen;
    runAsync(this, [printerName] {
        try { return qMakePair(capabilities(printerName), QString()); }
        catch (const std::exception &e) { return qMakePair(Capabilities(), QString::fromUtf8(e.what())); }
    }, [this, printerName, gen](QPair<Capabilities, QString> res) {
        if (gen != refreshGen) return;
        capsLoading.remove(printerName);
        if (res.second.isEmpty()) capsCache.insert(printerName, res.first);
        else capsErrors.insert(printerName, res.second);
        if (printerName == currentPrinter()) rebuildDriverOptions(printerName);
        updateUiState();
        adjustSize();
    });
}

void QuickPrintDialog::rebuildDriverOptions(const QString &printerName) {
    const QMap<QString, QString> saved = PrinterPrefs::optionsFor(printerName);
    auto fill = [&](QLabel *lbl, QComboBox *combo, const QString &role) {
        combo->blockSignals(true);
        combo->clear();
        if (printerName.isEmpty() || !capsCache.contains(printerName)) {
            lbl->hide();
            combo->hide();
            combo->blockSignals(false);
            return;
        }
        const Option *opt = findRoleOption(capsCache.value(printerName), role);
        if (!opt || opt->choices.isEmpty()) {
            lbl->hide();
            combo->hide();
            combo->blockSignals(false);
            return;
        }
        for (const auto &ch : opt->choices) combo->addItem(ch.second, ch.first);
        QString selectedVal = opt->selected;
        if (saved.contains(opt->key) && !optionChoiceLabel(*opt, saved.value(opt->key)).isEmpty())
            selectedVal = saved.value(opt->key);
        combo->setCurrentIndex(qMax(0, combo->findData(selectedVal)));
        lbl->show();
        combo->show();
        combo->blockSignals(false);
    };
    fill(mediaLabel, mediaCombo, "media");
    fill(colorLabel, colorCombo, "color");
    fill(sidesLabel, sidesCombo, "sides");
}

void QuickPrintDialog::updateUiState() {
    const bool mergeMode = isMergePdfMode();
    const bool hasFiles = !validFiles.isEmpty();

    devices->setEnabled(!busy && !refreshingPrinters);
    refreshBtn->setEnabled(!busy && !refreshingPrinters);
    printBox->setEnabled(!busy && !refreshingPrinters);
    pdfBox->setEnabled(!busy && !refreshingPrinters);
    rangeEdit->setEnabled(!busy && hasFiles);
    openMainBtn->setEnabled(!busy);
    cancelBtn->setEnabled(!busy || !previous.state->stop.load());
    cancelBtn->setText(busy ? "取消任务" : "关闭");
    if (retrying) {
        devices->setEnabled(false);
        refreshBtn->setEnabled(false);
        printBox->setEnabled(false);
        pdfBox->setEnabled(false);
        rangeEdit->setEnabled(false);
        openMainBtn->setEnabled(false);
        pickFilesBtn->setEnabled(false);
        printBtn->setText("重试未提交份数");
        printBtn->setEnabled(!busy);
        return;
    }
    pickFilesBtn->setEnabled(!busy);

    if (refreshingPrinters) {
        printBtn->setEnabled(false);
        return;
    }

    if (mergeMode) {
        printBtn->setText("合并另存为 PDF");
        printBtn->setEnabled(!busy && hasFiles);
        if (physicalPrinters.isEmpty()) {
            noticeLabel->setText("未找到物理打印机，可直接使用「合并另存为 PDF」。");
            noticeLabel->show();
        } else {
            noticeLabel->hide();
        }
        return;
    }

    printBtn->setText("立即打印");
    const QString p = currentPrinter();
    if (p.isEmpty()) {
        noticeLabel->setText("未检测到可用打印机。");
        noticeLabel->show();
        printBtn->setEnabled(false);
        return;
    }
    if (capsLoading.contains(p) || (!capsCache.contains(p) && !capsErrors.contains(p))) {
        noticeLabel->setText("正在读取打印机驱动选项…");
        noticeLabel->show();
        printBtn->setEnabled(false);
        return;
    }
    if (capsErrors.contains(p)) {
        noticeLabel->setText(capsErrors.value(p));
        noticeLabel->show();
        printBtn->setEnabled(false);
        return;
    }
    const QString driverNotice = capsCache.value(p).notice;
    if (!driverNotice.isEmpty()) {
        noticeLabel->setText(driverNotice);
        noticeLabel->show();
    } else {
        noticeLabel->hide();
    }
    printBtn->setEnabled(!busy && hasFiles);
}

void QuickPrintDialog::startPrint() {
    if (busy || validFiles.isEmpty()) return;
    const bool saving = isMergePdfMode();
    const QString pageRange = rangeEdit->text().trimmed();

    if (retrying) {
        if (!ui::checkSources(this, pendingRecord)) return;
        previous.state->stop.store(false);
        previous.state->uncertain = false;
        launch(previous);
        return;
    }
    Batch b;
    pendingRecord = HistoryRecord();
    pendingRecord.mode = saving ? "merge_pdf" : "print";
    pendingRecord.source = "quick";
    if (saving) {
        const QString defaultName = validFiles.size() == 1
            ? (QFileInfo(validFiles.first()).completeBaseName() + ".pdf")
            : QString("材料汇总.pdf");
        QFileDialog dialog(this, "合并另存为 PDF", {}, "PDF (*.pdf)");
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setDefaultSuffix("pdf");
        dialog.selectFile(defaultName);
        if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) return;
        b.destination = dialog.selectedFiles().first();
        pendingRecord.destination = b.destination;

        const QString paper = pdfPaperCombo->currentData().toString();
        const QString paperLabel = pdfPaperCombo->currentText();
        for (const QString &path : validFiles) {
            Entry e;
            e.path = path;
            e.range = pageRange;
            e.paperSize = paper;
            b.files.append(e);

            HistoryFileEntry hf;
            hf.path = path;
            hf.name = QFileInfo(path).fileName();
            hf.range = pageRange;
            hf.pdfPaper = paper;
            hf.summary = paperLabel;
            pendingRecord.files.append(hf);
        }
    } else {
        const QString printerName = currentPrinter();
        if (printerName.isEmpty() || !capsCache.contains(printerName)) return;
        const Capabilities &caps = capsCache.value(printerName);

        const QMap<QString, QString> savedOpts = PrinterPrefs::optionsFor(printerName);
        QMap<QString, QString> opts;
        for (const auto &o : caps.options) {
            if (o.advanced) {
                const QString ov = savedOpts.value(o.key);
                if (!ov.isEmpty() && !optionChoiceLabel(o, ov).isEmpty())
                    opts.insert(o.key, ov);
                continue;
            }
            QString val = o.selected;
            if (savedOpts.contains(o.key) && !optionChoiceLabel(o, savedOpts.value(o.key)).isEmpty())
                val = savedOpts.value(o.key);
            opts.insert(o.key, val);
        }
        QStringList summaryParts;
        auto applyRole = [&](const QString &role, QComboBox *combo) {
            if (!combo->isVisible()) return;
            if (const Option *opt = findRoleOption(caps, role)) {
                const QString val = combo->currentData().toString();
                if (!val.isEmpty()) {
                    opts.insert(opt->key, val);
                    summaryParts << combo->currentText();
                }
            }
        };
        applyRole("media", mediaCombo);
        applyRole("color", colorCombo);
        applyRole("sides", sidesCombo);

        QString paperSize;
        if (const Option *mediaOpt = findRoleOption(caps, "media")) {
            const QString raw = opts.value(mediaOpt->key);
            if (raw != autoMediaValue()) {
                paperSize = normalizePaperSize(raw);
                if (paperSize.isEmpty()) paperSize = normalizePaperSize(optionChoiceLabel(*mediaOpt, raw));
            }
        }

        b.ticket.printer = printerName;
        b.ticket.copies = copiesSpin->value();
        b.ticket.bySet = orderCombo->currentIndex() == 0;
        b.ticket.options = opts;

        pendingRecord.printer = printerName;
        pendingRecord.copies = b.ticket.copies;
        pendingRecord.bySet = b.ticket.bySet;
        const QString fileSummary = summaryParts.isEmpty() ? "默认" : summaryParts.join(" · ");

        for (const QString &path : validFiles) {
            Entry e;
            e.path = path;
            e.range = pageRange;
            e.printer = printerName;
            e.paperSize = paperSize;
            e.options = opts;
            b.files.append(e);

            HistoryFileEntry hf;
            hf.path = path;
            hf.name = QFileInfo(path).fileName();
            hf.range = pageRange;
            hf.summary = fileSummary;
            pendingRecord.files.append(hf);
        }
    }

    previous = b;
    launch(previous);
}

void QuickPrintDialog::launch(Batch &b) {
    const bool saving = !b.destination.isEmpty();
    pendingRecord.capture(b);
    ui::configureTask(this, b);
    busy = true;
    updateUiState();
    statusLabel->setText(saving ? "正在准备合并…" : "正在准备打印…");
    statusLabel->show();
    progressBar->setRange(0, b.files.size());
    progressBar->setValue(0);
    progressBar->show();
    adjustSize();

    work.setFuture(QtConcurrent::run([this, b] {
        try {
            runBatch(b, [this, b](int row, const QString &s) {
                QMetaObject::invokeMethod(this, [this, b, row, s] {
                    const QString fname = (row >= 0 && row < b.files.size())
                        ? QFileInfo(b.files[row].path).fileName() : QString();
                    statusLabel->setText(fname.isEmpty() ? s : (fname + " · " + s));
                    if (s.startsWith("已准备")) progressBar->setValue(row + 1);
                }, Qt::QueuedConnection);
            });
            return QString();
        } catch (const std::exception &e) {
            return QString::fromUtf8(e.what());
        }
    }));
}

void QuickPrintDialog::reject() {
    if (busy) {
        statusLabel->setText("任务正在处理，请稍候…");
        statusLabel->show();
        return;
    }
    QDialog::reject();
}

void QuickPrintDialog::closeEvent(QCloseEvent *event) {
    if (busy) {
        event->ignore();
        statusLabel->setText("任务正在处理，请稍候…");
        statusLabel->show();
        return;
    }
    QDialog::closeEvent(event);
}
