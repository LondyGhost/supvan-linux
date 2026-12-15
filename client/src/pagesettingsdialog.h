#pragma once

#include "papercatalog.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QListWidget;
class QSpinBox;

// 长度范围 = 反编译 InitMaterial 的 T50/T50S/T50Plus/T50Pro/T80Pro 分支（原版
// 其他机型是 6..200 / 30..800 / 6..1200，原型对准 T50/T80 不进那些分支）。
constexpr double kSettingsLengthMinMm = 20.0;
constexpr double kSettingsLengthMaxMm = 120.0;

// 「设置」对话框（2026-12-05，反编译 Supvan.Editor.DialogForms.PageSettingsForm）：
// 原版窗体「材料选项」ClientSize 560×463，tabControl1 三页「材料 / 布局 / 孔」。
// 原型对准 T50/T80 系列（PrinterSeries.T50..T80Pro 分支）：
//   - 「孔」页只对 SP 系 PlateModel 出现（tabPageHole.Parent = null）→ 不渲染；
//   - 「镜像」组仅 MP 系旗形标签可见（grbFalg.Visible）→ 不渲染；
//   - 「读取(&R)」在 T50 系可用，但原型无设备层（HID/USB/网络都读不到）→ 恒禁用
//     （原版 Load 里 SP/BP 禁用是同款「读不到」口径）；
//   - 长度范围 = T50/T50S/T50Plus/T50Pro/T80Pro 分支的 20..120 mm；
//   - 页边距 0.2..(Tape−2)/2、步 0.1、两位小数；拼接数量 1..8、间距 0..10 步 0.2。
// 与原版的差异（自定口径，状态档已注明）：类型列表用文字项（原版大图标 ListView）；
// 规格下拉按本地 papers.json 反查（原版 PrinterManager.GetLabelKinds 联网+本地合并）。
class PageSettingsDialog final : public QDialog {
    Q_OBJECT
public:
    // presets = 介质目录（papers.json）；currentPreset = 当前介质预设（目录序）；
    // pageWidthMm/pageHeightMm = 画布页尺寸（方向初值按它对预设宽高的关系推）。
    explicit PageSettingsDialog(const QVector<PaperPreset> &presets,
                                const PaperPreset &currentPreset,
                                double pageWidthMm, double pageHeightMm,
                                QWidget *parent = nullptr);

    // 确定后的结果：改完的预设副本（padding / orientation / 拼接四值）、
    // 新页长（连续纸才有效）、「自动」勾选态。
    const PaperPreset &values() const { return current_; }
    // 「自动」勾选态 / 「长度·自动」启用态（连续纸类可用，模切纸禁用）。
    // 实现在 .cpp（QCheckBox 完整类型在那边）。
    bool lengthAuto() const;
    bool lengthEnabled() const;
    double pageLengthMm() const { return pageLengthMm_; }
    // 选中的目录下标（-1 = 没选中/目录没有）；MainWindow 用它写回 presets_。
    int presetIndex() const { return presetIndex_; }

    // 自检用（无头）：不点控件直接落值（与确定按钮走的同一份 current_ 副本）。
    void applyPaddingForTest(const PaperPadding &padding) { current_.padding = padding; }
    void applySpacingForTest(int vCount, double vSpaceMm, int hCount, double hSpaceMm)
    {
        current_.vCount = vCount;
        current_.vSpaceMm = vSpaceMm;
        current_.hCount = hCount;
        current_.hSpaceMm = hSpaceMm;
    }
    void applyLengthForTest(double lengthMm)
    {
        pageLengthMm_ = qBound(kSettingsLengthMinMm, lengthMm, kSettingsLengthMaxMm);
    }

private:
    void syncModels();
    void syncLengthEnabled();

    QVector<PaperPreset> presets_;
    PaperPreset current_;
    double pageLengthMm_ = 0;
    int presetIndex_ = -1;
    double pageWidthMm_ = 0;
    double pageHeightMm_ = 0;

    QListWidget *kindList_ = nullptr;
    QComboBox *modelCombo_ = nullptr;
    QDoubleSpinBox *lengthSpin_ = nullptr;
    QCheckBox *lengthAutoCheck_ = nullptr;
    QDoubleSpinBox *paddingLeft_ = nullptr;
    QDoubleSpinBox *paddingRight_ = nullptr;
    QDoubleSpinBox *paddingTop_ = nullptr;
    QDoubleSpinBox *paddingBottom_ = nullptr;
    QSpinBox *vCountSpin_ = nullptr;
    QDoubleSpinBox *vSpaceSpin_ = nullptr;
    QSpinBox *hCountSpin_ = nullptr;
    QDoubleSpinBox *hSpaceSpin_ = nullptr;
};
