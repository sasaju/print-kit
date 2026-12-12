#include "window.h"
#include "converter.h"
#include <QApplication>
#include <QTreeWidget>
#include <QHeaderView>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QPainter>
#include <QFormLayout>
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
class FileQueue final : public QTreeWidget {
public:
    std::function<void(const QStringList &)> receive;
    FileQueue() {
        setColumnCount(3);
        setHeaderLabels({"文件","打印页码","状态"});
        setRootIsDecorated(false);
        setSelectionMode(QAbstractItemView::ExtendedSelection);
        setDragDropMode(QAbstractItemView::InternalMove);
        setDefaultDropAction(Qt::MoveAction);
        setDropIndicatorShown(true);
        header()->setStretchLastSection(false);
        header()->setSectionResizeMode(0,QHeaderView::Stretch);
        header()->setSectionResizeMode(1,QHeaderView::Interactive);
        header()->setSectionResizeMode(2,QHeaderView::Interactive);
        setColumnWidth(1,95); setColumnWidth(2,120);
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
            p.drawText(viewport()->rect(),Qt::AlignCenter,"拖入 Word 或 PDF 文件");
        }
    }
};
QLabel *label(const QString &s,const char *name) {
    auto l=new QLabel(s); l->setObjectName(name); return l;
}
QFrame *card() { auto f=new QFrame; f->setObjectName("card"); return f; }
void emptyLayout(QLayout *layout) {
    while (auto it=layout->takeAt(0)) { delete it->widget(); delete it; }
}
// QFutureWatcher delivers results on the GUI thread, including during printer changes.
template<class Fn,class Done>
void load(QObject *owner, Fn fn, Done done) {
    using T=decltype(fn());
    auto w=new QFutureWatcher<T>(owner);
    QObject::connect(w,&QFutureWatcher<T>::finished,owner,[w,done] {
        done(w->result()); w->deleteLater();
    });
    w->setFuture(QtConcurrent::run(fn));
}
}

Window::Window() {
    setWindowTitle("打印清单");
    resize(1050,680);
    auto canvas=new QWidget; canvas->setObjectName("canvas"); setCentralWidget(canvas);
    auto outer=new QVBoxLayout(canvas); outer->setContentsMargins(20,16,20,18); outer->setSpacing(12);
    outer->addWidget(label("打印清单","heading"));
    auto columns=new QHBoxLayout; columns->setSpacing(14); outer->addLayout(columns,1);
    auto left=card(); columns->addWidget(left,3);
    auto list=new QVBoxLayout(left); list->setContentsMargins(15,15,15,15);
    auto title=new QHBoxLayout; list->addLayout(title);
    title->addWidget(label("文件队列","section")); title->addStretch();
    count=label("0 个文件","muted"); title->addWidget(count);
    auto tools=new QHBoxLayout; list->addLayout(tools);
    add=new QPushButton("添加文件"); remove=new QPushButton("移除"); clear=new QPushButton("清空");
    tools->addWidget(add); tools->addStretch(); tools->addWidget(remove); tools->addWidget(clear);
    auto fileQueue=new FileQueue; queue=fileQueue;
    fileQueue->receive=[this](const QStringList &paths){addFiles(paths);};
    list->addWidget(queue,1);
    auto pageRow=new QHBoxLayout; list->addLayout(pageRow);
    pageRow->addWidget(new QLabel("选中文件页码"));
    range=new QLineEdit; range->setPlaceholderText("全部页，或输入 1-3,5"); pageRow->addWidget(range,1);
    connect(range,&QLineEdit::textEdited,this,[this](const QString &s){
        if (queue->selectedItems().size()==1) {
            auto item=queue->selectedItems().first();
            item->setData(1,Qt::UserRole,s); item->setText(1,s.trimmed().isEmpty() ? "全部" : s);
        }
    });
    connect(queue,&QTreeWidget::itemSelectionChanged,this,[this]{updateActions();});
    connect(add,&QPushButton::clicked,this,[this]{addFiles(QFileDialog::getOpenFileNames(this,
        "添加文件",{}, "Word 和 PDF (*.doc *.docx *.pdf *.DOC *.DOCX *.PDF);;所有文件 (*)"));});
    connect(remove,&QPushButton::clicked,this,[this]{qDeleteAll(queue->selectedItems()); updateActions();});
    connect(clear,&QPushButton::clicked,this,[this]{queue->clear(); updateActions();});

    auto right=card(); right->setMinimumWidth(280); columns->addWidget(right,2);
    auto panel=new QVBoxLayout(right); panel->setContentsMargins(15,15,15,15);
    panel->addWidget(label("打印设置","section"));
    auto scroll=new QScrollArea; scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame);
    scroll->setObjectName("settingsScroll");
    settings=new QWidget; settings->setObjectName("settingsPanel"); scroll->setWidget(settings); panel->addWidget(scroll,1);
    auto controlsLayout=new QVBoxLayout(settings); controlsLayout->setContentsMargins(1,7,3,5);
    auto printerRow=new QHBoxLayout; devices=new QComboBox; refresh=new QPushButton("刷新");
    printerRow->addWidget(devices,1); printerRow->addWidget(refresh);
    controlsLayout->addWidget(new QLabel("打印机")); controlsLayout->addLayout(printerRow);
    auto base=new QFormLayout; controlsLayout->addLayout(base);
    copies=new QSpinBox; copies->setRange(1,999); base->addRow("份数",copies);
    order=new QComboBox; order->addItems({"按整套","按文件"}); base->addRow("打印顺序",order);
    optionBox=new QWidget; new QFormLayout(optionBox); optionBox->layout()->setContentsMargins(0,0,0,0);
    controlsLayout->addWidget(optionBox);
    advanced=new QPushButton("驱动高级选项"); advanced->setCheckable(true);
    controlsLayout->addWidget(advanced);
    advancedBox=new QWidget; new QFormLayout(advancedBox); advancedBox->layout()->setContentsMargins(0,0,0,0);
    controlsLayout->addWidget(advancedBox); advancedBox->hide(); advanced->hide();
    connect(advanced,&QPushButton::toggled,advancedBox,&QWidget::setVisible);
    notice=label("","notice"); notice->setWordWrap(true); controlsLayout->addWidget(notice);
    controlsLayout->addStretch();
    print=new QPushButton("开始打印"); print->setObjectName("primary");
    save=new QPushButton("合并另存为 PDF"); panel->addWidget(print); panel->addWidget(save);
    connect(print,&QPushButton::clicked,this,[this]{start(false);});
    connect(save,&QPushButton::clicked,this,[this]{start(true);});
    connect(refresh,&QPushButton::clicked,this,[this]{refreshPrinters();});
    connect(devices,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this]{loadOptions();});
    rpcState=label(WpsConverter::description(),"muted"); statusBar()->addPermanentWidget(rpcState);
#ifdef Q_OS_LINUX
    load(this,[]{
        QProcess p;
        p.start("dpkg-query",{"-W","-f=${db:Status-Abbrev} ${Version}\\n","wps-office",
                              "cn.wps.wps-office-pro","cn.wps.wps-office"});
        if (!p.waitForFinished(3000)) return QString();
        for (const QString &line:QString::fromUtf8(p.readAllStandardOutput()).split('\n'))
            if (line.startsWith("ii ")) return line.mid(3).trimmed();
        return QString();
    },[this](const QString &version){
        if (!version.isEmpty()) rpcState->setText("WPS "+version+" · "+WpsConverter::description());
    });
#endif
    progress=new QProgressBar; progress->setMaximumWidth(110); progress->setTextVisible(false);
    progress->setFixedHeight(5); statusBar()->addPermanentWidget(progress); progress->hide();

    tray=new QSystemTrayIcon(windowIcon(),this);
    auto menu=new QMenu(this); menu->addAction("显示主窗口",this,[this]{showWindow();});
    menu->addAction("退出",this,[this]{requestExit();});
    tray->setContextMenu(menu); tray->setToolTip("打印清单");
    connect(tray,&QSystemTrayIcon::activated,this,[this](QSystemTrayIcon::ActivationReason reason){
        if (reason==QSystemTrayIcon::Trigger || reason==QSystemTrayIcon::DoubleClick) showWindow();
    });
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        qApp->setQuitOnLastWindowClosed(false);
        tray->show();
    }
    connect(&work,&QFutureWatcher<QString>::finished,this,[this]{
        busy=false; progress->hide(); updateActions();
        const QString error=work.result();
        const QString summary=error.isEmpty() ? "本批任务已处理" : "任务中止：" + error;
        statusBar()->showMessage(summary);
        if (!error.isEmpty()) {
            if (isVisible()) QMessageBox::warning(this,"任务中止",error);
            else tray->showMessage("打印清单",summary,QSystemTrayIcon::Warning);
        }
        if (exiting) qApp->quit();
    });
    updateActions(); refreshPrinters();
}

void Window::addFiles(const QStringList &paths) {
    if (busy) return;
    QStringList skipped;
    for (const auto &path:paths) {
        QFileInfo f(path);
        const QString ext=f.suffix().toLower();
        if (!f.isFile() || !QStringList({"pdf","doc","docx"}).contains(ext)) {
            skipped << (ext=="ofd" ? f.fileName()+"：请先在数科 OFD 中另存为 PDF，确认印章后再添加。" :
                                   f.fileName()+"：不支持此文件"); continue;
        }
        auto item=new QTreeWidgetItem(queue,{f.fileName(),"全部","待处理"});
        item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled);
        item->setData(0,Qt::UserRole,f.absoluteFilePath()); item->setToolTip(0,f.absoluteFilePath());
    }
    updateActions();
    if (!skipped.isEmpty()) QMessageBox::information(this,"部分文件未添加",skipped.join("\n"));
}

void Window::refreshPrinters() {
    const auto old=devices->currentData().toString();
    const int generation=++discovery;
    ready=false; refresh->setEnabled(false); devices->setEnabled(false);
    notice->setText("正在查找打印机…"); updateActions();
    load(this,[]{return printers();},[this,old,generation](QVector<Printer> found){
        if (generation!=discovery) return;
        devices->blockSignals(true); devices->clear();
        int selected=0;
        for (const auto &p:found) {
            devices->addItem(p.name,p.name);
            if ((old.isEmpty() && p.isDefault) || p.name==old) selected=devices->count()-1;
        }
        devices->setCurrentIndex(selected); devices->blockSignals(false);
        refresh->setEnabled(true); devices->setEnabled(!found.isEmpty()); loadOptions();
    });
}

void Window::loadOptions() {
    const int generation=++discovery;
    const auto name=devices->currentData().toString();
    ready=false; controls.clear(); emptyLayout(optionBox->layout()); emptyLayout(advancedBox->layout());
    advanced->setChecked(false); advanced->hide(); updateActions();
    if (name.isEmpty()) { notice->setText("未找到打印机，可继续合并 PDF。"); return; }
    notice->setText("正在读取驱动选项…");
    load(this,[name]{
        try { return qMakePair(capabilities(name),QString()); }
        catch (const std::exception &e) { return qMakePair(Capabilities(),QString::fromUtf8(e.what())); }
    },[this,generation](QPair<Capabilities,QString> result){
        if (generation!=discovery) return;
        caps=result.first; ready=result.second.isEmpty();
        notice->setText(ready ? caps.notice : result.second);
        for (const auto &o:caps.options) {
            auto combo=new QComboBox;
            for (const auto &v:o.choices) combo->addItem(v.second,v.first);
            combo->setCurrentIndex(qMax(0,combo->findData(o.selected)));
            auto box=o.advanced ? advancedBox : optionBox;
            static_cast<QFormLayout *>(box->layout())->addRow(o.label,combo);
            controls.insert(o.key,combo);
            if (o.advanced) advanced->show();
        }
        updateActions();
    });
}

void Window::updateActions() {
    int n=queue->topLevelItemCount();
    count->setText(QString("%1 个文件").arg(n)); add->setEnabled(!busy);
    remove->setEnabled(!busy && !queue->selectedItems().isEmpty()); clear->setEnabled(!busy && n);
    queue->setDragEnabled(!busy); queue->setAcceptDrops(!busy);
    range->setEnabled(!busy && queue->selectedItems().size()==1);
    if (range->isEnabled()) {
        const QString saved=queue->selectedItems().first()->data(1,Qt::UserRole).toString();
        if (range->text()!=saved) range->setText(saved);
    } else {
        range->clear();
    }
    settings->setEnabled(!busy); print->setEnabled(!busy && n && ready); save->setEnabled(!busy && n);
}

void Window::start(bool saving) {
    if (busy) return;
    Batch b;
    for (int i=0;i<queue->topLevelItemCount();++i) {
        auto item=queue->topLevelItem(i);
        b.files.append({item->data(0,Qt::UserRole).toString(),item->data(1,Qt::UserRole).toString()});
    }
    if (saving) {
        QFileDialog dialog(this,"合并另存为 PDF",{},"PDF (*.pdf)");
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setDefaultSuffix("pdf");
        dialog.selectFile("材料汇总.pdf");
        if (dialog.exec()!=QDialog::Accepted || dialog.selectedFiles().isEmpty()) return;
        b.destination=dialog.selectedFiles().first();
    } else {
        b.ticket.printer=devices->currentData().toString(); b.ticket.copies=copies->value();
        b.ticket.bySet=order->currentIndex()==0;
        for (auto it=controls.begin();it!=controls.end();++it)
            b.ticket.options.insert(it.key(),it.value()->currentData().toString());
        if (!caps.notice.isEmpty() && QMessageBox::question(this,"确认打印设置",
            caps.notice+"\n按当前设置继续打印？")!=QMessageBox::Yes) return;
    }
    for (int i=0;i<b.files.size();++i) queue->topLevelItem(i)->setText(2,"等待准备");
    busy=true; updateActions(); progress->show(); progress->setRange(0,b.files.size()); progress->setValue(0);
    statusBar()->showMessage(saving ? "正在准备合并" : "正在准备打印");
    work.setFuture(QtConcurrent::run([this,b]{
        try {
            runBatch(b,[this](int row,const QString &s){
                QMetaObject::invokeMethod(this,[this,row,s]{
                    auto item=queue->topLevelItem(row); if (!item) return;
                    item->setText(2,s); item->setToolTip(2,s);
                    statusBar()->showMessage(item->text(0)+" · "+s);
                    if (s=="已准备") progress->setValue(row+1);
                },Qt::QueuedConnection);
            });
            return QString();
        } catch (const std::exception &e) { return QString::fromUtf8(e.what()); }
    }));
}

void Window::showWindow() { showNormal(); raise(); activateWindow(); }
void Window::requestExit() {
    if (busy) {
        showWindow();
        if (QMessageBox::question(this,"退出打印清单","任务仍在处理，完成后退出？")==QMessageBox::Yes)
            exiting=true;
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
