#pragma once
#include "core/processmonitor.h"
#include <QDialog>

class QLabel;
class QPushButton;
class QTimer;
class QTreeWidget;

class ProcessMonitorDialog final : public QDialog {
public:
    explicit ProcessMonitorDialog(QWidget *parent = nullptr);

private:
    void refreshNow();

    ProcessMonitor monitor;
    QTimer *timer = nullptr;
    QLabel *countValue = nullptr;
    QLabel *cpuValue = nullptr;
    QLabel *memValue = nullptr;
    QLabel *statusLabel = nullptr;
    QTreeWidget *tree = nullptr;
    QPushButton *cleanupBtn = nullptr;
};
