#pragma once
#include "core/history.h"
#include <QMessageBox>
#include <QFileInfo>
#include <QWidget>

namespace ui {
inline void configureTask(QWidget *owner, Batch &batch) {
    auto *state = batch.state.get();
    state->confirm = [owner, state](const QString &summary) {
        bool accepted = false;
        QMetaObject::invokeMethod(owner, [&] {
            if (state->stop.load()) return;
            if (!owner->isVisible() || owner->isMinimized()) owner->showNormal();
            owner->raise();
            accepted = QMessageBox::question(owner, "确认提交打印",
                summary + "\n\n确认提交到系统打印队列？", QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No) == QMessageBox::Yes;
        }, Qt::BlockingQueuedConnection);
        return accepted;
    };
}

inline bool checkSources(QWidget *parent, const HistoryRecord &record) {
    QStringList changed;
    for (const auto &f : record.files) {
        if (record.partial() && f.submitted >= record.copies) continue;
        const QFileInfo fi(f.path);
        if (f.size >= 0 && fi.exists() &&
            (f.size != fi.size() || f.modified != fi.lastModified().toMSecsSinceEpoch()))
            changed << f.name;
    }
    if (record.uncertain && QMessageBox::warning(parent, "请核对系统打印队列",
        "上次任务中断，部分作业可能已经提交。请先核对系统打印队列和实际出纸，继续可能重复打印。仍要继续吗？",
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return false;
    return changed.isEmpty() || QMessageBox::question(parent, "原文件已改变",
        changed.mid(0, 8).join("\n") + "\n以上文件已修改，继续使用当前版本？",
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
}

inline void warnHistory(QWidget *parent) {
    QMessageBox::warning(parent, "打印记录保存失败",
        "无法写入本地打印记录，请检查磁盘空间和目录权限。已提交的作业不受影响，请勿因此重复提交。");
}
}
