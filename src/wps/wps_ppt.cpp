#include <QFileInfo>
#include <signal.h>
#include <wpp/wppapi.h>
#include "wpshelper.h"

using namespace wppapi;

namespace {
class PptSession final : public OfficeSession {
public:
    PptSession(IKRpcClient *rpcClient, AllocateFn allocFn, FreeFn releaseFn)
        : rpc(rpcClient), alloc(allocFn), release(releaseFn) {}
    ~PptSession() override { shutdown(); }

    int start(QString &error) override {
        const HRESULT appHr = rpc->getWppApplication(reinterpret_cast<IUnknown **>(&app));
        if (appHr != S_OK || !app) {
            LONGLONG stalePid = 0;
            if (rpc->getProcessPid(&stalePid) == S_OK && isDedicatedRpcProcess(stalePid))
                kill(static_cast<pid_t>(stalePid), SIGTERM);
            error = QString("WPS 演示 RPC 无法创建实例，HRESULT %1").arg(QString::number(quint32(appHr), 16));
            return 4;
        }
        const HRESULT pidHr = rpc->getProcessPid(&pid);
        if (pidHr != S_OK || (!isDedicatedRpcProcess(pid) && !isChildProcess(pid))) {
            app->Release();
            app = nullptr;
            error = QString("无法确认独立 WPS 演示实例的归属 (pid=%1)").arg(pid);
            return 5;
        }
        return 0;
    }

    bool isAlive() const override {
        return app != nullptr && pid > 1 && kill(static_cast<pid_t>(pid), 0) == 0;
    }

    qint64 backendPid() const override {
        return static_cast<qint64>(pid);
    }

    bool convert(const QString &sourcePath, const QString &pdfPath,
                 const QString &, QString &error) override {
        if (!isAlive()) {
            error = "WPS 演示后台实例已退出";
            return false;
        }
        BSTR sourceBstr = alloc(sourcePath.utf16());
        BSTR outputBstr = alloc(pdfPath.utf16());
        if (!sourceBstr || !outputBstr) {
            if (sourceBstr) release(sourceBstr);
            if (outputBstr) release(outputBstr);
            error = "无法分配路径字符串";
            return false;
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
        if (presList) presList->Release();
        release(outputBstr);
        release(sourceBstr);

        if (hr != S_OK || !QFileInfo(pdfPath).size()) {
            error = QString("WPS 演示打开或导出失败，HRESULT %1").arg(QString::number(quint32(hr), 16));
            return false;
        }
        return true;
    }

    void shutdown() override {
        if (!app && pid <= 1) return;
        const LONGLONG targetPid = pid;
        if (app) {
            if (isDedicatedRpcProcess(targetPid))
                app->Quit();
            app->Release();
            app = nullptr;
        }
        cleanupRpcProcess(targetPid);
        pid = 0;
    }

private:
    IKRpcClient *rpc = nullptr;
    AllocateFn alloc = nullptr;
    FreeFn release = nullptr;
    _Application *app = nullptr;
    LONGLONG pid = 0;
};
} // namespace

std::unique_ptr<OfficeSession> createPptSession(IKRpcClient *rpc, AllocateFn alloc, FreeFn release) {
    return std::unique_ptr<OfficeSession>(new PptSession(rpc, alloc, release));
}
