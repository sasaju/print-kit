#pragma once
#include "core/history.h"
#include <QVector>
#include <QWidget>
#include <functional>

class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTreeWidget;

namespace ui { class ElidedLabel; }

class HistoryPage final : public QWidget {
public:
    explicit HistoryPage(QWidget *parent = nullptr);

    void reload();
    void setRecords(const QVector<HistoryRecord> &list);

    std::function<void(const HistoryRecord &)> onReloadToQueue;

private:
    void applyFilter(const QString &preferredId = {});
    void showDetail(const QString &id);
    const HistoryRecord *findRecord(const QString &id) const;

    QVector<HistoryRecord> records;

    QLabel *summaryLabel = nullptr;
    QLineEdit *searchEdit = nullptr;
    QPushButton *clearBtn = nullptr;
    QTreeWidget *listTree = nullptr;

    QStackedWidget *detailStack = nullptr;
    QLabel *detailTitle = nullptr;
    QLabel *detailStatusBadge = nullptr;
    QPushButton *deleteBtn = nullptr;
    QLabel *metaTime = nullptr;
    ui::ElidedLabel *metaTarget = nullptr;
    QLabel *metaMode = nullptr;
    QLabel *metaJobsCaption = nullptr;
    QLabel *metaJobs = nullptr;
    QLabel *metaErrorCaption = nullptr;
    QLabel *metaError = nullptr;
    QLabel *filesHeading = nullptr;
    QTreeWidget *filesTree = nullptr;
    QPushButton *openFolderBtn = nullptr;
    QPushButton *reloadBtn = nullptr;

    QString currentId;
};
