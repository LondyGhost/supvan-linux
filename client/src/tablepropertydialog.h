#pragma once

#include "labelcanvas.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QSpinBox;

// 表格属性对话框（表格·表格属性 → tsbpropery_Click → ShowDrawTableProperty）。
// 控件与字段映射全部来自 IL 语料（03-data-objects.json TableForm 15 方法）：
// tabWidth/tabHeight（盒子宽高 mm）、cmbLineStyle（LibCore LineStyle 0..5）、
// cbKeepSize（IsKeepTableBounds）、cbPrint（IsPrinted）、nudLineWidht（原版
// 字段名即拼错；FillFormat.LineWeight）、nudRowNum/nudColumnNum（行数/列数，
// ChangeTableRowsColumns：差值 → AddRows/删行）。
// 原版 CustomgroupBox（单元行高/列宽）只在表格内编辑单元时可见
//（UpdateCustomGroupBoxVisibility：GetInEditTableCell 非空）——原型无单元编辑
// 态，不渲染。中文标签文案原版无语料 → 原型自定（状态文档注明）。
class TablePropertyDialog : public QDialog {
    Q_OBJECT
public:
    explicit TablePropertyDialog(const CanvasItem &item, QWidget *parent = nullptr);

    // OK 后写回（行列数在尾部增删，口径同 ChangeTableRowsColumns）。
    void applyTo(CanvasItem *item) const;

private:
    QDoubleSpinBox *tabWidth_ = nullptr;
    QDoubleSpinBox *tabHeight_ = nullptr;
    QSpinBox *nudRowNum_ = nullptr;
    QSpinBox *nudColumnNum_ = nullptr;
    QComboBox *cmbLineStyle_ = nullptr;
    QDoubleSpinBox *nudLineWidht_ = nullptr; // 原版控件名即拼错的 nudLineWidht
    QCheckBox *cbKeepSize_ = nullptr;
    QCheckBox *cbPrint_ = nullptr;
};
