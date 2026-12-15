#include "ui/historypage.h"
#include "ui/widgets.h"
#include <QDate>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyle>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace {
class HistoryListWidget final : public QTreeWidget {
public:
    QString emptyText;
    HistoryListWidget() {
        setColumnCount(3);
        setHeaderLabels({"时间", "文件", "去向与结果"});
        setRootIsDecorated(false);
        setSelectionMode(QAbstractItemView::SingleSelection);
        setUniformRowHeights(true);
        header()->setStretchLastSection(false);
        header()->setSectionResizeMode(0, QHeaderView::Interactive);
        header()->setSectionResizeMode(1, QHeaderView::Stretch);
        header()->setSectionResizeMode(2, QHeaderView::Interactive);
        setColumnWidth(0, 108);
        setColumnWidth(2, 168);
    }
protected:
    void paintEvent(QPaintEvent *e) override {
        QTreeWidget::paintEvent(e);
        if (!topLevelItemCount()) {
            QPainter p(viewport());
            p.setPen(QColor("#606973"));
            p.drawText(viewport()->rect(), Qt::AlignCenter, emptyText);
        }
    }
};

QString formatShortTime(const QDateTime &dt) {
    if (!dt.isValid()) return "--";
    const QDate today = QDate::currentDate();
    if (dt.date() == today) return "今天 " + dt.toString("HH:mm");
    if (dt.date() == today.addDays(-1)) return "昨天 " + dt.toString("HH:mm");
    if (dt.date().year() == today.year()) return dt.toString("MM-dd HH:mm");
    return dt.toString("yy-MM-dd HH:mm");
}

QString recordFilesSummary(const HistoryRecord &r) {
    if (r.files.isEmpty()) return "（无文件）";
    const QString first = r.files.first().name;
    if (r.files.size() == 1) return first;
    return QString("%1 等 %2 个").arg(first).arg(r.files.size());
}

QString recordTargetSummary(const HistoryRecord &r) {
    if (r.uncertain) return "需核对";
    if (r.partial()) return "部分提交";
    if (!r.success) return r.error.contains("取消") ? "已取消" : "失败";
    if (r.mode == "merge_pdf") return "合并 PDF";
    QStringList printers;
    for (const auto &f : r.files) {
        const QString p = f.printer.isEmpty() ? r.printer : f.printer;
        if (!p.isEmpty() && !printers.contains(p)) printers << p;
    }
    QString target = printers.size() > 1
        ? QString("%1 台打印机").arg(printers.size())
        : (printers.isEmpty() ? r.printer : printers.first());
    if (target.isEmpty()) target = "打印";
    return r.copies > 1 ? QString("%1 · %2份").arg(target).arg(r.copies) : target;
}

bool matchesSearch(const HistoryRecord &r, const QString &kw) {
    if (kw.isEmpty()) return true;
    if (r.printer.contains(kw, Qt::CaseInsensitive)) return true;
    if (r.destination.contains(kw, Qt::CaseInsensitive)) return true;
    for (const auto &f : r.files) {
        if (f.name.contains(kw, Qt::CaseInsensitive) ||
            f.path.contains(kw, Qt::CaseInsensitive) ||
            f.printer.contains(kw, Qt::CaseInsensitive))
            return true;
    }
    return false;
}
} // namespace

HistoryPage::HistoryPage(QWidget *parent) : QWidget(parent) {
    auto *columns = new QHBoxLayout(this);
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(14);

    // Left card: chronological history table + quick search
    auto *left = ui::makeCard();
    columns->addWidget(left, 3);
    auto *leftLay = new QVBoxLayout(left);
    leftLay->setContentsMargins(15, 15, 15, 15);
    leftLay->setSpacing(10);

    auto *headRow = new QHBoxLayout;
    headRow->addWidget(ui::makeLabel("打印记录", "section"));
    headRow->addStretch();
    summaryLabel = ui::makeLabel("", "muted");
    headRow->addWidget(summaryLabel);
    leftLay->addLayout(headRow);

    auto *filterRow = new QHBoxLayout;
    filterRow->setSpacing(8);
    searchEdit = new QLineEdit;
    searchEdit->setPlaceholderText("搜索文件名、打印机或保存路径…");
    searchEdit->setClearButtonEnabled(true);
    clearBtn = new QPushButton("清空记录");
    clearBtn->setCursor(Qt::PointingHandCursor);
    filterRow->addWidget(searchEdit, 1);
    filterRow->addWidget(clearBtn, 0);
    leftLay->addLayout(filterRow);

    auto *tree = new HistoryListWidget;
    tree->emptyText = "暂无打印记录\n提交打印或合并 PDF 后会自动记录在此（默认保留 7 天）";
    listTree = tree;
    leftLay->addWidget(listTree, 1);

    // Right card: selected record details + one-click reload to queue
    auto *right = ui::makeCard();
    right->setMinimumWidth(320);
    columns->addWidget(right, 2);
    auto *rightLay = new QVBoxLayout(right);
    rightLay->setContentsMargins(15, 15, 15, 15);
    rightLay->setSpacing(10);

    detailStack = new QStackedWidget;
    rightLay->addWidget(detailStack, 1);

    auto *emptyPane = new QWidget;
    auto *emptyLay = new QVBoxLayout(emptyPane);
    auto *emptyHint = ui::makeLabel("选择左侧一条记录查看详情\n可查看文件明细或一键重新载入到打印队列", "muted");
    emptyHint->setAlignment(Qt::AlignCenter);
    emptyHint->setWordWrap(true);
    emptyLay->addWidget(emptyHint);
    detailStack->addWidget(emptyPane);

    auto *detailPane = new QWidget;
    auto *dLay = new QVBoxLayout(detailPane);
    dLay->setContentsMargins(0, 0, 0, 0);
    dLay->setSpacing(10);

    auto *dHead = new QHBoxLayout;
    dHead->setSpacing(8);
    detailTitle = ui::makeLabel("打印任务", "section");
    detailStatusBadge = ui::makeLabel("已提交", "badgeSuccess");
    deleteBtn = new QPushButton("删除");
    deleteBtn->setObjectName("subtle");
    deleteBtn->setCursor(Qt::PointingHandCursor);
    dHead->addWidget(detailTitle);
    dHead->addWidget(detailStatusBadge);
    dHead->addStretch();
    dHead->addWidget(deleteBtn);
    dLay->addLayout(dHead);

    auto *metaCard = ui::makeCard("subcard");
    auto *metaForm = new QFormLayout(metaCard);
    metaForm->setContentsMargins(12, 10, 12, 10);
    metaForm->setHorizontalSpacing(10);
    metaForm->setVerticalSpacing(6);
    auto makeCap = [](const QString &t) {
        auto *l = ui::makeLabel(t, "fieldLabel");
        l->setFixedWidth(48);
        return l;
    };
    metaTime = new QLabel;
    metaTarget = new ui::ElidedLabel;
    metaMode = new QLabel;
    metaJobsCaption = makeCap("作业号");
    metaJobs = new QLabel;
    metaJobs->setWordWrap(true);
    metaErrorCaption = makeCap("原因");
    metaError = ui::makeLabel("", "notice");
    metaError->setWordWrap(true);

    metaForm->addRow(makeCap("时间"), metaTime);
    metaForm->addRow(makeCap("去向"), metaTarget);
    metaForm->addRow(makeCap("方式"), metaMode);
    metaForm->addRow(metaJobsCaption, metaJobs);
    metaForm->addRow(metaErrorCaption, metaError);
    dLay->addWidget(metaCard);

    filesHeading = ui::makeLabel("包含文件", "fieldLabel");
    dLay->addWidget(filesHeading);

    filesTree = new QTreeWidget;
    filesTree->setColumnCount(3);
    filesTree->setHeaderLabels({"文件", "页码", "配置"});
    filesTree->setRootIsDecorated(false);
    filesTree->setSelectionMode(QAbstractItemView::NoSelection);
    filesTree->header()->setStretchLastSection(false);
    filesTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    filesTree->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    filesTree->header()->setSectionResizeMode(2, QHeaderView::Interactive);
    filesTree->setColumnWidth(1, 56);
    filesTree->setColumnWidth(2, 118);
    dLay->addWidget(filesTree, 1);

    auto *btnRow = new QHBoxLayout;
    btnRow->setSpacing(8);
    openFolderBtn = new QPushButton("打开所在位置");
    openFolderBtn->setCursor(Qt::PointingHandCursor);
    reloadBtn = new QPushButton("载入到打印队列");
    reloadBtn->setObjectName("primary");
    reloadBtn->setCursor(Qt::PointingHandCursor);
    btnRow->addWidget(openFolderBtn);
    btnRow->addWidget(reloadBtn, 1);
    dLay->addLayout(btnRow);

    detailStack->addWidget(detailPane);

    connect(searchEdit, &QLineEdit::textChanged, this, [this] { applyFilter(currentId); });
    connect(listTree, &QTreeWidget::itemSelectionChanged, this, [this] {
        const auto sel = listTree->selectedItems();
        showDetail(sel.isEmpty() ? QString() : sel.first()->data(0, Qt::UserRole).toString());
    });
    connect(deleteBtn, &QPushButton::clicked, this, [this] {
        if (currentId.isEmpty()) return;
        setRecords(HistoryStore::removeById(currentId));
    });
    connect(clearBtn, &QPushButton::clicked, this, [this] {
        if (records.isEmpty()) return;
        if (QMessageBox::question(this, "清空打印记录",
                "确定清空全部已保存的打印记录吗？此操作无法撤销。") != QMessageBox::Yes)
            return;
        HistoryStore::clearAll();
        setRecords({});
    });
    connect(openFolderBtn, &QPushButton::clicked, this, [this] {
        const HistoryRecord *r = findRecord(currentId);
        if (!r || r->destination.isEmpty()) return;
        const QFileInfo fi(r->destination);
        const QString dir = fi.exists() ? fi.absolutePath() : QFileInfo(r->destination).dir().absolutePath();
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    connect(reloadBtn, &QPushButton::clicked, this, [this] {
        const HistoryRecord *r = findRecord(currentId);
        if (r && onReloadToQueue) onReloadToQueue(*r);
    });
}

void HistoryPage::reload() {
    setRecords(HistoryStore::load());
}

void HistoryPage::setRecords(const QVector<HistoryRecord> &list) {
    records = list;
    applyFilter(currentId);
}

const HistoryRecord *HistoryPage::findRecord(const QString &id) const {
    for (const auto &r : records)
        if (r.id == id) return &r;
    return nullptr;
}

void HistoryPage::applyFilter(const QString &preferredId) {
    const int days = HistoryStore::retentionDays();
    const QString scope = days > 0 ? QString("近 %1 天").arg(days) : QString("全部保留");
    summaryLabel->setText(QString("%1 · 共 %2 条").arg(scope).arg(records.size()));
    clearBtn->setEnabled(!records.isEmpty());

    const QString kw = searchEdit->text().trimmed();
    auto *hl = static_cast<HistoryListWidget *>(listTree);
    hl->emptyText = kw.isEmpty()
        ? QString("暂无打印记录\n提交打印或合并 PDF 后会自动记录在此（%1）").arg(days > 0 ? QString("保留 %1 天").arg(days) : "永久保留")
        : QString("未找到与「%1」匹配的记录").arg(kw);

    listTree->blockSignals(true);
    listTree->clear();
    QTreeWidgetItem *toSelect = nullptr;
    for (const auto &r : records) {
        if (!matchesSearch(r, kw)) continue;
        const QString timeStr = formatShortTime(r.timestamp);
        const QString filesStr = recordFilesSummary(r);
        const QString targetStr = recordTargetSummary(r);
        auto *item = new QTreeWidgetItem(listTree, {timeStr, filesStr, targetStr});
        item->setData(0, Qt::UserRole, r.id);
        item->setToolTip(0, r.timestamp.toString("yyyy-MM-dd HH:mm:ss"));
        QStringList allNames;
        for (const auto &f : r.files) allNames << f.name;
        item->setToolTip(1, allNames.join("\n"));
        item->setToolTip(2, r.mode == "merge_pdf" ? r.destination : targetStr);
        if (!r.success) item->setForeground(2, QColor("#b42318"));
        else if (r.mode == "merge_pdf") item->setForeground(2, QColor("#005fb8"));
        else item->setForeground(2, QColor("#3a424a"));

        if (!preferredId.isEmpty() && r.id == preferredId) toSelect = item;
        else if (!toSelect) toSelect = item;
    }
    if (toSelect) {
        toSelect->setSelected(true);
        listTree->setCurrentItem(toSelect);
    }
    listTree->blockSignals(false);
    showDetail(toSelect ? toSelect->data(0, Qt::UserRole).toString() : QString());
}

void HistoryPage::showDetail(const QString &id) {
    currentId = id;
    const HistoryRecord *r = findRecord(id);
    if (!r) {
        detailStack->setCurrentIndex(0);
        return;
    }
    detailStack->setCurrentIndex(1);

    QString title = r->mode == "merge_pdf" ? "合并另存为 PDF" : "打印任务";
    if (r->source == "quick") title += "（快速打印）";
    detailTitle->setText(title);

    if (!r->success) {
        detailStatusBadge->setText(recordTargetSummary(*r));
        detailStatusBadge->setObjectName("badgeError");
    } else if (r->mode == "merge_pdf") {
        detailStatusBadge->setText("已保存");
        detailStatusBadge->setObjectName("badgeSuccess");
    } else {
        detailStatusBadge->setText("已提交");
        detailStatusBadge->setObjectName("badgeSuccess");
    }
    detailStatusBadge->style()->unpolish(detailStatusBadge);
    detailStatusBadge->style()->polish(detailStatusBadge);

    metaTime->setText(r->timestamp.toString("yyyy-MM-dd HH:mm:ss"));
    if (r->mode == "merge_pdf") {
        metaTarget->setText(r->destination.isEmpty() ? "PDF 文件" : r->destination);
        metaTarget->setToolTip(r->destination);
        metaMode->setText("合并为单个 PDF");
    } else {
        QStringList usedPrinters;
        for (const auto &f : r->files) {
            const QString p = f.printer.isEmpty() ? r->printer : f.printer;
            if (!p.isEmpty() && !usedPrinters.contains(p)) usedPrinters << p;
        }
        const QString targetText = usedPrinters.isEmpty() ? r->printer : usedPrinters.join("、");
        metaTarget->setText(targetText.isEmpty() ? "默认打印机" : targetText);
        metaTarget->setToolTip(targetText);
        metaMode->setText(QString("%1 份 · %2").arg(r->copies).arg(r->bySet ? "按整套" : "按文件"));
    }

    const bool hasJobs = !r->jobIds.isEmpty();
    metaJobsCaption->setVisible(hasJobs);
    metaJobs->setVisible(hasJobs);
    if (hasJobs) {
        if (r->jobIds.size() <= 6) {
            metaJobs->setText(r->jobIds.join(", "));
            metaJobs->setToolTip(QString());
        } else {
            metaJobs->setText(QString("共 %1 个作业（%2 ~ %3）")
                .arg(r->jobIds.size()).arg(r->jobIds.first(), r->jobIds.last()));
            metaJobs->setToolTip(r->jobIds.join(", "));
        }
    }

    const bool hasErr = !r->success && !r->error.isEmpty();
    metaErrorCaption->setVisible(hasErr);
    metaError->setVisible(hasErr);
    if (hasErr) metaError->setText(r->error);

    filesTree->clear();
    int existingCount = 0;
    int pendingCount = 0;
    for (const auto &f : r->files) {
        const bool exists = QFileInfo::exists(f.path);
        if (exists) ++existingCount;
        if (exists && f.submitted < r->copies) ++pendingCount;
        const QString rangeStr = f.range.trimmed().isEmpty() ? "全部" : f.range;
        QString cfgStr = f.summary.isEmpty() ? "默认" : f.summary;
        if (f.pages) cfgStr += QString(" · %1 页").arg(f.pages);
        if (!f.jobs.isEmpty()) {
            const QString jobText = f.jobs.size() <= 2
                ? f.jobs.join(", ")
                : QString("%1~%2").arg(f.jobs.first(), f.jobs.last());
            cfgStr += QString(" · 已提交 %1 份 %2").arg(f.submitted).arg(jobText);
        }
        auto *item = new QTreeWidgetItem(filesTree, {f.name, rangeStr, cfgStr});
        item->setToolTip(0, exists ? f.path : (f.path + "\n（文件已移动或删除）"));
        item->setToolTip(1, rangeStr);
        item->setToolTip(2, cfgStr);
        if (!exists) {
            for (int c = 0; c < 3; ++c) item->setForeground(c, QColor("#98a0a8"));
        }
    }
    filesHeading->setText(existingCount == r->files.size()
        ? QString("包含文件（%1 个）").arg(r->files.size())
        : QString("包含文件（%1 个，其中 %2 个已不存在）").arg(r->files.size()).arg(r->files.size() - existingCount));

    const bool canOpenDest = (r->mode == "merge_pdf" && !r->destination.isEmpty() &&
                              QFileInfo(r->destination).dir().exists());
    openFolderBtn->setVisible(canOpenDest);
    if (r->partial()) {
        reloadBtn->setEnabled(pendingCount > 0);
        reloadBtn->setText(pendingCount > 0 ? "载入未提交份数" : "无可重试文件");
    } else {
        reloadBtn->setEnabled(existingCount > 0);
        reloadBtn->setText(existingCount > 0 ? "载入到打印队列" : "原文件均已不存在");
    }
}
