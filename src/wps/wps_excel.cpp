#include <QFileInfo>
#include <signal.h>
#include <et/etapi.h>
#include "wpshelper.h"

using namespace etapi;

namespace {
const IID kIidWorksheet = {
    0x000208D8, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}
};
const IID kIidIPageSetup = {
    0x000208B4, 0x0001, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}
};

bool mapExcelPaperSize(const QString &paper, XlPaperSize &out) {
    if (paper.compare("A3", Qt::CaseInsensitive) == 0) { out = xlPaperA3; return true; }
    if (paper.compare("A4", Qt::CaseInsensitive) == 0) { out = xlPaperA4; return true; }
    if (paper.compare("A5", Qt::CaseInsensitive) == 0) { out = xlPaperA5; return true; }
    if (paper.compare("B4", Qt::CaseInsensitive) == 0) { out = xlPaperB4; return true; }
    if (paper.compare("B5", Qt::CaseInsensitive) == 0) { out = xlPaperB5; return true; }
    if (paper.compare("Letter", Qt::CaseInsensitive) == 0) { out = xlPaperLetter; return true; }
    if (paper.compare("Legal", Qt::CaseInsensitive) == 0) { out = xlPaperLegal; return true; }
    return false;
}

class ExcelSession final : public OfficeSession {
public:
    ExcelSession(IKRpcClient *rpcClient, AllocateFn allocFn, FreeFn releaseFn)
        : rpc(rpcClient), alloc(allocFn), release(releaseFn) {}
    ~ExcelSession() override { shutdown(); }

    int start(QString &error) override {
        const HRESULT appHr = rpc->getEtApplication(reinterpret_cast<IUnknown **>(&app));
        if (appHr != S_OK || !app) {
            LONGLONG stalePid = 0;
            if (rpc->getProcessPid(&stalePid) == S_OK && isDedicatedRpcProcess(stalePid))
                kill(static_cast<pid_t>(stalePid), SIGTERM);
            error = QString("WPS 表格 RPC 无法创建实例，HRESULT %1").arg(QString::number(quint32(appHr), 16));
            return 4;
        }
        const HRESULT pidHr = rpc->getProcessPid(&pid);
        if (pidHr != S_OK || (!isDedicatedRpcProcess(pid) && !isChildProcess(pid))) {
            app->Release();
            app = nullptr;
            error = QString("无法确认独立 WPS 表格实例的归属 (pid=%1)").arg(pid);
            return 5;
        }
        app->put_Visible(0, VARIANT_FALSE);
        app->put_DisplayAlerts(0, VARIANT_FALSE);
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
            error = "WPS 表格后台实例已退出";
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

        VARIANT missing = {}, yes = {}, no = {}, outVar = {}, qualityVar = {};
        V_VT(&missing) = VT_ERROR; V_ERROR(&missing) = 0x80020004;
        V_VT(&yes) = VT_BOOL; V_BOOL(&yes) = VARIANT_TRUE;
        V_VT(&no) = VT_BOOL; V_BOOL(&no) = VARIANT_FALSE;
        V_VT(&outVar) = VT_BSTR; V_BSTR(&outVar) = outputBstr;
        V_VT(&qualityVar) = VT_I4; V_I4(&qualityVar) = xlQualityStandard;

        Workbooks *books = nullptr;
        _Workbook *wb = nullptr;
        HRESULT hr = app->get_Workbooks(&books);
        if (hr == S_OK && books) {
            hr = books->Open(sourceBstr, no, yes, missing, missing, missing, yes, missing, missing,
                             no, no, missing, no, missing, missing, 0,
                             reinterpret_cast<Workbook **>(&wb));
        }
        if (wb) {
            XlPaperSize xlPaper = xlPaperA4;
            if (mapExcelPaperSize(paperSize, xlPaper)) {
                Sheets *sheets = nullptr;
                if (wb->get_Worksheets(&sheets) == S_OK && sheets) {
                    long count = 0;
                    if (sheets->get_Count(&count) == S_OK) {
                        for (long i = 1; i <= count; ++i) {
                            VARIANT idx = {};
                            V_VT(&idx) = VT_I4; V_I4(&idx) = i;
                            IDispatch *disp = nullptr;
                            if (sheets->get_Item(idx, &disp) == S_OK && disp) {
                                _Worksheet *ws = nullptr;
                                if (disp->QueryInterface(kIidWorksheet, reinterpret_cast<void **>(&ws)) == S_OK && ws) {
                                    PageSetup *ps = nullptr;
                                    if (ws->get_PageSetup(&ps) == S_OK && ps) {
                                        IPageSetup *ips = nullptr;
                                        if (ps->QueryInterface(kIidIPageSetup, reinterpret_cast<void **>(&ips)) == S_OK && ips) {
                                            XlPaperSize currentPaper = xlPaperUser;
                                            if (ips->get_PaperSize(&currentPaper) != S_OK || currentPaper != xlPaper) {
                                                XlPageOrientation orient = xlPortrait;
                                                const bool hasOrient = (ips->get_Orientation(&orient) == S_OK &&
                                                                        (orient == xlPortrait || orient == xlLandscape));
                                                ips->put_PaperSize(xlPaper);
                                                if (hasOrient)
                                                    ips->put_Orientation(orient);
                                            }
                                            ips->Release();
                                        }
                                        ps->Release();
                                    }
                                    ws->Release();
                                }
                                disp->Release();
                            }
                        }
                    }
                    sheets->Release();
                }
            }
            hr = wb->ExportAsFixedFormat(xlTypePDF, outVar, qualityVar, yes, no,
                                         missing, missing, no, missing);
            wb->Close(no, missing, missing, 0);
            wb->Release();
        }
        if (books) books->Release();
        release(outputBstr);
        release(sourceBstr);

        if (hr != S_OK || !QFileInfo(pdfPath).size()) {
            error = QString("WPS 表格打开或导出失败，HRESULT %1").arg(QString::number(quint32(hr), 16));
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

std::unique_ptr<OfficeSession> createExcelSession(IKRpcClient *rpc, AllocateFn alloc, FreeFn release) {
    return std::unique_ptr<OfficeSession>(new ExcelSession(rpc, alloc, release));
}
