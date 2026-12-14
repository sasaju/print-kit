#pragma once
#include <QDateTime>
#include "core/model.h"
#include <QString>
#include <QStringList>
#include <QVector>

struct HistoryFileEntry {
    QMap<QString,QString> options;
    qint64 size = -1, modified = -1;
    int submitted = 0, pages = 0;
    QStringList jobs;
    QString path;
    QString name;
    QString range;
    QString printer;       // per-file printer override (empty = default)
    QString pdfPaper;      // per-file PDF paper override
    QString mediaOverride; // per-file driver media override
    QString colorOverride; // per-file driver color override
    QString sidesOverride; // per-file driver sides override
    QString summary;       // human-readable config summary at submission time
};

struct HistoryRecord {
    QString id;
    QDateTime timestamp;
    QString mode;          // "print" or "merge_pdf"
    QString source;        // "main" or "quick"
    bool success = true, uncertain = false;
    void capture(const Batch &batch);
    void finish(const RunState &state, const QString &message);
    bool partial() const;
    QString error;
    QString printer;       // default printer name (empty in merge_pdf mode)
    QString destination;   // saved PDF path in merge_pdf mode
    int copies = 1;
    bool bySet = true;
    QStringList jobIds;    // CUPS job IDs like "#12"
    QVector<HistoryFileEntry> files;
};

class HistoryStore {
public:
    static QString filePath();
    static bool saveDraft(const HistoryRecord &record);
    static HistoryRecord draft();
    static int retentionDays();
    static QVector<HistoryRecord> load(int maxDays = -1);
    static bool saveAll(const QVector<HistoryRecord> &records);
    static QVector<HistoryRecord> append(HistoryRecord record, bool *saved = nullptr);
    static QVector<HistoryRecord> removeById(const QString &id);
    static void clearAll();
};
