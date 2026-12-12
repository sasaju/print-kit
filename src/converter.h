#pragma once
#include <QString>
class IDocumentConverter {
public:
    virtual ~IDocumentConverter() = default;
    virtual void toPdf(const QString &source, const QString &pdf, const QString &paperSize = {}) = 0;
};
class WpsConverter final : public IDocumentConverter {
public:
    static QString description();
    void toPdf(const QString &source, const QString &pdf, const QString &paperSize = {}) override;
};
