#include "converter.h"
#include "model.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>

static QString helper() {
    return QCoreApplication::applicationDirPath() + "/print-kit-wps";
}

static QString modeForSource(const QString &source) {
    const QString ext = QFileInfo(source).suffix().toLower();
    if (ext == "doc" || ext == "docx" || ext == "wps" || ext == "wpt") return "wps";
    if (ext == "xls" || ext == "xlsx" || ext == "et" || ext == "ett") return "et";
    if (ext == "ppt" || ext == "pptx" || ext == "dps" || ext == "dpt") return "wpp";
    return {};
}

static QStringList libNamesForMode(const QString &mode) {
    if (mode == "et") return {"librpcetapi_sysqt5.so", "librpcetapi.so"};
    if (mode == "wpp") return {"librpcwppapi_sysqt5.so", "librpcwppapi.so"};
    return {"librpcwpsapi_sysqt5.so", "librpcwpsapi.so"};
}

static QString libraryForMode(const QString &mode) {
    QString overridePath = qEnvironmentVariable("PRINT_KIT_WPS_RPC");
    if (overridePath.isEmpty())
        overridePath = QSettings("print-kit", "print-kit").value("wpsRpcPath").toString().trimmed();
    const QStringList names = libNamesForMode(mode);
    if (!overridePath.isEmpty()) {
        const QFileInfo ov(overridePath);
        if (ov.isDir()) {
            for (const QString &lib : names)
                if (QFileInfo::exists(ov.absoluteFilePath() + "/" + lib))
                    return QFileInfo(ov.absoluteFilePath() + "/" + lib).canonicalFilePath();
        } else if (ov.isFile()) {
            if (mode == "wps") return ov.canonicalFilePath();
            const QString dir = ov.absolutePath();
            for (const QString &lib : names)
                if (QFileInfo::exists(dir + "/" + lib))
                    return QFileInfo(dir + "/" + lib).canonicalFilePath();
        }
    }
    const QStringList dirs = {
        "/opt/apps/cn.wps.wps-office-pro/files/kingsoft/wps-office/office6",
        "/opt/apps/cn.wps.wps-office-365/files/kingsoft/wps-office/office6",
        "/opt/apps/cn.wps.wps-office/files/kingsoft/wps-office/office6",
        "/opt/kingsoft/wps-office/office6", "/usr/lib/office6"};
    for (const QString &dir : dirs)
        for (const QString &lib : names)
            if (QFileInfo::exists(dir + "/" + lib)) return dir + "/" + lib;
    return {};
}

QString WpsConverter::description() {
    QStringList supported;
    if (!libraryForMode("wps").isEmpty()) supported << "Word";
    if (!libraryForMode("et").isEmpty()) supported << "Excel";
    if (!libraryForMode("wpp").isEmpty()) supported << "PPT";
    if (supported.isEmpty()) return "WPS RPC 未检测到 · 可处理 PDF";
    if (!QFileInfo(helper()).isExecutable()) return "检测到 WPS · 转换组件未安装";
    return QString("WPS RPC 已检测（%1）").arg(supported.join("/"));
}

void WpsConverter::toPdf(const QString &source, const QString &pdf, const QString &paperSize) {
    const QString mode = modeForSource(source);
    if (mode.isEmpty()) throw Failure("不支持的办公文档类型：" + QFileInfo(source).fileName());
    const QString lib = libraryForMode(mode);
    if (lib.isEmpty()) {
        const QString appName = mode == "et" ? "WPS 表格" : (mode == "wpp" ? "WPS 演示" : "WPS 文字");
        throw Failure("未检测到 " + appName + " RPC 组件");
    }
    if (!QFileInfo(helper()).isExecutable()) throw Failure("检测到 WPS · 转换组件未安装");

    QStringList toolArgs = {mode, lib, source, pdf};
    if (!paperSize.isEmpty()) toolArgs << paperSize;

    try {
        runTool(helper(), toolArgs);
    } catch (const Failure &e) {
        const QString msg = QString::fromUtf8(e.what());
        const QString bundledStdCpp = QFileInfo(lib).absolutePath() + "/libstdc++.so.6";
        if (msg.contains("GLIBCXX_") && QFileInfo::exists(bundledStdCpp)) {
            const QString existing = qEnvironmentVariable("LD_PRELOAD");
            const QString preload = existing.isEmpty() ? bundledStdCpp : (bundledStdCpp + ":" + existing);
            runTool(helper(), toolArgs, 180000, {{"LD_PRELOAD", preload}});
            return;
        }
        throw;
    }
}
