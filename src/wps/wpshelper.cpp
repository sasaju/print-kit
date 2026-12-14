#include "wpshelper.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <QSocketNotifier>
#include <QVector>
#include <QUuid>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

bool isChildProcess(qint64 pid) {
    while (pid > 1) {
        QFile stat(QString("/proc/%1/stat").arg(pid));
        if (!stat.open(QIODevice::ReadOnly)) break;
        const QByteArray line = stat.readAll();
        const auto fields = line.mid(line.lastIndexOf(')') + 2).split(' ');
        if (fields.size() < 2) break;
        pid = fields.at(1).toLongLong();
        if (pid == getpid()) return true;
    }
    return false;
}

// librpc*api launches WPS via QProcess::startDetached with -automation and -rpcserverport=,
// Detached workers no longer have our parent PID. Require the unique environment
// marker of this helper in addition to the automation flags.
static bool belongsToHelper(qint64 pid) {
    if (pid <= 1) return false;
    const auto token = qgetenv("PRINT_KIT_SESSION");
    QFile env(QString("/proc/%1/environ").arg(pid));
    return !token.isEmpty() && env.open(QIODevice::ReadOnly) &&
           env.readAll().split('\0').contains(QByteArray("PRINT_KIT_SESSION=") + token);
}
bool isDedicatedRpcProcess(qint64 pid) {
    if (!belongsToHelper(pid)) return false;
    QFile cmdline(QString("/proc/%1/cmdline").arg(pid));
    if (!cmdline.open(QIODevice::ReadOnly)) return false;
    const QByteArray raw = cmdline.readAll();
    return raw.contains("-rpcserverport=") || raw.contains("-automation") || raw.contains("-shield");
}

namespace {
QVector<pid_t> directChildrenOf(pid_t parentPid) {
    QVector<pid_t> result;
    const QStringList entries = QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &name : entries) {
        bool ok = false;
        const pid_t p = static_cast<pid_t>(name.toLongLong(&ok));
        if (!ok || p <= 1 || p == parentPid) continue;
        QFile stat(QString("/proc/%1/stat").arg(p));
        if (!stat.open(QIODevice::ReadOnly)) continue;
        const QByteArray line = stat.readAll();
        const int rp = line.lastIndexOf(')');
        if (rp < 0) continue;
        const auto fields = line.mid(rp + 2).split(' ');
        if (fields.size() >= 2 && fields.at(1).toLongLong() == parentPid)
            result.append(p);
    }
    return result;
}

void signalDedicatedTree(pid_t rootPid, int sig) {
    for (pid_t child : directChildrenOf(rootPid))
        if (belongsToHelper(child)) kill(child, sig);
    if (isDedicatedRpcProcess(rootPid)) kill(rootPid, sig);
}

void writeAll(int fd, const QByteArray &data) {
    if (fd < 0) return;
    const char *ptr = data.constData();
    ssize_t left = data.size();
    while (left > 0) {
        const ssize_t n = ::write(fd, ptr, static_cast<size_t>(left));
        if (n <= 0) break;
        ptr += n;
        left -= n;
    }
}

void writeErr(int errFd, const QString &msg) {
    writeAll(errFd, msg.toUtf8() + "\n");
}

void writeJsonLine(int outFd, const QJsonObject &obj) {
    writeAll(outFd, QJsonDocument(obj).toJson(QJsonDocument::Compact) + "\n");
}

int runSessionLoop(QApplication &qt, OfficeSession &session, int inFd, int outFd) {
    QJsonObject ready;
    ready.insert("event", "ready");
    ready.insert("wpsPid", session.backendPid());
    writeJsonLine(outFd, ready);

    QByteArray readBuf;
    QSocketNotifier notifier(inFd, QSocketNotifier::Read);
    QObject::connect(&notifier, &QSocketNotifier::activated, [&]() {
        char chunk[4096];
        const ssize_t n = ::read(inFd, chunk, sizeof(chunk));
        if (n <= 0) {
            notifier.setEnabled(false);
            session.shutdown();
            qt.quit();
            return;
        }
        readBuf.append(chunk, static_cast<int>(n));
        while (true) {
            const int nl = readBuf.indexOf('\n');
            if (nl < 0) break;
            const QByteArray line = readBuf.left(nl).trimmed();
            readBuf.remove(0, nl + 1);
            if (line.isEmpty()) continue;

            QJsonParseError perr;
            const QJsonDocument doc = QJsonDocument::fromJson(line, &perr);
            if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
                QJsonObject resp;
                resp.insert("ok", false);
                resp.insert("error", "无效的转换指令");
                resp.insert("alive", session.isAlive());
                writeJsonLine(outFd, resp);
                continue;
            }
            const QJsonObject req = doc.object();
            const QString cmd = req.value("cmd").toString("convert");
            if (cmd == "quit") {
                notifier.setEnabled(false);
                session.shutdown();
                QJsonObject resp;
                resp.insert("ok", true);
                writeJsonLine(outFd, resp);
                qt.quit();
                return;
            }
            const QString src = req.value("source").toString();
            const QString pdf = req.value("pdf").toString();
            const QString paper = req.value("paper").toString();
            QString err;
            const bool ok = session.convert(src, pdf, paper, err);
            const bool alive = session.isAlive();
            QJsonObject resp;
            resp.insert("ok", ok);
            if (!ok) resp.insert("error", err);
            resp.insert("alive", alive);
            writeJsonLine(outFd, resp);
            if (!alive) {
                notifier.setEnabled(false);
                session.shutdown();
                qt.quit();
                return;
            }
        }
    });

    const int rc = qt.exec();
    session.shutdown();
    return rc;
}
} // namespace

void cleanupRpcProcess(qint64 pid) {
    if (pid <= 1) return;
    const pid_t target = static_cast<pid_t>(pid);

    // 1. Give app->Quit() up to 2.0s to exit gracefully.
    for (int i = 0; i < 20 && kill(target, 0) == 0; ++i)
        usleep(100000);
    if (kill(target, 0) != 0) return;
    if (!isDedicatedRpcProcess(pid)) return;

    // 2. Send SIGTERM to the dedicated WPS/ET/WPP process (and any direct children) and wait 1.5s.
    signalDedicatedTree(target, SIGTERM);
    for (int i = 0; i < 15 && kill(target, 0) == 0; ++i)
        usleep(100000);
    if (kill(target, 0) != 0) return;

    // 3. Escalate to SIGKILL if the dedicated RPC instance ignored SIGTERM (common in WPS/ET).
    if (isDedicatedRpcProcess(pid)) {
        signalDedicatedTree(target, SIGKILL);
        for (int i = 0; i < 10 && kill(target, 0) == 0; ++i)
            usleep(50000);
    }
}

int main(int argc, char **argv) {
    // Isolate parent IPC pipes with FD_CLOEXEC and redirect stdio to /dev/null so spawned
    // WPS / wpscloudsvr / promecefpluginhost children never inherit our pipes or pollute stdout.
    const int protoInFd = fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, 3);
    const int protoOutFd = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
    const int protoErrFd = fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3);
    const int devNull = ::open("/dev/null", O_RDWR);
    if (devNull >= 0) {
        dup2(devNull, STDIN_FILENO);
        dup2(devNull, STDOUT_FILENO);
        dup2(devNull, STDERR_FILENO);
        if (devNull > 2) ::close(devNull);
    }

    if (getpgrp() != getpid() && setsid() < 0) {
        writeErr(protoErrFd, "无法创建独立会话");
        return 1;
    }
    qputenv("PRINT_KIT_SESSION", QUuid::createUuid().toByteArray());
    QApplication qt(argc, argv);
    const auto args = qt.arguments();

    // Modes:
    //   1) Single-shot: print-kit-wps <wps|et|wpp> <libPath> <sourcePath> <pdfPath> [paperSize]
    //   2) Session:     print-kit-wps --batch-server <wps|et|wpp> <libPath>
    // Note: Do NOT name this flag "--session" because Qt5 QGuiApplication consumes it for X11 SM.
    bool sessionMode = false;
    QString mode, libPath, sourcePath, pdfPath, paperSize;
    if (args.size() == 4 && args[1] == "--batch-server") {
        sessionMode = true;
        mode = args[2];
        libPath = args[3];
    } else if (args.size() >= 5 && args.size() <= 6) {
        mode = args[1];
        libPath = args[2];
        sourcePath = args[3];
        pdfPath = args[4];
        paperSize = args.size() >= 6 ? args[5] : QString();
    } else {
        return 2;
    }

    const char *factoryName = nullptr;
    QString binName;
    if (mode == "wps") { factoryName = "createWpsRpcInstance"; binName = "wps"; }
    else if (mode == "et") { factoryName = "createEtRpcInstance"; binName = "et"; }
    else if (mode == "wpp") { factoryName = "createPptRpcInstance"; binName = "wpp"; }
    else { writeErr(protoErrFd, "未知转换模式：" + mode); return 2; }

    QLibrary lib(libPath);
    lib.setLoadHints(QLibrary::ResolveAllSymbolsHint | QLibrary::PreventUnloadHint);
    using Factory = HRESULT (*)(IKRpcClient **);
    const auto create = reinterpret_cast<Factory>(lib.resolve(factoryName));
    const auto alloc = reinterpret_cast<AllocateFn>(lib.resolve("_XSysAllocString"));
    const auto release = reinterpret_cast<FreeFn>(lib.resolve("_XSysFreeString"));
    if (!create || !alloc || !release) {
        writeErr(protoErrFd, lib.errorString());
        return 3;
    }

    IKRpcClient *rpc = nullptr;
    if (create(&rpc) != S_OK || !rpc) {
        writeErr(protoErrFd, "WPS RPC 无法初始化客户端");
        return 4;
    }

    // Launch office6/<wps|et|wpp> directly to bypass /usr/bin/* fusion-mode GUI hub,
    // and pass -shield -multiply for an isolated background instance.
    const QString exeBin = QFileInfo(libPath).absolutePath() + "/" + binName;
    BSTR exePath = nullptr;
    if (QFileInfo(exeBin).isExecutable()) {
        exePath = alloc(exeBin.utf16());
        if (exePath) rpc->setProcessPath(exePath);
    }
    BSTR procArgs[2] = {
        alloc(QStringLiteral("-shield").utf16()),
        alloc(QStringLiteral("-multiply").utf16())
    };
    if (procArgs[0] && procArgs[1])
        rpc->setProcessArgs(2, procArgs);
    // Allow slower ARM devices / cold starts enough time to bring up the RPC server (60s in usec).
    rpc->setStartTimeout(60 * 1000 * 1000);

    std::unique_ptr<OfficeSession> session;
    if (mode == "wps") session = createWordSession(rpc, alloc, release);
    else if (mode == "et") session = createExcelSession(rpc, alloc, release);
    else if (mode == "wpp") session = createPptSession(rpc, alloc, release);

    int rc = 0;
    QString err;
    const int startRc = session->start(err);
    if (startRc != 0) {
        writeErr(protoErrFd, err);
        rc = startRc;
    } else if (sessionMode) {
        rc = runSessionLoop(qt, *session, protoInFd, protoOutFd);
    } else {
        if (!session->convert(sourcePath, pdfPath, paperSize, err)) {
            writeErr(protoErrFd, err);
            rc = 6;
        }
        session->shutdown();
    }

    if (exePath) release(exePath);
    if (procArgs[0]) release(procArgs[0]);
    if (procArgs[1]) release(procArgs[1]);
    if (protoInFd >= 0) ::close(protoInFd);
    if (protoOutFd >= 0) ::close(protoOutFd);
    if (protoErrFd >= 0) ::close(protoErrFd);
    return rc;
}
