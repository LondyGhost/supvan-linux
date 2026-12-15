#pragma once

#include <QColor>
#include <QDialog>
#include <QString>
#include <QVector>

class QComboBox;
class QTreeWidget;
class QLabel;
class QGridLayout;

// 缩略图的纸面形状。
// - Rect：普通矩形纸面
// - Round：圆形（⌀50）
// - Flag：02F/03F 线缆标签的「旗形主体 + 窄尾」，见 LabelTile 的 tail* 字段
// - WrapSheet：不浪费版的竖长片材（45mm*65mm / 38mm*60mm 共用一张原版位图）
// - NoWasteLoop：不浪费版 73mm*25mm 的「主体在右、尾巴在左」环状展开图
// - NoWasteStep：不浪费版 78mm*25mm / 95mm*30mm 的「主体在左满高、尾巴带在右」
//   展开图；stepAtBottom 为真时上下翻转（原版截图里 95/78 各有一项是这样）
enum class TileKind { Rect, Round, Flag, WrapSheet, NoWasteLoop, NoWasteStep };

// 一个耗材缩略图。
// 尺寸、型号来自 IL 里的 PageModel（如 T51021 / 25mm*38mm+40mm）和用户截图；
// 颜色取自截图像素，仅用于「看起来像」，不代表读到原程序的耗材定义。
struct LabelTile {
    QString sizeText;
    QString name;
    QString model;
    double widthMm = 40.0;
    double heightMm = 30.0;
    QColor paperColor = QColor(255, 255, 255);
    bool rounded = false;
    int art = 0; // 0 纯纸 1 封口贴 2 商品价格签 3 合格证 4 卷烟价签 5 圆形

    TileKind kind = TileKind::Rect;
    // Flag 专用：尾巴长度、尾巴高度、尾巴在左（默认在右）、折线位置（mm，<0 表示无）。
    double tailLengthMm = 0.0;
    double tailHeightMm = 7.5;
    bool tailAtLeft = false;
    // 尾巴长度**算在 widthMm 之内**（不浪费版：整条 78 mm 都在页内，尾巴不额外加长）。
    // 02F/03F 是 false——widthMm 只是主体，尾巴在页外。
    bool tailInPage = false;
    double foldAtMm = -1.0;

    // 画布上的纸面外形（缩略图不使用）：02F/03F 实测约 1 mm 圆角、无描边。
    // <0 表示沿用 rounded 的默认外形。
    double cornerRadiusMm = -1.0;
    bool drawBorder = true;

    // 缩略图的花色只用来「看起来像」；画布上的纸面另有颜色。
    // 不浪费版截图里画布是白纸，缩略图却是蓝/红/黄，所以两者分开记录。
    // 无效（默认）时画布用 paperColor。
    QColor canvasColor;

    // 不浪费版：画布纸面按「主体 + 右上缺角 + 尾巴带」画，
    // 主体宽 = widthMm − tailLengthMm（78−40=38 / 95−50=45）。
    bool noWastePaper = false;
    // 不浪费版 78/95 缩略图：尾巴带贴在下方（原版截图里各有这样一项）。
    bool stepAtBottom = false;
};

// 用户截图「常用标签」分类下的 9 个缩略图，顺序与截图一致。
QVector<LabelTile> commonLabelTiles();

// 按分类名取缩略图列表（供 --tile-category 取证用）；未知分类回落到「常用标签」。
QVector<LabelTile> labelTilesFor(const QString &category);

// IL: BuildT50Plus02FCableKindVO / BuildT50Plus03FCableKindVO 里的 PageModel。
// 02F: TapeWidth 25 / TapeLength 38 / TapeTailLength 40（末 4 项为 +35、尾部在左的变体）；
// 03F: TapeWidth 30 / TapeLength 45 / TapeTailLength 50。
QVector<LabelTile> cable02FTiles();
QVector<LabelTile> cable03FTiles();

// 不浪费版线缆标签（原版「新建」窗口截图两批）：
//   ① 用户 2026-11-04 截图（image-2 / 1.png）：45mm*65mm、38mm*60mm 竖长片材
//      （原版两项用同一张位图，逐像素相同），73mm*25mm 淡黄、白 —— 环状展开图；
//   ② 同一天更早的 image-1（3×3）里的 9 项：78mm*25mm ×6、95mm*30mm ×3，
//      「主体在左满高、尾巴带在右」，颜色按截图取样（白/红/淡黄/蓝/绿）。
// ② 是**原有**的耗材，① 是新加的；两批都在同一个分类里，顺序照截图（①在前）。
// 73 那一项的原版画布量回是 78×25 mm（`ref-nowaste-canvas-original.png` 上写着 78 mm），
// 所以点击后页宽仍给 78；尺寸文字照原版写 73mm*25mm，不去改原版的说法。
QVector<LabelTile> noWasteTiles();

// 新建标签对话框：顶部 SUPVAN 横幅 + 左侧图标栏 + 分类树 + 右侧缩略图网格 + 底部红字提示。
class NewLabelDialog final : public QDialog {
    Q_OBJECT
public:
    explicit NewLabelDialog(QWidget *parent = nullptr);

    QString selectedSizeText() const { return selected_.sizeText; }
    double selectedWidthMm() const { return selected_.widthMm; }
    double selectedHeightMm() const { return selected_.heightMm; }
    QColor selectedPaperColor() const
    {
        return selected_.canvasColor.isValid() ? selected_.canvasColor : selected_.paperColor;
    }
    bool selectedRounded() const { return selected_.rounded; }
    double selectedFoldAtMm() const { return selected_.foldAtMm; }
    double selectedCornerRadiusMm() const { return selected_.cornerRadiusMm; }
    bool selectedDrawBorder() const { return selected_.drawBorder; }
    // 不浪费版的纸面主体宽度（mm）；<0 表示这张耗材不是不浪费版。
    double selectedOutlineBodyMm() const
    {
        return selected_.noWastePaper
                   ? qMax(1.0, selected_.widthMm - selected_.tailLengthMm)
                   : -1.0;
    }
    QString selectedPrinter() const;

    // 截图取证用：直接选中分类树里的某一项（如「02F线缆标签」）。
    void selectCategory(const QString &category);

private:
    QWidget *buildBanner();
    QWidget *buildPrinterBar();
    QWidget *buildSideBar();
    QWidget *buildTree();
    QWidget *buildGallery();
    QWidget *buildFooter();
    void fillGallery(const QString &category);
    void selectTile(const LabelTile &tile);
    QString currentCategory() const;

    QTreeWidget *tree_{};
    QWidget *gridHost_{};
    QGridLayout *grid_{};
    QComboBox *printer_{};
    QLabel *hint_{};
    LabelTile selected_;
    QString category_;
};
