#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QDebug>
#include <signal.h>
#include <unistd.h>
#include <wps/wpsapi.h>

using namespace wpsapi;

static bool isChildProcess(qint64 pid) {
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

// librpcwpsapi launches WPS via QProcess::startDetached with -automation and -rpcserverport=,
// which reparents the worker process to init/systemd. Verify ownership via its RPC cmdline.
static bool isDedicatedRpcProcess(qint64 pid) {
    if (pid <= 1) return false;
    QFile cmdline(QString("/proc/%1/cmdline").arg(pid));
    if (!cmdline.open(QIODevice::ReadOnly)) return false;
    const QByteArray raw = cmdline.readAll();
    return raw.contains("-rpcserverport=") || raw.contains("-automation") || raw.contains("-shield");
}

int main(int argc, char **argv) {
    if (getpgrp() != getpid() && setsid() < 0) {
        qCritical() << "无法创建独立会话";
        return 1;
    }
    QApplication qt(argc, argv);
    const auto args = qt.arguments();
    if (args.size() != 4) return 2;
    QLibrary lib(args[1]);
    lib.setLoadHints(QLibrary::ResolveAllSymbolsHint | QLibrary::PreventUnloadHint);
    using Factory = HRESULT (*)(IKRpcClient **);
    using Allocate = BSTR (*)(const OLECHAR *);
    using Free = void (*)(BSTR);
    const auto create = reinterpret_cast<Factory>(lib.resolve("createWpsRpcInstance"));
    const auto alloc = reinterpret_cast<Allocate>(lib.resolve("_XSysAllocString"));
    const auto release = reinterpret_cast<Free>(lib.resolve("_XSysFreeString"));
    if (!create || !alloc || !release) {
        qCritical().noquote() << lib.errorString();
        return 3;
    }
    IKRpcClient *rpc = nullptr;
    if (create(&rpc) != S_OK || !rpc) {
        qCritical() << "WPS RPC 无法初始化客户端";
        return 4;
    }
    // Launch office6/wps directly to bypass /usr/bin/wps fusion-mode GUI hub (wpsoffice /prometheus),
    // and pass -shield -multiply so this conversion uses an isolated background instance.
    const QString wpsBin = QFileInfo(args[1]).absolutePath() + "/wps";
    BSTR exePath = nullptr;
    if (QFileInfo(wpsBin).isExecutable()) {
        exePath = alloc(wpsBin.utf16());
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

    _Application *app = nullptr;
    const HRESULT appHr = rpc->getWpsApplication(reinterpret_cast<IUnknown **>(&app));
    if (exePath) release(exePath);
    if (procArgs[0]) release(procArgs[0]);
    if (procArgs[1]) release(procArgs[1]);
    if (appHr != S_OK || !app) {
        LONGLONG stalePid = 0;
        if (rpc->getProcessPid(&stalePid) == S_OK && isDedicatedRpcProcess(stalePid))
            kill(static_cast<pid_t>(stalePid), SIGTERM);
        qCritical() << "WPS RPC 无法创建文字应用实例，HRESULT" << QString::number(quint32(appHr), 16);
        return 4;
    }

    LONGLONG pid = 0;
    const HRESULT pidHr = rpc->getProcessPid(&pid);
    const bool dedicated = (pidHr == S_OK && (isDedicatedRpcProcess(pid) || isChildProcess(pid)));
    if (!dedicated) {
        app->Release();
        qCritical() << "无法确认独立 WPS 实例的归属 (pid=" << pid << ")";
        return 5;
    }

    VARIANT missing = {}, yes = {}, no = {}, discard = {}, source = {};
    V_VT(&missing) = VT_ERROR; V_ERROR(&missing) = 0x80020004;
    V_VT(&yes) = VT_BOOL; V_BOOL(&yes) = VARIANT_TRUE;
    V_VT(&no) = VT_BOOL; V_BOOL(&no) = VARIANT_FALSE;
    V_VT(&discard) = VT_I4; V_I4(&discard) = wdDoNotSaveChanges;
    V_VT(&source) = VT_BSTR; V_BSTR(&source) = alloc(args[2].utf16());
    BSTR output = alloc(args[3].utf16());
    if (!V_BSTR(&source) || !output) {
        if (V_BSTR(&source)) release(V_BSTR(&source));
        if (output) release(output);
        app->Quit(&discard, &missing, &missing);
        app->Release();
        qCritical() << "无法分配路径字符串";
        return 6;
    }

    // Best-effort UI suppression: some Linux WPS builds return non-S_OK from put_Visible
    // even when automation works normally, so do not abort document open on these calls.
    app->put_Visible(VARIANT_FALSE);
    app->put_DisplayAlerts(wdAlertsNone);

    Documents *docs = nullptr;
    _Document *doc = nullptr;
    HRESULT hr = app->get_Documents(&docs);
    if (hr == S_OK && docs)
        hr = docs->Open(&source, &no, &yes, &no, &missing, &missing, &no, &missing, &missing,
                        &missing, &missing, &no, &no, &missing, &yes, &missing,
                        reinterpret_cast<Document **>(&doc));
    if (doc) {
        hr = doc->ExportAsFixedFormat(output, wdExportFormatPDF, VARIANT_FALSE, wdExportOptimizeForPrint,
            wdExportAllDocument, 1, 1, wdExportDocumentContent, VARIANT_TRUE, VARIANT_TRUE,
            wdExportCreateNoBookmarks, VARIANT_TRUE, VARIANT_TRUE, VARIANT_FALSE, &missing);
        doc->Close(&discard, &missing, &missing);
        doc->Release();
    }
    long remaining = -1;
    if (docs) {
        docs->get_Count(&remaining);
        docs->Release();
    }
    if (remaining <= 0)
        app->Quit(&discard, &missing, &missing);
    app->Release();
    release(output);
    release(V_BSTR(&source));

    if (remaining <= 0 && pid > 1) {
        for (int i = 0; i < 20 && kill(static_cast<pid_t>(pid), 0) == 0; ++i)
            usleep(100000);
        if (kill(static_cast<pid_t>(pid), 0) == 0 && isDedicatedRpcProcess(pid))
            kill(static_cast<pid_t>(pid), SIGTERM);
    }

    if (hr != S_OK || !QFileInfo(args[3]).size()) {
        qCritical() << "WPS 打开或导出失败，HRESULT" << QString::number(quint32(hr), 16);
        return 6;
    }
    return 0;
}
