#pragma once
#include <QStringList>
#include <QMap>
#include <QVector>
#include <functional>
#include <atomic>
#include <memory>

inline std::atomic<int> &activeBatches() {
    static std::atomic<int> count{0};
    return count;
}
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
    bool multiCollated = false, rejecting = false;
    QString notice;
};
struct Printer { QString name; bool isDefault; };
struct Ticket {
    QString printer;
    QMap<QString, QString> options;
    int copies = 1;
    bool bySet = true;
};
struct RunState {
    std::atomic<bool> stop{false};
    QVector<int> submitted, pages;
    QVector<QStringList> jobs;
    bool uncertain = false;
    std::function<bool(const QString &)> confirm;
    std::function<void()> checkpoint;
    void check() const {
        if (stop.load()) throw Failure("已取消后续任务，已提交的作业请在系统打印队列中管理");
    }
};
struct Batch {
    QVector<Entry> files;
    Ticket ticket;
    QString destination;
    std::shared_ptr<RunState> state = std::make_shared<RunState>();
};
QString batchSummary(const Batch &batch);
using Status = std::function<void(int, const QString &)>;
QVector<Printer> printers();
Capabilities capabilities(const QString &printer);
void submitBatch(const QStringList &paths, const Batch &batch, const Status &status);
void runBatch(const Batch &batch, const Status &status);
QString normalizePaperSize(const QString &value);
inline QString autoMediaValue() { return QStringLiteral("__auto_doc_media__"); }
inline QString autoMediaLabel() { return QStringLiteral("自动（按文档大小）"); }
QByteArray runTool(const QString &program, const QStringList &args, int timeout = 180000,
                   const QMap<QString, QString> &extraEnv = {}, const RunState *state = nullptr);
