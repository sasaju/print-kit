#include "core/model.h"
#include <QMessageBox>
#include "ui/processmonitordialog.h"
#include "ui/widgets.h"
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

ProcessMonitorDialog::ProcessMonitorDialog(QWidget *parent) : QDialog(parent) {
    // Use Qt::Window so Linux/UOS taskbar registers an independent entry when minimized.
    setWindowFlags(Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
                   Qt::WindowMinimizeButtonHint | Qt::WindowMaximizeButtonHint |
                   Qt::WindowCloseButtonHint);
    setWindowTitle("进程管理 - 打印清单");
    setWindowIcon(QIcon(":/icons/app-icon.png"));
    resize(590, 410);
    setMinimumSize(500, 320);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(12);

    // Top summary metric cards (3 compact cards)
    auto *summaryRow = new QHBoxLayout;
    summaryRow->setSpacing(10);
    auto makeMetricCard = [](const QString &caption, QLabel *&valueOut) {
        auto *card = ui::makeCard();
        auto *v = new QVBoxLayout(card);
        v->setContentsMargins(14, 10, 14, 10);
        v->setSpacing(2);
        v->addWidget(ui::makeLabel(caption, "fieldLabel"));
        valueOut = ui::makeLabel("--", "section");
        v->addWidget(valueOut);
        return card;
    };
    summaryRow->addWidget(makeMetricCard("相关进程数", countValue), 1);
    summaryRow->addWidget(makeMetricCard("总 CPU 占用", cpuValue), 1);
    summaryRow->addWidget(makeMetricCard("总内存占用", memValue), 1);
    root->addLayout(summaryRow);

    // Main process table card
    auto *tableCard = ui::makeCard();
    auto *tableLay = new QVBoxLayout(tableCard);
    tableLay->setContentsMargins(14, 12, 14, 12);
    tableLay->setSpacing(8);

    auto *headRow = new QHBoxLayout;
    headRow->addWidget(ui::makeLabel("实时进程列表", "section"));
    headRow->addStretch();
    statusLabel = ui::makeLabel("每 1.5 秒自动刷新", "muted");
    headRow->addWidget(statusLabel);
    tableLay->addLayout(headRow);

    tree = new QTreeWidget;
    tree->setColumnCount(5);
    tree->setHeaderLabels({"进程", "角色", "PID", "CPU", "内存"});
    tree->setRootIsDecorated(false);
    tree->setSelectionMode(QAbstractItemView::SingleSelection);
    tree->setUniformRowHeights(true);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    tree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(2, QHeaderView::Interactive);
    tree->header()->setSectionResizeMode(3, QHeaderView::Interactive);
    tree->header()->setSectionResizeMode(4, QHeaderView::Interactive);
    tree->setColumnWidth(0, 128);
    tree->setColumnWidth(2, 74);
    tree->setColumnWidth(3, 72);
    tree->setColumnWidth(4, 88);
    tableLay->addWidget(tree, 1);
    root->addWidget(tableCard, 1);

    // Bottom action row
    auto *footer = new QHBoxLayout;
    footer->setSpacing(8);
    cleanupBtn = new QPushButton("关闭空闲常驻会话");
    cleanupBtn->setToolTip("安全关闭由打印清单启动的常驻或空闲 WPS/ET/WPP 后台进程，不影响你手动打开的 WPS 窗口。");
    cleanupBtn->setCursor(Qt::PointingHandCursor);
    auto *refreshBtn = new QPushButton("立即刷新");
    refreshBtn->setCursor(Qt::PointingHandCursor);
    auto *closeBtn = new QPushButton("关闭");
    closeBtn->setCursor(Qt::PointingHandCursor);
    footer->addWidget(cleanupBtn);
    footer->addStretch();
    footer->addWidget(refreshBtn);
    footer->addWidget(closeBtn);
    root->addLayout(footer);

    connect(cleanupBtn, &QPushButton::clicked, this, [this] {
        if (activeBatches().load() || QMessageBox::question(this, "关闭常驻会话",
            "仅关闭打印清单管理的空闲 WPS 会话，继续吗？") != QMessageBox::Yes) return;
        cleanupBtn->setEnabled(false);
        statusLabel->setText("正在清理后台 WPS 进程…");
        const bool done = ProcessMonitor::cleanupWpsProcesses();
        refreshNow();
        statusLabel->setText(done ? "已关闭常驻会话" : "任务处理中，请稍后再试");
    });
    connect(refreshBtn, &QPushButton::clicked, this, [this] { refreshNow(); });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);

    timer = new QTimer(this);
    timer->setInterval(1500);
    connect(timer, &QTimer::timeout, this, [this] { refreshNow(); });
    timer->start();

    refreshNow();
}

void ProcessMonitorDialog::refreshNow() {
    const qint64 selectedPid = tree->selectedItems().isEmpty()
        ? 0 : tree->selectedItems().first()->data(0, Qt::UserRole).toLongLong();

    const ProcessSnapshot snap = monitor.sample();
    countValue->setText(QString("%1 个").arg(snap.items.size()));
    cpuValue->setText(QString::number(snap.totalCpuPercent, 'f', 1) + "%");
    memValue->setText(QString::number(snap.totalMemoryMb, 'f', 1) + " MB");

    bool hasRemovable = false;
    tree->blockSignals(true);
    tree->clear();
    for (const auto &p : snap.items) {
        if (p.removable) hasRemovable = true;
        auto *item = new QTreeWidgetItem(tree, {
            p.name,
            p.role,
            QString::number(p.pid),
            QString::number(p.cpuPercent, 'f', 1) + "%",
            QString::number(p.memoryMb, 'f', 1) + " MB"
        });
        item->setData(0, Qt::UserRole, p.pid);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(4, Qt::AlignRight | Qt::AlignVCenter);
        item->setToolTip(0, QString("%1 (PID %2)").arg(p.name).arg(p.pid));
        item->setToolTip(1, p.role);
        if (p.pid == selectedPid) {
            item->setSelected(true);
            tree->setCurrentItem(item);
        }
    }
    tree->blockSignals(false);
    cleanupBtn->setEnabled(hasRemovable && !activeBatches().load());
}
