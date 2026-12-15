#pragma once

#include "labelcanvas.h"

#include <QDialog>

class QCheckBox;
class QGroupBox;
class QLineEdit;
class QSpinBox;
class QLabel;
class QPushButton;

// 「排列文本」对话框（2026-12-04；原版窗体按反编译 ArrangeTextForm 还原）：
//   左「预览」面板（370×340，自绘字形）+ 右「设置」页 = 6 个路径类型钮
//   （1 直线 / 2 折线 / 3 曲线 / 4 矩形 / 5 弧 / 6 圆，38×40 图标钮，默认选 1）
//   +「文本」框（默认 ABCD1234）+「开始/结束」角度（0..360，仅弧·圆可用）
//   +「显示基准线(&G)」（默认勾选；只进预览 —— 原版 FormClosing 落对象恒 false）。
// ClientSize 655×371、按钮 68×24 = 反编译实证；其余布点照原版坐标近似。
// 与原版的差异（文档已注明）：按钮用文字不画图标（原型无资源库）、预览
// 缩放取常量 0.55（原版按字数在 0.25..0.8 挑，预览观感自定口径）。
class ArrangeTextDialog final : public QDialog {
    Q_OBJECT
public:
    explicit ArrangeTextDialog(QWidget *parent = nullptr);

    ArrangeTextValue values() const;
    void setValues(const ArrangeTextValue &v);

private:
    void syncButtons();
    void syncAngles();
    void syncPreview();

    QLineEdit *content_ = nullptr;
    QCheckBox *showBaseline_ = nullptr;
    QSpinBox *startSpin_ = nullptr;
    QSpinBox *endSpin_ = nullptr;
    QLabel *preview_ = nullptr;
    QVector<QPushButton *> pathButtons_;
    int pathStyle_ = 1;
};
