#pragma once

#include <QFont>
#include <QPainter>
#include <QString>
#include <QStringList>
#include <QVector>

// §10.45 字效：原版 ribbon 文本组「字效」A▾ 下拉的 8 项（2026-11-25 用户截图，
// 与 REA 用户字符串表 0x701003cc–0x701004a8 逐项对上）。画布、PDF、打印光栅
// 共用这一套绘制（打印光栅走 paintLabelToPage）。
enum class TextEffect {
    None = 0,         // 无效果
    GradShadow = 1,   // 渐阴影
    Shadow = 2,       // 阴影
    Horizontal = 3,   // 水平
    Outline = 4,      // 轮廓线
    SurroundLine = 5, // 包围线
    OuterFrame = 6,   // 文字外框
    Invert = 7,       // 颜色翻转
};

inline int textEffectCount() { return 8; }
QString textEffectName(int effect);

// 一行文本按「槽内左对齐 + 垂直居中」绘制，与 drawText(slot, AlignLeft|
// AlignVCenter) 同基线（fm.height 居中、fm.ascent 基线）。letterSpacingPx > 0
// 时逐字符定位（advance 用同一字体度量 + 固定间距）：Qt 的 PDF 引擎
//（QPrinter::PdfFormat）把 QFont::AbsoluteSpacing 的 device px 按 ~1/100 inch
// 落盘（实测放大 pxPerMm×0.254 ≈ 12 倍，raster 画布不受影响），所以带字间距
// 的 PDF 文本不走 QFont 属性，和画布一样按「逐字符 advance + 间距」排。
void drawSlotText(QPainter &painter, const QFont &font, const QRectF &slot,
                  const QString &line, double letterSpacingPx = 0.0);

// 逐行画带字效的文本。lines 与 lineRects 一一对应（画布/PDF 同一套槽几何：
// 每行一个「框高 ÷ 行数」的槽，行内左对齐、垂直居中）；blockRect 是整块
// 文本的对象框（外框/反白底以它为界）。shadowPx / strokeWidthPx 由调用方
// 按自己的像素密度给（画布 kPxPerMm、PDF pxPerMm）。letterSpacingPx > 0 时
// 逐字符定位（PDF；画布 raster 传 0，字间距由 font 属性生效）。
// 说明：菜单项名字是原版实证；除阴影类外各项的视觉语义按名字合理重构
//（原版效果长什么样没有截图），文档已注明。
void drawTextWithEffect(QPainter &painter, const QFont &font,
                        const QStringList &lines, const QVector<QRectF> &lineRects,
                        const QRectF &blockRect, int effect,
                        double shadowPx, double strokeWidthPx,
                        double letterSpacingPx = 0.0);
