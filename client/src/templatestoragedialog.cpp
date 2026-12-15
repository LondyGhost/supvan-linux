#include "templatestoragedialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

// ── 存储模板到打印机（2026-12-09，反编译 frmPrintProtocolTemplateSetting）──
// 反编译原文钉死：标题「模板存储」、ClientSize 308×292；
//   模板名称 MaxLength 20 + 旁注「字母数字不超过20个字符」；
//   打印设置组：浓度（Value 5）、速度（0..10 Value 2）、份数（1..1000 Value 1）、
//     水平/垂直偏移 ±6.0、180度旋转；
//   存储位置下拉（DropDownList）：DRAM / Internal Flash / 本地 + 旁注
//     「临时存储选择DRAM」；编程语言下拉：ZPL / TSPL / CPCL；
//   「测试模板」复选默认勾（chkPrint Checked=1，Location(5,262)）。
// menuItemPrintProtocol_Click IL：读对话框五属性写 PrintConfig（TemplateName/
//   Speed/Copy/Density/OffsetX/Y×DPI/FlipType=rotate?3:0/StorageLocation/
//   TemplateLanguage），再走 PrintDriver_ZPL 下发——设备协议无真机不验证 →
//   原型确定后状态栏报告参数并注明「未验证」（占位动作）。
// 布点差异：WinForms 绝对坐标 → Qt 布局（组序/文案/范围/默认值全照抄）。

TemplateStorageDialog::TemplateStorageDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(QStringLiteral("模板存储"));
    setModal(true);

    auto *root = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    nameEdit_ = new QLineEdit(this);
    nameEdit_->setMaxLength(20);
    form->addRow(QStringLiteral("模板名称："), nameEdit_);
    auto *hint = new QLabel(QStringLiteral("字母数字不超过20个字符"), this);
    hint->setStyleSheet(QStringLiteral("color:gray;"));
    form->addRow(QString(), hint);
    root->addLayout(form);

    auto *printGroup = new QGroupBox(QStringLiteral("打印设置"), this);
    auto *printForm = new QFormLayout(printGroup);
    densitySpin_ = new QDoubleSpinBox(printGroup);
    densitySpin_->setRange(0, 30);
    densitySpin_->setValue(5);
    printForm->addRow(QStringLiteral("浓度："), densitySpin_);
    speedSpin_ = new QDoubleSpinBox(printGroup);
    speedSpin_->setRange(0, 10);
    speedSpin_->setValue(2);
    printForm->addRow(QStringLiteral("速度："), speedSpin_);
    copiesSpin_ = new QSpinBox(printGroup);
    copiesSpin_->setRange(1, 1000);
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

    auto *storeForm = new QFormLayout;
    storageCombo_ = new QComboBox(this);
    storageCombo_->addItems({QStringLiteral("DRAM"), QStringLiteral("Internal Flash"),
                             QStringLiteral("本地")});
    storeForm->addRow(QStringLiteral("存储位置："), storageCombo_);
    auto *storeHint = new QLabel(QStringLiteral("临时存储选择DRAM"), this);
    storeHint->setStyleSheet(QStringLiteral("color:gray;"));
    storeForm->addRow(QString(), storeHint);
    languageCombo_ = new QComboBox(this);
    languageCombo_->addItems({QStringLiteral("ZPL"), QStringLiteral("TSPL"),
                              QStringLiteral("CPCL")});
    storeForm->addRow(QStringLiteral("编程语言："), languageCombo_);
    root->addLayout(storeForm);

    testCheck_ = new QCheckBox(QStringLiteral("测试模板"), this);
    testCheck_->setChecked(true);
    root->addWidget(testCheck_);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        // 原版无显式名称校验（lblHint 只是提示）；空名走 "TEST"（同族
        // frmPrintScriptSetting 的回退口径）。
        if (nameEdit_->text().trimmed().isEmpty()) {
            QMessageBox::information(this, QStringLiteral("模板存储"),
                                     QStringLiteral("请输入模板名称"));
            return;
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}
