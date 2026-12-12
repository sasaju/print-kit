#pragma once
#include <QStringList>
#include <QMap>
#include <QVector>
#include <functional>
#include <stdexcept>

struct Failure : std::runtime_error {
    explicit Failure(const QString &message) : std::runtime_error(message.toUtf8().constData()) {}
};
struct Entry {
    QString path;
    QString range;
    QString printer;
    QString paperSize;
    QMap<QString, QString> options;
};
struct Option {
    QString key, label, selected, role; // role: "sides", "color", "media", "source", or ""
    QVector<QPair<QString, QString>> choices; // driver value and display label
    bool advanced = false;
};
struct Capabilities {
    QVector<Option> options;
    int maxCopies = 1;
    bool multiCollated = false;
    QString notice;
};
struct Printer { QString name; bool isDefault; };
struct Ticket {
    QString printer;
    QMap<QString, QString> options;
    int copies = 1;
    bool bySet = true;
};
struct Batch { QVector<Entry> files; Ticket ticket; QString destination; };
using Status = std::function<void(int, const QString &)>;
QVector<Printer> printers();
Capabilities capabilities(const QString &printer);
void submitBatch(const QStringList &paths, const Batch &batch, const Status &status);
void runBatch(const Batch &batch, const Status &status);
QString normalizePaperSize(const QString &value);
QByteArray runTool(const QString &program, const QStringList &args, int timeout = 180000,
                   const QMap<QString, QString> &extraEnv = {});
