#include "model.h"
#include "converter.h"
#include <QTemporaryDir>
#include <QSaveFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QDir>
#ifdef Q_OS_LINUX
#include <signal.h>
#include <unistd.h>
#endif

QString normalizePaperSize(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v.isEmpty()) return {};
    if (v == "a3" || v.contains("iso_a3") || v.contains("_a3_")) return "A3";
    if (v == "a4" || v.contains("iso_a4") || v.contains("_a4_")) return "A4";
    if (v == "a5" || v.contains("iso_a5") || v.contains("_a5_")) return "A5";
    if (v == "b4" || v.contains("iso_b4") || v.contains("jis_b4")) return "B4";
    if (v == "b5" || v.contains("iso_b5") || v.contains("jis_b5")) return "B5";
    if (v == "letter" || v.contains("na_letter")) return "Letter";
    if (v == "legal" || v.contains("na_legal")) return "Legal";
    return {};
}

static bool paperDimensionsPt(const QString &paperSize, int &w, int &h) {
    const QString norm = normalizePaperSize(paperSize);
    if (norm == "A3") { w = 842; h = 1191; return true; }
    if (norm == "A4") { w = 595; h = 842; return true; }
    if (norm == "A5") { w = 420; h = 595; return true; }
    if (norm == "B4") { w = 709; h = 1001; return true; }
    if (norm == "B5") { w = 499; h = 709; return true; }
    if (norm == "Letter") { w = 612; h = 792; return true; }
    if (norm == "Legal") { w = 612; h = 1008; return true; }
    return false;
}

QByteArray runTool(const QString &program, const QStringList &args, int timeout,
                   const QMap<QString, QString> &extraEnv) {
    QProcess proc;
    const bool isWpsHelper = program.endsWith("/print-kit-wps") || program.endsWith("\\print-kit-wps");
    if (!isWpsHelper || !extraEnv.isEmpty()) {
        auto env = QProcessEnvironment::systemEnvironment();
        if (!isWpsHelper) {
            // Keep LC_CTYPE/UTF-8 intact so non-ASCII file paths stay valid; only normalize messages.
            env.insert("LC_MESSAGES", "C");
        }
        for (auto it = extraEnv.cbegin(); it != extraEnv.cend(); ++it)
            env.insert(it.key(), it.value());
        proc.setProcessEnvironment(env);
    }
    proc.start(program, args);
    if (!proc.waitForStarted()) throw Failure(program + " 启动失败：" + proc.errorString());
    if (!proc.waitForFinished(timeout)) {
#ifdef Q_OS_LINUX
        // The WPS helper creates a private session before starting its RPC child.
        const auto pid = static_cast<pid_t>(proc.processId());
        if (pid > 1 && isWpsHelper && getsid(pid) == pid)
            kill(-pid, SIGKILL);
#endif
        proc.kill();
        proc.waitForFinished();
        throw Failure(program + " 处理超时");
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        QByteArray rawErr = proc.readAllStandardError().trimmed();
        if (rawErr.isEmpty()) rawErr = proc.readAllStandardOutput().trimmed();
        QString detail = QString::fromUtf8(rawErr);
        if (detail.isEmpty()) detail = QString("退出码 %1").arg(proc.exitCode());
        throw Failure(program + "：" + detail.right(1500));
    }
    return proc.readAllStandardOutput();
}

struct PdfInfo {
    int pages = 0;
    bool landscape = false;
};

static PdfInfo inspectPdf(const QString &path) {
    const auto output = QString::fromLatin1(runTool("pdfinfo", {path}));
    const auto pagesMatch = QRegularExpression("(?m)^Pages:[ \\t]+(\\d+)").match(output);
    PdfInfo info;
    info.pages = pagesMatch.captured(1).toInt();
    if (info.pages < 1) throw Failure("无法读取 PDF 页数");
    const auto sizeMatch = QRegularExpression("(?m)^Page size:[ \\t]+([\\d.]+)[ \\t]*x[ \\t]*([\\d.]+)").match(output);
    if (sizeMatch.hasMatch())
        info.landscape = sizeMatch.captured(1).toDouble() > sizeMatch.captured(2).toDouble();
    return info;
}

using Span = QPair<int, int>;
static QVector<Span> ranges(const QString &input, int count) {
    if (input.trimmed().isEmpty()) return {{1, count}};
    QVector<Span> spans;
    const QRegularExpression pattern("^([1-9]\\d*)(?:\\s*-\\s*([1-9]\\d*))?$");
    int previous = 0;
    QString normalized(input);
    normalized.replace(QChar(0xff0c), ',');
    normalized.replace(QChar(0xff0d), '-');
    normalized.replace(QChar(0x2013), '-');
    normalized.replace(QChar(0x2014), '-');
    for (const QString &part : normalized.split(',')) {
        const auto m = pattern.match(part.trimmed());
        const int from = m.captured(1).toInt();
        const int to = m.captured(2).isEmpty() ? from : m.captured(2).toInt();
        if (!m.hasMatch() || from <= previous || to < from || to > count)
            throw Failure(QString("页码范围无效（共 %1 页，请按升序填写，如 1-3,5）").arg(count));
        spans.append({from, to});
        previous = to;
    }
    return spans;
}

static QString join(const QStringList &parts, const QString &out) {
    if (parts.size() == 1) return parts.first();
    runTool("pdfunite", QStringList(parts) << out);
    return out;
}

static void savePdf(const QString &path, const QString &destination) {
    QFile input(path);
    QSaveFile output(destination);
    if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly))
        throw Failure("无法读取临时 PDF 或创建输出文件：" + destination);
    QByteArray buf(256 * 1024, Qt::Uninitialized);
    qint64 n;
    while ((n = input.read(buf.data(), buf.size())) > 0)
        if (output.write(buf.constData(), n) != n) throw Failure(output.errorString());
    if (n < 0) throw Failure(input.errorString());
    if (!output.commit()) throw Failure(output.errorString());
}

void runBatch(const Batch &batch, const Status &status) {
    if (batch.files.isEmpty()) throw Failure("队列为空");
    QTemporaryDir temp;
    if (!temp.isValid()) throw Failure("无法创建私有临时目录");
    const bool saving = !batch.destination.isEmpty();
    QStringList prepared;
    QMap<QString, QString> converted;
    WpsConverter converter;

    // Pre-pass: validate files and collect unique Office conversions so BatchReuse
    // can convert same-type Office files serially in a single WPS session per type.
    QVector<WpsConversionTask> officeTasks;
    for (int i = 0; i < batch.files.size(); ++i) {
        const auto &entry = batch.files[i];
        const QFileInfo info(entry.path);
        if (!info.isFile() || !info.isReadable()) {
            status(i, "准备失败");
            throw Failure(info.fileName() + "：文件无法读取");
        }
        if (saving && QFileInfo(batch.destination) == info) {
            status(i, "准备失败");
            throw Failure(info.fileName() + "：保存位置与输入文件相同");
        }
        const QString ext = info.suffix().toLower();
        if (ext == "pdf") continue;
        const bool isPpt = (ext == "ppt" || ext == "pptx" || ext == "dps" || ext == "dpt");
        const QString targetPaper = normalizePaperSize(entry.paperSize);
        const QString wpsPaper = isPpt ? QString() : targetPaper;
        const QString cacheKey = info.canonicalFilePath() + "|" + wpsPaper;
        if (!converted.contains(cacheKey)) {
            const QString output = temp.filePath(QString::number(i) + "-office.pdf");
            converted.insert(cacheKey, output);
            officeTasks.append({i, info.absoluteFilePath(), output, wpsPaper});
        }
    }

    if (!officeTasks.isEmpty()) {
        int currentRow = officeTasks.first().row;
        try {
            converter.convertBatch(officeTasks, [&](int row) {
                currentRow = row;
                status(row, "正在转换");
            });
        } catch (const std::exception &e) {
            status(currentRow, "准备失败");
            const QString fname = (currentRow >= 0 && currentRow < batch.files.size())
                ? QFileInfo(batch.files[currentRow].path).fileName() : QString();
            throw Failure(fname.isEmpty() ? QString::fromUtf8(e.what())
                                          : (fname + "：" + QString::fromUtf8(e.what())));
        }
    }

    qint64 expected = 0;
    for (int i = 0; i < batch.files.size(); ++i) {
        const auto &entry = batch.files[i];
        const QFileInfo info(entry.path);
        try {
            const QString prefix = temp.filePath(QString::number(i));
            const QString ext = info.suffix().toLower();
            const bool isPdf = (ext == "pdf");
            const bool isPpt = (ext == "ppt" || ext == "pptx" || ext == "dps" || ext == "dpt");
            const QString targetPaper = normalizePaperSize(entry.paperSize);
            QString pdf = info.absoluteFilePath();
            if (!isPdf) {
                const QString wpsPaper = isPpt ? QString() : targetPaper;
                const QString cacheKey = info.canonicalFilePath() + "|" + wpsPaper;
                pdf = converted.value(cacheKey);
            }
            status(i, "正在准备");
            const PdfInfo pdfInfo = inspectPdf(pdf);
            const auto spans = ranges(entry.range, pdfInfo.pages);
            for (const auto &span : spans) expected += (span.second - span.first + 1);
            const bool hasRange = !entry.range.trimmed().isEmpty();
            int paperW = 0, paperH = 0;
            const bool hasPaperDims = paperDimensionsPt(targetPaper, paperW, paperH);
            const bool needRescale = hasPaperDims && (isPpt || (saving && isPdf));
            if (needRescale && pdfInfo.landscape) std::swap(paperW, paperH);

            if ((saving && (batch.files.size() > 1 || hasRange || needRescale)) ||
                (!saving && (hasRange || needRescale))) {
                QStringList parts;
                for (auto span : spans) {
                    const QString part = prefix + "-" + QString::number(span.first) + ".pdf";
                    QStringList cairoArgs = {"-pdf"};
                    if (needRescale) {
                        cairoArgs << "-paperw" << QString::number(paperW)
                                  << "-paperh" << QString::number(paperH) << "-expand";
                    } else {
                        cairoArgs << "-origpagesizes";
                    }
                    cairoArgs << "-f" << QString::number(span.first)
                              << "-l" << QString::number(span.second) << pdf << part;
                    runTool("pdftocairo", cairoArgs);
                    parts << part;
                }
                pdf = join(parts, prefix + "-pages.pdf");
            }
            prepared << pdf;
            status(i, "已准备");
        } catch (const std::exception &e) {
            status(i, "准备失败");
            throw Failure(info.fileName() + "：" + QString::fromUtf8(e.what()));
        }
    }
    if (!saving) {
        submitBatch(prepared, batch, status);
        return;
    }
    const QString merged = join(prepared, temp.filePath("merged.pdf"));
    if (inspectPdf(merged).pages != expected) throw Failure("合并结果页数不符");
    savePdf(merged, batch.destination);
    for (int i = 0; i < prepared.size(); ++i) status(i, "已保存");
}
