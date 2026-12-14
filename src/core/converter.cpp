#include "converter.h"
#include "model.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSettings>
#include <QThread>
#include <QWaitCondition>
#include <map>
#include <memory>
#ifdef Q_OS_LINUX
#include <signal.h>
#include <unistd.h>
#endif

namespace {
constexpr int kBatchReuseChunkLimit = 15;
constexpr int kResidentRecycleLimit = 30;
constexpr int kSessionStartTimeoutMs = 90000;
constexpr int kSessionConvertTimeoutMs = 180000;

QMutex &activeRegistryMutex() {
    static QMutex m;
    return m;
}
QMap<qint64, ActiveWpsProcess> &activeRegistryMap() {
    static QMap<qint64, ActiveWpsProcess> m;
    return m;
}
void registerActiveSession(qint64 helperPid, qint64 wpsPid, const QString &mode, bool resident) {
    if (helperPid <= 0) return;
    QMutexLocker lk(&activeRegistryMutex());
    activeRegistryMap().insert(helperPid, {helperPid, wpsPid, mode, resident});
}
void unregisterActiveSession(qint64 helperPid) {
    if (helperPid <= 0) return;
    QMutexLocker lk(&activeRegistryMutex());
    activeRegistryMap().remove(helperPid);
}

QString helperPath() {
    return QCoreApplication::applicationDirPath() + "/print-kit-wps";
}

QStringList libNamesForMode(const QString &mode) {
    if (mode == "et") return {"librpcetapi_sysqt5.so", "librpcetapi.so"};
    if (mode == "wpp") return {"librpcwppapi_sysqt5.so", "librpcwppapi.so"};
    return {"librpcwpsapi_sysqt5.so", "librpcwpsapi.so"};
}

QString libraryForMode(const QString &mode) {
    QString overridePath = qEnvironmentVariable("PRINT_KIT_WPS_RPC");
    if (overridePath.isEmpty())
        overridePath = QSettings("print-kit", "print-kit").value("wpsRpcPath").toString().trimmed();
    const QStringList names = libNamesForMode(mode);
    if (!overridePath.isEmpty()) {
        const QFileInfo ov(overridePath);
        if (ov.isDir()) {
            for (const QString &lib : names)
                if (QFileInfo::exists(ov.absoluteFilePath() + "/" + lib))
                    return QFileInfo(ov.absoluteFilePath() + "/" + lib).canonicalFilePath();
        } else if (ov.isFile()) {
            if (mode == "wps") return ov.canonicalFilePath();
            const QString dir = ov.absolutePath();
            for (const QString &lib : names)
                if (QFileInfo::exists(dir + "/" + lib))
                    return QFileInfo(dir + "/" + lib).canonicalFilePath();
        }
    }
    const QStringList dirs = {
        "/opt/apps/cn.wps.wps-office-pro/files/kingsoft/wps-office/office6",
        "/opt/apps/cn.wps.wps-office-365/files/kingsoft/wps-office/office6",
        "/opt/apps/cn.wps.wps-office/files/kingsoft/wps-office/office6",
        "/opt/kingsoft/wps-office/office6", "/usr/lib/office6"};
    for (const QString &dir : dirs)
        for (const QString &lib : names)
            if (QFileInfo::exists(dir + "/" + lib)) return dir + "/" + lib;
    return {};
}

QString resolveHelperAndLib(const QString &mode) {
    if (mode.isEmpty()) throw Failure("不支持的办公文档类型");
    const QString lib = libraryForMode(mode);
    if (lib.isEmpty()) {
        const QString appName = mode == "et" ? "WPS 表格" : (mode == "wpp" ? "WPS 演示" : "WPS 文字");
        throw Failure("未检测到 " + appName + " RPC 组件");
    }
    if (!QFileInfo(helperPath()).isExecutable())
        throw Failure("检测到 WPS · 转换组件未安装");
    return lib;
}

void killHelperProcessGroup(QProcess &proc) {
#ifdef Q_OS_LINUX
    const auto pid = static_cast<pid_t>(proc.processId());
    if (pid > 1 && getsid(pid) == pid)
        kill(-pid, SIGKILL);
#endif
    proc.kill();
    proc.waitForFinished(3000);
}

void convertSingleShot(const QString &mode, const QString &lib,
                       const QString &source, const QString &pdf, const QString &paperSize) {
    QStringList toolArgs = {mode, lib, source, pdf};
    if (!paperSize.isEmpty()) toolArgs << paperSize;

    try {
        runTool(helperPath(), toolArgs);
    } catch (const Failure &e) {
        const QString msg = QString::fromUtf8(e.what());
        const QString bundledStdCpp = QFileInfo(lib).absolutePath() + "/libstdc++.so.6";
        if (msg.contains("GLIBCXX_") && QFileInfo::exists(bundledStdCpp)) {
            const QString existing = qEnvironmentVariable("LD_PRELOAD");
            const QString preload = existing.isEmpty() ? bundledStdCpp : (bundledStdCpp + ":" + existing);
            runTool(helperPath(), toolArgs, kSessionConvertTimeoutMs, {{"LD_PRELOAD", preload}});
            return;
        }
        throw;
    }
}

// Manages one reusable `print-kit-wps --session <mode> <lib>` worker on a single thread.
class WpsSessionClient {
public:
    WpsSessionClient(QString modeName, QString libFile, bool isResident = false)
        : mode(std::move(modeName)), lib(std::move(libFile)), resident(isResident) {}
    ~WpsSessionClient() { close(); }

    bool isRunning() const {
        return proc && proc->state() == QProcess::Running;
    }

    int conversionsDone() const { return convertedCount; }

    void start() {
        close();
        QString err;
        if (tryStart(false, err)) return;
        const QString bundledStdCpp = QFileInfo(lib).absolutePath() + "/libstdc++.so.6";
        if (err.contains("GLIBCXX_") && QFileInfo::exists(bundledStdCpp)) {
            if (tryStart(true, err)) return;
        }
        throw Failure(err.isEmpty() ? "WPS 会话启动失败" : err);
    }

    void convert(const QString &source, const QString &pdf, const QString &paperSize) {
        if (!isRunning()) throw Failure("WPS 后台会话未运行");

        QJsonObject req;
        req.insert("cmd", "convert");
        req.insert("source", source);
        req.insert("pdf", pdf);
        if (!paperSize.isEmpty()) req.insert("paper", paperSize);

        const QByteArray payload = QJsonDocument(req).toJson(QJsonDocument::Compact) + "\n";
        if (proc->write(payload) != payload.size()) {
            forceKill();
            throw Failure("写入 WPS 会话指令失败");
        }
        QElapsedTimer timer;
        timer.start();
        while (proc->bytesToWrite() > 0) {
            const int rem = kSessionConvertTimeoutMs - static_cast<int>(timer.elapsed());
            if (rem <= 0 || !proc->waitForBytesWritten(rem)) {
                forceKill();
                throw Failure("发送 WPS 会话指令超时");
            }
        }

        QByteArray line;
        if (!readLine(line, kSessionConvertTimeoutMs - static_cast<int>(timer.elapsed()))) {
            const QString stderrText = QString::fromUtf8(proc->readAllStandardError().trimmed());
            const bool timedOut = timer.elapsed() >= kSessionConvertTimeoutMs;
            forceKill();
            if (timedOut) throw Failure("print-kit-wps 处理超时");
            throw Failure(stderrText.isEmpty() ? "WPS 后台会话意外中断" : ("print-kit-wps：" + stderrText.right(1500)));
        }

        QJsonParseError perr;
        const QJsonDocument doc = QJsonDocument::fromJson(line, &perr);
        if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
            forceKill();
            throw Failure("WPS 后台会话返回异常数据");
        }
        const QJsonObject resp = doc.object();
        const bool alive = resp.value("alive").toBool(true);
        if (!resp.value("ok").toBool(false)) {
            const QString msg = resp.value("error").toString("WPS 转换失败");
            if (!alive) forceKill();
            throw Failure(msg);
        }
        ++convertedCount;
        if (!alive) forceKill();
    }

    void close() {
        if (!proc) return;
        unregisterActiveSession(registeredHelperPid);
        registeredHelperPid = 0;
        if (proc->state() == QProcess::Running) {
            proc->write("{\"cmd\":\"quit\"}\n");
            proc->closeWriteChannel();
            if (!proc->waitForFinished(5000))
                killHelperProcessGroup(*proc);
        }
        proc.reset();
        readBuf.clear();
        convertedCount = 0;
    }

private:
    bool tryStart(bool preloadStdCpp, QString &errorOut) {
        std::unique_ptr<QProcess> p(new QProcess);
        if (preloadStdCpp) {
            auto env = QProcessEnvironment::systemEnvironment();
            const QString bundled = QFileInfo(lib).absolutePath() + "/libstdc++.so.6";
            const QString existing = env.value("LD_PRELOAD");
            env.insert("LD_PRELOAD", existing.isEmpty() ? bundled : (bundled + ":" + existing));
            p->setProcessEnvironment(env);
        }
        p->start(helperPath(), {"--batch-server", mode, lib});
        if (!p->waitForStarted(10000)) {
            errorOut = helperPath() + " 启动失败：" + p->errorString();
            return false;
        }
        proc = std::move(p);
        readBuf.clear();
        convertedCount = 0;

        QByteArray readyLine;
        if (!readLine(readyLine, kSessionStartTimeoutMs)) {
            const QString err = QString::fromUtf8(proc->readAllStandardError().trimmed());
            forceKill();
            errorOut = err.isEmpty() ? "WPS 会话启动超时或异常退出" : ("print-kit-wps：" + err.right(1500));
            return false;
        }
        QJsonParseError perr;
        const QJsonDocument doc = QJsonDocument::fromJson(readyLine, &perr);
        if (perr.error != QJsonParseError::NoError || doc.object().value("event").toString() != "ready") {
            const QString err = QString::fromUtf8(proc->readAllStandardError().trimmed());
            forceKill();
            errorOut = err.isEmpty() ? "WPS 会话未能就绪" : ("print-kit-wps：" + err.right(1500));
            return false;
        }
        registeredHelperPid = proc->processId();
        const qint64 wpsPid = static_cast<qint64>(doc.object().value("wpsPid").toDouble(0));
        registerActiveSession(registeredHelperPid, wpsPid, mode, resident);
        return true;
    }

    bool readLine(QByteArray &outLine, int timeoutMs) {
        QElapsedTimer timer;
        timer.start();
        while (true) {
            const int nl = readBuf.indexOf('\n');
            if (nl >= 0) {
                outLine = readBuf.left(nl).trimmed();
                readBuf.remove(0, nl + 1);
                if (!outLine.isEmpty()) return true;
                continue;
            }
            if (!proc || proc->state() != QProcess::Running) {
                if (proc) readBuf.append(proc->readAllStandardOutput());
                const int lastNl = readBuf.indexOf('\n');
                if (lastNl >= 0) {
                    outLine = readBuf.left(lastNl).trimmed();
                    readBuf.remove(0, lastNl + 1);
                    if (!outLine.isEmpty()) return true;
                }
                return false;
            }
            const int rem = timeoutMs - static_cast<int>(timer.elapsed());
            if (rem <= 0) return false;
            if (proc->waitForReadyRead(qMin(rem, 500)))
                readBuf.append(proc->readAllStandardOutput());
        }
    }

    void forceKill() {
        unregisterActiveSession(registeredHelperPid);
        registeredHelperPid = 0;
        if (proc) {
            killHelperProcessGroup(*proc);
            proc.reset();
        }
        readBuf.clear();
        convertedCount = 0;
    }

    QString mode;
    QString lib;
    bool resident = false;
    qint64 registeredHelperPid = 0;
    std::unique_ptr<QProcess> proc;
    QByteArray readBuf;
    int convertedCount = 0;
};

// Dedicated single-thread owner for resident WPS sessions so QProcess stays thread-affine.
class ResidentManager final : public QThread {
public:
    static ResidentManager &instance() {
        static ResidentManager mgr;
        return mgr;
    }

    void convert(const QString &mode, const QString &lib,
                 const QString &source, const QString &pdf, const QString &paperSize) {
        QMutexLocker lk(&opMutex);
        ensureThreadStarted();

        QMutexLocker reqLk(&reqMutex);
        currentOp = Op::Convert;
        reqMode = mode;
        reqLib = lib;
        reqSource = source;
        reqPdf = pdf;
        reqPaper = paperSize;
        reqError.clear();
        reqDone = false;
        hasRequest = true;
        reqCond.wakeOne();
        while (!reqDone) doneCond.wait(&reqMutex);
        const QString err = reqError;
        if (!err.isEmpty()) throw Failure(err);
    }

    void shutdownAll() {
        QMutexLocker lk(&opMutex);
        if (!isRunning()) return;
        {
            QMutexLocker reqLk(&reqMutex);
            currentOp = Op::ShutdownAll;
            reqDone = false;
            hasRequest = true;
            reqCond.wakeOne();
            while (!reqDone) doneCond.wait(&reqMutex);
        }
    }

    void stopThread() {
        QMutexLocker lk(&opMutex);
        if (!isRunning()) return;
        {
            QMutexLocker reqLk(&reqMutex);
            currentOp = Op::Stop;
            reqDone = false;
            hasRequest = true;
            reqCond.wakeOne();
            while (!reqDone) doneCond.wait(&reqMutex);
        }
        wait(6000);
    }

    ~ResidentManager() override { stopThread(); }

protected:
    void run() override {
        std::map<QString, std::unique_ptr<WpsSessionClient>> sessions;
        QMap<QString, QString> sessionLibs;
        while (true) {
            Op op = Op::None;
            QString mode, lib, source, pdf, paper;
            {
                QMutexLocker lk(&reqMutex);
                while (!hasRequest) reqCond.wait(&reqMutex);
                op = currentOp;
                mode = reqMode;
                lib = reqLib;
                source = reqSource;
                pdf = reqPdf;
                paper = reqPaper;
                hasRequest = false;
            }

            QString err;
            if (op == Op::Convert) {
                try {
                    auto &sess = sessions[mode];
                    const bool libChanged = (sessionLibs.value(mode) != lib);
                    if (!sess || !sess->isRunning() || libChanged || sess->conversionsDone() >= kResidentRecycleLimit) {
                        if (sess) sess->close();
                        sess.reset(new WpsSessionClient(mode, lib, true));
                        sessionLibs.insert(mode, lib);
                        sess->start();
                    }
                    try {
                        sess->convert(source, pdf, paper);
                    } catch (const std::exception &) {
                        // If the resident instance died mid-flight, retry once on a fresh session.
                        if (!sess->isRunning()) {
                            sess.reset(new WpsSessionClient(mode, lib, true));
                            sessionLibs.insert(mode, lib);
                            sess->start();
                            sess->convert(source, pdf, paper);
                        } else {
                            throw;
                        }
                    }
                } catch (const std::exception &e) {
                    err = QString::fromUtf8(e.what());
                }
            } else if (op == Op::ShutdownAll || op == Op::Stop) {
                for (auto &kv : sessions)
                    if (kv.second) kv.second->close();
                sessions.clear();
                sessionLibs.clear();
            }

            {
                QMutexLocker lk(&reqMutex);
                reqError = err;
                reqDone = true;
                doneCond.wakeOne();
            }
            if (op == Op::Stop) break;
        }
    }

private:
    enum class Op { None, Convert, ShutdownAll, Stop };

    void ensureThreadStarted() {
        if (!isRunning()) start();
    }

    QMutex opMutex;
    QMutex reqMutex;
    QWaitCondition reqCond;
    QWaitCondition doneCond;
    Op currentOp = Op::None;
    bool hasRequest = false;
    bool reqDone = false;
    QString reqMode, reqLib, reqSource, reqPdf, reqPaper, reqError;
};
} // namespace

QString WpsConverter::modeForSource(const QString &source) {
    const QString ext = QFileInfo(source).suffix().toLower();
    if (ext == "doc" || ext == "docx" || ext == "wps" || ext == "wpt") return "wps";
    if (ext == "xls" || ext == "xlsx" || ext == "et" || ext == "ett") return "et";
    if (ext == "ppt" || ext == "pptx" || ext == "dps" || ext == "dpt") return "wpp";
    return {};
}

WpsInstanceMode WpsConverter::instanceModeFromKey(const QString &key) {
    if (key == "per_file") return WpsInstanceMode::PerFile;
    if (key == "resident") return WpsInstanceMode::Resident;
    return WpsInstanceMode::BatchReuse;
}

QString WpsConverter::instanceModeKey(WpsInstanceMode mode) {
    if (mode == WpsInstanceMode::PerFile) return "per_file";
    if (mode == WpsInstanceMode::Resident) return "resident";
    return "batch";
}

WpsInstanceMode WpsConverter::instanceMode() {
    const QString raw = QSettings("print-kit", "print-kit").value("wpsMode", "batch").toString();
    return instanceModeFromKey(raw);
}

QVector<ActiveWpsProcess> WpsConverter::activeProcesses() {
    QMutexLocker lk(&activeRegistryMutex());
    QVector<ActiveWpsProcess> list;
    for (auto it = activeRegistryMap().cbegin(); it != activeRegistryMap().cend(); ++it)
        list.append(it.value());
    return list;
}

void WpsConverter::shutdownResident() {
    ResidentManager::instance().shutdownAll();
}

QString WpsConverter::description() {
    QStringList supported;
    if (!libraryForMode("wps").isEmpty()) supported << "Word";
    if (!libraryForMode("et").isEmpty()) supported << "Excel";
    if (!libraryForMode("wpp").isEmpty()) supported << "PPT";
    if (supported.isEmpty()) return "WPS RPC 未检测到 · 可处理 PDF";
    if (!QFileInfo(helperPath()).isExecutable()) return "检测到 WPS · 转换组件未安装";
    return QString("WPS RPC 已检测（%1）").arg(supported.join("/"));
}

void WpsConverter::toPdf(const QString &source, const QString &pdf, const QString &paperSize) {
    const QString mode = modeForSource(source);
    if (mode.isEmpty()) throw Failure("不支持的办公文档类型：" + QFileInfo(source).fileName());
    const QString lib = resolveHelperAndLib(mode);
    if (instanceMode() == WpsInstanceMode::Resident) {
        ResidentManager::instance().convert(mode, lib, source, pdf, paperSize);
    } else {
        convertSingleShot(mode, lib, source, pdf, paperSize);
    }
}

void WpsConverter::convertBatch(const QVector<WpsConversionTask> &tasks,
                                const std::function<void(int)> &onConverting) {
    if (tasks.isEmpty()) return;
    const WpsInstanceMode instMode = instanceMode();

    if (instMode == WpsInstanceMode::PerFile) {
        for (const auto &t : tasks) {
            if (onConverting) onConverting(t.row);
            const QString appMode = modeForSource(t.source);
            const QString lib = resolveHelperAndLib(appMode);
            convertSingleShot(appMode, lib, t.source, t.pdf, t.paperSize);
        }
        return;
    }

    if (instMode == WpsInstanceMode::Resident) {
        for (const auto &t : tasks) {
            if (onConverting) onConverting(t.row);
            const QString appMode = modeForSource(t.source);
            const QString lib = resolveHelperAndLib(appMode);
            ResidentManager::instance().convert(appMode, lib, t.source, t.pdf, t.paperSize);
        }
        return;
    }

    // BatchReuse (default): group tasks by Office app type (wps -> et -> wpp),
    // reuse one session per type sequentially, and close immediately when done.
    QStringList modeOrder;
    QMap<QString, QVector<WpsConversionTask>> grouped;
    for (const auto &t : tasks) {
        const QString appMode = modeForSource(t.source);
        if (appMode.isEmpty())
            throw Failure("不支持的办公文档类型：" + QFileInfo(t.source).fileName());
        if (!grouped.contains(appMode)) modeOrder << appMode;
        grouped[appMode].append(t);
    }

    for (const QString &appMode : modeOrder) {
        const QString lib = resolveHelperAndLib(appMode);
        const auto &group = grouped.value(appMode);
        if (group.size() == 1) {
            if (onConverting) onConverting(group.first().row);
            convertSingleShot(appMode, lib, group.first().source, group.first().pdf, group.first().paperSize);
            continue;
        }
        std::unique_ptr<WpsSessionClient> session;
        for (const auto &t : group) {
            if (onConverting) onConverting(t.row);
            if (!session || !session->isRunning() || session->conversionsDone() >= kBatchReuseChunkLimit) {
                if (session) session->close();
                session.reset(new WpsSessionClient(appMode, lib));
                session->start();
            }
            try {
                session->convert(t.source, t.pdf, t.paperSize);
            } catch (const std::exception &) {
                if (!session->isRunning()) {
                    // Retry once on a fresh session if the previous worker crashed unexpectedly.
                    session.reset(new WpsSessionClient(appMode, lib));
                    session->start();
                    session->convert(t.source, t.pdf, t.paperSize);
                } else {
                    throw;
                }
            }
        }
        if (session) session->close();
    }
}
