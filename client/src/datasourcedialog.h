#pragma once

#include <QDialog>
#include <QString>

class QCheckBox;
class QComboBox;
class QLabel;
class QPlainTextEdit;

// 数据源值（§10.41）：与 CanvasItem 的共享变量三字段一一对应。
struct DataSourceValues {
    bool isVariable = false;       // 「数据源」下拉选「变量」→ varElement 非空
    QString varElement;            // '1'..'9'（变量档）
    bool isSharedVariable = false; // 「源自其他变量」复选框（原版无条件保存）
    int sharedVariableType = 0;    // 共享变量类型（下拉只有 Rfid TID → 0）
};

// 「数据源」对话框（§10.41；原版 CommonPropertyForm 的 tpDataSource 属性页，
// 只给文本/条码开 —— RFID 的 Excel/序列号档本工程没有，也不做）。控件与文案
// 全按 #US token 原文：「数据源：」{常量, 变量}（0x7001f4d6/0x7001ea7a/
// 0x7001ea80）+ 变量名组（lblDataType=「变量名：」0x7001eb74 + cmbDataType
// {'1'..'9'} + 灰字提示 0x7001f634）+「变量共享名称：」（0x7001f5e2）下拉
// {"Rfid TID" 0x7001eac0} + 多行示例框（纯展示）+「源自其他变量」复选框
//（0x7001f61a）。联动照 cmbDataSource_SelectedIndexChanged 的 IL：
//   - 选「变量」→「源自其他变量」取消勾 + 禁用、变量名组显示、灰字提示显示；
//   - 选「常量」→ 复选框启用、变量名组与灰字提示隐藏；
//   - 复选框只控制「变量共享名称」下拉的启停（checkSharedVariable_CheckedChanged）。
// 保存语义（SaveDrawObjectProperty）见 values()。对话框尺寸未取证（原版是
// 属性窗里的一页，没有独立 ClientSize），不固定大小。
class DataSourceDialog final : public QDialog {
    Q_OBJECT
public:
    explicit DataSourceDialog(const DataSourceValues &initial, QWidget *parent = nullptr);

    // 确定后的写回值：isVariable=false 时 varElement 置空（原版 null 不序列化）；
    // IsSharedVariable/SharedVariableType 无论哪档都按控件现状返回（原版无条件写）。
    DataSourceValues values() const;

private:
    void syncSourceUi();  // 「数据源」切换联动（= cmbDataSource_SelectedIndexChanged）

    QComboBox *sourceCombo_ = nullptr;
    QWidget *dataColumnPanel_ = nullptr;  // palDataColumn
    QComboBox *dataTypeCombo_ = nullptr;  // cmbDataType：变量名 '1'..'9'
    QLabel *varNameTip_ = nullptr;        // 灰字「应用于ZPL协议模板…」
    QComboBox *sharedListCombo_ = nullptr;
    QPlainTextEdit *exampleEdit_ = nullptr;
    QCheckBox *sharedCheck_ = nullptr;
};
