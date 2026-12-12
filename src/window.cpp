#include "window.h"
#include "converter.h"
#include <QApplication>
#include <QTreeWidget>
#include <QHeaderView>
#include <QDragEnterEvent>
#include <QWheelEvent>
#include <QMimeData>
#include <QPainter>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QScrollArea>
#include <QSpinBox>
#include <QComboBox>
#include <QMessageBox>
#include <QProgressBar>
#include <QStatusBar>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QProcess>
#include <QtConcurrentRun>

namespace {
constexpr const char *kMergePdfPrinter = "__PRINT_KIT_MERGE_PDF__";
constexpr const char *kMixedSentinel = "__PRINT_KIT_MIXED__";
constexpr const char *kPdfOrigSentinel = "__PRINT_KIT_ORIG__";

enum ItemRole {
    RolePath = Qt::UserRole,
    RolePrinter = Qt::UserRole + 1,
    RoleMedia = Qt::UserRole + 2,
    RoleColor = Qt::UserRole + 3,
    RoleSides = Qt::UserRole + 4,
    RolePdfPaper = Qt::UserRole + 5
};

const QVector<QPair<QString, QString>> kPdfPaperChoices = {
    {"A4", "A4"},
    {"A3", "A3"},
    {"A5", "A5"},
    {"B4", "B4"},
    {"B5", "B5"},
    {"Letter", "Letter"},
    {"Legal", "Legal"}
};

QString pdfPaperLabel(const QString &value) {
    if (value == kPdfOrigSentinel) return "原文档大小";
    for (const auto &ch : kPdfPaperChoices)
        if (ch.first == value) return ch.second;
    return value;
}

int roleKeyToItemRole(const QString &role) {
    if (role == "media") return RoleMedia;
    if (role == "color") return RoleColor;
    if (role == "sides") return RoleSides;
    return RolePath;
}

const Option *findOptionByRole(const Capabilities &caps, const QString &role) {
    for (const auto &o : caps.options)
        if (o.role == role) return &o;
    return nullptr;
}

QString choiceLabel(const Option &o, const QString &value) {
    for (const auto &ch : o.choices)
        if (ch.first == value) return ch.second;
    return {};
}

// Never change combo/spin values via mouse wheel; let parent scroll area scroll smoothly.
class NoWheelComboBox final : public QComboBox {
public:
    explicit NoWheelComboBox(QWidget *parent = nullptr) : QComboBox(parent) {
        setFocusPolicy(Qt::StrongFocus);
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

// Single-line label that elides overflow text without stretching its container, with full tooltip.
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
            p.drawText(viewport()->rect(), Qt::AlignCenter, "拖入 Word、Excel、PPT 或 PDF 文件");
        }
    }
};

QLabel *label(const QString &s, const char *name) {
    auto l = new QLabel(s); l->setObjectName(name); return l;
}
QFrame *card(const char *name = "card") {
    auto f = new QFrame; f->setObjectName(name); return f;
}
void emptyLayout(QLayout *layout) {
    while (auto it = layout->takeAt(0)) { delete it->widget(); delete it; }
}
template<class Fn, class Done>
void load(QObject *owner, Fn fn, Done done) {
    using T = decltype(fn());
    auto w = new QFutureWatcher<T>(owner);
    QObject::connect(w, &QFutureWatcher<T>::finished, owner, [w, done] {
        done(w->result()); w->deleteLater();
    });
    w->setFuture(QtConcurrent::run(fn));
}
}

Window::Window() {
    setWindowTitle("打印清单");
    resize(1100, 710);
    auto canvas = new QWidget; canvas->setObjectName("canvas"); setCentralWidget(canvas);
    auto outer = new QVBoxLayout(canvas); outer->setContentsMargins(20, 16, 20, 18); outer->setSpacing(12);
    outer->addWidget(label("打印清单", "heading"));
    auto columns = new QHBoxLayout; columns->setSpacing(14); outer->addLayout(columns, 1);

    // Left card: file queue + per-file/batch override controls
    auto left = card(); columns->addWidget(left, 3);
    auto list = new QVBoxLayout(left); list->setContentsMargins(15, 15, 15, 15); list->setSpacing(10);
    auto title = new QHBoxLayout; list->addLayout(title);
    title->addWidget(label("文件队列", "section")); title->addStretch();
    count = label("0 个文件", "muted"); title->addWidget(count);
    auto tools = new QHBoxLayout; list->addLayout(tools);
    add = new QPushButton("添加文件"); remove = new QPushButton("移除"); clear = new QPushButton("清空");
    tools->addWidget(add); tools->addStretch(); tools->addWidget(remove); tools->addWidget(clear);
    auto fileQueue = new FileQueue; queue = fileQueue;
    fileQueue->receive = [this](const QStringList &paths) { addFiles(paths); };
    list->addWidget(queue, 1);

    auto overrideBox = card("subcard");
    auto overrideLayout = new QVBoxLayout(overrideBox);
    overrideLayout->setContentsMargins(12, 10, 12, 10);
    overrideLayout->setSpacing(8);

    auto selHeader = new QHBoxLayout; selHeader->setSpacing(8);
    selectionHint = new ElidedLabel("未选中文件（支持 Ctrl / Shift 多选批量设置）");
    selectionHint->setObjectName("muted");
    resetOverrides = new QPushButton("恢复默认");
    resetOverrides->setObjectName("subtle");
    selHeader->addWidget(selectionHint, 1);
    selHeader->addWidget(resetOverrides, 0);
    overrideLayout->addLayout(selHeader);

    auto pageRow = new QHBoxLayout; pageRow->setSpacing(8);
    pageRow->addWidget(new QLabel("页码"));
    range = new QLineEdit; range->setPlaceholderText("全部页，或输入 1-3,5");
    pageRow->addWidget(range, 1);
    overrideLayout->addLayout(pageRow);

    overrideRow = new QWidget;
    auto fieldsRow = new QHBoxLayout(overrideRow);
    fieldsRow->setContentsMargins(0, 0, 0, 0);
    fieldsRow->setSpacing(8);
    auto makeField = [&](const QString &titleText, QComboBox *&combo, QLabel **outLabel = nullptr) {
        auto box = new QWidget;
        auto v = new QVBoxLayout(box);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(4);
        auto lbl = label(titleText, "fieldLabel");
        if (outLabel) *outLabel = lbl;
        combo = new NoWheelComboBox;
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(5);
        v->addWidget(lbl);
        v->addWidget(combo);
        return box;
    };
    itemPrinterCol = makeField("打印机", itemPrinter);
    auto itemMediaCol = makeField("纸张", itemMedia, &itemMediaLabel);
    itemColorCol = makeField("色彩", itemColor);
    itemSidesCol = makeField("单双面", itemSides);
    fieldsRow->addWidget(itemPrinterCol, 2);
    fieldsRow->addWidget(itemMediaCol, 1);
    fieldsRow->addWidget(itemColorCol, 1);
    fieldsRow->addWidget(itemSidesCol, 1);
    overrideLayout->addWidget(overrideRow);
    list->addWidget(overrideBox);

    connect(range, &QLineEdit::textEdited, this, [this](const QString &s) {
        if (queue->selectedItems().size() == 1) {
            auto item = queue->selectedItems().first();
            item->setData(1, Qt::UserRole, s);
            updateItemSummary(item);
            updateActions();
        }
    });
    connect(itemPrinter, QOverload<int>::of(&QComboBox::activated), this, [this](int) { applySelectionPrinter(); });
    connect(itemMedia, QOverload<int>::of(&QComboBox::activated), this, [this](int) { applySelectionRoleOverride("media", itemMedia); });
    connect(itemColor, QOverload<int>::of(&QComboBox::activated), this, [this](int) { applySelectionRoleOverride("color", itemColor); });
    connect(itemSides, QOverload<int>::of(&QComboBox::activated), this, [this](int) { applySelectionRoleOverride("sides", itemSides); });
    connect(resetOverrides, &QPushButton::clicked, this, [this] { resetSelectionOverrides(); });
    connect(queue, &QTreeWidget::itemSelectionChanged, this, [this] { syncSelectionControls(); updateActions(); });
    connect(add, &QPushButton::clicked, this, [this] {
        addFiles(QFileDialog::getOpenFileNames(this,
            "添加文件", {},
            "办公文档和 PDF (*.doc *.docx *.wps *.wpt *.xls *.xlsx *.et *.ett *.ppt *.pptx *.dps *.dpt *.pdf *.DOC *.DOCX *.WPS *.WPT *.XLS *.XLSX *.ET *.ETT *.PPT *.PPTX *.DPS *.DPT *.PDF);;所有文件 (*)"));
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        qDeleteAll(queue->selectedItems()); syncSelectionControls(); updateActions();
    });
    connect(clear, &QPushButton::clicked, this, [this] {
        queue->clear(); syncSelectionControls(); updateActions();
    });

    // Right card: default print settings + single primary action button
    auto right = card(); right->setMinimumWidth(295); columns->addWidget(right, 2);
    auto panel = new QVBoxLayout(right); panel->setContentsMargins(15, 15, 15, 15); panel->setSpacing(10);
    panel->addWidget(label("打印设置", "section"));
    auto scroll = new QScrollArea; scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame);
    scroll->setObjectName("settingsScroll");
    settings = new QWidget; settings->setObjectName("settingsPanel"); scroll->setWidget(settings); panel->addWidget(scroll, 1);
    auto controlsLayout = new QVBoxLayout(settings); controlsLayout->setContentsMargins(1, 4, 3, 5); controlsLayout->setSpacing(8);
    auto printerRow = new QHBoxLayout; devices = new NoWheelComboBox; refresh = new QPushButton("刷新");
    devices->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    devices->setMinimumContentsLength(10);
    printerRow->addWidget(devices, 1); printerRow->addWidget(refresh);
    controlsLayout->addWidget(new QLabel("默认打印机")); controlsLayout->addLayout(printerRow);

    pdfOptionsBox = new QWidget;
    auto pdfForm = new QFormLayout(pdfOptionsBox);
    pdfForm->setContentsMargins(0, 2, 0, 0);
    pdfPaperSize = new NoWheelComboBox;
    pdfPaperSize->addItem("原文档大小", "");
    for (const auto &ch : kPdfPaperChoices) pdfPaperSize->addItem(ch.second, ch.first);
    pdfForm->addRow("页面大小", pdfPaperSize);
    controlsLayout->addWidget(pdfOptionsBox);
    pdfOptionsBox->hide();

    printControlsBox = new QWidget;
    auto printBoxLayout = new QVBoxLayout(printControlsBox);
    printBoxLayout->setContentsMargins(0, 2, 0, 0); printBoxLayout->setSpacing(8);
    auto base = new QFormLayout; base->setContentsMargins(0, 0, 0, 0); printBoxLayout->addLayout(base);
    copies = new NoWheelSpinBox; copies->setRange(1, 999); base->addRow("份数", copies);
    order = new NoWheelComboBox; order->addItems({"按整套", "按文件"}); base->addRow("打印顺序", order);
    optionBox = new QWidget; new QFormLayout(optionBox); optionBox->layout()->setContentsMargins(0, 0, 0, 0);
    printBoxLayout->addWidget(optionBox);
    advanced = new QPushButton("驱动高级选项"); advanced->setCheckable(true);
    printBoxLayout->addWidget(advanced);
    advancedBox = new QWidget; new QFormLayout(advancedBox); advancedBox->layout()->setContentsMargins(0, 0, 0, 0);
    printBoxLayout->addWidget(advancedBox); advancedBox->hide(); advanced->hide();
    connect(advanced, &QPushButton::toggled, advancedBox, &QWidget::setVisible);
    controlsLayout->addWidget(printControlsBox);

    notice = label("", "notice"); notice->setWordWrap(true); controlsLayout->addWidget(notice);
    controlsLayout->addStretch();

    actionButton = new QPushButton("开始打印"); actionButton->setObjectName("primary");
    panel->addWidget(actionButton);
    connect(actionButton, &QPushButton::clicked, this, [this] { start(); });
    connect(refresh, &QPushButton::clicked, this, [this] { refreshPrinters(); });
    connect(devices, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { loadDefaultPrinterOptions(); });
    connect(pdfPaperSize, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        refreshQueueSummaries(); updateActions();
    });
    connect(copies, QOverload<int>::of(&QSpinBox::valueChanged), this, [this] { updateActions(); });
    connect(order, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { updateActions(); });

    rpcState = label(WpsConverter::description(), "muted"); statusBar()->addPermanentWidget(rpcState);
#ifdef Q_OS_LINUX
    load(this, [] {
        QProcess p;
        p.start("dpkg-query", {"-W", "-f=${db:Status-Abbrev} ${Version}\\n", "wps-office",
                               "cn.wps.wps-office-pro", "cn.wps.wps-office"});
        if (!p.waitForFinished(3000)) return QString();
        for (const QString &line : QString::fromUtf8(p.readAllStandardOutput()).split('\n'))
            if (line.startsWith("ii ")) return line.mid(3).trimmed();
        return QString();
    }, [this](const QString &version) {
        if (!version.isEmpty()) rpcState->setText("WPS " + version + " · " + WpsConverter::description());
    });
#endif
    progress = new QProgressBar; progress->setMaximumWidth(110); progress->setTextVisible(false);
    progress->setFixedHeight(5); statusBar()->addPermanentWidget(progress); progress->hide();

    tray = new QSystemTrayIcon(windowIcon(), this);
    auto menu = new QMenu(this); menu->addAction("显示主窗口", this, [this] { showWindow(); });
    menu->addAction("退出", this, [this] { requestExit(); });
    tray->setContextMenu(menu); tray->setToolTip("打印清单");
    connect(tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) showWindow();
    });
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        qApp->setQuitOnLastWindowClosed(false);
        tray->show();
    }
    connect(&work, &QFutureWatcher<QString>::finished, this, [this] {
        busy = false; progress->hide(); syncSelectionControls(); updateActions();
        const QString error = work.result();
        const QString summary = error.isEmpty() ? "本批任务已处理" : "任务中止：" + error;
        statusBar()->showMessage(summary);
        if (!error.isEmpty()) {
            if (isVisible()) QMessageBox::warning(this, "任务中止", error);
            else tray->showMessage("打印清单", summary, QSystemTrayIcon::Warning);
        }
        if (exiting) qApp->quit();
    });
    syncSelectionControls(); updateActions(); refreshPrinters();
}

bool Window::isMergePdfMode() const {
    return devices->currentData().toString() == kMergePdfPrinter;
}

QString Window::defaultPrinter() const {
    const QString d = devices->currentData().toString();
    return d == kMergePdfPrinter ? QString() : d;
}

QString Window::effectivePrinter(const QTreeWidgetItem *item) const {
    const QString overridePrinter = item->data(0, RolePrinter).toString();
    return overridePrinter.isEmpty() ? defaultPrinter() : overridePrinter;
}

QString Window::effectivePdfPaper(const QTreeWidgetItem *item) const {
    const QString ov = item->data(0, RolePdfPaper).toString();
    if (ov == kPdfOrigSentinel) return {};
    if (!ov.isEmpty()) return ov;
    return pdfPaperSize->currentData().toString();
}

QMap<QString, QString> Window::defaultOptionsFor(const QString &printerName) const {
    QMap<QString, QString> result;
    if (!capsCache.contains(printerName)) return result;
    const Capabilities &caps = capsCache.value(printerName);
    const auto saved = printerDefaults.value(printerName);
    for (const auto &o : caps.options) {
        QString val = o.selected;
        if (saved.contains(o.key) && !choiceLabel(o, saved.value(o.key)).isEmpty())
            val = saved.value(o.key);
        result.insert(o.key, val);
    }
    return result;
}

QMap<QString, QString> Window::resolvedOptionsFor(const QTreeWidgetItem *item) const {
    const QString p = effectivePrinter(item);
    QMap<QString, QString> opts = defaultOptionsFor(p);
    if (!capsCache.contains(p)) return opts;
    const Capabilities &caps = capsCache.value(p);
    for (const QString &role : QStringList({"media", "color", "sides"})) {
        const QString ov = item->data(0, roleKeyToItemRole(role)).toString();
        if (ov.isEmpty()) continue;
        if (const Option *opt = findOptionByRole(caps, role))
            opts.insert(opt->key, ov);
    }
    return opts;
}

QString Window::validateItem(const QTreeWidgetItem *item) const {
    if (isMergePdfMode()) return {};
    const QString p = effectivePrinter(item);
    if (p.isEmpty()) return "未选择打印机";
    if (!physicalPrinters.contains(p)) return QString("打印机不可用：%1").arg(p);
    if (capsErrors.contains(p)) return capsErrors.value(p);
    if (!capsCache.contains(p)) return {}; // still loading
    const Capabilities &caps = capsCache.value(p);
    for (const QString &role : QStringList({"media", "color", "sides"})) {
        const QString ov = item->data(0, roleKeyToItemRole(role)).toString();
        if (ov.isEmpty()) continue;
        const Option *opt = findOptionByRole(caps, role);
        if (!opt || choiceLabel(*opt, ov).isEmpty()) {
            const QString roleName = role == "media" ? "纸张" : (role == "color" ? "色彩" : "单双面");
            return QString("%1 不支持%2设置（%3）").arg(p, roleName, ov);
        }
    }
    return {};
}

void Window::addFiles(const QStringList &paths) {
    if (busy) return;
    static const QStringList kSupported = {
        "pdf", "doc", "docx", "wps", "wpt", "xls", "xlsx", "et", "ett", "ppt", "pptx", "dps", "dpt"
    };
    QStringList skipped;
    for (const auto &path : paths) {
        QFileInfo f(path);
        const QString ext = f.suffix().toLower();
        if (!f.isFile() || !kSupported.contains(ext)) {
            skipped << (ext == "ofd" ? f.fileName() + "：请先在数科 OFD 中另存为 PDF，确认印章后再添加。" :
                                       f.fileName() + "：不支持此文件");
            continue;
        }
        auto item = new QTreeWidgetItem(queue, {f.fileName(), "全部", "默认", "待处理"});
        item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled);
        item->setData(0, RolePath, f.absoluteFilePath());
        item->setToolTip(0, f.absoluteFilePath());
        updateItemSummary(item);
    }
    syncSelectionControls();
    updateActions();
    if (!skipped.isEmpty()) QMessageBox::information(this, "部分文件未添加", skipped.join("\n"));
}

void Window::refreshPrinters() {
    const QString old = devices->currentData().toString();
    const int gen = ++refreshGen;
    capsCache.clear(); capsErrors.clear(); capsLoading.clear();
    refresh->setEnabled(false); devices->setEnabled(false);
    notice->setText("正在查找打印机…"); updateActions();
    load(this, [] { return printers(); }, [this, old, gen](QVector<Printer> found) {
        if (gen != refreshGen) return;
        physicalPrinters.clear();
        devices->blockSignals(true); devices->clear();
        int selected = -1;
        for (const auto &p : found) {
            physicalPrinters << p.name;
            devices->addItem(p.name, p.name);
            if ((old.isEmpty() && p.isDefault) || p.name == old) selected = devices->count() - 1;
        }
        devices->addItem("合并另存为 PDF", kMergePdfPrinter);
        if (old == kMergePdfPrinter || found.isEmpty()) {
            selected = devices->count() - 1;
        } else if (selected < 0) {
            selected = 0;
        }
        devices->setCurrentIndex(selected);
        devices->blockSignals(false);
        refresh->setEnabled(true); devices->setEnabled(true);
        for (int i = 0; i < queue->topLevelItemCount(); ++i) {
            const QString p = queue->topLevelItem(i)->data(0, RolePrinter).toString();
            if (!p.isEmpty() && physicalPrinters.contains(p)) ensureCapabilities(p);
        }
        loadDefaultPrinterOptions();
    });
}

void Window::ensureCapabilities(const QString &printerName) {
    if (printerName.isEmpty() || printerName == kMergePdfPrinter) return;
    if (capsCache.contains(printerName) || capsErrors.contains(printerName) || capsLoading.contains(printerName))
        return;
    capsLoading.insert(printerName);
    const int gen = refreshGen;
    load(this, [printerName] {
        try { return qMakePair(capabilities(printerName), QString()); }
        catch (const std::exception &e) { return qMakePair(Capabilities(), QString::fromUtf8(e.what())); }
    }, [this, printerName, gen](QPair<Capabilities, QString> result) {
        if (gen != refreshGen) return;
        capsLoading.remove(printerName);
        if (result.second.isEmpty()) capsCache.insert(printerName, result.first);
        else capsErrors.insert(printerName, result.second);
        if (printerName == defaultPrinter()) rebuildOptionControls(printerName);
        refreshQueueSummaries();
        syncSelectionControls();
        updateActions();
    });
}

void Window::rebuildOptionControls(const QString &printerName) {
    controls.clear();
    emptyLayout(optionBox->layout());
    emptyLayout(advancedBox->layout());
    advanced->setChecked(false);
    advanced->hide();
    if (!capsCache.contains(printerName)) return;
    const Capabilities &caps = capsCache.value(printerName);
    const auto saved = defaultOptionsFor(printerName);
    for (const auto &o : caps.options) {
        auto combo = new NoWheelComboBox;
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(6);
        for (const auto &v : o.choices) combo->addItem(v.second, v.first);
        const QString selectedVal = saved.value(o.key, o.selected);
        combo->setCurrentIndex(qMax(0, combo->findData(selectedVal)));
        auto box = o.advanced ? advancedBox : optionBox;
        static_cast<QFormLayout *>(box->layout())->addRow(o.label, combo);
        controls.insert(o.key, combo);
        if (o.advanced) advanced->show();
        const QString key = o.key;
        connect(combo, QOverload<int>::of(&QComboBox::activated), this, [this, printerName, key, combo](int) {
            printerDefaults[printerName].insert(key, combo->currentData().toString());
            refreshQueueSummaries();
            updateActions();
        });
    }
}

void Window::loadDefaultPrinterOptions() {
    controls.clear();
    emptyLayout(optionBox->layout());
    emptyLayout(advancedBox->layout());
    advanced->setChecked(false);
    advanced->hide();
    const bool mergeMode = isMergePdfMode();
    printControlsBox->setVisible(!mergeMode);
    pdfOptionsBox->setVisible(mergeMode);

    // In Merge PDF mode, keep per-file page size visible and collapse physical-printer-only columns.
    itemPrinterCol->setVisible(!mergeMode);
    itemColorCol->setVisible(!mergeMode);
    itemSidesCol->setVisible(!mergeMode);
    itemMediaLabel->setText(mergeMode ? "页面大小" : "纸张");

    if (!mergeMode) {
        const QString name = defaultPrinter();
        if (!name.isEmpty()) {
            if (capsCache.contains(name)) rebuildOptionControls(name);
            else ensureCapabilities(name);
        }
    }
    refreshQueueSummaries();
    syncSelectionControls();
    updateActions();
}

void Window::updateItemSummary(QTreeWidgetItem *item) {
    const QString r = item->data(1, Qt::UserRole).toString().trimmed();
    item->setText(1, r.isEmpty() ? "全部" : r);
    item->setToolTip(1, r.isEmpty() ? "全部页面" : ("打印页码：" + r));

    if (isMergePdfMode()) {
        const QString pdfOv = item->data(0, RolePdfPaper).toString();
        if (pdfOv.isEmpty()) {
            item->setText(2, "默认");
            item->setToolTip(2, "页面大小跟随右侧默认设置");
            item->setForeground(2, QColor("#737a82"));
        } else {
            const QString lbl = pdfPaperLabel(pdfOv);
            item->setText(2, lbl);
            item->setToolTip(2, "单文件页面大小：" + lbl);
            item->setForeground(2, QColor("#005fb8"));
        }
        return;
    }

    const QString ovPrinter = item->data(0, RolePrinter).toString();
    const QString effPrinter = effectivePrinter(item);
    const QString err = validateItem(item);
    QStringList parts;
    if (!ovPrinter.isEmpty()) parts << ovPrinter;
    for (const QString &role : QStringList({"media", "color", "sides"})) {
        const QString ov = item->data(0, roleKeyToItemRole(role)).toString();
        if (ov.isEmpty()) continue;
        if (capsCache.contains(effPrinter)) {
            const Option *opt = findOptionByRole(capsCache.value(effPrinter), role);
            const QString lbl = opt ? choiceLabel(*opt, ov) : QString();
            parts << (lbl.isEmpty() ? ("不支持:" + ov) : lbl);
        } else {
            parts << (ov + "…");
        }
    }
    if (!err.isEmpty()) {
        item->setText(2, parts.isEmpty() ? "配置无效" : parts.join(" · "));
        item->setToolTip(2, err);
        item->setForeground(2, QColor("#b42318"));
    } else if (parts.isEmpty()) {
        item->setText(2, "默认");
        item->setToolTip(2, "跟随右侧默认打印设置");
        item->setForeground(2, QColor("#737a82"));
    } else {
        const QString summary = parts.join(" · ");
        item->setText(2, summary);
        item->setToolTip(2, summary);
        item->setForeground(2, QColor("#005fb8"));
    }
}

void Window::refreshQueueSummaries() {
    for (int i = 0; i < queue->topLevelItemCount(); ++i)
        updateItemSummary(queue->topLevelItem(i));
}

void Window::syncSelectionControls() {
    const auto selected = queue->selectedItems();
    const int selCount = selected.size();
    const bool mergeMode = isMergePdfMode();

    if (selCount == 0) {
        const QString hint = "未选中文件（支持 Ctrl / Shift 多选批量设置）";
        selectionHint->setText(hint);
        selectionHint->setToolTip(hint);
    } else if (selCount == 1) {
        const QString fullName = selected.first()->text(0);
        const QString fullPath = selected.first()->data(0, RolePath).toString();
        selectionHint->setText("已选 1 个文件：" + fullName);
        selectionHint->setToolTip(fullPath.isEmpty() ? fullName : fullPath);
    } else {
        const QString hint = QString("批量设置（已选 %1 个文件）").arg(selCount);
        QStringList names;
        for (int i = 0; i < qMin(selCount, 12); ++i) names << selected[i]->text(0);
        if (selCount > 12) names << QString("… 共 %1 个文件").arg(selCount);
        selectionHint->setText(hint);
        selectionHint->setToolTip(names.join("\n"));
    }

    range->setEnabled(!busy && selCount == 1);
    if (selCount == 1) {
        range->setPlaceholderText("全部页，或输入 1-3,5");
        const QString saved = selected.first()->data(1, Qt::UserRole).toString();
        if (range->text() != saved) range->setText(saved);
    } else {
        range->clear();
        range->setPlaceholderText(selCount > 1 ? "多选时请单独设置各文件页码" : "全部页，或输入 1-3,5");
    }

    bool anyOverride = false;
    for (auto *item : selected) {
        if (!item->data(1, Qt::UserRole).toString().trimmed().isEmpty() ||
            (mergeMode && !item->data(0, RolePdfPaper).toString().isEmpty()) ||
            (!mergeMode && (!item->data(0, RolePrinter).toString().isEmpty() ||
                            !item->data(0, RoleMedia).toString().isEmpty() ||
                            !item->data(0, RoleColor).toString().isEmpty() ||
                            !item->data(0, RoleSides).toString().isEmpty()))) {
            anyOverride = true;
            break;
        }
    }
    resetOverrides->setEnabled(!busy && selCount > 0 && anyOverride);

    if (mergeMode) {
        itemMedia->blockSignals(true);
        itemMedia->clear();
        if (selCount == 0) {
            itemMedia->addItem("跟随默认", "");
            itemMedia->setEnabled(false);
        } else {
            QSet<QString> distinctVals;
            for (auto *it : selected) distinctVals.insert(it->data(0, RolePdfPaper).toString());
            if (distinctVals.size() > 1)
                itemMedia->addItem("（多项不同）", kMixedSentinel);
            itemMedia->addItem("跟随默认", "");
            itemMedia->addItem("原文档大小", kPdfOrigSentinel);
            for (const auto &ch : kPdfPaperChoices) itemMedia->addItem(ch.second, ch.first);
            if (distinctVals.size() == 1)
                itemMedia->setCurrentIndex(qMax(0, itemMedia->findData(*distinctVals.cbegin())));
            else
                itemMedia->setCurrentIndex(0);
            itemMedia->setEnabled(!busy);
        }
        itemMedia->blockSignals(false);
        return;
    }

    // Populate per-file printer selector
    itemPrinter->blockSignals(true);
    itemPrinter->clear();
    itemPrinter->setEnabled(!busy && selCount > 0 && !physicalPrinters.isEmpty());
    if (selCount > 0) {
        QSet<QString> distinctOvPrinters;
        for (auto *it : selected) distinctOvPrinters.insert(it->data(0, RolePrinter).toString());
        if (distinctOvPrinters.size() > 1)
            itemPrinter->addItem("（多项不同）", kMixedSentinel);
        itemPrinter->addItem("跟随默认", "");
        for (const QString &p : physicalPrinters) itemPrinter->addItem(p, p);
        if (distinctOvPrinters.size() == 1) {
            const QString val = *distinctOvPrinters.cbegin();
            if (!val.isEmpty() && itemPrinter->findData(val) < 0)
                itemPrinter->addItem("不可用：" + val, val);
            itemPrinter->setCurrentIndex(qMax(0, itemPrinter->findData(val)));
        } else {
            itemPrinter->setCurrentIndex(0);
        }
    } else {
        itemPrinter->addItem("跟随默认", "");
    }
    itemPrinter->blockSignals(false);

    // Populate media / color / sides selectors based on effective target printer
    auto fillRoleCombo = [&](QComboBox *combo, const QString &role) {
        combo->blockSignals(true);
        combo->clear();
        if (selCount == 0) {
            combo->addItem("跟随默认", "");
            combo->setEnabled(false);
            combo->blockSignals(false);
            return;
        }
        QSet<QString> effPrinters;
        for (auto *it : selected) effPrinters.insert(effectivePrinter(it));
        if (effPrinters.size() > 1) {
            combo->addItem("请先统一打印机", kMixedSentinel);
            combo->setEnabled(false);
            combo->blockSignals(false);
            return;
        }
        const QString target = *effPrinters.cbegin();
        if (target.isEmpty() || !physicalPrinters.contains(target)) {
            combo->addItem("打印机不可用", "");
            combo->setEnabled(false);
            combo->blockSignals(false);
            return;
        }
        if (capsLoading.contains(target) || (!capsCache.contains(target) && !capsErrors.contains(target))) {
            ensureCapabilities(target);
            combo->addItem("读取驱动中…", "");
            combo->setEnabled(false);
            combo->blockSignals(false);
            return;
        }
        if (capsErrors.contains(target)) {
            combo->addItem("读取失败", "");
            combo->setEnabled(false);
            combo->blockSignals(false);
            return;
        }
        const Option *opt = findOptionByRole(capsCache.value(target), role);
        if (!opt || opt->choices.isEmpty()) {
            combo->addItem("驱动未提供", "");
            combo->setEnabled(false);
            combo->blockSignals(false);
            return;
        }
        QSet<QString> distinctVals;
        const int rKey = roleKeyToItemRole(role);
        for (auto *it : selected) distinctVals.insert(it->data(0, rKey).toString());
        if (distinctVals.size() > 1)
            combo->addItem("（多项不同）", kMixedSentinel);
        combo->addItem("跟随默认", "");
        for (const auto &ch : opt->choices) combo->addItem(ch.second, ch.first);
        if (distinctVals.size() == 1) {
            const QString val = *distinctVals.cbegin();
            if (!val.isEmpty() && combo->findData(val) < 0)
                combo->addItem("不支持：" + val, val);
            combo->setCurrentIndex(qMax(0, combo->findData(val)));
        } else {
            combo->setCurrentIndex(0);
        }
        combo->setEnabled(!busy);
        combo->blockSignals(false);
    };

    fillRoleCombo(itemMedia, "media");
    fillRoleCombo(itemColor, "color");
    fillRoleCombo(itemSides, "sides");
}

void Window::applySelectionPrinter() {
    const QString chosen = itemPrinter->currentData().toString();
    if (chosen == kMixedSentinel) return;
    const auto selected = queue->selectedItems();
    if (selected.isEmpty()) return;
    const QString effTarget = chosen.isEmpty() ? defaultPrinter() : chosen;
    if (!effTarget.isEmpty()) ensureCapabilities(effTarget);

    for (auto *item : selected) {
        const QString prevEff = effectivePrinter(item);
        item->setData(0, RolePrinter, chosen);
        if (capsCache.contains(effTarget)) {
            const Capabilities &newCaps = capsCache.value(effTarget);
            const bool hadOldCaps = capsCache.contains(prevEff);
            for (const QString &role : QStringList({"media", "color", "sides"})) {
                const int rKey = roleKeyToItemRole(role);
                const QString ov = item->data(0, rKey).toString();
                if (ov.isEmpty()) continue;
                const Option *newOpt = findOptionByRole(newCaps, role);
                if (!newOpt) { item->setData(0, rKey, QString()); continue; }
                if (!choiceLabel(*newOpt, ov).isEmpty()) continue;
                QString remapped;
                if (hadOldCaps) {
                    if (const Option *oldOpt = findOptionByRole(capsCache.value(prevEff), role)) {
                        const QString oldLbl = choiceLabel(*oldOpt, ov);
                        if (!oldLbl.isEmpty()) {
                            for (const auto &ch : newOpt->choices) {
                                if (ch.second.compare(oldLbl, Qt::CaseInsensitive) == 0) {
                                    remapped = ch.first;
                                    break;
                                }
                            }
                        }
                    }
                }
                item->setData(0, rKey, remapped);
            }
        }
        updateItemSummary(item);
    }
    syncSelectionControls();
    updateActions();
}

void Window::applySelectionRoleOverride(const QString &role, QComboBox *combo) {
    const QString chosen = combo->currentData().toString();
    if (chosen == kMixedSentinel) return;
    const int rKey = (isMergePdfMode() && role == "media") ? RolePdfPaper : roleKeyToItemRole(role);
    for (auto *item : queue->selectedItems()) {
        item->setData(0, rKey, chosen);
        updateItemSummary(item);
    }
    syncSelectionControls();
    updateActions();
}

void Window::resetSelectionOverrides() {
    for (auto *item : queue->selectedItems()) {
        item->setData(1, Qt::UserRole, QString());
        if (isMergePdfMode()) {
            item->setData(0, RolePdfPaper, QString());
        } else {
            item->setData(0, RolePrinter, QString());
            item->setData(0, RoleMedia, QString());
            item->setData(0, RoleColor, QString());
            item->setData(0, RoleSides, QString());
        }
        updateItemSummary(item);
    }
    syncSelectionControls();
    updateActions();
}

void Window::updateActions() {
    const int n = queue->topLevelItemCount();
    const bool mergeMode = isMergePdfMode();
    count->setText(QString("%1 个文件").arg(n));
    add->setEnabled(!busy);
    remove->setEnabled(!busy && !queue->selectedItems().isEmpty());
    clear->setEnabled(!busy && n > 0);
    queue->setDragEnabled(!busy);
    queue->setAcceptDrops(!busy);
    settings->setEnabled(!busy);
    overrideRow->setEnabled(!busy);

    if (mergeMode) {
        actionButton->setText("合并另存为 PDF");
        actionButton->setEnabled(!busy && n > 0);
        if (physicalPrinters.isEmpty())
            notice->setText("未找到物理打印机。当前已选「合并另存为 PDF」，可选择页面大小并按所选页码合并保存。");
        else
            notice->setText("将按队列顺序、所选页码及页面大小合并保存为单个 PDF（单文件打印机设置将被忽略）。");
        return;
    }

    actionButton->setText("开始打印");
    const QString defP = defaultPrinter();
    QStringList usedPrinters;
    QSet<QString> usedSet;
    if (!defP.isEmpty()) { usedPrinters << defP; usedSet.insert(defP); }
    bool anyLoading = false;
    QString firstError;
    for (int i = 0; i < n; ++i) {
        auto *item = queue->topLevelItem(i);
        const QString p = effectivePrinter(item);
        if (!p.isEmpty() && !usedSet.contains(p)) { usedPrinters << p; usedSet.insert(p); }
        const QString err = validateItem(item);
        if (!err.isEmpty() && firstError.isEmpty()) firstError = item->text(0) + "：" + err;
    }
    for (const QString &p : usedPrinters) {
        if (capsLoading.contains(p) || (!capsCache.contains(p) && !capsErrors.contains(p))) {
            anyLoading = true;
            if (physicalPrinters.contains(p)) ensureCapabilities(p);
        }
        if (capsErrors.contains(p) && firstError.isEmpty()) firstError = p + "：" + capsErrors.value(p);
    }

    QStringList queuePrinters;
    QMap<QString, QVector<QMap<QString, QString>>> optsByPrinter;
    for (int i = 0; i < n; ++i) {
        auto *item = queue->topLevelItem(i);
        const QString p = effectivePrinter(item);
        if (!optsByPrinter.contains(p)) queuePrinters << p;
        optsByPrinter[p].append(resolvedOptionsFor(item));
    }
    bool hasMixedSamePrinter = false;
    for (auto it = optsByPrinter.cbegin(); it != optsByPrinter.cend(); ++it) {
        const auto &vec = it.value();
        for (int k = 1; k < vec.size(); ++k)
            if (vec[k] != vec[0]) { hasMixedSamePrinter = true; break; }
    }

    QStringList notices;
    if (!firstError.isEmpty()) {
        notices << firstError;
    } else if (anyLoading) {
        notices << "正在读取打印机驱动选项…";
    } else {
        if (queuePrinters.size() > 1) {
            notices << QString("队列包含 %1 台打印机（%2），各机器内部将按所选顺序输出，跨机器需人工合套。")
                           .arg(queuePrinters.size()).arg(queuePrinters.join("、"));
        } else if (hasMixedSamePrinter && order->currentIndex() == 0 && copies->value() > 1) {
            notices << "同机混打（不同文件纸张/色彩/单双面不同），将按整套顺序逐份提交作业。";
        }
        if (capsCache.contains(defP) && !capsCache.value(defP).notice.isEmpty())
            notices << capsCache.value(defP).notice;
    }
    notice->setText(notices.join("\n"));
    actionButton->setEnabled(!busy && n > 0 && !anyLoading && firstError.isEmpty());
}

void Window::start() {
    if (busy) return;
    const bool saving = isMergePdfMode();
    Batch b;
    for (int i = 0; i < queue->topLevelItemCount(); ++i) {
        auto *item = queue->topLevelItem(i);
        Entry e;
        e.path = item->data(0, RolePath).toString();
        e.range = item->data(1, Qt::UserRole).toString();
        if (saving) {
            e.paperSize = effectivePdfPaper(item);
        } else {
            e.printer = effectivePrinter(item);
            e.options = resolvedOptionsFor(item);
            if (capsCache.contains(e.printer)) {
                if (const Option *mediaOpt = findOptionByRole(capsCache.value(e.printer), "media")) {
                    const QString rawMedia = e.options.value(mediaOpt->key);
                    e.paperSize = normalizePaperSize(rawMedia);
                    if (e.paperSize.isEmpty())
                        e.paperSize = normalizePaperSize(choiceLabel(*mediaOpt, rawMedia));
                }
            }
        }
        b.files.append(e);
    }
    if (b.files.isEmpty()) return;

    if (saving) {
        QFileDialog dialog(this, "合并另存为 PDF", {}, "PDF (*.pdf)");
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setDefaultSuffix("pdf");
        dialog.selectFile("材料汇总.pdf");
        if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) return;
        b.destination = dialog.selectedFiles().first();
    } else {
        b.ticket.printer = defaultPrinter();
        b.ticket.copies = copies->value();
        b.ticket.bySet = order->currentIndex() == 0;
        b.ticket.options = defaultOptionsFor(b.ticket.printer);

        QStringList usedPrinters;
        QMap<QString, int> printerCounts;
        for (const auto &e : b.files) {
            if (!printerCounts.contains(e.printer)) usedPrinters << e.printer;
            printerCounts[e.printer] += 1;
        }
        QStringList warnings;
        if (usedPrinters.size() > 1) {
            QStringList lines;
            for (const QString &p : usedPrinters)
                lines << QString("• %1：%2 个文件").arg(p).arg(printerCounts.value(p));
            warnings << ("本次将发往多台打印机（各机器内部按" + order->currentText() + "输出，跨机器需人工合套）：\n" + lines.join("\n"));
        }
        for (const QString &p : usedPrinters) {
            if (capsCache.contains(p) && !capsCache.value(p).notice.isEmpty())
                warnings << (usedPrinters.size() > 1 ? (p + "：" + capsCache.value(p).notice) : capsCache.value(p).notice);
        }
        if (!warnings.isEmpty() && QMessageBox::question(this, "确认打印设置",
            warnings.join("\n\n") + "\n\n按当前设置继续打印？") != QMessageBox::Yes) {
            return;
        }
    }

    for (int i = 0; i < b.files.size(); ++i) queue->topLevelItem(i)->setText(3, "等待准备");
    busy = true; syncSelectionControls(); updateActions();
    progress->show(); progress->setRange(0, b.files.size()); progress->setValue(0);
    statusBar()->showMessage(saving ? "正在准备合并" : "正在准备打印");
    work.setFuture(QtConcurrent::run([this, b] {
        try {
            runBatch(b, [this](int row, const QString &s) {
                QMetaObject::invokeMethod(this, [this, row, s] {
                    auto item = queue->topLevelItem(row); if (!item) return;
                    item->setText(3, s); item->setToolTip(3, s);
                    statusBar()->showMessage(item->text(0) + " · " + s);
                    if (s == "已准备") progress->setValue(row + 1);
                }, Qt::QueuedConnection);
            });
            return QString();
        } catch (const std::exception &e) { return QString::fromUtf8(e.what()); }
    }));
}

void Window::showWindow() { showNormal(); raise(); activateWindow(); }
void Window::requestExit() {
    if (busy) {
        showWindow();
        if (QMessageBox::question(this, "退出打印清单", "任务仍在处理，完成后退出？") == QMessageBox::Yes)
            exiting = true;
        return;
    }
    qApp->quit();
}
void Window::closeEvent(QCloseEvent *event) {
    if (tray->isVisible() && QSystemTrayIcon::isSystemTrayAvailable()) {
        hide(); event->ignore(); return;
    }
    if (busy) { event->ignore(); requestExit(); return; }
    QMainWindow::closeEvent(event);
    qApp->quit();
}
