#pragma once
#include "model.h"

using CapabilityReader = std::function<Capabilities(const QString &)>;
using Sender = std::function<int(const QString &, const QStringList &, const QStringList &,
                                 const QMap<QString, QString> &, int, bool, RunState &)>;
void dispatchJobs(const QStringList &paths, const Batch &batch, const Status &status,
                  const CapabilityReader &readCaps, const Sender &sendJob);
