#include "ui/task.h"
#include <QTimer>
#include "ui/window.h"
#include "ui/aboutpage.h"
#include "ui/historypage.h"
#include "ui/quickprintdialog.h"
#include "ui/settingspage.h"
#include "ui/widgets.h"
#include "core/converter.h"
#include "core/printerprefs.h"
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStatusBar>
#include <QSystemTrayIcon>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#ifdef PRINT_KIT_USE_DBUS_NOTIFY
#include <QDBusConnection>
#include <QDBusMessage>
#include <QVariantMap>
#endif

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
    RolePdfPaper = Qt::UserRole + 5,
    RoleOptions, RoleSubmitted, RoleJobs
};

QString pdfPaperLabel(const QString &value) {
    if (value == kPdfOrigSentinel) return "原文档大小";
    for (const auto &ch : ui::pdfPaperChoices())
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

void emptyLayout(QLayout *layout) {
    while (auto *it = layout->takeAt(0)) { delete it->widget(); delete it; }
}

template<class Fn, class Done>
void loadAsync(QObject *owner, Fn fn, Done done) {
    using T = decltype(fn());
    auto *w = new QFutureWatcher<T>(owner);
    QObject::connect(w, &QFutureWatcher<T>::finished, owner, [w, done] {
        done(w->result()); w->deleteLater();
    });
    w->setFuture(QtConcurrent::run(fn));
}

void notifyDesktop(QSystemTrayIcon *tray, const QString &title, const QString &body,
                   bool warning, int timeoutMs = 3000) {
#ifdef PRINT_KIT_USE_DBUS_NOTIFY
    // Send FreeDesktop notification over D-Bus directly so Qt5's QDBusTrayIcon::showMessage()
    // does not switch the StatusNotifierItem tray icon to NeedsAttention (blue info circle).
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        const QString appIcon = qApp->desktopFileName().isEmpty()
            ? QStringLiteral("print-kit") : qApp->desktopFileName();
        QVariantMap hints;
        hints.insert(QStringLiteral("desktop-entry"), appIcon);
        hints.insert(QStringLiteral("urgency"), QVariant::fromValue<uchar>(warning ? 2 : 1));
        QDBusMessage msg = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.Notifications"),
            QStringLiteral("/org/freedesktop/Notifications"),
            QStringLiteral("org.freedesktop.Notifications"),
            QStringLiteral("Notify"));
        msg << title << quint32(0) << appIcon << title << body
            << QStringList() << hints << qint32(timeoutMs);
        if (bus.send(msg)) return;
    }
#endif
    if (tray && tray->isVisible()) {
        tray->showMessage(title, body,
            warning ? QSystemTrayIcon::Warning : QSystemTrayIcon::Information, timeoutMs);
    }
}
} // namespace

Window::Window(bool standaloneQuick) : standaloneQuickMode(standaloneQuick) {
    setWindowTitle("快印盒");
    setWindowIcon(QIcon(":/icons/app-icon.png"));
    resize(1100, 710);

    auto *canvas = new QWidget;
    canvas->setObjectName("canvas");
    setCentralWidget(canvas);
    auto *outer = new QVBoxLayout(canvas);
    outer->setContentsMargins(18, 12, 18, 16);
    outer->setSpacing(10);

    // Compact top-left icon navigation strip (no menu bar, no redundant title heading)
    auto *topBar = new QHBoxLayout;
    topBar->setContentsMargins(2, 0, 2, 0);
    topBar->setSpacing(6);
    auto *navGroup = new QButtonGroup(this);
    navGroup->setExclusive(true);
    auto makeNavBtn = [&](const QString &iconPath, const QString &tip, int pageIdx) {
        auto *btn = new QPushButton;
        btn->setObjectName("navIcon");
        btn->setCheckable(true);
        btn->setFixedSize(36, 34);
        btn->setIcon(QIcon(iconPath));
        btn->setIconSize(QSize(19, 19));
        btn->setToolTip(tip);
        btn->setCursor(Qt::PointingHandCursor);
        navGroup->addButton(btn, pageIdx);
        topBar->addWidget(btn);
        return btn;
    };
    navPrint = makeNavBtn(":/icons/icon-print.png", "打印队列", 0);
    navHistory = makeNavBtn(":/icons/icon-history.png", "打印记录", 1);
    navSettings = makeNavBtn(":/icons/icon-settings.png", "设置", 2);
    navAbout = makeNavBtn(":/icons/icon-about.png", "关于", 3);
    navPrint->setChecked(true);
    topBar->addStretch();
    outer->addLayout(topBar);

    historyPage = new HistoryPage;
    settingsPage = new SettingsPage;
    pages = new QStackedWidget;
    pages->addWidget(buildPrintPage());
    pages->addWidget(historyPage);
    pages->addWidget(settingsPage);
    pages->addWidget(new AboutPage);
    outer->addWidget(pages, 1);

    connect(navGroup, QOverload<int>::of(&QButtonGroup::buttonClicked), this, [this](int idx) {
        switchToPage(idx);
    });

    historyPage->onReloadToQueue = [this](const HistoryRecord &rec) { loadFromHistory(rec); };
    settingsPage->onCloseToTrayChanged = [this](bool v) { closeToTray = v; };
    settingsPage->onDefaultOrderChanged = [this](int idx) { order->setCurrentIndex(idx); };
    settingsPage->onDefaultPdfPaperChanged = [this](const QString &val) {
        const int idx = pdfPaperSize->findData(val);
        if (idx >= 0) pdfPaperSize->setCurrentIndex(idx);
    };
    settingsPage->onHistoryRetentionChanged = [this](int) { historyPage->reload(); };
    settingsPage->onRefreshPrintersRequested = [this] { refreshPrinters(); };
    settingsPage->onEnsurePrinterCapsRequested = [this](const QString &p) { ensureCapabilities(p); };
    settingsPage->onDefaultPrinterChanged = [this](const QString &chosen) {
        if (chosen.isEmpty()) {
            refreshPrinters();
            return;
        }
        const int idx = devices->findData(chosen);
        if (idx >= 0) devices->setCurrentIndex(idx);
    };
    settingsPage->onPrinterOptionsChanged = [this](const QString &printerName) {
        printerDefaults = PrinterPrefs::loadAllOptions();
        if (printerName.isEmpty() || printerName == defaultPrinter())
            rebuildOptionControls(defaultPrinter());
        refreshQueueSummaries();
        updateActions();
    };
    settingsPage->onWpsConfigChanged = [this] { updateWpsStatus(); };

    rpcState = ui::makeLabel(WpsConverter::description(), "muted");
    statusBar()->addPermanentWidget(rpcState);
#ifdef Q_OS_LINUX
    loadAsync(this, [] {
        QProcess p;
        p.start("dpkg-query", {"-W", "-f=${db:Status-Abbrev} ${Version}\\n", "wps-office",
                               "cn.wps.wps-office-pro", "cn.wps.wps-office"});
        if (!p.waitForFinished(3000)) return QString();
        for (const QString &line : QString::fromUtf8(p.readAllStandardOutput()).split('\n'))
            if (line.startsWith("ii ")) return line.mid(3).trimmed();
        return QString();
    }, [this](const QString &version) {
        wpsPkgVersion = version;
        updateWpsStatus();
    });
#endif
    progress = new QProgressBar;
    progress->setMaximumWidth(110);
    progress->setTextVisible(false);
    progress->setFixedHeight(5);
    statusBar()->addPermanentWidget(progress);
    progress->hide();

    tray = new QSystemTrayIcon(QIcon(":/icons/app-icon.png"), this);
    auto *menu = new QMenu(this);
    menu->addAction("显示主窗口", this, [this] { showWindow(); });
    menu->addAction("退出", this, [this] { requestExit(); });
    tray->setContextMenu(menu);
    tray->setToolTip("快印盒");
    connect(tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) showWindow();
    });
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        qApp->setQuitOnLastWindowClosed(false);
        if (!standaloneQuickMode) tray->show();
    } else if (standaloneQuickMode) {
        qApp->setQuitOnLastWindowClosed(false);
    }
    connect(&work, &QFutureWatcher<QString>::finished, this, [this] {
        busy = false; progress->hide();
        const QString error = work.result();
        pendingRecord.finish(*task, error);
        bool saved = false;
        historyPage->setRecords(HistoryStore::append(pendingRecord, &saved));
        uncertain = task->uncertain;
        if (error.isEmpty()) {
            queue->clear();
        } else if (pendingRecord.partial()) {
            for (int i = pendingRecord.files.size() - 1; i >= 0; --i) {
                const auto &f = pendingRecord.files.at(i);
                if (f.submitted >= pendingRecord.copies) {
                    delete queue->takeTopLevelItem(i);
                    continue;
                }
                auto *item = queue->topLevelItem(i);
                item->setData(0, RoleSubmitted, f.submitted);
                item->setData(0, RoleJobs, f.jobs);
                item->setText(3, QString("还需 %1 份").arg(pendingRecord.copies - f.submitted));
            }
        }
        persistQueue();
        syncSelectionControls(); updateActions();
        if (!saved) ui::warnHistory(this);
        const QString detail = error + (pendingRecord.partial() ? "\n队列仅保留未提交的份数。" : "")
            + (uncertain ? "\n本次作业状态不确定，请先核对系统打印队列。" : "");
        const QString summary = error.isEmpty()
            ? QString(pendingRecord.mode == "merge_pdf" ? "合并 PDF 已保存" : "本批任务已提交")
                + (saved ? "，并记入打印记录" : "，记录未保存")
            : ("任务中止：" + detail);
        statusBar()->showMessage(summary);
        if (!error.isEmpty()) {
            if (isVisible()) QMessageBox::warning(this, "任务中止", detail);
            else notifyDesktop(tray, "快印盒", summary, true, 5000);
        }
        if (exiting && !activeQuickDialogs) qApp->quit();
    });

    auto *draftTimer = new QTimer(this);
    draftTimer->setSingleShot(true);
    auto dirty = [draftTimer] { draftTimer->start(350); };
    connect(queue->model(), &QAbstractItemModel::dataChanged, this, dirty);
    connect(queue->model(), &QAbstractItemModel::rowsRemoved, this, dirty);
    connect(queue->model(), &QAbstractItemModel::rowsMoved, this, dirty);
    connect(queue->model(), &QAbstractItemModel::modelReset, this, dirty);
    connect(copies, QOverload<int>::of(&QSpinBox::valueChanged), this, dirty);
    for (auto *combo : {devices, order, pdfPaperSize})
        connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, dirty);
    connect(draftTimer, &QTimer::timeout, this, [this] { persistQueue(); });
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { persistQueue(); });
    settingsPage->reload();
    historyPage->reload();
    printerDefaults = PrinterPrefs::loadAllOptions();
    closeToTray = settingsPage->closeToTray();
    order->setCurrentIndex(settingsPage->defaultOrder());
    const int pIdx = pdfPaperSize->findData(settingsPage->defaultPdfPaper());
    if (pIdx >= 0) pdfPaperSize->setCurrentIndex(pIdx);

    updateWpsStatus();
    syncSelectionControls();
    updateActions();
    refreshPrinters();
}

void Window::switchToPage(int index) {
    if (index < 0 || index >= pages->count()) return;
    pages->setCurrentIndex(index);
    if (index == 0) navPrint->setChecked(true);
    else if (index == 1) { navHistory->setChecked(true); historyPage->reload(); }
    else if (index == 2) { navSettings->setChecked(true); updateWpsStatus(); settingsPage->refreshPrinterControls(); }
    else if (index == 3) navAbout->setChecked(true);
}

QWidget *Window::buildPrintPage() {
    auto *page = new QWidget;
    auto *columns = new QHBoxLayout(page);
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(14);

    // Left card: file queue + per-file/batch override controls
    auto *left = ui::makeCard(); columns->addWidget(left, 3);
    auto *list = new QVBoxLayout(left); list->setContentsMargins(15, 15, 15, 15); list->setSpacing(10);
    auto *title = new QHBoxLayout; list->addLayout(title);
    title->addWidget(ui::makeLabel("文件队列", "section")); title->addStretch();
    count = ui::makeLabel("0 个文件", "muted"); title->addWidget(count);
    auto *tools = new QHBoxLayout; list->addLayout(tools);
    add = new QPushButton("添加文件"); remove = new QPushButton("移除"); clear = new QPushButton("清空");
    tools->addWidget(add); tools->addStretch(); tools->addWidget(remove); tools->addWidget(clear);
    auto *fileQueue = new ui::FileQueue; queue = fileQueue;
    fileQueue->receive = [this](const QStringList &paths) { addFiles(paths); };
    list->addWidget(queue, 1);

    auto *overrideBox = ui::makeCard("subcard");
    auto *overrideLayout = new QVBoxLayout(overrideBox);
    overrideLayout->setContentsMargins(12, 10, 12, 10);
    overrideLayout->setSpacing(8);

    auto *selHeader = new QHBoxLayout; selHeader->setSpacing(8);
    selectionHint = new ui::ElidedLabel("未选中文件（支持 Ctrl / Shift 多选批量设置）");
    selectionHint->setObjectName("muted");
    resetOverrides = new QPushButton("恢复默认");
    resetOverrides->setObjectName("subtle");
    selHeader->addWidget(selectionHint, 1);
    selHeader->addWidget(resetOverrides, 0);
    overrideLayout->addLayout(selHeader);

    auto *pageRow = new QHBoxLayout; pageRow->setSpacing(8);
    pageRow->addWidget(new QLabel("页码"));
    range = new QLineEdit; range->setPlaceholderText("全部页，或输入 1-3,5");
    pageRow->addWidget(range, 1);
    overrideLayout->addLayout(pageRow);

    overrideRow = new QWidget;
    auto *fieldsRow = new QHBoxLayout(overrideRow);
    fieldsRow->setContentsMargins(0, 0, 0, 0);
    fieldsRow->setSpacing(8);
    auto makeField = [&](const QString &titleText, QComboBox *&combo, QLabel **outLabel = nullptr) {
        auto *box = new QWidget;
        auto *v = new QVBoxLayout(box);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(4);
        auto *lbl = ui::makeLabel(titleText, "fieldLabel");
        if (outLabel) *outLabel = lbl;
        combo = new ui::NoWheelComboBox;
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(5);
        v->addWidget(lbl);
        v->addWidget(combo);
        return box;
    };
    itemPrinterCol = makeField("打印机", itemPrinter);
    auto *itemMediaCol = makeField("纸张", itemMedia, &itemMediaLabel);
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
            auto *item = queue->selectedItems().first();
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
        addFiles(QFileDialog::getOpenFileNames(this, "添加文件", {}, ui::supportedFileFilter()));
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        qDeleteAll(queue->selectedItems()); syncSelectionControls(); updateActions();
    });
    connect(clear, &QPushButton::clicked, this, [this] {
        queue->clear(); syncSelectionControls(); updateActions();
    });

    // Right card: default print settings + single primary action button
    auto *right = ui::makeCard(); right->setMinimumWidth(295); columns->addWidget(right, 2);
    auto *panel = new QVBoxLayout(right); panel->setContentsMargins(15, 15, 15, 15); panel->setSpacing(10);
    panel->addWidget(ui::makeLabel("打印设置", "section"));
    auto *scroll = new QScrollArea; scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame);
    scroll->setObjectName("settingsScroll");
    settings = new QWidget; settings->setObjectName("settingsPanel"); scroll->setWidget(settings); panel->addWidget(scroll, 1);
    auto *controlsLayout = new QVBoxLayout(settings); controlsLayout->setContentsMargins(1, 4, 3, 5); controlsLayout->setSpacing(8);
    auto *printerRow = new QHBoxLayout; devices = new ui::NoWheelComboBox; refresh = new QPushButton("刷新");
    devices->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    devices->setMinimumContentsLength(10);
    printerRow->addWidget(devices, 1); printerRow->addWidget(refresh);
    controlsLayout->addWidget(new QLabel("默认打印机")); controlsLayout->addLayout(printerRow);

    pdfOptionsBox = new QWidget;
    auto *pdfForm = new QFormLayout(pdfOptionsBox);
    pdfForm->setContentsMargins(0, 2, 0, 0);
    pdfPaperSize = new ui::NoWheelComboBox;
    pdfPaperSize->addItem("原文档大小", "");
    for (const auto &ch : ui::pdfPaperChoices()) pdfPaperSize->addItem(ch.second, ch.first);
    pdfForm->addRow("页面大小", pdfPaperSize);
    controlsLayout->addWidget(pdfOptionsBox);
    pdfOptionsBox->hide();

    printControlsBox = new QWidget;
    auto *printBoxLayout = new QVBoxLayout(printControlsBox);
    printBoxLayout->setContentsMargins(0, 2, 0, 0); printBoxLayout->setSpacing(8);
    auto *base = new QFormLayout; base->setContentsMargins(0, 0, 0, 0); printBoxLayout->addLayout(base);
    copies = new ui::NoWheelSpinBox; copies->setRange(1, 999); base->addRow("份数", copies);
    order = new ui::NoWheelComboBox; order->addItems({"按整套", "按文件"}); base->addRow("打印顺序", order);
    optionBox = new QWidget; new QFormLayout(optionBox); optionBox->layout()->setContentsMargins(0, 0, 0, 0);
    printBoxLayout->addWidget(optionBox);
    advanced = new QPushButton("驱动高级选项"); advanced->setCheckable(true);
    printBoxLayout->addWidget(advanced);
    advancedBox = new QWidget; new QFormLayout(advancedBox); advancedBox->layout()->setContentsMargins(0, 0, 0, 0);
    printBoxLayout->addWidget(advancedBox); advancedBox->hide(); advanced->hide();
    connect(advanced, &QPushButton::toggled, advancedBox, &QWidget::setVisible);
    controlsLayout->addWidget(printControlsBox);

    notice = ui::makeLabel("", "notice"); notice->setWordWrap(true); controlsLayout->addWidget(notice);
    controlsLayout->addStretch();

    actionButton = new QPushButton("开始打印"); actionButton->setObjectName("primary");
    stopButton = new QPushButton("取消任务");
    panel->addWidget(stopButton);
    connect(stopButton, &QPushButton::clicked, this, [this] {
        if (!busy || !task) return;
        task->stop.store(true);
        stopButton->setEnabled(false);
        statusBar()->showMessage("正在取消，等待当前操作结束…");
    });
    panel->addWidget(actionButton);
    connect(actionButton, &QPushButton::clicked, this, [this] { start(); });
    connect(refresh, &QPushButton::clicked, this, [this] { refreshPrinters(); });
    connect(devices, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { loadDefaultPrinterOptions(); });
    connect(devices, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        PrinterPrefs::setDefaultPrinter(devices->currentData().toString());
    });
    connect(pdfPaperSize, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        refreshQueueSummaries(); updateActions();
    });
    connect(copies, QOverload<int>::of(&QSpinBox::valueChanged), this, [this] { updateActions(); });
    connect(order, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { updateActions(); });

    return page;
}

void Window::updateWpsStatus() {
    const QString desc = WpsConverter::description();
    const QString full = wpsPkgVersion.isEmpty() ? desc : ("WPS " + wpsPkgVersion + " · " + desc);
    rpcState->setText(full);
    if (settingsPage) settingsPage->setWpsStatusText(full);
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
        if (o.advanced) {
            const QString ov = saved.value(o.key);
            if (!ov.isEmpty() && !choiceLabel(o, ov).isEmpty())
                result.insert(o.key, ov);
            continue;
        }
        QString val = o.selected;
        if (saved.contains(o.key) && !choiceLabel(o, saved.value(o.key)).isEmpty())
            val = saved.value(o.key);
        result.insert(o.key, val);
    }
    return result;
}

QMap<QString, QString> Window::resolvedOptionsFor(const QTreeWidgetItem *item) const {
    const QString p = effectivePrinter(item);
    QMap<QString, QString> opts;
    const auto snapshot = item->data(0, RoleOptions).toMap();
    for (auto it = snapshot.cbegin(); it != snapshot.cend(); ++it) opts.insert(it.key(), it.value().toString());
    const auto defaults = defaultOptionsFor(p);
    if (opts.isEmpty()) opts = defaults;
    if (!capsCache.contains(p)) return opts;
    const Capabilities &caps = capsCache.value(p);
    for (const QString &role : QStringList({"media", "color", "sides"})) {
        const QString ov = item->data(0, roleKeyToItemRole(role)).toString();
        if (const Option *opt = findOptionByRole(caps, role)) {
            if (!ov.isEmpty()) opts.insert(opt->key, ov);
            else if (defaults.contains(opt->key)) opts.insert(opt->key, defaults.value(opt->key));
        }
    }
    return opts;
}

QString Window::validateItem(const QTreeWidgetItem *item) const {
    if (isMergePdfMode()) return {};
    const QString p = effectivePrinter(item);
    if (p.isEmpty()) return "未选择打印机";
    if (!physicalPrinters.contains(p)) return QString("打印机不可用：%1").arg(p);
    if (capsErrors.contains(p)) return capsErrors.value(p);
    if (!capsCache.contains(p)) return {};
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
    if (busy) {
        QMessageBox::information(this, "正在处理任务", "当前正在执行打印任务，请等待完成后再添加文件。");
        return;
    }
    QSet<QString> seen;
    for (int i = 0; i < queue->topLevelItemCount(); ++i)
        seen.insert(QFileInfo(queue->topLevelItem(i)->data(0, RolePath).toString()).canonicalFilePath());
    bool asked = false, keep = false;
    const QStringList &kSupported = ui::supportedExtensions();
    QStringList skipped;
    for (const auto &path : paths) {
        QFileInfo f(path);
        const QString ext = f.suffix().toLower();
        if (!f.isFile() || !kSupported.contains(ext)) {
            skipped << (ext == "ofd" ? f.fileName() + "：请先在数科 OFD 中另存为 PDF，确认印章后再添加。" :
                                       f.fileName() + "：不支持此文件");
            continue;
        }
        if (seen.contains(f.canonicalFilePath())) {
            if (!asked) {
                asked = true;
                keep = QMessageBox::question(this, "重复文件", f.fileName() +
                    " 已在队列中，仍要添加本次选择中的重复文件吗？", QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::No) == QMessageBox::Yes;
            }
            if (!keep) continue;
        }
        seen.insert(f.canonicalFilePath());
        auto *item = new QTreeWidgetItem(queue, {f.fileName(), "全部", "默认", "待处理"});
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
    loadAsync(this, [] { return printers(); }, [this, old, gen](QVector<Printer> found) {
        if (gen != refreshGen) return;
        printersLoaded = true;
        physicalPrinters.clear();
        const QString savedDef = old.isEmpty() ? PrinterPrefs::defaultPrinter() : old;
        devices->blockSignals(true); devices->clear();
        int selected = -1;
        int sysDefault = -1;
        for (const auto &p : found) {
            physicalPrinters << p.name;
            devices->addItem(p.name, p.name);
            if (p.isDefault && sysDefault < 0) sysDefault = devices->count() - 1;
            if (!savedDef.isEmpty() && p.name == savedDef) selected = devices->count() - 1;
        }
        devices->addItem("合并另存为 PDF", kMergePdfPrinter);
        if (savedDef == kMergePdfPrinter || found.isEmpty()) selected = devices->count() - 1;
        else if (selected < 0) selected = sysDefault >= 0 ? sysDefault : 0;
        devices->setCurrentIndex(selected);
        devices->blockSignals(false);
        refresh->setEnabled(true); devices->setEnabled(true);
        settingsPage->setPrinters(physicalPrinters);
        for (int i = 0; i < queue->topLevelItemCount(); ++i) {
            const QString p = queue->topLevelItem(i)->data(0, RolePrinter).toString();
            if (!p.isEmpty() && physicalPrinters.contains(p)) ensureCapabilities(p);
        }
        loadDefaultPrinterOptions();
        restoreQueue();
    });
}

void Window::ensureCapabilities(const QString &printerName) {
    if (printerName.isEmpty() || printerName == kMergePdfPrinter) return;
    if (capsCache.contains(printerName) || capsErrors.contains(printerName) || capsLoading.contains(printerName))
        return;
    capsLoading.insert(printerName);
    const int gen = refreshGen;
    loadAsync(this, [printerName] {
        try { return qMakePair(capabilities(printerName), QString()); }
        catch (const std::exception &e) { return qMakePair(Capabilities(), QString::fromUtf8(e.what())); }
    }, [this, printerName, gen](QPair<Capabilities, QString> result) {
        if (gen != refreshGen) return;
        capsLoading.remove(printerName);
        if (result.second.isEmpty()) capsCache.insert(printerName, result.first);
        else capsErrors.insert(printerName, result.second);
        settingsPage->setPrinterCapabilities(printerName, result.first, result.second);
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
    const auto saved = printerDefaults.value(printerName);
    bool hasAdvanced = false;
    for (const auto &o : caps.options) {
        auto *combo = new ui::NoWheelComboBox;
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(6);
        if (o.advanced) {
            if (!hasAdvanced) {
                auto *advHint = ui::makeLabel("以下为可选项，保留「默认」将交由打印机驱动自行决定。", "muted");
                advHint->setWordWrap(true);
                static_cast<QFormLayout *>(advancedBox->layout())->addRow(advHint);
                hasAdvanced = true;
            }
            const QString defLbl = choiceLabel(o, o.selected);
            combo->addItem(defLbl.isEmpty() ? "默认（跟随驱动）" : QString("默认（%1）").arg(defLbl), "");
            for (const auto &v : o.choices) combo->addItem(v.second, v.first);
            const QString savedVal = saved.value(o.key);
            combo->setCurrentIndex(savedVal.isEmpty() ? 0 : qMax(0, combo->findData(savedVal)));
            static_cast<QFormLayout *>(advancedBox->layout())->addRow(o.label, combo);
            advanced->show();
        } else {
            for (const auto &v : o.choices) combo->addItem(v.second, v.first);
            const QString selectedVal = saved.contains(o.key) ? saved.value(o.key) : o.selected;
            combo->setCurrentIndex(qMax(0, combo->findData(selectedVal)));
            static_cast<QFormLayout *>(optionBox->layout())->addRow(o.label, combo);
        }
        controls.insert(o.key, combo);
        const QString key = o.key;
        const bool isAdv = o.advanced;
        connect(combo, QOverload<int>::of(&QComboBox::activated), this, [this, printerName, key, isAdv, combo](int) {
            const QString val = combo->currentData().toString();
            if (isAdv && val.isEmpty()) {
                printerDefaults[printerName].remove(key);
                PrinterPrefs::removeOption(printerName, key);
            } else {
                printerDefaults[printerName].insert(key, val);
                PrinterPrefs::setOption(printerName, key, val);
            }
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
            const Option *opt = findOptionByRole(capsCache.constFind(effPrinter).value(), role);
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
            for (const auto &ch : ui::pdfPaperChoices()) itemMedia->addItem(ch.second, ch.first);
            if (distinctVals.size() == 1)
                itemMedia->setCurrentIndex(qMax(0, itemMedia->findData(*distinctVals.cbegin())));
            else
                itemMedia->setCurrentIndex(0);
            itemMedia->setEnabled(!busy);
        }
        itemMedia->blockSignals(false);
        return;
    }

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
        const Option *opt = findOptionByRole(capsCache.constFind(target).value(), role);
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
        item->setData(0, RoleOptions, QVariant());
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
                    if (const Option *oldOpt = findOptionByRole(capsCache.constFind(prevEff).value(), role)) {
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
            item->setData(0, RoleOptions, QVariant());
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
    if (n == 0) uncertain = false;
    bool partial = false, retry = uncertain;
    for (int i = 0; i < n; ++i) {
        const auto value = queue->topLevelItem(i)->data(0, RoleSubmitted);
        partial |= value.toInt() > 0;
        retry |= value.isValid();
    }
    stopButton->setVisible(busy);
    stopButton->setEnabled(busy && task && !task->stop.load());
    actionButton->setVisible(!busy);
    settings->setEnabled(!busy);
    copies->setEnabled(!partial);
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

    actionButton->setText(retry ? "重试未提交份数" : "开始打印");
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
    if (uncertain && !ui::checkSources(this, queueRecord())) return;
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
                if (const Option *mediaOpt = findOptionByRole(capsCache.constFind(e.printer).value(), "media")) {
                    const QString rawMedia = e.options.value(mediaOpt->key);
                    if (rawMedia != autoMediaValue()) {
                        e.paperSize = normalizePaperSize(rawMedia);
                        if (e.paperSize.isEmpty())
                            e.paperSize = normalizePaperSize(choiceLabel(*mediaOpt, rawMedia));
                    }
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

    pendingRecord = queueRecord();
    pendingRecord.uncertain = false;
    pendingRecord.destination = b.destination;
    pendingRecord.capture(b);
    task = b.state;
    if (!saving) {
        for (const auto &f : pendingRecord.files) {
            task->submitted << f.submitted;
            task->jobs << f.jobs;
        }
    }
    ui::configureTask(this, b);
    auto draft = pendingRecord;
    draft.uncertain = !saving;
    if (!HistoryStore::saveDraft(draft)) {
        if (QMessageBox::warning(this, "无法保存恢复信息", "本次任务中断后可能无法恢复，继续吗？",
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    } else if (!saving) {
        task->checkpoint = [draft, state = task.get()]() mutable {
            draft.finish(*state, "任务中断");
            draft.uncertain = true;
            if (!HistoryStore::saveDraft(draft))
                throw Failure("已提交作业，但无法保存恢复信息，已停止后续提交");
        };
    }
    for (int i = 0; i < b.files.size(); ++i) queue->topLevelItem(i)->setText(3, "等待准备");
    busy = true; syncSelectionControls(); updateActions();
    progress->show(); progress->setRange(0, b.files.size()); progress->setValue(0);
    statusBar()->showMessage(saving ? "正在准备合并" : "正在准备打印");
    work.setFuture(QtConcurrent::run([this, b] {
        try {
            runBatch(b, [this](int row, const QString &s) {
                QMetaObject::invokeMethod(this, [this, row, s] {
                    auto *item = queue->topLevelItem(row); if (!item) return;
                    item->setText(3, s); item->setToolTip(3, s);
                    statusBar()->showMessage(item->text(0) + " · " + s);
                    if (s.startsWith("已准备")) progress->setValue(row + 1);
                }, Qt::QueuedConnection);
            });
            return QString();
        } catch (const std::exception &e) { return QString::fromUtf8(e.what()); }
    }));
}

HistoryRecord Window::queueRecord() const {
    HistoryRecord record;
    const bool saving = isMergePdfMode();
    record.mode = saving ? "merge_pdf" : "print";
    record.source = "main";
    record.uncertain = uncertain;
    record.success = false;
    record.printer = saving ? QString() : defaultPrinter();
    record.copies = saving ? 1 : copies->value();
    record.bySet = saving ? true : order->currentIndex() == 0;
    for (int i = 0; i < queue->topLevelItemCount(); ++i) {
        auto *item = queue->topLevelItem(i);
        HistoryFileEntry hf;
        hf.path = item->data(0, RolePath).toString();
        hf.name = item->text(0);
        hf.range = item->data(1, Qt::UserRole).toString();
        hf.printer = item->data(0, RolePrinter).toString();
        hf.pdfPaper = item->data(0, RolePdfPaper).toString();
        if (saving && hf.pdfPaper.isEmpty())
            hf.pdfPaper = effectivePdfPaper(item).isEmpty() ? kPdfOrigSentinel : effectivePdfPaper(item);
        hf.mediaOverride = item->data(0, RoleMedia).toString();
        hf.colorOverride = item->data(0, RoleColor).toString();
        hf.sidesOverride = item->data(0, RoleSides).toString();
        hf.summary = item->text(2);
        hf.submitted = item->data(0, RoleSubmitted).toInt();
        hf.jobs = item->data(0, RoleJobs).toStringList();
        const auto opts = item->data(0, RoleOptions).toMap();
        for (auto it = opts.cbegin(); it != opts.cend(); ++it) hf.options.insert(it.key(), it.value().toString());
        record.files.append(hf);
    }

    return record;
}

void Window::persistQueue() {
    if (!draftChecked || busy) return;
    auto record = queueRecord();
    for (int i = 0; i < record.files.size(); ++i) {
        auto &f = record.files[i];
        const QFileInfo info(f.path);
        if (info.isFile()) {
            f.size = info.size();
            f.modified = info.lastModified().toMSecsSinceEpoch();
        }
    }
    const bool ok = HistoryStore::saveDraft(record);
    if (!ok && !draftFailed) statusBar()->showMessage("无法保存待处理队列，请检查磁盘权限");
    draftFailed = !ok;
}

void Window::restoreQueue() {
    if (draftChecked || !printersLoaded || standaloneQuickMode || busy) return;
    const auto draft = HistoryStore::draft();
    if (!draft.files.isEmpty() && QMessageBox::question(this, "恢复上次队列",
        QString("发现 %1 个待处理文件，恢复到队列？选择否将丢弃草稿。").arg(draft.files.size())) == QMessageBox::Yes)
    {
        const auto incoming = queueRecord();
        queue->clear();
        loadFromHistory(draft);
        if (!incoming.files.isEmpty()) loadFromHistory(incoming);
    }
    draftChecked = true;
    persistQueue();
}

void Window::loadFromHistory(const HistoryRecord &record) {
    if (busy) {
        QMessageBox::information(this, "正在处理任务", "当前正在执行打印任务，请等待完成后再载入。");
        return;
    }
    const bool queueWasEmpty = (queue->topLevelItemCount() == 0);
    if (!queueWasEmpty && (record.partial() || record.uncertain)) {
        QMessageBox::information(this, "恢复任务", "请先清空当前队列，再恢复中断的任务。");
        return;
    }
    auto sources = record;
    sources.uncertain = false; // Loading is safe. Confirm uncertainty immediately before submission.
    if (!ui::checkSources(this, sources)) return;
    if (queueWasEmpty) {
        uncertain = record.uncertain;
        if (record.mode == "merge_pdf") {
            const int mIdx = devices->findData(kMergePdfPrinter);
            if (mIdx >= 0) devices->setCurrentIndex(mIdx);
        } else {
            if (!record.printer.isEmpty()) {
                const int pIdx = devices->findData(record.printer);
                if (pIdx >= 0) devices->setCurrentIndex(pIdx);
            }
            copies->setValue(qBound(1, record.copies, 999));
            order->setCurrentIndex(record.bySet ? 0 : 1);
        }
    }

    QStringList missing;
    int added = 0;
    for (const auto &hf : record.files) {
        if (record.partial() && hf.submitted >= record.copies) continue;
        QFileInfo fi(hf.path);
        if (!fi.isFile()) {
            missing << hf.name;
            continue;
        }
        auto *item = new QTreeWidgetItem(queue, {fi.fileName(), "全部", "默认", "待处理"});
        item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled);
        item->setData(0, RolePath, fi.absoluteFilePath());
        item->setData(1, Qt::UserRole, hf.range);
        if (record.partial()) {
            item->setData(0, RoleSubmitted, hf.submitted);
            item->setData(0, RoleJobs, hf.jobs);
            item->setText(3, QString("还需 %1 份").arg(record.copies - hf.submitted));
        }
        QVariantMap options;
        for (auto it = hf.options.cbegin(); it != hf.options.cend(); ++it) options.insert(it.key(), it.value());
        item->setData(0, RoleOptions, options);
        const bool missingPrinter = !record.printer.isEmpty() && !physicalPrinters.contains(record.printer);
        item->setData(0, RolePrinter, hf.printer.isEmpty() && missingPrinter ? record.printer : hf.printer);
        item->setData(0, RolePdfPaper, hf.pdfPaper);
        item->setData(0, RoleMedia, hf.mediaOverride);
        item->setData(0, RoleColor, hf.colorOverride);
        item->setData(0, RoleSides, hf.sidesOverride);
        item->setToolTip(0, fi.absoluteFilePath());
        if (!hf.printer.isEmpty() && physicalPrinters.contains(hf.printer))
            ensureCapabilities(hf.printer);
        updateItemSummary(item);
        ++added;
    }
    syncSelectionControls();
    updateActions();
    if (added > 0) {
        switchToPage(0);
        statusBar()->showMessage(QString("已从打印记录载入 %1 个文件").arg(added));
    }
    if (!missing.isEmpty()) {
        QMessageBox::information(this, "部分原文件未找到",
            "以下文件已移动或删除，未能载入：\n" + missing.join("\n"));
    }
}

void Window::enterMainMode() {
    standaloneQuickMode = false;
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        qApp->setQuitOnLastWindowClosed(false);
        if (!tray->isVisible()) tray->show();
    } else {
        qApp->setQuitOnLastWindowClosed(true);
    }
    showWindow();
    restoreQueue();
}

void Window::handleCommand(const LaunchCommand &cmd) {
    if (cmd.action == "quick-print") {
        openQuickPrint(cmd.files);
        return;
    }
    enterMainMode();
    if (cmd.action == "history") {
        switchToPage(1);
    } else if (cmd.action == "settings") {
        switchToPage(2);
    } else if (cmd.action == "processes") {
        switchToPage(2);
        if (settingsPage) settingsPage->openProcessMonitor();
    } else if (cmd.action == "about") {
        switchToPage(3);
    } else {
        if (!cmd.files.isEmpty()) {
            switchToPage(0);
            addFiles(cmd.files);
        }
    }
}

void Window::openQuickPrint(const QStringList &paths) {
    const QString preferred = devices->currentData().toString();
    auto *dlg = new QuickPrintDialog(
        paths,
        printersLoaded,
        physicalPrinters,
        preferred,
        capsCache,
        settingsPage ? settingsPage->defaultOrder() : 0,
        settingsPage ? settingsPage->defaultPdfPaper() : QString(),
        nullptr);
    ++activeQuickDialogs;

    connect(dlg, &QuickPrintDialog::openInMainWindowRequested, this, [this](const QStringList &files) {
        enterMainMode();
        switchToPage(0);
        if (!files.isEmpty()) addFiles(files);
    });
    connect(dlg, &QuickPrintDialog::printCompleted, this, [this](const QString &summary) {
        statusBar()->showMessage(summary);
        if (!standaloneQuickMode && !isVisible() && tray->isVisible())
            notifyDesktop(tray, "快印盒", summary, false, 3000);
    });
    connect(dlg, &QuickPrintDialog::historyUpdated, this, [this] {
        if (historyPage) historyPage->reload();
    });
    connect(dlg, &QObject::destroyed, this, [this] {
        activeQuickDialogs = qMax(0, activeQuickDialogs - 1);
        if ((exiting || (standaloneQuickMode && !isVisible())) && activeQuickDialogs == 0 && !busy)
            qApp->quit();
    });

    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

void Window::showWindow() { showNormal(); raise(); activateWindow(); }
void Window::requestExit() {
    if (busy || activeQuickDialogs > 0) {
        if (busy) {
            showWindow();
            if (QMessageBox::question(this, "退出快印盒", "任务仍在处理，完成后退出？") == QMessageBox::Yes)
                exiting = true;
            return;
        }
        QMessageBox::information(this, "退出快印盒", "仍有快速打印窗口打开，请先关闭后再退出。");
        return;
    }
    qApp->quit();
}
void Window::closeEvent(QCloseEvent *event) {
    if (!standaloneQuickMode && closeToTray && tray->isVisible() && QSystemTrayIcon::isSystemTrayAvailable()) {
        hide(); event->ignore(); return;
    }
    if (busy) { event->ignore(); requestExit(); return; }
    if (activeQuickDialogs > 0) {
        standaloneQuickMode = true;
        if (tray->isVisible()) tray->hide();
        hide();
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
    qApp->quit();
}
