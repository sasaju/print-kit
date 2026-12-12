#pragma once
#include <QString>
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

int convertWord(IKRpcClient *rpc, AllocateFn alloc, FreeFn release,
                const QString &source, const QString &pdf, const QString &paperSize);
int convertExcel(IKRpcClient *rpc, AllocateFn alloc, FreeFn release,
                 const QString &source, const QString &pdf, const QString &paperSize);
int convertPpt(IKRpcClient *rpc, AllocateFn alloc, FreeFn release,
               const QString &source, const QString &pdf, const QString &paperSize);
