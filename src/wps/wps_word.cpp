#include <QFileInfo>
#include <signal.h>
#include <wps/wpsapi.h>
#include "wpshelper.h"

using namespace wpsapi;

namespace {
bool mapWordPaperSize(const QString &paper, WdPaperSize &out) {
    if (paper.compare("A3", Qt::CaseInsensitive) == 0) { out = wdPaperA3; return true; }
    if (paper.compare("A4", Qt::CaseInsensitive) == 0) { out = wdPaperA4; return true; }
    if (paper.compare("A5", Qt::CaseInsensitive) == 0) { out = wdPaperA5; return true; }
    if (paper.compare("B4", Qt::CaseInsensitive) == 0) { out = wdPaperB4; return true; }
    if (paper.compare("B5", Qt::CaseInsensitive) == 0) { out = wdPaperB5; return true; }
    if (paper.compare("Letter", Qt::CaseInsensitive) == 0) { out = wdPaperLetter; return true; }
    if (paper.compare("Legal", Qt::CaseInsensitive) == 0) { out = wdPaperLegal; return true; }
    return false;
}

void applyWordPaperSize(PageSetup *ps, WdPaperSize targetPaper) {
    if (!ps) return;
    WdPaperSize currentPaper = wdPaperCustom;
    if (ps->get_PaperSize(&currentPaper) == S_OK && currentPaper == targetPaper)
        return; // Already on target paper size: keep original orientation & layout untouched.
    WdOrientation orient = wdOrientPortrait;
    bool hasOrient = (ps->get_Orientation(&orient) == S_OK &&
                      (orient == wdOrientPortrait || orient == wdOrientLandscape));
    if (!hasOrient) {
        single w = 0, h = 0;
        if (ps->get_PageWidth(&w) == S_OK && ps->get_PageHeight(&h) == S_OK && w > 0 && h > 0) {
            orient = (w > h) ? wdOrientLandscape : wdOrientPortrait;
            hasOrient = true;
        }
    }
    ps->put_PaperSize(targetPaper);
    if (hasOrient)
        ps->put_Orientation(orient);
}

class WordSession final : public OfficeSession {
public:
    WordSession(IKRpcClient *rpcClient, AllocateFn allocFn, FreeFn releaseFn)
        : rpc(rpcClient), alloc(allocFn), release(releaseFn) {}
    ~WordSession() override { shutdown(); }

    int start(QString &error) override {
        const HRESULT appHr = rpc->getWpsApplication(reinterpret_cast<IUnknown **>(&app));
        if (appHr != S_OK || !app) {
            LONGLONG stalePid = 0;
            if (rpc->getProcessPid(&stalePid) == S_OK && isDedicatedRpcProcess(stalePid))
                kill(static_cast<pid_t>(stalePid), SIGTERM);
            error = QString("WPS 文字 RPC 无法创建实例，HRESULT %1").arg(QString::number(quint32(appHr), 16));
            return 4;
        }
        const HRESULT pidHr = rpc->getProcessPid(&pid);
        if (pidHr != S_OK || (!isDedicatedRpcProcess(pid) && !isChildProcess(pid))) {
            app->Release();
            app = nullptr;
            error = QString("无法确认独立 WPS 文字实例的归属 (pid=%1)").arg(pid);
            return 5;
        }
        app->put_Visible(VARIANT_FALSE);
        app->put_DisplayAlerts(wdAlertsNone);
        return 0;
    }

    bool isAlive() const override {
        return app != nullptr && pid > 1 && kill(static_cast<pid_t>(pid), 0) == 0;
    }

    qint64 backendPid() const override {
        return static_cast<qint64>(pid);
    }

    bool convert(const QString &sourcePath, const QString &pdfPath,
                 const QString &paperSize, QString &error) override {
        if (!isAlive()) {
            error = "WPS 文字后台实例已退出";
            return false;
        }
        VARIANT missing = {}, yes = {}, no = {}, discard = {}, source = {};
        V_VT(&missing) = VT_ERROR; V_ERROR(&missing) = 0x80020004;
        V_VT(&yes) = VT_BOOL; V_BOOL(&yes) = VARIANT_TRUE;
        V_VT(&no) = VT_BOOL; V_BOOL(&no) = VARIANT_FALSE;
        V_VT(&discard) = VT_I4; V_I4(&discard) = wdDoNotSaveChanges;
        V_VT(&source) = VT_BSTR; V_BSTR(&source) = alloc(sourcePath.utf16());
        BSTR output = alloc(pdfPath.utf16());
        if (!V_BSTR(&source) || !output) {
            if (V_BSTR(&source)) release(V_BSTR(&source));
            if (output) release(output);
            error = "无法分配路径字符串";
            return false;
        }

        Documents *docs = nullptr;
        _Document *doc = nullptr;
        HRESULT hr = app->get_Documents(&docs);
        if (hr == S_OK && docs) {
            hr = docs->Open(&source, &no, &yes, &no, &missing, &missing, &no, &missing, &missing,
                            &missing, &missing, &no, &no, &missing, &yes, &missing,
                            reinterpret_cast<Document **>(&doc));
        }
        if (doc) {
            WdPaperSize wdPaper = wdPaperA4;
            if (mapWordPaperSize(paperSize, wdPaper)) {
                Sections *sections = nullptr;
                long count = 0;
                if (doc->get_Sections(&sections) == S_OK && sections &&
                    sections->get_Count(&count) == S_OK && count > 0) {
                    for (long i = 1; i <= count; ++i) {
                        Section *sec = nullptr;
                        if (sections->Item(i, &sec) == S_OK && sec) {
                            PageSetup *ps = nullptr;
                            if (sec->get_PageSetup(&ps) == S_OK && ps) {
                                applyWordPaperSize(ps, wdPaper);
                                ps->Release();
                            }
                            sec->Release();
                        }
                    }
                    sections->Release();
                } else {
                    if (sections) sections->Release();
                    PageSetup *ps = nullptr;
                    if (doc->get_PageSetup(&ps) == S_OK && ps) {
                        applyWordPaperSize(ps, wdPaper);
                        ps->Release();
                    }
                }
            }
            hr = doc->ExportAsFixedFormat(output, wdExportFormatPDF, VARIANT_FALSE, wdExportOptimizeForPrint,
                wdExportAllDocument, 1, 1, wdExportDocumentContent, VARIANT_TRUE, VARIANT_TRUE,
                wdExportCreateNoBookmarks, VARIANT_TRUE, VARIANT_TRUE, VARIANT_FALSE, &missing);
            doc->Close(&discard, &missing, &missing);
            doc->Release();
        }
        if (docs) docs->Release();
        release(output);
        release(V_BSTR(&source));

        if (hr != S_OK || !QFileInfo(pdfPath).size()) {
            error = QString("WPS 文字打开或导出失败，HRESULT %1").arg(QString::number(quint32(hr), 16));
            return false;
        }
        return true;
    }

    void shutdown() override {
        if (!app && pid <= 1) return;
        const LONGLONG targetPid = pid;
        if (app) {
            VARIANT missing = {}, discard = {};
            V_VT(&missing) = VT_ERROR; V_ERROR(&missing) = 0x80020004;
            V_VT(&discard) = VT_I4; V_I4(&discard) = wdDoNotSaveChanges;
            if (isDedicatedRpcProcess(targetPid))
                app->Quit(&discard, &missing, &missing);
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

std::unique_ptr<OfficeSession> createWordSession(IKRpcClient *rpc, AllocateFn alloc, FreeFn release) {
    return std::unique_ptr<OfficeSession>(new WordSession(rpc, alloc, release));
}
