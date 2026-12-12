#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QDebug>
#include <unistd.h>
#include <wps/wpsapi.h>

using namespace wpsapi;

// Only change global Writer settings on an instance launched by this helper.
static bool isChildProcess(qint64 pid) {
    while (pid > 1) {
        QFile stat(QString("/proc/%1/stat").arg(pid));
        if (!stat.open(QIODevice::ReadOnly)) break;
        const QByteArray line=stat.readAll();
        const auto fields=line.mid(line.lastIndexOf(')')+2).split(' ');
        if (fields.size()<2) break;
        pid=fields.at(1).toLongLong();
        if (pid==getpid()) return true;
    }
    return false;
}

int main(int argc,char **argv) {
    if (getpgrp()!=getpid() && setsid()<0) {
        qCritical()<<"无法创建独立会话"; return 1;
    }
    QApplication qt(argc,argv);
    const auto args=qt.arguments();
    if (args.size()!=4) return 2;
    QLibrary lib(args[1]);
    lib.setLoadHints(QLibrary::ResolveAllSymbolsHint | QLibrary::PreventUnloadHint);
    using Factory=HRESULT (*)(IKRpcClient **);
    using Allocate=BSTR (*)(const OLECHAR *);
    using Free=void (*)(BSTR);
    const auto create=reinterpret_cast<Factory>(lib.resolve("createWpsRpcInstance"));
    const auto alloc=reinterpret_cast<Allocate>(lib.resolve("_XSysAllocString"));
    const auto release=reinterpret_cast<Free>(lib.resolve("_XSysFreeString"));
    if (!create || !alloc || !release) { qCritical().noquote()<<lib.errorString(); return 3; }
    IKRpcClient *rpc=nullptr;
    _Application *app=nullptr;
    if (create(&rpc)!=S_OK || !rpc ||
        rpc->getWpsApplication(reinterpret_cast<IUnknown **>(&app))!=S_OK || !app) {
        qCritical()<<"WPS RPC 无法创建文字应用实例"; return 4;
    }
    LONGLONG pid=0;
    if (rpc->getProcessPid(&pid)!=S_OK || !isChildProcess(pid)) {
        app->Release(); qCritical()<<"无法确认独立 WPS 实例的归属"; return 5;
    }
    VARIANT missing={}, yes={}, no={}, discard={}, source={};
    V_VT(&missing)=VT_ERROR; V_ERROR(&missing)=0x80020004;
    V_VT(&yes)=VT_BOOL; V_BOOL(&yes)=VARIANT_TRUE;
    V_VT(&no)=VT_BOOL; V_BOOL(&no)=VARIANT_FALSE;
    V_VT(&discard)=VT_I4; V_I4(&discard)=wdDoNotSaveChanges;
    V_VT(&source)=VT_BSTR; V_BSTR(&source)=alloc(args[2].utf16());
    BSTR output=alloc(args[3].utf16());
    if (!V_BSTR(&source) || !output) {
        if (V_BSTR(&source)) release(V_BSTR(&source));
        if (output) release(output);
        app->Release();
        qCritical()<<"无法分配路径字符串"; return 6;
    }
    Documents *docs=nullptr;
    _Document *doc=nullptr;
    HRESULT hr=app->put_Visible(VARIANT_FALSE);
    if (hr==S_OK) hr=app->put_DisplayAlerts(wdAlertsNone);
    if (hr==S_OK) hr=app->get_Documents(&docs);
    if (hr==S_OK && docs)
        hr=docs->Open(&source,&no,&yes,&no,&missing,&missing,&no,&missing,&missing,
                      &missing,&missing,&no,&no,&missing,&yes,&missing,
                      reinterpret_cast<Document **>(&doc));
    if (doc) {
        hr=doc->ExportAsFixedFormat(output,wdExportFormatPDF,VARIANT_FALSE,wdExportOptimizeForPrint,
            wdExportAllDocument,1,1,wdExportDocumentContent,VARIANT_TRUE,VARIANT_TRUE,
            wdExportCreateNoBookmarks,VARIANT_TRUE,VARIANT_TRUE,VARIANT_FALSE,&missing);
        doc->Close(&discard,&missing,&missing);
        doc->Release();
    }
    long remaining=-1;
    if (docs) {
        docs->get_Count(&remaining);
        docs->Release();
    }
    if (remaining==0 && isChildProcess(pid)) app->Quit(&discard,&missing,&missing);
    app->Release();
    release(output); release(V_BSTR(&source));
    if (hr!=S_OK || !QFileInfo(args[3]).size()) {
        qCritical()<<"WPS 打开或导出失败，HRESULT"<<QString::number(quint32(hr),16); return 6;
    }
    return 0;
}
