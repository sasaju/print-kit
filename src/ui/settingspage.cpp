#include "ui/settingspage.h"
#include "ui/widgets.h"
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

SettingsPage::SettingsPage(QWidget *parent) : QWidget(parent) {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setAlignment(Qt::AlignHCenter | Qt::AlignTop);

    auto *wrapper = ui::makeCard();
    wrapper->setMaximumWidth(660);
    wrapper->setMinimumWidth(520);
    auto *lay = new QVBoxLayout(wrapper);
    lay->setContentsMargins(24, 22, 24, 22);
    lay->setSpacing(16);

    lay->addWidget(ui::makeLabel("设置", "section"));

    auto *generalGroup = ui::makeCard("subcard");
    auto *generalForm = new QFormLayout(generalGroup);
    generalForm->setContentsMargins(16, 14, 16, 14);
    generalForm->setSpacing(12);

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
    lay->addWidget(generalGroup);

    auto *wpsGroup = ui::makeCard("subcard");
    auto *wpsLay = new QVBoxLayout(wpsGroup);
    wpsLay->setContentsMargins(16, 14, 16, 14);
    wpsLay->setSpacing(10);
    auto *wpsHead = new QHBoxLayout;
    wpsHead->addWidget(ui::makeLabel("办公文档转换（WPS）", "fieldLabel"));
    wpsHead->addStretch();
    auto *recheckBtn = new QPushButton("重新检测");
    recheckBtn->setObjectName("subtle");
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
    lay->addWidget(wpsGroup);

    auto *footer = new QHBoxLayout;
    auto *savedTip = ui::makeLabel("更改会自动保存并立即生效", "muted");
    auto *resetBtn = new QPushButton("恢复默认设置");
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
    connect(wpsPathEdit, &QLineEdit::editingFinished, this, [this] {
        QSettings("print-kit", "print-kit").setValue("wpsRpcPath", wpsPathEdit->text().trimmed());
        if (onWpsConfigChanged) onWpsConfigChanged();
    });
    connect(browseBtn, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, "选择 WPS office6 目录");
        if (dir.isEmpty()) return;
        wpsPathEdit->setText(dir);
        QSettings("print-kit", "print-kit").setValue("wpsRpcPath", dir);
        if (onWpsConfigChanged) onWpsConfigChanged();
    });
    connect(clearPathBtn, &QPushButton::clicked, this, [this] {
        wpsPathEdit->clear();
        QSettings("print-kit", "print-kit").remove("wpsRpcPath");
        if (onWpsConfigChanged) onWpsConfigChanged();
    });
    connect(recheckBtn, &QPushButton::clicked, this, [this] {
        if (onWpsConfigChanged) onWpsConfigChanged();
    });
    connect(resetBtn, &QPushButton::clicked, this, [this] {
        QSettings("print-kit", "print-kit").clear();
        reload();
        if (onCloseToTrayChanged) onCloseToTrayChanged(closeToTray());
        if (onDefaultOrderChanged) onDefaultOrderChanged(defaultOrder());
        if (onDefaultPdfPaperChanged) onDefaultPdfPaperChanged(defaultPdfPaper());
        if (onWpsConfigChanged) onWpsConfigChanged();
    });
}

void SettingsPage::reload() {
    QSettings s("print-kit", "print-kit");
    const bool toTray = s.value("closeToTray", true).toBool();
    const int defOrder = qBound(0, s.value("defaultOrder", 0).toInt(), 1);
    const QString defPaper = s.value("defaultPdfPaper", "").toString();
    const QString customWps = s.value("wpsRpcPath", "").toString();

    closeActionCombo->setCurrentIndex(qMax(0, closeActionCombo->findData(toTray)));
    defaultOrderCombo->setCurrentIndex(qMax(0, defaultOrderCombo->findData(defOrder)));
    pdfPaperCombo->setCurrentIndex(qMax(0, pdfPaperCombo->findData(defPaper)));
    wpsPathEdit->setText(customWps);
}

void SettingsPage::setWpsStatusText(const QString &text) {
    wpsStatusLabel->setText("当前状态：" + text);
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
