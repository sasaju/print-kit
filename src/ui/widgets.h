#pragma once
#include <QComboBox>
#include <QDragEnterEvent>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QListView>
#include <QMimeData>
#include <QPainter>
#include <QSpinBox>
#include <QTreeWidget>
#include <QWheelEvent>
#include <functional>

namespace ui {

inline const QStringList &supportedExtensions() {
    static const QStringList exts = {
        "pdf", "doc", "docx", "wps", "wpt", "xls", "xlsx", "et", "ett", "ppt", "pptx", "dps", "dpt"
    };
    return exts;
}

inline QString supportedFileFilter() {
    return "支持的文件 (*.doc *.docx *.wps *.wpt *.xls *.xlsx *.et *.ett *.ppt *.pptx *.dps *.dpt *.pdf "
           "*.DOC *.DOCX *.WPS *.WPT *.XLS *.XLSX *.ET *.ETT *.PPT *.PPTX *.DPS *.DPT *.PDF);;所有文件 (*)";
}

inline const QVector<QPair<QString, QString>> &pdfPaperChoices() {
    static const QVector<QPair<QString, QString>> choices = {
        {"A4", "A4"},
        {"A3", "A3"},
        {"A5", "A5"},
        {"B4", "B4"},
        {"B5", "B5"},
        {"Letter", "Letter"},
        {"Legal", "Legal"}
    };
    return choices;
}

inline QLabel *makeLabel(const QString &text, const char *objectName) {
    auto *l = new QLabel(text);
    l->setObjectName(objectName);
    return l;
}

inline QFrame *makeCard(const char *objectName = "card") {
    auto *f = new QFrame;
    f->setObjectName(objectName);
    return f;
}

// Never change combo/spin values via mouse wheel; let parent scroll area scroll smoothly.
class NoWheelComboBox final : public QComboBox {
public:
    explicit NoWheelComboBox(QWidget *parent = nullptr) : QComboBox(parent) {
        setFocusPolicy(Qt::StrongFocus);
        auto *listView = new QListView(this);
        listView->setUniformItemSizes(true);
        listView->setSpacing(1);
        setView(listView);
    }
protected:
    void wheelEvent(QWheelEvent *e) override { e->ignore(); }
};

class NoWheelSpinBox final : public QSpinBox {
public:
    explicit NoWheelSpinBox(QWidget *parent = nullptr) : QSpinBox(parent) {
        setFocusPolicy(Qt::StrongFocus);
    }
protected:
    void wheelEvent(QWheelEvent *e) override { e->ignore(); }
};

// Single-line label that elides overflow text without stretching its container.
class ElidedLabel final : public QLabel {
public:
    explicit ElidedLabel(const QString &text = {}, QWidget *parent = nullptr) : QLabel(text, parent) {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setMinimumWidth(0);
    }
    QSize minimumSizeHint() const override {
        return QSize(0, fontMetrics().height());
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const QString elided = fontMetrics().elidedText(text(), Qt::ElideRight, width());
        p.setPen(palette().color(foregroundRole()));
        p.drawText(rect(), alignment() | Qt::AlignVCenter, elided);
    }
};

class FileQueue final : public QTreeWidget {
public:
    std::function<void(const QStringList &)> receive;
    FileQueue() {
        setColumnCount(4);
        setHeaderLabels({"文件", "页码", "特殊设置", "状态"});
        setRootIsDecorated(false);
        setSelectionMode(QAbstractItemView::ExtendedSelection);
        setDragDropMode(QAbstractItemView::InternalMove);
        setDefaultDropAction(Qt::MoveAction);
        setDropIndicatorShown(true);
        header()->setStretchLastSection(false);
        header()->setSectionResizeMode(0, QHeaderView::Stretch);
        header()->setSectionResizeMode(1, QHeaderView::Interactive);
        header()->setSectionResizeMode(2, QHeaderView::Interactive);
        header()->setSectionResizeMode(3, QHeaderView::Interactive);
        setColumnWidth(1, 74);
        setColumnWidth(2, 160);
        setColumnWidth(3, 108);
    }
protected:
    void dragEnterEvent(QDragEnterEvent *e) override {
        if (e->mimeData()->hasUrls()) e->acceptProposedAction();
        else QTreeWidget::dragEnterEvent(e);
    }
    void dragMoveEvent(QDragMoveEvent *e) override {
        if (e->mimeData()->hasUrls()) e->acceptProposedAction();
        else QTreeWidget::dragMoveEvent(e);
    }
    void dropEvent(QDropEvent *e) override {
        if (!e->mimeData()->hasUrls()) { QTreeWidget::dropEvent(e); return; }
        QStringList paths;
        for (const auto &u : e->mimeData()->urls()) if (u.isLocalFile()) paths << u.toLocalFile();
        receive(paths); e->acceptProposedAction();
    }
    void paintEvent(QPaintEvent *e) override {
        QTreeWidget::paintEvent(e);
        if (!topLevelItemCount()) {
            QPainter p(viewport());
            p.setPen(QColor("#606973"));
            p.drawText(viewport()->rect(), Qt::AlignCenter,
                       "拖入文件到此处\n支持 .doc / .docx / .xls / .xlsx / .ppt / .pptx / .wps / .et / .dps / .pdf");
        }
    }
};

} // namespace ui
