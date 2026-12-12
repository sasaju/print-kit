#include "wpshelper.h"
#include <QFileInfo>
#include <QDebug>
#include <signal.h>
#include <wpp/wppapi.h>

using namespace wppapi;

int convertPpt(IKRpcClient *rpc, AllocateFn alloc, FreeFn release,
               const QString &sourcePath, const QString &pdfPath, const QString &) {
    _Application *app = nullptr;
    const HRESULT appHr = rpc->getWppApplication(reinterpret_cast<IUnknown **>(&app));
    if (appHr != S_OK || !app) {
        LONGLONG stalePid = 0;
        if (rpc->getProcessPid(&stalePid) == S_OK && isDedicatedRpcProcess(stalePid))
            kill(static_cast<pid_t>(stalePid), SIGTERM);
        qCritical() << "WPS 演示 RPC 无法创建实例，HRESULT" << QString::number(quint32(appHr), 16);
        return 4;
    }

    LONGLONG pid = 0;
    const HRESULT pidHr = rpc->getProcessPid(&pid);
    if (pidHr != S_OK || (!isDedicatedRpcProcess(pid) && !isChildProcess(pid))) {
        app->Release();
        qCritical() << "无法确认独立 WPS 演示实例的归属 (pid=" << pid << ")";
        return 5;
    }

    BSTR sourceBstr = alloc(sourcePath.utf16());
    BSTR outputBstr = alloc(pdfPath.utf16());
    if (!sourceBstr || !outputBstr) {
        if (sourceBstr) release(sourceBstr);
        if (outputBstr) release(outputBstr);
        app->Quit();
        app->Release();
        cleanupRpcProcess(pid);
        qCritical() << "无法分配路径字符串";
        return 6;
    }

    // WPP does not support put_Visible(msoFalse); use WithWindow=msoFalse in Presentations::Open.
    Presentations *presList = nullptr;
    _Presentation *pres = nullptr;
    HRESULT hr = app->get_Presentations(&presList);
    if (hr == S_OK && presList) {
        hr = presList->Open(sourceBstr, msoTrue, msoFalse, msoFalse,
                            reinterpret_cast<Presentation **>(&pres));
    }
    if (pres) {
        hr = pres->SaveAs(outputBstr, ppSaveAsPDF, msoTriStateMixed);
        pres->Close();
        pres->Release();
    }

    long remaining = -1;
    if (presList) {
        presList->get_Count(&remaining);
        presList->Release();
    }
    if (remaining <= 0)
        app->Quit();
    app->Release();
    release(outputBstr);
    release(sourceBstr);

    if (remaining <= 0) cleanupRpcProcess(pid);

    if (hr != S_OK || !QFileInfo(pdfPath).size()) {
        qCritical() << "WPS 演示打开或导出失败，HRESULT" << QString::number(quint32(hr), 16);
        return 6;
    }
    return 0;
}
