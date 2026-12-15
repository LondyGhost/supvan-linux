#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSpinBox>

// 「编辑脚本」对话框（2026-12-09，反编译 frmPrintScriptSetting 全量布点还原）：
// 原版 = 脚本名称/扫码分割 + 打印设置组（浓度 0..30、速度 0..10、份数 1..10、
// 水平/垂直偏移 ±6.0、180度旋转）+ 脚本编辑组（红字提示/快捷生成/脚本正文）+
// 模板变量。确定后按 packageScript() 生成 Python 脚本，选目录写出
// <名称>.zpl（占位：HCreatePrintSetting/HCreatePrint 走打印机协议，无真机不验证）
// 与 <名称>.py。控件布点（ClientSize 666×535、控件坐标）逐项照反编译原文。
class ScriptsDialog final : public QDialog {
    Q_OBJECT
public:
    explicit ScriptsDialog(QWidget *parent = nullptr);

    // 生成的 Python 脚本正文（packageScript 同名还原）。确定后读取。
    QString script() const { return scriptEdit_->toPlainText(); }
    QString templateName() const { return nameEdit_->text().trimmed(); }
    bool rotate180() const { return rotateCheck_->isChecked(); }
    double offsetX() const { return offsetXSpin_->value(); }
    double offsetY() const { return offsetYSpin_->value(); }
    double density() const { return densitySpin_->value(); }
    double speed() const { return speedSpin_->value(); }
    int copies() const { return copiesSpin_->value(); }
    QString scancodeSplit() const { return splitCombo_->currentText(); }

private:
    // 原版 packageScript：固定骨架 + 扫码分割分支（无 = 整包、回车 = '\n'、
    // 其余取首字符）+ 模板变量（txtVers 逐位取数字去重）+ 份数。
    QString packageScript() const;

    QLineEdit *nameEdit_ = nullptr;
    QComboBox *splitCombo_ = nullptr;
    QDoubleSpinBox *densitySpin_ = nullptr;
    QDoubleSpinBox *speedSpin_ = nullptr;
    QDoubleSpinBox *offsetXSpin_ = nullptr;
    QDoubleSpinBox *offsetYSpin_ = nullptr;
    QSpinBox *copiesSpin_ = nullptr;
    QCheckBox *rotateCheck_ = nullptr;
    QLineEdit *versEdit_ = nullptr;
    QPlainTextEdit *scriptEdit_ = nullptr;
};
