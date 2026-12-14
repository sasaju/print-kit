#include "core/processmonitor.h"
#include "core/converter.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <algorithm>

#ifdef Q_OS_LINUX
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#elif defined(Q_OS_WIN)
#include <windows.h>
#include <psapi.h>
#endif

namespace {
#ifdef Q_OS_LINUX
QString appRoleName(const QString &mode, bool resident) {
    QString base = mode == "et" ? "WPS 表格" : (mode == "wpp" ? "WPS 演示" : "WPS 文字");
    return resident ? (base + "（常驻）") : (base + "（转换中）");
}

struct RawProc {
    qint64 pid = 0;
    qint64 ppid = 0;
    uid_t uid = 0;
    QString comm;
    QByteArray cmdline;
    quint64 cpuTicks = 0;
    double memoryMb = 0.0;
};

bool readProcInfo(qint64 pid, RawProc &out, double pageSizeMb) {
    const QString procDir = QString("/proc/%1").arg(pid);
    struct stat st = {};
    if (::stat(procDir.toLatin1().constData(), &st) != 0) return false;
    out.pid = pid;
    out.uid = st.st_uid;

    QFile statFile(procDir + "/stat");
    if (!statFile.open(QIODevice::ReadOnly)) return false;
    const QByteArray statRaw = statFile.readAll();
    const int lp = statRaw.indexOf('(');
    const int rp = statRaw.lastIndexOf(')');
    if (lp < 0 || rp <= lp) return false;
    out.comm = QString::fromUtf8(statRaw.mid(lp + 1, rp - lp - 1));

    const auto fields = statRaw.mid(rp + 2).split(' ');
    // After ')': 0=state, 1=ppid, ..., 11=utime, 12=stime, ..., 21=rss
    if (fields.size() <= 21) return false;
    out.ppid = fields.at(1).toLongLong();
    const quint64 utime = fields.at(11).toULongLong();
    const quint64 stime = fields.at(12).toULongLong();
    out.cpuTicks = utime + stime;
    const qint64 rssPages = fields.at(21).toLongLong();
    out.memoryMb = rssPages > 0 ? (static_cast<double>(rssPages) * pageSizeMb) : 0.0;

    QFile cmdFile(procDir + "/cmdline");
    if (cmdFile.open(QIODevice::ReadOnly))
        out.cmdline = cmdFile.readAll();
    return true;
}

bool isDedicatedWpsCmdline(const QByteArray &raw) {
    if (raw.isEmpty()) return false;
    return raw.contains("-rpcserverport=") ||
           (raw.contains("-shield") && raw.contains("-multiply")) ||
           raw.contains("-automation");
}

QString guessRoleFromProc(const RawProc &p, qint64 selfPid,
                          const QMap<qint64, QString> &knownRoles) {
    if (p.pid == selfPid) return "主程序";
    if (knownRoles.contains(p.pid)) return knownRoles.value(p.pid);
    if (p.comm == "print-kit-wps") return "WPS 转换助手";
    if (p.comm == "wps") return "WPS 文字（后台 RPC）";
    if (p.comm == "et") return "WPS 表格（后台 RPC）";
    if (p.comm == "wpp") return "WPS 演示（后台 RPC）";
    if (p.comm == "pdftocairo" || p.comm == "pdfunite" || p.comm == "pdfinfo") return "PDF 处理";
    if (p.comm.contains("wps") || p.comm.contains("cef")) return "WPS 关联子进程";
    return "关联子进程";
}
#endif
} // namespace

ProcessMonitor::ProcessMonitor() {
    wallTimer.start();
}

ProcessSnapshot ProcessMonitor::sample() {
    ProcessSnapshot snap;
    const qint64 elapsedMs = wallTimer.restart();
    const double dtSec = elapsedMs > 0 ? (static_cast<double>(elapsedMs) / 1000.0) : 0.0;

#ifdef Q_OS_LINUX
    const qint64 selfPid = QCoreApplication::applicationPid();
    const uid_t myUid = ::geteuid();
    const double pageSizeMb = static_cast<double>(::sysconf(_SC_PAGESIZE)) / (1024.0 * 1024.0);
    const double clkTck = static_cast<double>(::sysconf(_SC_CLK_TCK));

    // Scan /proc once to collect all processes owned by current user.
    QMap<qint64, RawProc> allProcs;
    const QStringList entries = QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &name : entries) {
        bool ok = false;
        const qint64 pid = name.toLongLong(&ok);
        if (!ok || pid <= 0) continue;
        RawProc rp;
        if (!readProcInfo(pid, rp, pageSizeMb)) continue;
        if (rp.uid != myUid) continue;
        allProcs.insert(pid, rp);
    }

    // Build set of relevant root PIDs: self + registered active WPS sessions + dedicated RPC WPS instances.
    QSet<qint64> rootPids;
    rootPids.insert(selfPid);

    QMap<qint64, QString> knownRoles;
    QSet<qint64> removablePids;
    for (const auto &act : WpsConverter::activeProcesses()) {
        if (act.helperPid > 1) {
            rootPids.insert(act.helperPid);
            knownRoles.insert(act.helperPid, act.resident ? "WPS 会话助手（常驻）" : "WPS 会话助手");
            removablePids.insert(act.helperPid);
        }
        if (act.wpsPid > 1) {
            rootPids.insert(act.wpsPid);
            knownRoles.insert(act.wpsPid, appRoleName(act.mode, act.resident));
            removablePids.insert(act.wpsPid);
        }
    }
    for (auto it = allProcs.cbegin(); it != allProcs.cend(); ++it) {
        const RawProc &rp = it.value();
        if (isDedicatedWpsCmdline(rp.cmdline)) {
            rootPids.insert(rp.pid);
            removablePids.insert(rp.pid);
        }
    }

    // Include all descendants of any root PID.
    QSet<qint64> selected = rootPids;
    bool expanded = true;
    while (expanded) {
        expanded = false;
        for (auto it = allProcs.cbegin(); it != allProcs.cend(); ++it) {
            const RawProc &rp = it.value();
            if (!selected.contains(rp.pid) && selected.contains(rp.ppid)) {
                selected.insert(rp.pid);
                if (removablePids.contains(rp.ppid)) removablePids.insert(rp.pid);
                expanded = true;
            }
        }
    }

    QMap<qint64, quint64> nextTicks;
    for (qint64 pid : selected) {
        if (!allProcs.contains(pid)) continue;
        const RawProc &rp = allProcs.value(pid);
        nextTicks.insert(pid, rp.cpuTicks);

        double cpu = 0.0;
        if (hasPrevSample && dtSec > 0.05 && clkTck > 0.0 && prevCpuTicks.contains(pid)) {
            const quint64 prev = prevCpuTicks.value(pid);
            if (rp.cpuTicks >= prev)
                cpu = 100.0 * static_cast<double>(rp.cpuTicks - prev) / (dtSec * clkTck);
        }

        ProcessInfo info;
        info.pid = rp.pid;
        info.ppid = rp.ppid;
        info.name = rp.comm;
        info.role = guessRoleFromProc(rp, selfPid, knownRoles);
        info.cpuPercent = cpu;
        info.memoryMb = rp.memoryMb;
        info.removable = (rp.pid != selfPid) && removablePids.contains(rp.pid);
        snap.items.append(info);
        snap.totalCpuPercent += info.cpuPercent;
        snap.totalMemoryMb += info.memoryMb;
    }

    std::sort(snap.items.begin(), snap.items.end(), [selfPid](const ProcessInfo &a, const ProcessInfo &b) {
        if (a.pid == selfPid) return true;
        if (b.pid == selfPid) return false;
        if (a.memoryMb != b.memoryMb) return a.memoryMb > b.memoryMb;
        return a.pid < b.pid;
    });

    prevCpuTicks = nextTicks;
    hasPrevSample = true;

#elif defined(Q_OS_WIN)
    const qint64 selfPid = QCoreApplication::applicationPid();
    HANDLE hProc = GetCurrentProcess();
    PROCESS_MEMORY_COUNTERS pmc = {};
    double memMb = 0.0;
    if (GetProcessMemoryInfo(hProc, &pmc, sizeof(pmc)))
        memMb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);

    FILETIME ftCreate = {}, ftExit = {}, ftKernel = {}, ftUser = {};
    quint64 ticks = 0;
    if (GetProcessTimes(hProc, &ftCreate, &ftExit, &ftKernel, &ftUser)) {
        ULARGE_INTEGER k, u;
        k.LowPart = ftKernel.dwLowDateTime; k.HighPart = ftKernel.dwHighDateTime;
        u.LowPart = ftUser.dwLowDateTime;   u.HighPart = ftUser.dwHighDateTime;
        ticks = k.QuadPart + u.QuadPart; // 100-ns units
    }
    double cpu = 0.0;
    if (hasPrevSample && dtSec > 0.05 && prevCpuTicks.contains(selfPid)) {
        const quint64 prev = prevCpuTicks.value(selfPid);
        if (ticks >= prev)
            cpu = 100.0 * (static_cast<double>(ticks - prev) / 10000000.0) / dtSec;
    }
    prevCpuTicks.insert(selfPid, ticks);
    hasPrevSample = true;

    ProcessInfo selfInfo;
    selfInfo.pid = selfPid;
    selfInfo.name = QFileInfo(QCoreApplication::applicationFilePath()).fileName();
    selfInfo.role = "主程序";
    selfInfo.cpuPercent = cpu;
    selfInfo.memoryMb = memMb;
    selfInfo.removable = false;
    snap.items.append(selfInfo);
    snap.totalCpuPercent = cpu;
    snap.totalMemoryMb = memMb;
#endif

    return snap;
}

int ProcessMonitor::cleanupWpsProcesses() {
    WpsConverter::shutdownResident();
    int cleaned = 0;
#ifdef Q_OS_LINUX
    const uid_t myUid = ::geteuid();
    const double pageSizeMb = static_cast<double>(::sysconf(_SC_PAGESIZE)) / (1024.0 * 1024.0);
    QVector<pid_t> targets;
    const QStringList entries = QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &name : entries) {
        bool ok = false;
        const qint64 pid = name.toLongLong(&ok);
        if (!ok || pid <= 1) continue;
        RawProc rp;
        if (!readProcInfo(pid, rp, pageSizeMb)) continue;
        if (rp.uid != myUid) continue;
        if (isDedicatedWpsCmdline(rp.cmdline))
            targets.append(static_cast<pid_t>(pid));
    }
    for (pid_t p : targets) {
        if (kill(p, SIGTERM) == 0) ++cleaned;
    }
    if (!targets.isEmpty()) {
        for (int i = 0; i < 12; ++i) {
            bool anyAlive = false;
            for (pid_t p : targets)
                if (kill(p, 0) == 0) { anyAlive = true; break; }
            if (!anyAlive) break;
            usleep(100000);
        }
        for (pid_t p : targets) {
            if (kill(p, 0) == 0) kill(p, SIGKILL);
        }
    }
#endif
    return cleaned;
}
