#include "converter.h"
#include "model.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

static QString helper() {
    return QCoreApplication::applicationDirPath() + "/print-kit-wps";
}
static QString library() {
    const QString overridePath = qEnvironmentVariable("PRINT_KIT_WPS_RPC");
    if (!overridePath.isEmpty()) return QFileInfo(overridePath).canonicalFilePath();
    const QStringList dirs = {
        "/opt/apps/cn.wps.wps-office-pro/files/kingsoft/wps-office/office6",
        "/opt/apps/cn.wps.wps-office-365/files/kingsoft/wps-office/office6",
        "/opt/apps/cn.wps.wps-office/files/kingsoft/wps-office/office6",
        "/opt/kingsoft/wps-office/office6", "/usr/lib/office6"};
    for (const QString &dir : dirs)
        for (const QString &lib : {"librpcwpsapi_sysqt5.so", "librpcwpsapi.so"})
            if (QFileInfo::exists(dir + "/" + lib)) return dir + "/" + lib;
    return {};
}
QString WpsConverter::description() {
    if (library().isEmpty()) return "WPS RPC 未检测到 · 可处理 PDF";
    if (!QFileInfo(helper()).isExecutable()) return "检测到 WPS · 转换组件未安装";
    return "WPS RPC 已检测 · 首次转换时连接";
}
void WpsConverter::toPdf(const QString &source, const QString &pdf) {
    const QString lib = library();
    if (lib.isEmpty() || !QFileInfo(helper()).isExecutable()) throw Failure(description());
    try {
        runTool(helper(), {lib, source, pdf});
    } catch (const Failure &e) {
        const QString msg = QString::fromUtf8(e.what());
        const QString bundledStdCpp = QFileInfo(lib).absolutePath() + "/libstdc++.so.6";
        if (msg.contains("GLIBCXX_") && QFileInfo::exists(bundledStdCpp)) {
            const QString existing = qEnvironmentVariable("LD_PRELOAD");
            const QString preload = existing.isEmpty() ? bundledStdCpp : (bundledStdCpp + ":" + existing);
            runTool(helper(), {lib, source, pdf}, 180000, {{"LD_PRELOAD", preload}});
            return;
        }
        throw;
    }
}
