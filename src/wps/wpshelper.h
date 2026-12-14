#pragma once
#include <QString>
#include <memory>
#ifndef __INCLUDE_WPSRPCSDK_STDAFX_H__
#include <pre_stddef.h>
#include <kfc/guid.h>
#ifndef __KFC_BASIC_INT_H__
#include <int.h>
#endif
#include <typedef.h>
#include <guiddef.h>
#include <objbase.h>
#include <strapi/strapi.h>
#include <comdef.h>
#include <wpsrpcsdk.h>
#endif

using AllocateFn = BSTR (*)(const OLECHAR *);
using FreeFn = void (*)(BSTR);

bool isChildProcess(qint64 pid);
bool isDedicatedRpcProcess(qint64 pid);
void cleanupRpcProcess(qint64 pid);

class OfficeSession {
public:
    virtual ~OfficeSession() = default;
    virtual int start(QString &error) = 0;
    virtual bool convert(const QString &sourcePath, const QString &pdfPath,
                         const QString &paperSize, QString &error) = 0;
    virtual void shutdown() = 0;
    virtual bool isAlive() const = 0;
    virtual qint64 backendPid() const = 0;
};

std::unique_ptr<OfficeSession> createWordSession(IKRpcClient *rpc, AllocateFn alloc, FreeFn release);
std::unique_ptr<OfficeSession> createExcelSession(IKRpcClient *rpc, AllocateFn alloc, FreeFn release);
std::unique_ptr<OfficeSession> createPptSession(IKRpcClient *rpc, AllocateFn alloc, FreeFn release);
