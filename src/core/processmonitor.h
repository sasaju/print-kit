#pragma once
#include <QElapsedTimer>
#include <QMap>
#include <QString>
#include <QVector>

struct ProcessInfo {
    qint64 pid = 0;
    qint64 ppid = 0;
    QString name;
    QString role;
    double cpuPercent = 0.0;
    double memoryMb = 0.0;
    bool removable = false; // True for WPS/ET/WPP helper or dedicated RPC backend
};

struct ProcessSnapshot {
    QVector<ProcessInfo> items;
    double totalCpuPercent = 0.0;
    double totalMemoryMb = 0.0;
};

class ProcessMonitor {
public:
    ProcessMonitor();
    ProcessSnapshot sample();

    // Cleanly stop resident WPS sessions and any lingering dedicated RPC WPS/ET/WPP processes.
    // Never touches user-opened interactive WPS windows.
    static int cleanupWpsProcesses();

private:
    QElapsedTimer wallTimer;
    bool hasPrevSample = false;
    QMap<qint64, quint64> prevCpuTicks;
};
