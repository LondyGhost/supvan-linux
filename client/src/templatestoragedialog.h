#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QSpinBox>

// 「存储模板到打印机」对话框（2026-12-09，反编译 frmPrintProtocolTemplateSetting
// 全量布点还原）：模板名称（Max 20，提示「字母数字不超过20个字符」）+ 打印设置组
//（浓度/速度/份数 1..1000/水平垂直偏移 ±6.0/180度旋转）+ 存储位置下拉
//（DRAM/Internal Flash/本地，旁注「临时存储选择DRAM」）+ 编程语言下拉
//（ZPL/TSPL/CPCL）+「测试模板」复选（默认勾）。确定后按所选语言生成模板
// 下发占位——原版走 PrintDriver_ZPL/协议下发（设备层无真机不验证，文档注明）。
class TemplateStorageDialog final : public QDialog {
    Q_OBJECT
public:
    explicit TemplateStorageDialog(QWidget *parent = nullptr);

    QString templateName() const { return nameEdit_->text().trimmed(); }
    QString storageLocation() const { return storageCombo_->currentText(); }
    QString language() const { return languageCombo_->currentText(); }
    bool testPrint() const { return testCheck_->isChecked(); }
    bool rotate180() const { return rotateCheck_->isChecked(); }
    double offsetX() const { return offsetXSpin_->value(); }
    double offsetY() const { return offsetYSpin_->value(); }
    double density() const { return densitySpin_->value(); }
    double speed() const { return speedSpin_->value(); }
    int copies() const { return copiesSpin_->value(); }

private:
    QLineEdit *nameEdit_ = nullptr;
    QComboBox *storageCombo_ = nullptr;
    QComboBox *languageCombo_ = nullptr;
    QCheckBox *testCheck_ = nullptr;
    QCheckBox *rotateCheck_ = nullptr;
    QDoubleSpinBox *densitySpin_ = nullptr;
    QDoubleSpinBox *speedSpin_ = nullptr;
    QDoubleSpinBox *offsetXSpin_ = nullptr;
    QDoubleSpinBox *offsetYSpin_ = nullptr;
    QSpinBox *copiesSpin_ = nullptr;
};
