#pragma once
#include <QString>
#include <wpsrpcsdk.h>

using AllocateFn = BSTR (*)(const OLECHAR *);
using FreeFn = void (*)(BSTR);

bool isChildProcess(qint64 pid);
bool isDedicatedRpcProcess(qint64 pid);
void cleanupRpcProcess(qint64 pid);

int convertWord(IKRpcClient *rpc, AllocateFn alloc, FreeFn release,
                const QString &source, const QString &pdf, const QString &paperSize);
int convertExcel(IKRpcClient *rpc, AllocateFn alloc, FreeFn release,
                 const QString &source, const QString &pdf, const QString &paperSize);
int convertPpt(IKRpcClient *rpc, AllocateFn alloc, FreeFn release,
               const QString &source, const QString &pdf, const QString &paperSize);
