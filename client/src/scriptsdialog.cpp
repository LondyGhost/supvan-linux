#include "scriptsdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

// ── 编辑脚本（2026-12-09，反编译 frmPrintScriptSetting）──────────────────
// 反编译原文钉死的部分：
//   窗口标题「脚本设置」、ClientSize 666×535、FixedToolWindow；
//   脚本名称：MaxLength 20，默认 "TEST"（ctor templateName="TEST"）；
//   打印设置组「打印设置」(241,12) 413×93：浓度 0..30 默认 10、速度 0..10
//     默认 5（ctor 覆写 designer 的 2）、份数 1..10 默认 1、水平/垂直偏移
//     ±6.0（DecimalPlaces=1）、180度旋转默认不勾；
//   扫码分割下拉 10 项：无/回车/;/:/-/_/，/,/、//，默认选「无」；
//   脚本编辑组 (14,111) 640×373：红字提示「脚本支持手动修改和快捷生成」、
//     右下「快捷生成」钮、多行脚本正文；
//   「模板变量：」MaxLength 20（InitPrintConfig 从打印配置的变量层收集，
//     原型无打印配置 → 留空手填）；
//   packageScript()：Python 骨架逐行照抄反编译（SUPVAN_OpenTemplateFile →
//     GetPortData → 分割 → UpdateFormVariables → SetPrintCopies → SaveToFile）；
//   FormClosing(OK)：名称空回退 "TEST"；脚本不含「本名称的 OpenTemplateFile
//     行」时强制重新生成；再弹目录选择，写出 <名称>.zpl + <名称>.py。
//   SaveScript：ZPL 字节流 = PrintDriver_ZPL.HCreatePrintSetting + 逐页
//     HCreatePrint —— 设备协议层无真机验证 → 原型写占位文件并在状态栏注明
//     （文档挂「未验证」，见 继续分析状态.md 2026-12-09）。
// 布点差异：WinForms 绝对坐标 → Qt 布局（组序/控件序/文案/范围/默认值全照抄，
// 像素坐标不照搬——字体度量不同，绝对定位会把控件叠在一起）。

ScriptsDialog::ScriptsDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(QStringLiteral("脚本设置"));
    setModal(true);
    // 原版 FixedToolWindow 666×535；Qt 给布局留点余量，宽照抄。
    setMinimumWidth(666);

    auto *root = new QVBoxLayout(this);

    // 顶行：脚本名称 + 扫码分割（反编译：两控件同在 (83,y) 列，原型并排一行）
    auto *topForm = new QFormLayout;
    nameEdit_ = new QLineEdit(QStringLiteral("TEST"), this);
    nameEdit_->setMaxLength(20);
    topForm->addRow(QStringLiteral("脚本名称："), nameEdit_);
    splitCombo_ = new QComboBox(this);
    // 原文 Items.AddRange 10 项，默认 SelectedIndex=0（Load 事件）。
    splitCombo_->addItems({QStringLiteral("无"), QStringLiteral("回车"),
                           QStringLiteral(";"), QStringLiteral(":"),
                           QStringLiteral("-"), QStringLiteral("_"),
                           QStringLiteral("，"), QStringLiteral(","),
                           QStringLiteral("、"), QStringLiteral("/")});
    topForm->addRow(QStringLiteral("扫码分割："), splitCombo_);
    root->addLayout(topForm);

    // 打印设置组
    auto *printGroup = new QGroupBox(QStringLiteral("打印设置"), this);
    auto *printForm = new QFormLayout(printGroup);
    densitySpin_ = new QDoubleSpinBox(printGroup);
    densitySpin_->setRange(0, 30);
    densitySpin_->setValue(10);
    printForm->addRow(QStringLiteral("浓度："), densitySpin_);
    speedSpin_ = new QDoubleSpinBox(printGroup);
    speedSpin_->setRange(0, 10);
    speedSpin_->setValue(5);
    printForm->addRow(QStringLiteral("速度："), speedSpin_);
    copiesSpin_ = new QSpinBox(printGroup);
    copiesSpin_->setRange(1, 10);
    copiesSpin_->setValue(1);
    printForm->addRow(QStringLiteral("份数："), copiesSpin_);
    offsetXSpin_ = new QDoubleSpinBox(printGroup);
    offsetXSpin_->setRange(-6.0, 6.0);
    offsetXSpin_->setDecimals(1);
    offsetXSpin_->setSingleStep(0.5);
    printForm->addRow(QStringLiteral("水平偏移："), offsetXSpin_);
    offsetYSpin_ = new QDoubleSpinBox(printGroup);
    offsetYSpin_->setRange(-6.0, 6.0);
    offsetYSpin_->setDecimals(1);
    offsetYSpin_->setSingleStep(0.5);
    printForm->addRow(QStringLiteral("垂直偏移："), offsetYSpin_);
    rotateCheck_ = new QCheckBox(QStringLiteral("180度旋转"), printGroup);
    printForm->addRow(QString(), rotateCheck_);
    root->addWidget(printGroup);

    // 脚本编辑组
    auto *scriptGroup = new QGroupBox(QStringLiteral("脚本编辑"), this);
    auto *scriptCol = new QVBoxLayout(scriptGroup);
    auto *tipLabel = new QLabel(QStringLiteral("脚本支持手动修改和快捷生成"), scriptGroup);
    QPalette warn = tipLabel->palette();
    warn.setColor(QPalette::WindowText, Qt::red);
    tipLabel->setPalette(warn);
    scriptCol->addWidget(tipLabel);
    auto *genRow = new QHBoxLayout;
    genRow->addStretch(1);
    auto *genButton = new QPushButton(QStringLiteral("快捷生成"), scriptGroup);
    genRow->addWidget(genButton);
    scriptCol->addLayout(genRow);
    scriptEdit_ = new QPlainTextEdit(scriptGroup);
    scriptEdit_->setTabChangesFocus(false);
    scriptCol->addWidget(scriptEdit_, 1);
    root->addWidget(scriptGroup, 1);

    // 模板变量（Load 时由打印配置收集；原型无配置 → 手填，默认空）。
    auto *versForm = new QFormLayout;
    versEdit_ = new QLineEdit(this);
    versEdit_->setMaxLength(20);
    versForm->addRow(QStringLiteral("模板变量："), versEdit_);
    root->addLayout(versForm);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        // FormClosing(OK) 原文：名称空回退 "TEST"；脚本不含本名称的
        // OpenTemplateFile 行 → 强制重新生成；随后选目录写文件。
        const QString name = nameEdit_->text().trimmed();
        const QString openLine = QStringLiteral(
            "    content = SUPVAN_OpenTemplateFile(folder_name=\"%1\", "
            "template_name=\"%1.zpl\")").arg(name);
        if (!scriptEdit_->toPlainText().contains(openLine))
            scriptEdit_->setPlainText(packageScript());
        const QString dir = QFileDialog::getExistingDirectory(
            this, QStringLiteral("选择保存目录"));
        if (dir.isEmpty())
            return;                       // 取消目录选择 = 不关窗（原版同口径）
        const QString base = name.isEmpty() ? QStringLiteral("TEST") : name;
        // .py 照抄脚本正文（SaveScript 的 File.WriteAllText）。
        QFile py(dir + QLatin1Char('/') + base + QStringLiteral(".py"));
        if (py.open(QIODevice::WriteOnly | QIODevice::Text))
            py.write(scriptEdit_->toPlainText().toUtf8());
        // .zpl = HCreatePrintSetting + 逐页 HCreatePrint 的协议字节流——
        // 设备层无真机不验证 → 占位文件 + 首行注明（文档挂「未验证」）。
        QFile zpl(dir + QLatin1Char('/') + base + QStringLiteral(".zpl"));
        if (zpl.open(QIODevice::WriteOnly | QIODevice::Text)) {
            const QString placeholder = QStringLiteral(
                "# 原版此处为 PrintDriver_ZPL.HCreatePrintSetting/HCreatePrint 生成的\n"
                "# 打印协议字节流（打印设置: 浓度 %1 速度 %2 份数 %3 偏移 %4,%5\n"
                "# 180旋转 %6）。设备协议未经真机验证，原型输出占位文件。\n")
                    .arg(densitySpin_->value())
                    .arg(speedSpin_->value())
                    .arg(copiesSpin_->value())
                    .arg(offsetXSpin_->value())
                    .arg(offsetYSpin_->value())
                    .arg(rotateCheck_->isChecked() ? QStringLiteral("开")
                                                   : QStringLiteral("关"));
            zpl.write(placeholder.toUtf8());
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    // Load 事件：脚本正文 = packageScript()。
    scriptEdit_->setPlainText(packageScript());
    connect(genButton, &QPushButton::clicked, this, [this] {
        // btnPackageScript_Click：快捷生成 = 无条件重算脚本正文。
        scriptEdit_->setPlainText(packageScript());
    });
}

QString ScriptsDialog::packageScript() const
{
    // 逐行照抄反编译 packageScript（\r\n 原样保留 = 原版 Windows 文本）。
    QString s = QStringLiteral(
        "import os\r\n"
        "import time\r\n"
        "from supvan_script import *\r\n"
        "\r\n"
        "if __name__ == '__main__':\r\n");
    QString name = nameEdit_->text().trimmed();
    if (name.isEmpty())
        name = QStringLiteral("TEST");
    s += QStringLiteral("    content = SUPVAN_OpenTemplateFile(folder_name=\"%1\", "
                        "template_name=\"%1.zpl\")\r\n").arg(name);
    s += QStringLiteral("    if content is None:exit()\r\n");
    QString loop = QStringLiteral(
        "    while True:\r\n"
        "        data_packet = SUPVAN_GetPortData(PORT_USBHOST0, 100)\r\n"
        "        if data_packet.length > 0:\r\n"
        "            decoded_data = data_packet.data[:data_packet.length].strip()\r\n"
        "            if not decoded_data: continue\r\n");
    const QString split = splitCombo_->currentText().trimmed();
    const bool hasSplit = !split.isEmpty() && split != QStringLiteral("无");
    if (!hasSplit) {
        loop += QStringLiteral("            valarray = [decoded_data]\r\n");
    } else {
        // 回车 = '\n'（原文 "\\n" 转义写进 Python），其余取首字符。
        const QString ch = split == QStringLiteral("回车")
                               ? QStringLiteral("\\n")
                               : QString(split.at(0));
        loop += QStringLiteral("            valarray = decoded_data.split('%1')\r\n")
                    .arg(ch);
    }
    // 模板变量：txtVers 逐位取数字去重（原文 for c in text8）；无分割时只留一个。
    QList<QString> vars;
    const QString vers = versEdit_->text();
    for (const QChar &c : vers) {
        if (c.isDigit() && !vars.contains(QString(c)))
            vars << QString(c);
    }
    if (!hasSplit && vars.size() > 1)
        vars = vars.mid(0, 1);
    const int need = qMax(1, vars.size());
    loop += QStringLiteral("            if len(valarray) >= %1:\r\n").arg(need);
    QString args;
    for (int i = 0; i < vars.size(); ++i)
        args += QStringLiteral(", Input%1=valarray[%2]").arg(vars.at(i)).arg(i);
    loop += QStringLiteral("                updated = SUPVAN_UpdateFormVariables("
                           "content%1)\r\n").arg(args);
    loop += QStringLiteral("                if updated is None:break\r\n");
    loop += QStringLiteral("                copies = SUPVAN_SetPrintCopies(updated, %1)\r\n")
                .arg(copiesSpin_->value());
    loop += QStringLiteral("                if copies is None:break\r\n");
    loop += QStringLiteral("                SUPVAN_SaveToFile(copies)\r\n");
    return s + loop;
}
