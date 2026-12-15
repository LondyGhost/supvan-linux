#pragma once

#include "labelcanvas.h"

#include <QDialog>

class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;

// 「序号」对话框（§10.40；原版 SerialNumberForm 逐方法反编译还原，UI 原文以
// IL/#US 为准）：「样式:」下拉 +「间隔:」数值框 /「起始值:」「结束值:」一行 /
// 「前缀:」「后缀:」纵向两行 /「多行文字:」大文本框（仅多行样式启用）+ 确定/取消。
// 反编译里另有「类型(&T):」「计数(&N):」两个标签——创建配置齐全但从未加进控件树
// （孤儿控件，运行时不可见），本工程不搬；原版真实层级是 TabControl→「序号」页→
// groupBox2 包全部可见控件，截图无页签感，这里直接平铺。
// 行为定案（全部 IL 实证，详见 画布渲染证据.md §10.40）：
//   - 样式下拉 10 项按原版插入序，userData=样式值；反查不到 → 第 0 项；
//   - 间隔范围 [1,1000]、默认 1（原版 Minimum/Maximum/Value 的 decimal 字面量）；
//   - 起始/结束 MaxLength=4，前缀/后缀=50，多行=1000（Qt 无对应 API，确定时截断）；
//   - 全角 ASCII 过原版 ConvertoDBC 转半角后再校验/存储（前缀/后缀不过）；
//   - 确定按原版 IsValid 逐分支校验（保留原版误用起始文案等怪癖），失败弹
//     「错误」提示框不关窗；通过后按样式补零规范化（1/10→整数重写、2→3 位、
//     5→2 位、11→4 位，其余原样）。
class SerialDialog final : public QDialog {
    Q_OBJECT
public:
    explicit SerialDialog(const SerialValue &initial, QWidget *parent = nullptr);

    // 确定且校验通过后的写回值（start/end 已过 DBC 与规范化；index 透传不动）。
    SerialValue values() const;

private:
    void syncEnabled();  // 多行文字框按样式启停（原版 cmbstyle_SelectedIndexChanged）
    void onAccept();     // 原版 FormClosing 的写回 + 校验 + 规范化链

    QComboBox *style_ = nullptr;
    QSpinBox *interval_ = nullptr;
    QLineEdit *start_ = nullptr;
    QLineEdit *end_ = nullptr;
    QLineEdit *prefix_ = nullptr;
    QLineEdit *suffix_ = nullptr;
    QPlainTextEdit *valuesEdit_ = nullptr;
    SerialValue value_;  // 接受时落定
};
