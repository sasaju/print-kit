#include "ui/aboutpage.h"
#include "ui/widgets.h"
#include <QApplication>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
QString openSourceLicenseText() {
    return QStringLiteral(
        "打印清单 (Print Kit)\n"
        "Copyright (c) 2026 lifly.cn (sasaju)\n"
        "本软件基于 MIT License 开源发布。\n"
        "\n"
        "============================================================\n"
        "第三方开源组件与运行期接口说明\n"
        "============================================================\n"
        "\n"
        "1. Qt 5 (QtWidgets / QtGui / QtCore / QtConcurrent / QtNetwork)\n"
        "   版权所有：The Qt Company Ltd.\n"
        "   开源协议：GNU Lesser General Public License v3.0 (LGPL-3.0)\n"
        "   使用方式：动态链接系统共享库（用户可自由替换系统 Qt 运行库）。\n"
        "   官方许可：https://www.qt.io/licensing/\n"
        "   系统本地协议文本：/usr/share/common-licenses/LGPL-3\n"
        "\n"
        "2. CUPS (libcups2)\n"
        "   版权所有：OpenPrinting / Apple Inc.\n"
        "   开源协议：Apache License 2.0 (with LLVM Exception)\n"
        "   使用方式：动态链接系统打印服务共享库。\n"
        "   项目主页：https://openprinting.github.io/cups/\n"
        "   系统本地协议文本：/usr/share/common-licenses/Apache-2.0\n"
        "\n"
        "3. Poppler (poppler-utils: pdfinfo / pdftocairo / pdfunite)\n"
        "   版权所有：The Poppler Developers\n"
        "   开源协议：GNU General Public License v2.0 / v3.0\n"
        "   使用方式：以独立外部命令行进程方式调用系统工具处理 PDF 页码与合并。\n"
        "   项目主页：https://poppler.freedesktop.org/\n"
        "\n"
        "4. WPS Office RPC 接口说明\n"
        "   处理 Word / Excel / PPT / WPS 文档时，仅在运行期动态加载用户本机\n"
        "   已安装的金山 WPS Office 公开 RPC 组件进行格式转换，本安装包不包含\n"
        "   亦不分发任何 WPS Office 闭源程序或动态库。\n"
        "\n"
        "============================================================\n"
        "MIT License（本软件许可原文）\n"
        "============================================================\n"
        "\n"
        "Permission is hereby granted, free of charge, to any person obtaining a copy\n"
        "of this software and associated documentation files (the \"Software\"), to deal\n"
        "in the Software without restriction, including without limitation the rights\n"
        "to use, copy, modify, merge, publish, distribute, sublicense, and/or sell\n"
        "copies of the Software, and to permit persons to whom the Software is\n"
        "furnished to do so, subject to the following conditions:\n"
        "\n"
        "The above copyright notice and this permission notice shall be included in all\n"
        "copies or substantial portions of the Software.\n"
        "\n"
        "THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR\n"
        "IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,\n"
        "FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE\n"
        "AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER\n"
        "LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,\n"
        "OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE\n"
        "SOFTWARE.\n"
    );
}
} // namespace

AboutPage::AboutPage(QWidget *parent) : QWidget(parent) {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setAlignment(Qt::AlignHCenter | Qt::AlignTop);

    auto *wrapper = ui::makeCard();
    wrapper->setMaximumWidth(620);
    wrapper->setMinimumWidth(520);
    auto *lay = new QVBoxLayout(wrapper);
    lay->setContentsMargins(32, 28, 32, 26);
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
    auto *licenseLabel = new QLabel("MIT License · Copyright © 2026 lifly.cn");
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
    infoForm->addRow("开源协议", licenseLabel);
    infoForm->addRow("Gitee 仓库", giteeLink);
    infoForm->addRow("GitHub 仓库", githubLink);
    lay->addWidget(infoCard);

    auto *footerRow = new QHBoxLayout;
    footerRow->setContentsMargins(0, 4, 0, 0);
    auto *licenseBtn = new QPushButton("开源许可与第三方组件");
    licenseBtn->setCursor(Qt::PointingHandCursor);
    footerRow->addStretch();
    footerRow->addWidget(licenseBtn);
    footerRow->addStretch();
    lay->addLayout(footerRow);

    connect(licenseBtn, &QPushButton::clicked, this, [this] {
        QDialog dlg(this);
        dlg.setWindowFlags(Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
                           Qt::WindowCloseButtonHint);
        dlg.setWindowTitle("开源许可与第三方组件 - 打印清单");
        dlg.setWindowIcon(QIcon(":/icons/app-icon.png"));
        dlg.resize(620, 480);

        auto *dLay = new QVBoxLayout(&dlg);
        dLay->setContentsMargins(16, 14, 16, 14);
        dLay->setSpacing(10);

        auto *editor = new QPlainTextEdit;
        editor->setReadOnly(true);
        editor->setPlainText(openSourceLicenseText());
        dLay->addWidget(editor, 1);

        auto *btnBar = new QHBoxLayout;
        btnBar->addStretch();
        auto *closeBtn = new QPushButton("关闭");
        closeBtn->setCursor(Qt::PointingHandCursor);
        btnBar->addWidget(closeBtn);
        dLay->addLayout(btnBar);
        connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

        dlg.exec();
    });

    outer->addWidget(wrapper);
    outer->addStretch();
}
