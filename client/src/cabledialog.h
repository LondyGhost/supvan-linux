#pragma once

#include "labelcanvas.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QRadioButton;
class QSpinBox;

// 「线缆标签」对话框（2026-12-06；原版窗体按反编译 CableForm 还原）：
//   ClientSize 520×490、标题「线缆标签」。顶部「标签类型(&T):」下拉 =
//   对折标签 / 缠绕标签 / 面板标签 / 端口标签（CableStyle 0..3，记住上次用过的
//   = LastUsedStyle 静态字段）；「预览」画布 476×125 实时重画（pbPreview_Paint
//   每次 BuildDrawCable + BuildCableLayouts + Draw）。
//   对折（Folded）：计量单位 电缆周长/电缆直径（btnPerimeter/btnDiameter，切档
//     时数值 ×/÷π）+ 数值 2..200 mm + 布局 4 钮（AAAA/AABB/AAAAV/AABBV，
//     原版图标钮「线缆标签_布局1..4」，样式一/样式二钮禁用）。
//   缠绕（Wrap）：计量单位同上（数值最小 5）+ 样式一/样式二（SytleFull，
//     样式二 = 块数减半）+「重复文本(&R)」（RepeatText，关 = 单格铺满）。
//   面板/端口（FacePlate/Panel）：方向 纵向/横向 + 分割线 无/点/划/实
//     （SplitStyle 0..3，原版图标钮「线缆标签_分割线1..3」+「无」文字钮）+
//     对象设置：模块长度 2..200 mm（ReBuildBounds 用）+ 块数 1..50。
// 与原版的差异（文档已注明）：布局/分割线钮用文字不画图标（原型无资源库）；
// 预览画布按对话框当前值实时重画（同原版 Controls_Modified → Invalidate）。
// 四类型参数槽独立 = 原版语义：CableForm 持 _drawCableFolded/_drawCableWrap/
// _drawCableFacePlate 三个独立对象，InitXxxLayout 各自从对应对象带值——切走
// 再切回，上一类型的改动不丢、也不串到别的类型。LastUsedStyle 是原版静态
// 字段（跨对话框实例），只在新建模式 Done() 时写回；双击编辑不记样式。
class CableDialog final : public QDialog {
    Q_OBJECT
public:
    explicit CableDialog(QWidget *parent = nullptr);
    // 双击编辑：带出对象当前参数（= 原版 InitViewByDrawObject）。
    void setValues(const CableValue &v);
    CableValue values() const;

private:
    void syncPages();     // cbbCableStyles_SelectedIndexChanged 的显隐切换
    void syncPreview();   // Controls_Modified → pbPreview.Invalidate
    void syncUnitValue(bool perimeter); // btnPerimeter_CheckedChanged 的 ×/÷π 换算
    // 控件 → 类型参数槽的暂存（原版 BuildDrawCable 每次新建对象，原型用槽
    // 记住各类型当前值，切类型不丢——同 _drawCable* 三对象并持的口径）。
    void stashCurrent();

    // LastUsedStyle = CableForm 静态字段：跨对话框实例，只记新建模式确认的样式。
    static int lastUsedStyle_;
    bool editMode_ = false; // setValues() = 双击编辑（Edit 模式，Done 不写 LastUsedStyle）
    // 四类型参数槽（原版 _drawCableFolded/Wrap/FacePlate 三对象并持口径：
    // 切类型各带各的值，互不覆盖）。
    CableValue slots_[4];
    CableValue value_;
    QLabel *preview_ = nullptr;
    QComboBox *styleCombo_ = nullptr;
    // 对折/缠绕共容器：计量单位 + 数值。
    QRadioButton *perimeterBtn_ = nullptr;
    QRadioButton *diameterBtn_ = nullptr;
    QDoubleSpinBox *sizeSpin_ = nullptr;
    QVector<QLabel *> sizeRowLabels_; // 「数值(&L):」/「mm」标签（面板·端口要藏）
    QCheckBox *repeatText_ = nullptr;
    // 缠绕：样式一/样式二。
    QRadioButton *styleFullBtn_ = nullptr;
    QRadioButton *styleHalfBtn_ = nullptr;
    QGroupBox *styleBox_ = nullptr;
    // 面板/端口三组的宿主（方向/分割线/对象设置）。
    QGroupBox *dirBox_ = nullptr;
    QGroupBox *splitBox_ = nullptr;
    QGroupBox *objBox_ = nullptr;
    QGroupBox *textBox_ = nullptr;
    QGroupBox *unitBox_ = nullptr;
    // 对折：布局 4 钮。
    QVector<QRadioButton *> layoutBtns_;
    QGroupBox *layoutBox_ = nullptr;
    // 面板/端口：方向 + 分割线 + 对象设置。
    QRadioButton *portraitBtn_ = nullptr;
    QRadioButton *landscapeBtn_ = nullptr;
    QVector<QRadioButton *> splitBtns_; // 无/点/划/实 = SplitStyle 0..3
    QSpinBox *blockCountSpin_ = nullptr;
    QDoubleSpinBox *blockWidthSpin_ = nullptr;
    // 对折文本 AB。
    class QLineEdit *textAEdit_ = nullptr;
    class QLineEdit *textBEdit_ = nullptr;
};
