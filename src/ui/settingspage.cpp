#include "ui/settingspage.h"
#include "core/converter.h"
#include "core/printerprefs.h"
#include "ui/processmonitordialog.h"
#include "ui/widgets.h"
#include <QCoreApplication>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QVBoxLayout>

namespace {
constexpr const char *kSettingsMergePdf = "__PRINT_KIT_MERGE_PDF__";

void clearLayoutWidgets(QLayout *layout) {
    while (auto *it = layout->takeAt(0)) {
        delete it->widget();
        delete it;
    }
}

QString optionChoiceLabel(const Option &o, const QString &val) {
    for (const auto &ch : o.choices)
        if (ch.first == val) return ch.second;
    return {};
}
} // namespace

SettingsPage::SettingsPage(QWidget *parent) : QWidget(parent) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);

    auto *scroll = new QScrollArea;
    scroll->setObjectName("settingsScroll");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    root->addWidget(scroll);

    auto *scrollContent = new QWidget;
    scrollContent->setObjectName("settingsPanel");
    scroll->setWidget(scrollContent);

    auto *outer = new QVBoxLayout(scrollContent);
    outer->setContentsMargins(0, 0, 0, 8);
    outer->setAlignment(Qt::AlignHCenter | Qt::AlignTop);

    auto *wrapper = ui::makeCard();
    wrapper->setMaximumWidth(680);
    wrapper->setMinimumWidth(520);
    auto *lay = new QVBoxLayout(wrapper);
    lay->setContentsMargins(24, 22, 24, 22);
    lay->setSpacing(14);

    lay->addWidget(ui::makeLabel("设置", "section"));

    // 1. General preferences
    auto *generalGroup = ui::makeCard("subcard");
    auto *generalForm = new QFormLayout(generalGroup);
    generalForm->setContentsMargins(16, 14, 16, 14);
    generalForm->setSpacing(10);

    closeActionCombo = new ui::NoWheelComboBox;
    closeActionCombo->addItem("最小化到系统托盘（推荐）", true);
    closeActionCombo->addItem("直接退出程序", false);
    generalForm->addRow("关闭窗口时", closeActionCombo);

    defaultOrderCombo = new ui::NoWheelComboBox;
    defaultOrderCombo->addItem("按整套（A-B-C，A-B-C）", 0);
    defaultOrderCombo->addItem("按文件（A-A，B-B，C-C）", 1);
    generalForm->addRow("默认打印顺序", defaultOrderCombo);

    pdfPaperCombo = new ui::NoWheelComboBox;
    pdfPaperCombo->addItem("原文档大小", "");
    for (const auto &ch : ui::pdfPaperChoices()) pdfPaperCombo->addItem(ch.second, ch.first);
    generalForm->addRow("合并 PDF 默认页面大小", pdfPaperCombo);

    historyDaysCombo = new ui::NoWheelComboBox;
    historyDaysCombo->addItem("最近 7 天（默认）", 7);
    historyDaysCombo->addItem("最近 14 天", 14);
    historyDaysCombo->addItem("最近 30 天", 30);
    historyDaysCombo->addItem("永久保留", 0);
    generalForm->addRow("打印记录保留时间", historyDaysCombo);
    lay->addWidget(generalGroup);

    // 2. Default printer & per-printer persistent parameters
    auto *printerGroup = ui::makeCard("subcard");
    auto *printerLay = new QVBoxLayout(printerGroup);
    printerLay->setContentsMargins(16, 14, 16, 14);
    printerLay->setSpacing(10);

    auto *printerHead = new QHBoxLayout;
    printerHead->setSpacing(8);
    printerHead->addWidget(ui::makeLabel("默认打印机与参数配置", "fieldLabel"));
    printerHead->addStretch();
    auto *refreshPrintersBtn = new QPushButton("刷新打印机");
    refreshPrintersBtn->setObjectName("subtle");
    refreshPrintersBtn->setCursor(Qt::PointingHandCursor);
    resetPrinterBtn = new QPushButton("恢复此机默认");
    resetPrinterBtn->setObjectName("subtle");
    resetPrinterBtn->setCursor(Qt::PointingHandCursor);
    printerHead->addWidget(refreshPrintersBtn);
    printerHead->addWidget(resetPrinterBtn);
    printerLay->addLayout(printerHead);

    auto *printerSelectForm = new QFormLayout;
    printerSelectForm->setContentsMargins(0, 0, 0, 0);
    printerSelectForm->setSpacing(10);

    defaultPrinterCombo = new ui::NoWheelComboBox;
    defaultPrinterCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    printerSelectForm->addRow("启动默认打印机", defaultPrinterCombo);

    configPrinterCombo = new ui::NoWheelComboBox;
    configPrinterCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    printerSelectForm->addRow("配置单台打印机参数", configPrinterCombo);
    printerLay->addLayout(printerSelectForm);

    printerParamsHint = ui::makeLabel("正在查找打印机…", "muted");
    printerParamsHint->setWordWrap(true);
    printerLay->addWidget(printerParamsHint);

    printerOptionsBox = new QWidget;
    auto *optForm = new QFormLayout(printerOptionsBox);
    optForm->setContentsMargins(0, 2, 0, 0);
    optForm->setSpacing(10);
    printerLay->addWidget(printerOptionsBox);

    printerAdvBtn = new QPushButton("驱动高级选项");
    printerAdvBtn->setCheckable(true);
    printerAdvBtn->setCursor(Qt::PointingHandCursor);
    printerAdvBtn->hide();
    printerLay->addWidget(printerAdvBtn);

    printerAdvBox = new QWidget;
    auto *advForm = new QFormLayout(printerAdvBox);
    advForm->setContentsMargins(0, 2, 0, 0);
    advForm->setSpacing(10);
    printerAdvBox->hide();
    printerLay->addWidget(printerAdvBox);
    connect(printerAdvBtn, &QPushButton::toggled, printerAdvBox, &QWidget::setVisible);
    lay->addWidget(printerGroup);

    // 3. WPS conversion settings
    auto *wpsGroup = ui::makeCard("subcard");
    auto *wpsLay = new QVBoxLayout(wpsGroup);
    wpsLay->setContentsMargins(16, 14, 16, 14);
    wpsLay->setSpacing(10);
    auto *wpsHead = new QHBoxLayout;
    wpsHead->addWidget(ui::makeLabel("办公文档转换（WPS）", "fieldLabel"));
    wpsHead->addStretch();
    auto *recheckBtn = new QPushButton("重新检测");
    recheckBtn->setObjectName("subtle");
    recheckBtn->setCursor(Qt::PointingHandCursor);
    wpsHead->addWidget(recheckBtn);
    wpsLay->addLayout(wpsHead);

    wpsStatusLabel = ui::makeLabel("", "muted");
    wpsStatusLabel->setWordWrap(true);
    wpsLay->addWidget(wpsStatusLabel);

    auto *pathRow = new QHBoxLayout;
    pathRow->setSpacing(8);
    wpsPathEdit = new QLineEdit;
    wpsPathEdit->setPlaceholderText("留空自动检测（可选填 WPS office6 目录或 librpcwpsapi*.so 路径）");
    auto *browseBtn = new QPushButton("浏览");
    auto *clearPathBtn = new QPushButton("清除");
    pathRow->addWidget(wpsPathEdit, 1);
    pathRow->addWidget(browseBtn);
    pathRow->addWidget(clearPathBtn);
    wpsLay->addLayout(pathRow);

    // Collapsible advanced WPS settings (collapsed by default)
    wpsAdvBtn = new QPushButton("高级设置");
    wpsAdvBtn->setObjectName("subtle");
    wpsAdvBtn->setCheckable(true);
    wpsAdvBtn->setChecked(false);
    wpsAdvBtn->setCursor(Qt::PointingHandCursor);
    auto *advToggleRow = new QHBoxLayout;
    advToggleRow->setContentsMargins(0, 2, 0, 0);
    advToggleRow->addWidget(wpsAdvBtn);
    advToggleRow->addStretch();
    wpsLay->addLayout(advToggleRow);

    wpsAdvBox = new QWidget;
    auto *wpsAdvForm = new QFormLayout(wpsAdvBox);
    wpsAdvForm->setContentsMargins(0, 4, 0, 0);
    wpsAdvForm->setSpacing(10);

    const QString tipBatch =
        "单批内按类型串行复用（推荐）：同一批任务里同类文档共用一次 WPS 进程，转完即退出，兼顾速度与低内存。";
    const QString tipPerFile =
        "按需临时启动：每个文档单独启动并退出 WPS，最省内存、单文件彻底隔离，适合内存极低的设备。";
    const QString tipResident =
        "后台常驻：WPS 进程常驻后台免冷启动，响应最快，适合配置较高的设备（退出打印清单时自动关闭）。";
    const QString allModeTips =
        "• " + tipBatch + "\n• " + tipPerFile + "\n• " + tipResident;

    auto *wpsModeLabel = new QLabel("WPS 实例模式");
    wpsModeLabel->setToolTip(allModeTips);
    wpsModeCombo = new ui::NoWheelComboBox;
    wpsModeCombo->addItem("单批内按类型串行复用（推荐）", "batch");
    wpsModeCombo->setItemData(0, tipBatch, Qt::ToolTipRole);
    wpsModeCombo->addItem("按需临时启动", "per_file");
    wpsModeCombo->setItemData(1, tipPerFile, Qt::ToolTipRole);
    wpsModeCombo->addItem("后台常驻", "resident");
    wpsModeCombo->setItemData(2, tipResident, Qt::ToolTipRole);
    wpsModeCombo->setToolTip(allModeTips);

    wpsAdvForm->addRow(wpsModeLabel, wpsModeCombo);

    auto *procBtn = new QPushButton("打开进程管理窗口");
    procBtn->setCursor(Qt::PointingHandCursor);
    procBtn->setToolTip("另起小窗口实时监测当前软件及关联 WPS 进程的 CPU、内存占用与总占用情况。");
    auto *procRow = new QHBoxLayout;
    procRow->setContentsMargins(0, 0, 0, 0);
    procRow->addWidget(procBtn, 0);
    procRow->addStretch();
    wpsAdvForm->addRow("进程管理", procRow);

    wpsAdvBox->hide();
    wpsLay->addWidget(wpsAdvBox);
    connect(wpsAdvBtn, &QPushButton::toggled, wpsAdvBox, &QWidget::setVisible);
    connect(procBtn, &QPushButton::clicked, this, [this] { openProcessMonitor(); });
    lay->addWidget(wpsGroup);

    // Footer
    auto *footer = new QHBoxLayout;
    auto *savedTip = ui::makeLabel("更改会自动保存并立即生效（重启后保留）", "muted");
    auto *resetBtn = new QPushButton("恢复默认设置");
    resetBtn->setCursor(Qt::PointingHandCursor);
    footer->addWidget(savedTip);
    footer->addStretch();
    footer->addWidget(resetBtn);
    lay->addLayout(footer);

    outer->addWidget(wrapper);
    outer->addStretch();

    connect(closeActionCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        const bool val = closeToTray();
        QSettings("print-kit", "print-kit").setValue("closeToTray", val);
        if (onCloseToTrayChanged) onCloseToTrayChanged(val);
    });
    connect(defaultOrderCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        const int idx = defaultOrder();
        QSettings("print-kit", "print-kit").setValue("defaultOrder", idx);
        if (onDefaultOrderChanged) onDefaultOrderChanged(idx);
    });
    connect(pdfPaperCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        const QString val = defaultPdfPaper();
        QSettings("print-kit", "print-kit").setValue("defaultPdfPaper", val);
        if (onDefaultPdfPaperChanged) onDefaultPdfPaperChanged(val);
    });
    connect(historyDaysCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        const int days = historyRetentionDays();
        QSettings("print-kit", "print-kit").setValue("historyRetentionDays", days);
        if (onHistoryRetentionChanged) onHistoryRetentionChanged(days);
    });
    connect(refreshPrintersBtn, &QPushButton::clicked, this, [this] {
        printerParamsHint->setText("正在刷新打印机列表…");
        printerParamsHint->show();
        if (onRefreshPrintersRequested) onRefreshPrintersRequested();
    });
    connect(defaultPrinterCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        const QString chosen = defaultPrinterCombo->currentData().toString();
        PrinterPrefs::setDefaultPrinter(chosen);
        if (onDefaultPrinterChanged) onDefaultPrinterChanged(chosen);
    });
    connect(configPrinterCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        rebuildPrinterOptions();
    });
    connect(resetPrinterBtn, &QPushButton::clicked, this, [this] {
        const QString target = configPrinterCombo->currentData().toString();
        if (target.isEmpty()) return;
        PrinterPrefs::clearPrinter(target);
        rebuildPrinterOptions();
        if (onPrinterOptionsChanged) onPrinterOptionsChanged(target);
    });
    connect(wpsPathEdit, &QLineEdit::editingFinished, this, [this] {
        QSettings("print-kit", "print-kit").setValue("wpsRpcPath", wpsPathEdit->text().trimmed());
        WpsConverter::shutdownResident();
        if (onWpsConfigChanged) onWpsConfigChanged();
    });
    connect(wpsModeCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        const QString modeKey = wpsModeCombo->currentData().toString();
        QSettings("print-kit", "print-kit").setValue("wpsMode", modeKey);
        if (modeKey != "resident") WpsConverter::shutdownResident();
    });
    connect(browseBtn, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, "选择 WPS office6 目录");
        if (dir.isEmpty()) return;
        wpsPathEdit->setText(dir);
        QSettings("print-kit", "print-kit").setValue("wpsRpcPath", dir);
        WpsConverter::shutdownResident();
        if (onWpsConfigChanged) onWpsConfigChanged();
    });
    connect(clearPathBtn, &QPushButton::clicked, this, [this] {
        wpsPathEdit->clear();
        QSettings("print-kit", "print-kit").remove("wpsRpcPath");
        WpsConverter::shutdownResident();
        if (onWpsConfigChanged) onWpsConfigChanged();
    });
    connect(recheckBtn, &QPushButton::clicked, this, [this] {
        if (onWpsConfigChanged) onWpsConfigChanged();
    });
    connect(resetBtn, &QPushButton::clicked, this, [this] {
        WpsConverter::shutdownResident();
        QSettings("print-kit", "print-kit").clear();
        reload();
        setPrinters(knownPrinters);
        if (onCloseToTrayChanged) onCloseToTrayChanged(closeToTray());
        if (onDefaultOrderChanged) onDefaultOrderChanged(defaultOrder());
        if (onDefaultPdfPaperChanged) onDefaultPdfPaperChanged(defaultPdfPaper());
        if (onHistoryRetentionChanged) onHistoryRetentionChanged(historyRetentionDays());
        if (onDefaultPrinterChanged) onDefaultPrinterChanged(PrinterPrefs::defaultPrinter());
        if (onPrinterOptionsChanged) onPrinterOptionsChanged(QString());
        if (onWpsConfigChanged) onWpsConfigChanged();
    });
}

void SettingsPage::reload() {
    QSettings s("print-kit", "print-kit");
    const bool toTray = s.value("closeToTray", true).toBool();
    const int defOrder = qBound(0, s.value("defaultOrder", 0).toInt(), 1);
    const QString defPaper = s.value("defaultPdfPaper", "").toString();
    const int keepDays = s.value("historyRetentionDays", 7).toInt();
    const QString customWps = s.value("wpsRpcPath", "").toString();
    const QString wpsMode = s.value("wpsMode", "batch").toString();

    closeActionCombo->setCurrentIndex(qMax(0, closeActionCombo->findData(toTray)));
    defaultOrderCombo->setCurrentIndex(qMax(0, defaultOrderCombo->findData(defOrder)));
    pdfPaperCombo->setCurrentIndex(qMax(0, pdfPaperCombo->findData(defPaper)));
    historyDaysCombo->setCurrentIndex(qMax(0, historyDaysCombo->findData(keepDays)));
    wpsPathEdit->setText(customWps);
    wpsModeCombo->setCurrentIndex(qMax(0, wpsModeCombo->findData(wpsMode)));
}

void SettingsPage::setWpsStatusText(const QString &text) {
    wpsStatusLabel->setText("当前状态：" + text);
}

void SettingsPage::setPrinters(const QStringList &printers) {
    knownPrinters = printers;
    const QString savedDefault = PrinterPrefs::defaultPrinter();
    const QString prevConfig = configPrinterCombo->currentData().toString();

    defaultPrinterCombo->blockSignals(true);
    defaultPrinterCombo->clear();
    defaultPrinterCombo->addItem("跟随系统默认打印机", "");
    for (const QString &p : printers) defaultPrinterCombo->addItem(p, p);
    defaultPrinterCombo->addItem("合并另存为 PDF", kSettingsMergePdf);
    if (!savedDefault.isEmpty() && defaultPrinterCombo->findData(savedDefault) < 0)
        defaultPrinterCombo->addItem(savedDefault + "（当前未连接）", savedDefault);
    defaultPrinterCombo->setCurrentIndex(qMax(0, defaultPrinterCombo->findData(savedDefault)));
    defaultPrinterCombo->blockSignals(false);

    configPrinterCombo->blockSignals(true);
    configPrinterCombo->clear();
    if (printers.isEmpty()) {
        configPrinterCombo->addItem("未检测到物理打印机", "");
        configPrinterCombo->setEnabled(false);
    } else {
        for (const QString &p : printers) configPrinterCombo->addItem(p, p);
        int idx = -1;
        if (!prevConfig.isEmpty()) idx = configPrinterCombo->findData(prevConfig);
        if (idx < 0 && !savedDefault.isEmpty() && savedDefault != kSettingsMergePdf)
            idx = configPrinterCombo->findData(savedDefault);
        configPrinterCombo->setCurrentIndex(qMax(0, idx));
        configPrinterCombo->setEnabled(true);
    }
    configPrinterCombo->blockSignals(false);
    rebuildPrinterOptions();
}

void SettingsPage::setPrinterCapabilities(const QString &printerName, const Capabilities &caps, const QString &error) {
    if (error.isEmpty()) {
        capsErrors.remove(printerName);
        capsCache.insert(printerName, caps);
    } else {
        capsCache.remove(printerName);
        capsErrors.insert(printerName, error);
    }
    if (configPrinterCombo->currentData().toString() == printerName)
        rebuildPrinterOptions();
}

void SettingsPage::refreshPrinterControls() {
    const QString savedDefault = PrinterPrefs::defaultPrinter();
    const int idx = defaultPrinterCombo->findData(savedDefault);
    if (idx >= 0) {
        defaultPrinterCombo->blockSignals(true);
        defaultPrinterCombo->setCurrentIndex(idx);
        defaultPrinterCombo->blockSignals(false);
    }
    rebuildPrinterOptions();
}

void SettingsPage::rebuildPrinterOptions() {
    clearLayoutWidgets(printerOptionsBox->layout());
    clearLayoutWidgets(printerAdvBox->layout());
    printerAdvBtn->setChecked(false);
    printerAdvBtn->hide();
    printerAdvBox->hide();

    const QString target = configPrinterCombo->currentData().toString();
    if (target.isEmpty()) {
        resetPrinterBtn->setEnabled(false);
        printerParamsHint->setText("当前未检测到物理打印机；连接打印机后，可在此为每台打印机单独保存默认纸张、色彩和单双面参数。");
        printerParamsHint->show();
        return;
    }

    if (capsErrors.contains(target)) {
        resetPrinterBtn->setEnabled(!PrinterPrefs::optionsFor(target).isEmpty());
        printerParamsHint->setText("读取驱动选项失败：" + capsErrors.value(target));
        printerParamsHint->show();
        return;
    }

    if (!capsCache.contains(target)) {
        resetPrinterBtn->setEnabled(false);
        printerParamsHint->setText("正在读取「" + target + "」的驱动选项…");
        printerParamsHint->show();
        if (onEnsurePrinterCapsRequested) onEnsurePrinterCapsRequested(target);
        return;
    }

    const Capabilities &caps = capsCache.value(target);
    const QMap<QString, QString> saved = PrinterPrefs::optionsFor(target);
    resetPrinterBtn->setEnabled(!saved.isEmpty());

    if (caps.options.isEmpty()) {
        printerParamsHint->setText("该打印机驱动未提供可配置选项。");
        printerParamsHint->show();
        return;
    }

    printerParamsHint->setText("修改以下选项后将自动记住，作为「" + target + "」的默认参数（主窗口和快速打印均生效）。");
    printerParamsHint->show();

    auto *optForm = static_cast<QFormLayout *>(printerOptionsBox->layout());
    auto *advForm = static_cast<QFormLayout *>(printerAdvBox->layout());
    bool hasAdvanced = false;

    for (const auto &o : caps.options) {
        auto *combo = new ui::NoWheelComboBox;
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(6);

        if (o.advanced) {
            if (!hasAdvanced) {
                auto *advHint = ui::makeLabel("以下为可选项，保留「默认」将交由打印机驱动自行决定。", "muted");
                advHint->setWordWrap(true);
                advForm->addRow(advHint);
                hasAdvanced = true;
            }
            const QString defLbl = optionChoiceLabel(o, o.selected);
            combo->addItem(defLbl.isEmpty() ? "默认（跟随驱动）" : QString("默认（%1）").arg(defLbl), "");
            for (const auto &v : o.choices) combo->addItem(v.second, v.first);
            const QString savedVal = saved.value(o.key);
            combo->setCurrentIndex(savedVal.isEmpty() ? 0 : qMax(0, combo->findData(savedVal)));
            advForm->addRow(o.label, combo);
            printerAdvBtn->show();
        } else {
            for (const auto &v : o.choices) combo->addItem(v.second, v.first);
            const QString selectedVal = saved.contains(o.key) ? saved.value(o.key) : o.selected;
            combo->setCurrentIndex(qMax(0, combo->findData(selectedVal)));
            optForm->addRow(o.label, combo);
        }

        const QString key = o.key;
        const bool isAdv = o.advanced;
        connect(combo, QOverload<int>::of(&QComboBox::activated), this, [this, target, key, isAdv, combo](int) {
            const QString val = combo->currentData().toString();
            if (isAdv && val.isEmpty()) PrinterPrefs::removeOption(target, key);
            else PrinterPrefs::setOption(target, key, val);
            resetPrinterBtn->setEnabled(!PrinterPrefs::optionsFor(target).isEmpty());
            if (onPrinterOptionsChanged) onPrinterOptionsChanged(target);
        });
    }
}

bool SettingsPage::closeToTray() const {
    return closeActionCombo->currentData().toBool();
}

int SettingsPage::defaultOrder() const {
    return defaultOrderCombo->currentData().toInt();
}

QString SettingsPage::defaultPdfPaper() const {
    return pdfPaperCombo->currentData().toString();
}

int SettingsPage::historyRetentionDays() const {
    return historyDaysCombo->currentData().toInt();
}

void SettingsPage::openProcessMonitor() {
    if (!processMonitorDlg) {
        processMonitorDlg = new ProcessMonitorDialog(nullptr);
        processMonitorDlg->setAttribute(Qt::WA_DeleteOnClose);
        connect(qApp, &QCoreApplication::aboutToQuit, processMonitorDlg.data(), &QWidget::close);
    }
    processMonitorDlg->show();
    processMonitorDlg->raise();
    processMonitorDlg->activateWindow();
}
