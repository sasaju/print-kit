#include <QFileInfo>
#include <QDebug>
#include <signal.h>
#include <wps/wpsapi.h>
#include "wpshelper.h"

using namespace wpsapi;

static bool mapWordPaperSize(const QString &paper, WdPaperSize &out) {
    if (paper.compare("A3", Qt::CaseInsensitive) == 0) { out = wdPaperA3; return true; }
    if (paper.compare("A4", Qt::CaseInsensitive) == 0) { out = wdPaperA4; return true; }
    if (paper.compare("A5", Qt::CaseInsensitive) == 0) { out = wdPaperA5; return true; }
    if (paper.compare("B4", Qt::CaseInsensitive) == 0) { out = wdPaperB4; return true; }
    if (paper.compare("B5", Qt::CaseInsensitive) == 0) { out = wdPaperB5; return true; }
    if (paper.compare("Letter", Qt::CaseInsensitive) == 0) { out = wdPaperLetter; return true; }
    if (paper.compare("Legal", Qt::CaseInsensitive) == 0) { out = wdPaperLegal; return true; }
    return false;
}

int convertWord(IKRpcClient *rpc, AllocateFn alloc, FreeFn release,
                const QString &sourcePath, const QString &pdfPath, const QString &paperSize) {
    _Application *app = nullptr;
    const HRESULT appHr = rpc->getWpsApplication(reinterpret_cast<IUnknown **>(&app));
    if (appHr != S_OK || !app) {
        LONGLONG stalePid = 0;
        if (rpc->getProcessPid(&stalePid) == S_OK && isDedicatedRpcProcess(stalePid))
            kill(static_cast<pid_t>(stalePid), SIGTERM);
        qCritical() << "WPS 文字 RPC 无法创建实例，HRESULT" << QString::number(quint32(appHr), 16);
        return 4;
    }

    LONGLONG pid = 0;
    const HRESULT pidHr = rpc->getProcessPid(&pid);
    if (pidHr != S_OK || (!isDedicatedRpcProcess(pid) && !isChildProcess(pid))) {
        app->Release();
        qCritical() << "无法确认独立 WPS 文字实例的归属 (pid=" << pid << ")";
        return 5;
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
        app->Quit(&discard, &missing, &missing);
        app->Release();
        cleanupRpcProcess(pid);
        qCritical() << "无法分配路径字符串";
        return 6;
    }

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
        WdPaperSize wdPaper = wdPaperA4;
        if (mapWordPaperSize(paperSize, wdPaper)) {
            PageSetup *ps = nullptr;
            if (doc->get_PageSetup(&ps) == S_OK && ps) {
                ps->put_PaperSize(wdPaper);
                ps->Release();
            }
        }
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

    if (remaining <= 0) cleanupRpcProcess(pid);

    if (hr != S_OK || !QFileInfo(pdfPath).size()) {
        qCritical() << "WPS 文字打开或导出失败，HRESULT" << QString::number(quint32(hr), 16);
        return 6;
    }
    return 0;
}
