#include "wpshelper.h"
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QDebug>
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
// which reparents the worker process to init/systemd. Verify ownership via its RPC cmdline.
bool isDedicatedRpcProcess(qint64 pid) {
    if (pid <= 1) return false;
    QFile cmdline(QString("/proc/%1/cmdline").arg(pid));
    if (!cmdline.open(QIODevice::ReadOnly)) return false;
    const QByteArray raw = cmdline.readAll();
    return raw.contains("-rpcserverport=") || raw.contains("-automation") || raw.contains("-shield");
}

void cleanupRpcProcess(qint64 pid) {
    if (pid <= 1) return;
    for (int i = 0; i < 20 && kill(static_cast<pid_t>(pid), 0) == 0; ++i)
        usleep(100000);
    if (kill(static_cast<pid_t>(pid), 0) == 0 && isDedicatedRpcProcess(pid))
        kill(static_cast<pid_t>(pid), SIGTERM);
}

int main(int argc, char **argv) {
    if (getpgrp() != getpid() && setsid() < 0) {
        qCritical() << "无法创建独立会话";
        return 1;
    }
    QApplication qt(argc, argv);
    const auto args = qt.arguments();
    // Usage: print-kit-wps <mode: wps|et|wpp> <libPath> <sourcePath> <pdfPath> [paperSize]
    if (args.size() < 5 || args.size() > 6) return 2;
    const QString mode = args[1];
    const QString libPath = args[2];
    const QString sourcePath = args[3];
    const QString pdfPath = args[4];
    const QString paperSize = args.size() >= 6 ? args[5] : QString();

    const char *factoryName = nullptr;
    QString binName;
    if (mode == "wps") { factoryName = "createWpsRpcInstance"; binName = "wps"; }
    else if (mode == "et") { factoryName = "createEtRpcInstance"; binName = "et"; }
    else if (mode == "wpp") { factoryName = "createWppRpcInstance"; binName = "wpp"; }
    else { qCritical() << "未知转换模式：" << mode; return 2; }

    QLibrary lib(libPath);
    lib.setLoadHints(QLibrary::ResolveAllSymbolsHint | QLibrary::PreventUnloadHint);
    using Factory = HRESULT (*)(IKRpcClient **);
    const auto create = reinterpret_cast<Factory>(lib.resolve(factoryName));
    const auto alloc = reinterpret_cast<AllocateFn>(lib.resolve("_XSysAllocString"));
    const auto release = reinterpret_cast<FreeFn>(lib.resolve("_XSysFreeString"));
    if (!create || !alloc || !release) {
        qCritical().noquote() << lib.errorString();
        return 3;
    }

    IKRpcClient *rpc = nullptr;
    if (create(&rpc) != S_OK || !rpc) {
        qCritical() << "WPS RPC 无法初始化客户端";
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

    int rc = 6;
    if (mode == "wps") rc = convertWord(rpc, alloc, release, sourcePath, pdfPath, paperSize);
    else if (mode == "et") rc = convertExcel(rpc, alloc, release, sourcePath, pdfPath, paperSize);
    else if (mode == "wpp") rc = convertPpt(rpc, alloc, release, sourcePath, pdfPath, paperSize);

    if (exePath) release(exePath);
    if (procArgs[0]) release(procArgs[0]);
    if (procArgs[1]) release(procArgs[1]);
    return rc;
}
