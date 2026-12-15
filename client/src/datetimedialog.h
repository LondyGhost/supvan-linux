#pragma once

#include "labelcanvas.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDateEdit;
class QLabel;
class QTimeEdit;
class QSpinBox;

// 「日期和时间」对话框（B3；原版窗体未静态取证，结构按用户 2026-11-19 截图还原）：
//   页签「日期」= 复选「实时时间」/「日期」行（格式下拉 + 日期）/「时间」行
//   （格式下拉 + 时间）/「时间偏移」组（单位 = 分，数值可负）/「预览」组。
// 行为约定（截图可证的才当定案，其余标未取证）：
//   - 实时时间勾上后，固定日期/时间两个控件禁用（打印/显示按当前时刻 + 偏移）；
//   - 预览随格式、固定值、偏移即时刷新；
//   - 格式候选项是常用集合（原版下拉的完整清单未取证，选定后按字符串存进对象）。
class DateTimeDialog final : public QDialog {
    Q_OBJECT
public:
    explicit DateTimeDialog(const DateTimeValue &initial, QWidget *parent = nullptr);

    DateTimeValue values() const;

private:
    QWidget *buildDatePage();
    void syncPreview();
    void syncEnabled();

    QCheckBox *liveCheck_ = nullptr;
    QComboBox *dateFormat_ = nullptr;
    QDateEdit *dateEdit_ = nullptr;
    QComboBox *timeFormat_ = nullptr;
    QTimeEdit *timeEdit_ = nullptr;
    QSpinBox *offsetSpin_ = nullptr;
    QLabel *preview_ = nullptr;
};
