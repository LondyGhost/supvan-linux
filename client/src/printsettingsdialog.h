#pragma once

#include <QDialog>
#include <QString>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFrame;
class QGroupBox;
class QLabel;
class QLineEdit;
class QRadioButton;
class QSpinBox;

// 原版 PrintSettingsVO.PaperTypeSet 的取值（PrintSettingsForm 的下拉只有这四项）：
//   0 连续 Continuous
//   1 间隙 Gap（默认）
//   2 黑标 BlackMark
//   5 黑标卡纸/卡贴 BlackCard/Sticker
// 旧值 3 (BlackCard)、4 (BlackSticker)、6 都归一到 5（NormalizePaperTypeSet / GetPaperTypeSetFromSelection）。
enum class PrintPaperKind {
    Continuous = 0,
    Gap = 1,
    BlackMark = 2,
    BlackCardSticker = 5,
};

// 打印设置：字段顺序与原版 PrintSettingsVO 对齐，单位按原版：
//   gap 是整数毫米（numGap，范围 0..8）；水平/垂直偏移是毫米（1 位小数）。
// 注意：间隙这个数在「黑标」类型下标签变成「黑标高度:」，值仍是同一个 Gap 字段；
// 「连续」类型下原版把这个数禁用（连标签一起置灰）。
struct PrintSettings {
    QString model = QStringLiteral("T50Pro");
    int printMode = 0; // 0 热转印 / 1 热敏（radioRIBBONNO / radioRIBBONOFF）
    bool grayscale = false;

    int rangeMode = 0; // 0 全部 / 1 当前页 / 2 范围
    QString range = QStringLiteral("1");
    bool excelRange = false;
    QString excelRangeText;

    int copies = 1;
    bool oneByOne = true;
    bool excelCopies = false;

    int density = 4;
    int gap = 8;
    double hOffsetMm = 0.0;
    double vOffsetMm = 0.0;
    PrintPaperKind paper = PrintPaperKind::Gap;

    int cutMode = 2; // 0 全切 / 1 半切 / 2 全无
    int cutInterval = 1;
    int cutFirstCut = 0; // 0 无 / 1 切割

    int flip = 0; // 0 无 / 1 水平 / 2 垂直 / 3 水平垂直
};

// 「打印设置」窗口：控件位置与尺寸取自原版 PrintSettingsForm.InitializeComponent 的
// Location/Size（layout_from_il.py 还原），按 96 DPI 的逻辑像素绝对摆放，不套布局管理器，
// 目的是与原版窗口同一张脸。
class PrintSettingsDialog final : public QDialog {
    Q_OBJECT
public:
    // excelRowCount：已经导入的 Excel 表有几行数据（没导入 -1）。只做成「Excel打印范围」
    // 那一格的悬浮说明（原版没有提示位，不动版面），免得用户不知道该填什么。
    explicit PrintSettingsDialog(const PrintSettings &initial, QWidget *parent = nullptr,
                                 int excelRowCount = -1);

    PrintSettings settings() const { return settings_; }

private:
    void buildUi();
    void syncPaperType();
    void syncRange();
    void syncCut();
    void syncExcel();
    void readDevice();

    // tab 页内的坐标 → 本窗口坐标（原版 tabControl(12,12) + tabPage1(4,24)）。
    QRect r(int x, int y, int w, int h) const;

    PrintSettings settings_;

    QComboBox *modelCombo_ = nullptr;
    QComboBox *paperCombo_ = nullptr;
    QCheckBox *grayscaleBox_ = nullptr;
    QLabel *statusValue_ = nullptr;
    QLabel *infoValue_ = nullptr;

    QRadioButton *rangeAll_ = nullptr;
    QRadioButton *rangeCurrent_ = nullptr;
    QRadioButton *rangeCustom_ = nullptr;
    QLineEdit *rangeEdit_ = nullptr;
    QCheckBox *excelRangeBox_ = nullptr;
    QLineEdit *excelRangeEdit_ = nullptr;

    QSpinBox *copiesSpin_ = nullptr;
    QCheckBox *oneByOneBox_ = nullptr;
    QCheckBox *excelCopiesBox_ = nullptr;

    QSpinBox *densitySpin_ = nullptr;
    QLabel *gapLabel_ = nullptr;
    QSpinBox *gapSpin_ = nullptr;
    QDoubleSpinBox *hOffsetSpin_ = nullptr;
    QDoubleSpinBox *vOffsetSpin_ = nullptr;

    QRadioButton *cutAll_ = nullptr;
    QRadioButton *cutHalf_ = nullptr;
    QRadioButton *cutNone_ = nullptr;
    QSpinBox *cutIntervalSpin_ = nullptr;
    QComboBox *firstCutCombo_ = nullptr;

    QRadioButton *flipNone_ = nullptr;
    QRadioButton *flipH_ = nullptr;
    QRadioButton *flipV_ = nullptr;
    QRadioButton *flipBoth_ = nullptr;
};