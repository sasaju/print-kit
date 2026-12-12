#pragma once
#include <QWidget>
#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;

class SettingsPage final : public QWidget {
public:
    explicit SettingsPage(QWidget *parent = nullptr);

    void reload();
    void setWpsStatusText(const QString &text);

    bool closeToTray() const;
    int defaultOrder() const;
    QString defaultPdfPaper() const;

    std::function<void(bool)> onCloseToTrayChanged;
    std::function<void(int)> onDefaultOrderChanged;
    std::function<void(const QString &)> onDefaultPdfPaperChanged;
    std::function<void()> onWpsConfigChanged;

private:
    QComboBox *closeActionCombo;
    QComboBox *defaultOrderCombo;
    QComboBox *pdfPaperCombo;
    QLineEdit *wpsPathEdit;
    QLabel *wpsStatusLabel;
};
