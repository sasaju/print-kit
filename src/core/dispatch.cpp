#include "dispatch.h"
#include <QFileInfo>

static void validateOptions(const QString &printer, const QMap<QString,QString> &opts, const Capabilities &caps) {
    for (auto it=opts.cbegin(); it!=opts.cend(); ++it) {
        bool found=false;
        for (const auto &o:caps.options) if (o.key==it.key()) {
            if (o.role == "media" && it.value() == autoMediaValue()) { found = true; break; }
            for (const auto &choice:o.choices) if (choice.first==it.value()) found=true;
        }
        if (!found) throw Failure(QString("打印机 %1 驱动设置已变化或不支持 %2，请刷新打印机").arg(printer, it.key()));
    }
}

void dispatchJobs(const QStringList &paths, const Batch &batch, const Status &status,
                  const CapabilityReader &readCaps, const Sender &sendJob) {
    const auto &t=batch.ticket;
    auto &state = *batch.state;
    QStringList titles;
    for (auto &e:batch.files) titles << QFileInfo(e.path).fileName();

    // Group file indices by target printer while preserving queue order.
    QStringList printerOrder;
    QMap<QString, QVector<int>> groups;
    for (int i=0;i<batch.files.size();++i) {
        if (state.submitted[i] >= t.copies) continue;
        const QString target = batch.files[i].printer.isEmpty() ? t.printer : batch.files[i].printer;
        if (target.isEmpty()) throw Failure("未指定目标打印机");
        if (!groups.contains(target)) printerOrder << target;
        groups[target].append(i);
    }

    // Validate all target printers and their resolved options up front before submitting any job.
    QMap<QString, Capabilities> capsMap;
    QVector<QMap<QString,QString>> effectiveOpts(batch.files.size());
    for (const QString &printerName : printerOrder) {
        state.check();
        const Capabilities caps = readCaps(printerName);
        if (caps.rejecting) throw Failure(printerName + " 当前不接受新作业，请检查打印机");
        capsMap.insert(printerName, caps);
        for (int idx : groups.value(printerName)) {
            const auto &opts = batch.files[idx].options.isEmpty() ? t.options : batch.files[idx].options;
            validateOptions(printerName, opts, caps);
            effectiveOpts[idx] = opts;
        }
    }

    auto record=[&](int i,int id,int n) {
        state.submitted[i] += n;
        state.jobs[i] << ("#" + QString::number(id));
        status(i, QString("已提交 %1/%2 份 · #%3").arg(state.submitted[i]).arg(t.copies).arg(id));
    };

    for (const QString &printerName : printerOrder) {
        const auto &indices = groups.value(printerName);
        const Capabilities &caps = capsMap.value(printerName);
        bool uniformOpts = true;
        for (int k = 1; k < indices.size(); ++k) {
            if (state.submitted[indices[k]] != state.submitted[indices[0]] || effectiveOpts[indices[k]] != effectiveOpts[indices[0]]) {
                uniformOpts = false;
                break;
            }
        }
        const bool multi = t.bySet && indices.size() > 1 && uniformOpts && caps.multiCollated;
        if (multi) {
            QStringList groupPaths, groupTitles;
            for (int idx : indices) {
                groupPaths << paths[idx];
                groupTitles << titles[idx];
            }
            int remaining = t.copies - state.submitted[indices[0]];
            while (remaining > 0) {
                const int n = qMin(remaining, qMax(1, caps.maxCopies));
                state.check();
                const int id = sendJob(printerName, groupPaths, groupTitles, effectiveOpts[indices[0]], n, true, state);
                for (int idx : indices) record(idx, id, n);
                if (state.checkpoint) state.checkpoint();
                remaining -= n;
            }
            continue;
        }
        // Same printer with mixed per-file options (e.g. A3 + A4) or non-multiCollated:
        // when bySet is enabled, submit pass-by-pass so sets still come out collated on that printer.
        const int passes = t.bySet && indices.size() > 1 ? t.copies : 1;
        for (int pass = 0; pass < passes; ++pass) {
            for (int idx : indices) {
                const int target = passes == 1 ? t.copies : pass + 1;
                int remaining = target - state.submitted[idx];
                while (remaining > 0) {
                    const int n = qMin(remaining, qMax(1, caps.maxCopies));
                    state.check();
                    const int id = sendJob(printerName, {paths[idx]}, {titles[idx]}, effectiveOpts[idx], n, false, state);
                    record(idx, id, n);
                    if (state.checkpoint) state.checkpoint();
                    remaining -= n;
                }
            }
        }
    }
}
