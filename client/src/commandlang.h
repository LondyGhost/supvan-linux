#pragma once

#include "papercatalog.h"
#include "framecatalog.h"
#include "symbolcatalog.h"

#include <QImage>
#include <QString>
#include <QVector>

// 标签上的对象（原型的最小对象模型）：文本、一维条码、图片、线条、矩形、表格，
// 加形状 5 种（2026-12-04，ZPL/TSPL 不进命令流只出注释行，同 Frame/Symbol 先例）。
enum class LabelKind { Text, Barcode, Image, Line, Rect, Table, Symbol, Frame,
                       RoundRect, Ellipse, FillPie, Triangle, Arrow,
                       // 排列文本（2026-12-04）：字形轮廓只进画布/PDF/直出光栅，
                       // ZPL/TSPL 走注释行（同形状先例）。
                       ArrangeText };

struct LabelText {
    double xMm = 0;
    double yMm = 0;
    // 对象框的宽高（mm）。文本/条码/图片按它裁切与做旋转中心；
    // 线条/矩形/表格是几何形状，必须靠它才能画。0 = 按页面剩余宽度（老口径）。
    double widthMm = 0;
    double heightMm = 0;
    QString text;   // 可含 '\n'：画布上 Alt+Enter 换的行，逐行排布
    // 逐行行高（mm，= 画布文本框高 ÷ 行数）：画布、PDF、ZPL/TSPL 用同一个行距。
    // 0 = 老口径（没有画布框信息时按 1.2 / 1.6 倍的近似值走）。
    double lineHeightMm = 0.0;
    int pointSize = 12;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    // 字族（画布上选的字体）。只有画布与 PDF 会用它；ZPL/TSPL 只有内置字，
    // 命令流里不带这个字段，导出时按内置字出（文档已注明）。
    QString family;
    // 字效（§10.45）：0 = 无效果（TextEffect 枚举值）。只有画布与 PDF 会用它；
    // ZPL/TSPL 命令流没有对应指令，导出时留一行注释（同镜像的处理）。
    int textEffect = 0;
    // A7 其余项（§10.46）：上下标（0 无/1 上标/2 下标）与字间距（mm）。
    // 行间距经 lineHeightMm 携带（textsFromCanvas 已乘倍率），无需单独字段。
    // 只有画布与 PDF 会用；ZPL/TSPL 留注释行（同字效），.sef 无字段不持久化。
    int textScript = 0;
    double letterSpacingMm = 0.0;
    LabelKind kind = LabelKind::Text;
    // 条码用：模块高度与总宽（mm，就是画布上条码对象的框高与框宽）；
    // 条码下方的人眼可读行按画布单独出文本，位置/字号都在这里算好。
    double barcodeHeightMm = 10.0;
    double modulesMm = 0.0;
    double barcodeHrtMm = 0.0;  // 人眼可读行字高；0 = 不画
    double barcodeHrtXMm = 0.0; // 人眼可读行相对条码原点的横向偏移
    // 条码「设置」页字段（§10.37，原版 DrawBarCode 渲染公式）——目前只有 PDF
    // 出口消费；ZPL/TSPL 本轮不接，仍走上面的旧公式字段，输出字节不变。
    bool barcodePure = false;        // PureBarcode：不画人识读行
    double barcodeExcursionMm = 0.0; // 垂直偏移（mm）
    int barcodeAlign = 1;            // 0 左齐 / 1 居中 / 2 右齐 / >2 逐字符分散
    double barcodeCharSize = 1.0;    // 字符大小倍数
    bool barcodeShowStartEnd = false; // 显示起始/终止字符（仅 CODE39 包 *）
    double barcodeBarExMm = 0.0;     // 原版公式条高（mm）
    double barcodeHrtExMm = 0.0;     // 原版公式人识读行区高（mm；0 = 不画）
    // 文字方向（0/90/180/270）与镜像 / 翻转：画布与 PDF 按它画。
    // ZPL/TSPL 只有旋转参数（且 ZPL 只认 90° 一档），镜像不进命令流（文档已注明）。
    int rotationDeg = 0;
    bool mirrorH = false;
    bool mirrorV = false;
    // 条码码制（kind == Barcode）：原版对象 JSON 的 BarcodeFormat（ZXing 枚举值）。
    // 默认 4 = CODE39（反编译 DrawBarCode.cs 属性初始值）、16 = CODE128；
    // 未实现的码制各出口都不出墨（§10.36）。
    int barcodeFormat = 4;
    // 线条 / 矩形 / 表格：线宽、线条方向、表格行列与单元文本。
    double strokeMm = 0.3;
    bool antiDiagonal = false;
    // 表格线型（原版 LibCore LineStyle 枚举 0..5，与 Qt::PenStyle 数值一致）：
    // 画布与 PDF 消费；ZPL/TSPL 命令流无对应指令不携带（文档注明）。
    int lineStyle = 1;
    int rows = 0;
    int cols = 0;
    QVector<QString> cells;
    // 逐行/逐列行高列宽（分数，和 ≈ 1；空 = 均分）：画布逐行/列模型随对象带进
    // PDF 与 ZPL/TSPL 的线位与逐行字高。原型自定口径（原版命令流未知、无真机）。
    QVector<double> rowFracs;
    QVector<double> colFracs;
    // 符号对象：原版符号库的路径数据（PDF 画它；ZPL/TSPL 没有矢量路径，命令流里说明）。
    SymbolPath symbol;
    // §10.42 Raw 对象的 A 路径走「描边」不出填充实心（剪切框是空心框、
    // 电力标识是描边图形）：true = PDF strokePath（线宽用 strokeMm），
    // false = 常规符号实心。点数据已预映射到毫米框（原版拉伸非等比）。
    bool symbolStroke = false;
    // 装饰框对象：8 部件花边（PDF 画它；ZPL/TSPL 没有矢量路径，命令流里说明）。
    FrameMotif frame;
    // 图片对象（kind == Image）：位图按灰度阈值出 ^GFA（ZPL）；TSPL 的 BITMAP
    // 是二进制指令、文本命令流放不下，只写一行注释（PDF 与直出光栅都带图）。
    QImage image;
    // 排列文本对象（kind == ArrangeText）：字形轮廓路径（原版 mm×8 坐标系）。
    // PDF 画它；ZPL/TSPL 没有矢量路径，命令流里写一行注释（同形状先例）。
    SymbolPath arrangeGlyph;
    QString arrangeText;

    QString cellText(int row, int col) const
    {
        const int i = row * cols + col;
        return (i >= 0 && i < cells.size()) ? cells.at(i) : QString();
    }
};

// 逐行/逐列表格的行/列边界（毫米，页面系）：fracs 空 = 均分，否则按分数
// （按和归一，和≈1 的浮点漂移不放大）求累计边界，返回 n+1 个边界值。
// 画布几何、PDF、ZPL/TSPL 用同一个实现，保证四出口逐格对齐。
QVector<double> tableAxisBoundsMm(const QVector<double> &fracs, int n,
                                  double originMm, double totalMm);

// 生成 ZPL（Zebra Programming Language）文本。
// 命令片段（^FO/^A0N/^FD/^FS/^PW/^LL/^CI/^BY/^BC）来自 SupvanEditor 静态字符串证据；
// 具体坐标/DPI 换算与设备接受度未经真机验证。
// copies = 打印份数：>1 时写 ^PQ（copies = 1 时不写，输出与老版本逐字节一致）。
QString buildZpl(const PaperPreset &paper, const QVector<LabelText> &items, int dpi = 203,
                 int copies = 1);

// 生成 TSPL（TSC 打印机命令）文本。
// 命令片段（SIZE/GAP/DIRECTION/CLS/TEXT/BARCODE/PRINT）来自静态字符串证据，未经真机验证。
// copies = 打印份数：恒写 PRINT {copies},1（copies = 1 时与老输出一致）。
QString buildTspl(const PaperPreset &paper, const QVector<LabelText> &items, int dpi = 203,
                  int copies = 1);
