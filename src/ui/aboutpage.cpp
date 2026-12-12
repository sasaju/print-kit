#include "ui/aboutpage.h"
#include "ui/widgets.h"
#include <QApplication>
#include <QFormLayout>
#include <QLabel>
#include <QPixmap>
#include <QVBoxLayout>

AboutPage::AboutPage(QWidget *parent) : QWidget(parent) {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setAlignment(Qt::AlignHCenter | Qt::AlignTop);

    auto *wrapper = ui::makeCard();
    wrapper->setMaximumWidth(620);
    wrapper->setMinimumWidth(520);
    auto *lay = new QVBoxLayout(wrapper);
    lay->setContentsMargins(32, 30, 32, 28);
    lay->setSpacing(12);
    lay->setAlignment(Qt::AlignHCenter);

    auto *logo = new QLabel;
    logo->setAlignment(Qt::AlignCenter);
    logo->setPixmap(QPixmap(":/icons/app-icon.png").scaled(76, 76, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    lay->addWidget(logo);

    auto *appTitle = ui::makeLabel("打印清单 (Print Kit)", "aboutTitle");
    appTitle->setAlignment(Qt::AlignCenter);
    lay->addWidget(appTitle);

    auto *versionBadge = ui::makeLabel("v" + qApp->applicationVersion(), "badge");
    versionBadge->setAlignment(Qt::AlignCenter);
    lay->addWidget(versionBadge, 0, Qt::AlignHCenter);

    auto *desc = ui::makeLabel("适用于 ARM、Linux 国产系统的批量打印与 PDF 合并工具。\n"
                               "把文档拖进队列排好顺序，即可一键整套打印或合并保存。", "muted");
    desc->setAlignment(Qt::AlignCenter);
    desc->setWordWrap(true);
    lay->addWidget(desc);

    auto *infoCard = ui::makeCard("subcard");
    auto *infoForm = new QFormLayout(infoCard);
    infoForm->setContentsMargins(18, 14, 18, 14);
    infoForm->setSpacing(10);

    auto *fmtLabel = new QLabel(".doc / .docx / .xls / .xlsx / .ppt / .pptx / .wps / .et / .dps / .pdf");
    fmtLabel->setWordWrap(true);
    auto *featLabel = new QLabel("整套打印 · 多机与 A3/A4 混打 · 选页合并 PDF · 后台静默转换");
    featLabel->setWordWrap(true);
    auto *giteeLink = new QLabel(
        "<a href=\"https://gitee.com/sasaju/print-kit\" style=\"color:#005fb8;text-decoration:none;\">"
        "https://gitee.com/sasaju/print-kit</a>");
    giteeLink->setOpenExternalLinks(true);
    auto *githubLink = new QLabel(
        "<a href=\"https://github.com/sasaju/print-kit\" style=\"color:#005fb8;text-decoration:none;\">"
        "https://github.com/sasaju/print-kit</a>");
    githubLink->setOpenExternalLinks(true);

    infoForm->addRow("支持后缀", fmtLabel);
    infoForm->addRow("主要功能", featLabel);
    infoForm->addRow("Gitee 仓库", giteeLink);
    infoForm->addRow("GitHub 仓库", githubLink);
    lay->addWidget(infoCard);

    outer->addWidget(wrapper);
    outer->addStretch();
}
