#include "core/printerprefs.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>

namespace {
constexpr const char *kDefaultPrinterKey = "defaultPrinter";
constexpr const char *kPrinterDefaultsKey = "printerDefaultsJson";

void saveAllOptions(const QMap<QString, QMap<QString, QString>> &all) {
    QJsonObject root;
    for (auto it = all.cbegin(); it != all.cend(); ++it) {
        if (it.value().isEmpty()) continue;
        QJsonObject obj;
        for (auto oit = it.value().cbegin(); oit != it.value().cend(); ++oit)
            obj.insert(oit.key(), oit.value());
        root.insert(it.key(), obj);
    }
    QSettings s("print-kit", "print-kit");
    if (root.isEmpty()) s.remove(kPrinterDefaultsKey);
    else s.setValue(kPrinterDefaultsKey, QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
}
} // namespace

QString PrinterPrefs::defaultPrinter() {
    return QSettings("print-kit", "print-kit").value(kDefaultPrinterKey, "").toString();
}

void PrinterPrefs::setDefaultPrinter(const QString &printerName) {
    QSettings s("print-kit", "print-kit");
    if (printerName.isEmpty()) s.remove(kDefaultPrinterKey);
    else s.setValue(kDefaultPrinterKey, printerName);
}

QMap<QString, QMap<QString, QString>> PrinterPrefs::loadAllOptions() {
    QMap<QString, QMap<QString, QString>> result;
    const QString raw = QSettings("print-kit", "print-kit").value(kPrinterDefaultsKey).toString();
    if (raw.isEmpty()) return result;
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return result;
    const QJsonObject root = doc.object();
    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        if (!it.value().isObject()) continue;
        QMap<QString, QString> opts;
        const QJsonObject obj = it.value().toObject();
        for (auto oit = obj.constBegin(); oit != obj.constEnd(); ++oit)
            opts.insert(oit.key(), oit.value().toString());
        if (!opts.isEmpty()) result.insert(it.key(), opts);
    }
    return result;
}

QMap<QString, QString> PrinterPrefs::optionsFor(const QString &printerName) {
    if (printerName.isEmpty()) return {};
    return loadAllOptions().value(printerName);
}

void PrinterPrefs::setOption(const QString &printerName, const QString &key, const QString &value) {
    if (printerName.isEmpty() || key.isEmpty()) return;
    auto all = loadAllOptions();
    if (value.isEmpty()) all[printerName].remove(key);
    else all[printerName].insert(key, value);
    saveAllOptions(all);
}

void PrinterPrefs::removeOption(const QString &printerName, const QString &key) {
    if (printerName.isEmpty() || key.isEmpty()) return;
    auto all = loadAllOptions();
    if (all.contains(printerName)) {
        all[printerName].remove(key);
        saveAllOptions(all);
    }
}

void PrinterPrefs::clearPrinter(const QString &printerName) {
    if (printerName.isEmpty()) return;
    auto all = loadAllOptions();
    if (all.remove(printerName) > 0)
        saveAllOptions(all);
}
