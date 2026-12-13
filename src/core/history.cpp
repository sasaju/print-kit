#include "core/history.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>

namespace {
constexpr int kMaxRecords = 500;

QJsonObject fileToJson(const HistoryFileEntry &f) {
    QJsonObject o;
    o.insert("path", f.path);
    o.insert("name", f.name);
    if (!f.range.isEmpty()) o.insert("range", f.range);
    if (!f.printer.isEmpty()) o.insert("printer", f.printer);
    if (!f.pdfPaper.isEmpty()) o.insert("pdfPaper", f.pdfPaper);
    if (!f.mediaOverride.isEmpty()) o.insert("mediaOverride", f.mediaOverride);
    if (!f.colorOverride.isEmpty()) o.insert("colorOverride", f.colorOverride);
    if (!f.sidesOverride.isEmpty()) o.insert("sidesOverride", f.sidesOverride);
    if (!f.summary.isEmpty()) o.insert("summary", f.summary);
    return o;
}

HistoryFileEntry fileFromJson(const QJsonObject &o) {
    HistoryFileEntry f;
    f.path = o.value("path").toString();
    f.name = o.value("name").toString();
    if (f.name.isEmpty() && !f.path.isEmpty())
        f.name = QFileInfo(f.path).fileName();
    f.range = o.value("range").toString();
    f.printer = o.value("printer").toString();
    f.pdfPaper = o.value("pdfPaper").toString();
    f.mediaOverride = o.value("mediaOverride").toString();
    f.colorOverride = o.value("colorOverride").toString();
    f.sidesOverride = o.value("sidesOverride").toString();
    f.summary = o.value("summary").toString();
    return f;
}

QJsonObject recordToJson(const HistoryRecord &r) {
    QJsonObject o;
    o.insert("id", r.id);
    o.insert("timestamp", r.timestamp.toString(Qt::ISODate));
    o.insert("mode", r.mode);
    o.insert("source", r.source);
    o.insert("success", r.success);
    if (!r.error.isEmpty()) o.insert("error", r.error);
    if (!r.printer.isEmpty()) o.insert("printer", r.printer);
    if (!r.destination.isEmpty()) o.insert("destination", r.destination);
    o.insert("copies", r.copies);
    o.insert("bySet", r.bySet);
    if (!r.jobIds.isEmpty()) {
        QJsonArray ids;
        for (const QString &j : r.jobIds) ids.append(j);
        o.insert("jobIds", ids);
    }
    QJsonArray filesArr;
    for (const auto &f : r.files) filesArr.append(fileToJson(f));
    o.insert("files", filesArr);
    return o;
}

HistoryRecord recordFromJson(const QJsonObject &o) {
    HistoryRecord r;
    r.id = o.value("id").toString();
    r.timestamp = QDateTime::fromString(o.value("timestamp").toString(), Qt::ISODate);
    r.mode = o.value("mode").toString("print");
    r.source = o.value("source").toString("main");
    r.success = o.value("success").toBool(true);
    r.error = o.value("error").toString();
    r.printer = o.value("printer").toString();
    r.destination = o.value("destination").toString();
    r.copies = qMax(1, o.value("copies").toInt(1));
    r.bySet = o.value("bySet").toBool(true);
    for (const QJsonValue &v : o.value("jobIds").toArray()) {
        const QString s = v.toString();
        if (!s.isEmpty()) r.jobIds << s;
    }
    for (const QJsonValue &v : o.value("files").toArray()) {
        if (v.isObject()) r.files.append(fileFromJson(v.toObject()));
    }
    return r;
}

bool pruneRecords(QVector<HistoryRecord> &records, int maxDays) {
    const int before = records.size();
    if (maxDays > 0) {
        const QDateTime cutoff = QDateTime::currentDateTime().addDays(-maxDays);
        QVector<HistoryRecord> kept;
        kept.reserve(records.size());
        for (const auto &r : records) {
            if (!r.timestamp.isValid() || r.timestamp >= cutoff)
                kept.append(r);
        }
        records = kept;
    }
    std::stable_sort(records.begin(), records.end(), [](const HistoryRecord &a, const HistoryRecord &b) {
        return a.timestamp > b.timestamp;
    });
    if (records.size() > kMaxRecords)
        records.resize(kMaxRecords);
    return records.size() != before;
}
} // namespace

QString HistoryStore::filePath() {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dir.isEmpty()) dir = QDir::homePath() + "/.local/share/print-kit";
    QDir().mkpath(dir);
    return QDir(dir).filePath("history.json");
}

int HistoryStore::retentionDays() {
    const int val = QSettings("print-kit", "print-kit").value("historyRetentionDays", 7).toInt();
    return val < 0 ? 7 : val;
}

QVector<HistoryRecord> HistoryStore::load(int maxDays) {
    const int effectiveDays = maxDays >= 0 ? maxDays : retentionDays();
    QVector<HistoryRecord> records;
    QFile f(filePath());
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) return records;
    const QByteArray raw = f.readAll();
    f.close();

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return records;

    const QJsonArray arr = doc.object().value("records").toArray();
    records.reserve(arr.size());
    for (const QJsonValue &v : arr) {
        if (v.isObject()) records.append(recordFromJson(v.toObject()));
    }
    if (pruneRecords(records, effectiveDays))
        saveAll(records);
    return records;
}

bool HistoryStore::saveAll(const QVector<HistoryRecord> &records) {
    QJsonArray arr;
    for (const auto &r : records) arr.append(recordToJson(r));
    QJsonObject root;
    root.insert("version", 1);
    root.insert("records", arr);

    QSaveFile out(filePath());
    if (!out.open(QIODevice::WriteOnly)) return false;
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (out.write(bytes) != bytes.size()) return false;
    return out.commit();
}

QVector<HistoryRecord> HistoryStore::append(HistoryRecord record) {
    if (record.id.isEmpty())
        record.id = QUuid::createUuid().toString();
    if (!record.timestamp.isValid())
        record.timestamp = QDateTime::currentDateTime();

    const int days = retentionDays();
    QVector<HistoryRecord> records = load(days);
    records.prepend(record);
    pruneRecords(records, days);
    saveAll(records);
    return records;
}

QVector<HistoryRecord> HistoryStore::removeById(const QString &id) {
    QVector<HistoryRecord> records = load();
    QVector<HistoryRecord> kept;
    kept.reserve(records.size());
    for (const auto &r : records) {
        if (r.id != id) kept.append(r);
    }
    saveAll(kept);
    return kept;
}

void HistoryStore::clearAll() {
    saveAll({});
}
