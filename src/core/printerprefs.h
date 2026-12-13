#pragma once
#include <QMap>
#include <QString>

class PrinterPrefs {
public:
    // Preferred default printer saved in settings ("" = follow system default).
    static QString defaultPrinter();
    static void setDefaultPrinter(const QString &printerName);

    // Load/save per-printer driver option overrides (printerName -> { optionKey -> choiceValue }).
    static QMap<QString, QMap<QString, QString>> loadAllOptions();
    static QMap<QString, QString> optionsFor(const QString &printerName);
    static void setOption(const QString &printerName, const QString &key, const QString &value);
    static void removeOption(const QString &printerName, const QString &key);
    static void clearPrinter(const QString &printerName);
};
