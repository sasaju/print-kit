#include "core/dispatch.h"
#include "core/history.h"
#include "core/singleinstance.h"
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QPdfWriter>
#include <QPainter>
#include <QFile>
#include <QDebug>
#include <QUuid>

#define CHECK(test) do { if (!(test)) throw Failure(QString("line %1: %2").arg(__LINE__).arg(#test)); } while (false)
static const Status quiet = [](int, const QString &) {};

static void dispatchTests() {
    Batch b;
    b.ticket.printer = "office";
    b.ticket.copies = 3;
    QStringList paths{"a", "b", "c"};
    for (const auto &p : paths) {
        Entry e;
        e.path = p;
        b.files << e;
    }
    auto &s = *b.state;
    s.submitted.fill(0, 3);
    s.jobs.resize(3);
    s.pages = {1, 3, 4};
    for (auto &e : b.files) e.options["Duplex"] = "DuplexNoTumble";
    CHECK(batchSummary(b).contains("24 页"));
    CHECK(batchSummary(b).contains("15 张"));
    for (auto &e : b.files) e.options.clear();

    Capabilities caps;
    caps.maxCopies = 2;
    QStringList trace;
    int failAt = 4;
    auto read = [&](const QString &p) {
        auto c = caps;
        c.rejecting = p == "paused";
        return c;
    };
    Sender send = [&](const QString &printer, const QStringList &files, const QStringList &,
                      const QMap<QString, QString> &, int n, bool multi, RunState &) {
        CHECK(multi == (files.size() > 1));
        if (trace.size() == failAt) throw Failure("offline");
        trace << printer + "/" + files.join("") + QString::number(n);
        return trace.size();
    };
    try { dispatchJobs(paths, b, quiet, read, send); CHECK(false); }
    catch (const Failure &e) { CHECK(QString::fromUtf8(e.what()) == "offline"); }
    CHECK(s.submitted == QVector<int>({2,1,1}));
    failAt = -1;
    dispatchJobs(paths, b, quiet, read, send);
    CHECK(trace.size() == 9);
    for (int i = 0; i < 9; ++i) CHECK(trace[i] == "office/" + paths[i%3] + "1");
    CHECK(s.jobs[0].size() == 3);
    trace.clear();
    caps.multiCollated = true;
    s.submitted.fill(0);
    dispatchJobs(paths, b, quiet, read, send);
    CHECK(trace == QStringList({"office/abc2","office/abc1"}));
    trace.clear();
    s.submitted.fill(0);
    b.files[2].printer = "paused";
    bool failed = false;
    try { dispatchJobs(paths, b, quiet, read, send); } catch (const Failure &) { failed = true; }
    CHECK(failed && trace.isEmpty());
    b.files[2].printer = "second";
    b.ticket.bySet = false;
    s.checkpoint = [&] { s.stop.store(true); };
    try { dispatchJobs(paths, b, quiet, read, send); } catch (const Failure &) {}
    CHECK(trace.size() == 1 && s.submitted[0] == 2);
    s.stop.store(false);
    s.checkpoint = {};
    dispatchJobs(paths, b, quiet, read, send);
    CHECK(trace == QStringList({"office/a2","office/a1","office/b2","office/b1","second/c2","second/c1"}));
}

static void fileTests() {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const auto input = dir.filePath("source.pdf");
    {
        QPdfWriter pdf(input);
        QPainter painter(&pdf);
        painter.drawRect(10,10,100,100);
        pdf.setPageOrientation(QPageLayout::Landscape);
        CHECK(pdf.newPage());
        painter.drawRect(10,10,200,100);
    }
    Batch batch;
    Entry e;
    e.path = input;
    e.paperSize = "A4";
    batch.files << e;
    batch.destination = dir.filePath("result.pdf");
    runBatch(batch, quiet);
    CHECK(batch.state->pages[0] == 2);
    const auto info = runTool("pdfinfo", {"-f","1","-l","2",batch.destination});
    CHECK(info.contains("595 x 842") && info.contains("842 x 595"));
    batch.files[0].range = "2";
    batch.files << e;
    runBatch(batch, quiet);
    CHECK(batch.state->pages == QVector<int>({1,2}));
    batch.files[0].range = "3";
    bool invalid = false;
    try { runBatch(batch, quiet); } catch (const Failure &) { invalid = true; }
    CHECK(invalid);
    batch.state->stop.store(true);
    bool stopped = false;
    try { runBatch(batch, quiet); } catch (const Failure &) { stopped = true; }
    CHECK(stopped && !activeBatches().load());

    HistoryRecord record;
    record.mode = "print";
    record.files.resize(2);
    record.files[0].path = input;
    batch.files[0].options["Duplex"] = "DuplexTumble";
    record.capture(batch);
    batch.state->submitted[0] = 1;
    batch.state->jobs[0] << "#7";
    record.finish(*batch.state, "interrupted");
    CHECK(record.partial() && HistoryStore::saveDraft(record));
    const auto restored = HistoryStore::draft();
    CHECK(restored.files.size() == 2 && restored.partial());
    CHECK(restored.files[0].jobs.contains("#7") && restored.files[0].size > 0);
    CHECK(restored.files[0].options == batch.files[0].options);
    bool saved = false;
    HistoryStore::append(record, &saved);
    CHECK(saved && HistoryStore::load().first().files.first().submitted == 1);
    CHECK(QFile::remove(HistoryStore::filePath()));
    CHECK(HistoryStore::saveDraft({}) && HistoryStore::draft().files.isEmpty());
}

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    app.setOrganizationName("print-kit-test");
    app.setApplicationName(QUuid::createUuid().toString());
    try {
        CHECK(SingleInstance::parseArguments({"print-kit","--open"}).action == "show");
        CHECK(SingleInstance::parseArguments({"print-kit","--open","doc.pdf"}).action == "quick-print");
        dispatchTests();
        fileTests();
        fprintf(stdout, "All core tests passed\n");
    } catch (const std::exception &e) {
        fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
