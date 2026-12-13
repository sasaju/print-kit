#pragma once
#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>

struct HistoryFileEntry {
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
    bool success = true;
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
    static int retentionDays();
    static QVector<HistoryRecord> load(int maxDays = -1);
    static bool saveAll(const QVector<HistoryRecord> &records);
    static QVector<HistoryRecord> append(HistoryRecord record);
    static QVector<HistoryRecord> removeById(const QString &id);
    static void clearAll();
};
