#pragma once
#include <QString>
#include <QVector>
#include <functional>

enum class WpsInstanceMode {
    PerFile,    // Spawn and exit WPS per document (lowest peak memory, full isolation)
    BatchReuse, // Reuse one WPS process per app type within a single batch (default, recommended)
    Resident    // Keep background WPS session alive across batches for fastest response
};

struct WpsConversionTask {
    int row = -1;
    QString source;
    QString pdf;
    QString paperSize;
};

struct ActiveWpsProcess {
    qint64 helperPid = 0;
    qint64 wpsPid = 0;
    QString mode;     // "wps", "et", "wpp"
    bool resident = false;
};

class IDocumentConverter {
public:
    virtual ~IDocumentConverter() = default;
    virtual void toPdf(const QString &source, const QString &pdf, const QString &paperSize = {}) = 0;
};

class WpsConverter final : public IDocumentConverter {
public:
    static QString description();
    static QString modeForSource(const QString &source);
    static WpsInstanceMode instanceMode();
    static QString instanceModeKey(WpsInstanceMode mode);
    static WpsInstanceMode instanceModeFromKey(const QString &key);
    static QVector<ActiveWpsProcess> activeProcesses();
    static void shutdownResident();

    void toPdf(const QString &source, const QString &pdf, const QString &paperSize = {}) override;
    void convertBatch(const QVector<WpsConversionTask> &tasks,
                      const std::function<void(int)> &onConverting);
};
