#include "model.h"
#ifdef PRINT_KIT_USE_CUPS
#include <cups/cups.h>
#include <cups/ppd.h>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <memory>

namespace {
struct Dest {
    cups_dest_t *p;
    explicit Dest(const QString &name) : p(cupsGetNamedDest(CUPS_HTTP_DEFAULT, name.toUtf8().constData(), nullptr)) {
        if (!p) throw Failure("打印队列不可用：" + name);
    }
    ~Dest() { cupsFreeDests(1, p); }
};
struct Options {
    int count = 0;
    cups_option_t *data = nullptr;
    void add(const QString &k, const QString &v) {
        count = cupsAddOption(k.toUtf8().constData(), v.toUtf8().constData(), count, &data);
    }
    ~Options() { cupsFreeOptions(count, data); }
};
QString cupsError() { return QString::fromUtf8(cupsLastErrorString()); }
bool supportsSets(cups_dest_t *dest) {
    const char *uri=cupsGetOption("printer-uri-supported",dest->num_options,dest->options);
    if (!uri) return false;
    ipp_t *request=ippNewRequest(IPP_OP_GET_PRINTER_ATTRIBUTES);
    ippAddString(request,IPP_TAG_OPERATION,IPP_TAG_URI,"printer-uri",nullptr,uri);
    const char *attrs[]={"multiple-document-jobs-supported","multiple-document-handling-supported"};
    ippAddStrings(request,IPP_TAG_OPERATION,IPP_TAG_KEYWORD,"requested-attributes",2,nullptr,attrs);
    std::unique_ptr<ipp_t,decltype(&ippDelete)> reply(cupsDoRequest(CUPS_HTTP_DEFAULT,request,"/"),ippDelete);
    if (!reply || ippGetStatusCode(reply.get())>IPP_STATUS_OK_EVENTS_COMPLETE) return false;
    auto multi=ippFindAttribute(reply.get(),attrs[0],IPP_TAG_BOOLEAN);
    auto handling=ippFindAttribute(reply.get(),attrs[1],IPP_TAG_KEYWORD);
    return multi && ippGetBoolean(multi,0) && handling &&
        ippContainsString(handling,"separate-documents-collated-copies");
}
QString display(const QString &v) {
    static const QMap<QString,QString> names = {{"one-sided","单面"},{"two-sided-long-edge","双面 · 长边"},
        {"two-sided-short-edge","双面 · 短边"},{"monochrome","黑白"},{"color","彩色"},
        {"auto","自动"},{"DuplexNoTumble","双面 · 长边"},{"DuplexTumble","双面 · 短边"},
        {"Gray","黑白"},{"Grayscale","黑白"},{"None","无"},{"iso_a4_210x297mm","A4"}};
    return names.value(v,v);
}
struct Standard { const char *ipp, *ppd, *label; QStringList preferred; };
const QVector<Standard> standard = {
    {"sides","Duplex","单双面",{"two-sided-long-edge","DuplexNoTumble"}},
    {"print-color-mode","ColorModel","色彩",{"monochrome","Gray","Grayscale","Black"}},
    {"media","PageSize","纸张",{"iso_a4_210x297mm","A4"}},
    {"media-source","InputSlot","纸盒",{}}
};
void choose(Option &o, const QStringList &preferred, QStringList &missing) {
    for (const auto &p : preferred)
        for (const auto &item : o.choices)
            if (item.first.compare(p,Qt::CaseInsensitive)==0) { o.selected=item.first; return; }
    if (!preferred.isEmpty()) missing << o.label;
}
}

QVector<Printer> printers() {
    cups_dest_t *list = nullptr;
    const int n = cupsGetDests(&list);
    QVector<Printer> result;
    for (int i=0; i<n; ++i)
        if (!list[i].instance) result.append({QString::fromUtf8(list[i].name), bool(list[i].is_default)});
    cupsFreeDests(n,list);
    return result;
}

Capabilities capabilities(const QString &name) {
    Dest d(name);
    Capabilities caps;
    std::unique_ptr<cups_dinfo_t, decltype(&cupsFreeDestInfo)> info(
        cupsCopyDestInfo(CUPS_HTTP_DEFAULT,d.p),cupsFreeDestInfo);
    QStringList missing;
    QSet<QString> mapped;
    if (info) {
        auto attr = [&](const char *key) { return cupsFindDestSupported(CUPS_HTTP_DEFAULT,d.p,info.get(),key); };
        auto copies = attr("copies");
        if (copies && ippGetValueTag(copies)==IPP_TAG_RANGE)
            ippGetRange(copies,0,&caps.maxCopies);
        caps.multiCollated=supportsSets(d.p);
        for (const auto &s : standard) {
            auto a = attr(s.ipp);
            if (!a) continue;
            Option o;
            o.key=s.ipp; o.label=s.label;
            for (int i=0;i<ippGetCount(a);++i) {
                const auto raw=ippGetString(a,i,nullptr);
                if (!raw) continue;
                const QString v=QString::fromUtf8(raw);
                o.choices.append({v,display(v)});
            }
            if (o.choices.isEmpty()) continue;
            auto def=cupsFindDestDefault(CUPS_HTTP_DEFAULT,d.p,info.get(),s.ipp);
            const char *v=def ? ippGetString(def,0,nullptr) : nullptr;
            o.selected=v ? QString::fromUtf8(v) : o.choices.first().first;
            choose(o,s.preferred,missing);
            caps.options << o;
            mapped.insert(s.ppd);
        }
    }
    const char *tmp=cupsGetPPD(d.p->name);
    if (tmp) {
        const QByteArray path(tmp);
        std::unique_ptr<ppd_file_t,decltype(&ppdClose)> ppd(ppdOpenFile(path),ppdClose);
        QFile::remove(QFile::decodeName(path));
        if (ppd) {
            ppdMarkDefaults(ppd.get());
            cupsMarkOptions(ppd.get(),d.p->num_options,d.p->options);
            for (auto *p=ppdFirstOption(ppd.get()); p; p=ppdNextOption(ppd.get())) {
                const QString key=QString::fromLatin1(p->keyword);
                if (mapped.contains(key) || key=="PageRegion" || key=="Collate" ||
                    key=="Copies" || p->section==PPD_ORDER_EXIT || p->ui==PPD_UI_PICKMANY) continue;
                Option o;
                o.key=key; o.label=QString::fromUtf8(p->text); o.advanced=true;
                auto marked=ppdFindMarkedChoice(ppd.get(),p->keyword);
                o.selected=QString::fromLatin1(marked ? marked->choice : p->defchoice);
                for (int i=0;i<p->num_choices;++i) {
                    auto &c=p->choices[i];
                    if (QByteArray(c.choice)=="Custom") continue;
                    o.choices.append({QString::fromLatin1(c.choice),QString::fromUtf8(c.text)});
                }
                if (o.choices.isEmpty()) continue;
                for (const auto &s : standard) if (key==s.ppd) {
                    o.label=s.label; o.advanced=false;
                    choose(o,s.preferred,missing); mapped.insert(key); break;
                }
                caps.options << o;
            }
        }
    }
    for (const auto &s : standard)
        if (!s.preferred.isEmpty() && !mapped.contains(s.ppd)) missing << s.label;
    if (!missing.isEmpty()) caps.notice="以下首选设置不可用或未经驱动确认：" + missing.join("、");
    return caps;
}

static int sendJob(const QStringList &paths, const QStringList &titles,
                   const Ticket &ticket, int copies, bool multi) {
    Options opts;
    for (auto it=ticket.options.cbegin(); it!=ticket.options.cend();++it) opts.add(it.key(),it.value());
    opts.add("copies",QString::number(copies));
    if (copies>1) opts.add("Collate","True");
    if (multi) opts.add("multiple-document-handling","separate-documents-collated-copies");
    const QByteArray dest=ticket.printer.toUtf8();
    const QByteArray title=titles.join(" + ").left(120).toUtf8();
    const int id=cupsCreateJob(CUPS_HTTP_DEFAULT,dest.constData(),title.constData(),opts.count,opts.data);
    if (id<=0) throw Failure("创建作业失败：" + cupsError());
    try {
        QByteArray block(64*1024,Qt::Uninitialized);
        for (int i=0;i<paths.size();++i) {
            QFile f(paths[i]);
            if (!f.open(QIODevice::ReadOnly)) throw Failure(f.errorString());
            const QByteArray docTitle=titles[i].toUtf8();
            if (cupsStartDocument(CUPS_HTTP_DEFAULT,dest.constData(),id,docTitle.constData(),CUPS_FORMAT_PDF,
                                  i==paths.size()-1)!=HTTP_STATUS_CONTINUE) throw Failure(cupsError());
            qint64 n;
            while ((n=f.read(block.data(),block.size()))>0)
                if (cupsWriteRequestData(CUPS_HTTP_DEFAULT,block.constData(),size_t(n))!=HTTP_STATUS_CONTINUE)
                    throw Failure(cupsError());
            if (n<0) throw Failure(f.errorString());
            if (cupsFinishDocument(CUPS_HTTP_DEFAULT,dest.constData())>IPP_STATUS_OK_EVENTS_COMPLETE)
                throw Failure(cupsError());
        }
    } catch (const std::exception &e) {
        const auto result=cupsCancelJob2(CUPS_HTTP_DEFAULT,dest.constData(),id,0);
        throw Failure(QString("作业 #%1 提交中断（%2）：%3").arg(id)
            .arg(result<=IPP_STATUS_OK_EVENTS_COMPLETE ? "已请求取消" : "取消失败，请检查队列",QString::fromUtf8(e.what())));
    }
    return id;
}

void submitBatch(const QStringList &paths,const Batch &batch,const Status &status) {
    const auto &t=batch.ticket;
    const Capabilities caps=capabilities(t.printer);
    for (auto it=t.options.cbegin(); it!=t.options.cend(); ++it) {
        bool found=false;
        for (const auto &o:caps.options) if (o.key==it.key())
            for (const auto &choice:o.choices) if (choice.first==it.value()) found=true;
        if (!found) throw Failure("驱动设置已变化，请刷新打印机：" + it.key());
    }
    const bool multi=t.bySet && paths.size()>1 && caps.multiCollated;
    QStringList titles;
    for (auto &e:batch.files) titles << QFileInfo(e.path).fileName();
    QVector<QStringList> ids(paths.size());
    auto record=[&](int i,int id) {
        ids[i] << QString::number(id);
        status(i,"已提交 #" + ids[i].join(", "));
    };
    if (multi) {
        int remaining=t.copies;
        while (remaining>0) {
            const int n=qMin(remaining,qMax(1,caps.maxCopies));
            const int id=sendJob(paths,titles,t,n,true);
            for (int i=0;i<paths.size();++i) record(i,id);
            remaining-=n;
        }
        return;
    }
    const int passes=t.bySet && paths.size()>1 ? t.copies : 1;
    for (int pass=0;pass<passes;++pass) {
        for (int i=0;i<paths.size();++i) {
            int remaining=t.copies/passes;
            while (remaining>0) {
                const int n=qMin(remaining,qMax(1,caps.maxCopies));
                record(i,sendJob({paths[i]},{titles[i]},t,n,false));
                remaining-=n;
            }
        }
    }
}
#else
QVector<Printer> printers() {
    return {};
}
Capabilities capabilities(const QString &) {
    Capabilities caps;
    caps.notice = "当前构建未启用 CUPS，仅支持界面预览与 PDF 合并。";
    return caps;
}
void submitBatch(const QStringList &, const Batch &, const Status &) {
    throw Failure("当前平台构建未启用 CUPS 打印功能");
}
#endif
