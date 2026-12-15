#include "theme.h"

#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>

namespace Theme {

namespace {

const QRectF kBox(3.0, 3.0, 16.0, 16.0);

QPen strokePen(const QColor &c, qreal w)
{
    QPen p(c);
    p.setWidthF(w);
    p.setCapStyle(Qt::RoundCap);
    p.setJoinStyle(Qt::RoundJoin);
    return p;
}

void glyphText(QPainter &p, const QColor &c)
{
    QFont f(QStringLiteral("DejaVu Sans"));
    f.setPixelSize(16);
    f.setBold(true);
    p.setFont(f);
    p.setPen(c);
    p.drawText(QRectF(1, 1, 20, 20), Qt::AlignCenter, QStringLiteral("A"));
}

void glyphFrame(QPainter &p, const QColor &c)
{
    QPen q = strokePen(c, 1.3);
    q.setStyle(Qt::DashLine);
    p.setPen(q);
    p.setBrush(Qt::NoBrush);
    p.drawRect(kBox);
}

void glyphBarcode(QPainter &p, const QColor &c)
{
    static const qreal xs[] = {4.0, 6.0, 8.4, 10.2, 12.6, 14.4, 16.6};
    static const qreal ws[] = {1.0, 1.4, 0.8, 1.2, 1.4, 0.8, 1.0};
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    for (int i = 0; i < 7; ++i)
        p.drawRect(QRectF(xs[i], 4.0, ws[i], 14.0));
}

void glyphSerial(QPainter &p, const QColor &c)
{
    QFont f(QStringLiteral("DejaVu Sans"));
    f.setPixelSize(10);
    p.setFont(f);
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawText(QRectF(3, 1, 16, 9), Qt::AlignCenter, QStringLiteral("12"));
    p.drawLine(QPointF(4, 14), QPointF(18, 14));
    p.drawLine(QPointF(4, 14), QPointF(7.5, 11));
}

void glyphDateTime(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.4));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(11, 11), 7.5, 7.5);
    p.drawLine(QPointF(11, 11), QPointF(11, 6.5));
    p.drawLine(QPointF(11, 11), QPointF(14.5, 12.5));
}

void glyphImage(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(3, 5, 16, 12));
    QPainterPath path;
    path.moveTo(4, 16);
    path.lineTo(8.5, 10.5);
    path.lineTo(12, 14);
    path.lineTo(14.5, 11.5);
    path.lineTo(18, 16);
    p.drawPath(path);
    p.setBrush(c);
    p.setPen(Qt::NoPen);
    p.drawEllipse(QPointF(14.5, 8.5), 1.4, 1.4);
}

void glyphTable(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.2));
    p.setBrush(Qt::NoBrush);
    p.drawRect(kBox);
    p.drawLine(QPointF(3, 8.4), QPointF(19, 8.4));
    p.drawLine(QPointF(3, 13.8), QPointF(19, 13.8));
    p.drawLine(QPointF(8.4, 3), QPointF(8.4, 19));
    p.drawLine(QPointF(13.8, 3), QPointF(13.8, 19));
}

void glyphMark(QPainter &p, const QColor &c)
{
    QPainterPath path;
    path.moveTo(4, 4);
    path.lineTo(13, 4);
    path.lineTo(18, 11);
    path.lineTo(13, 18);
    path.lineTo(4, 18);
    path.closeSubpath();
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    p.setBrush(c);
    p.drawEllipse(QPointF(8, 11), 1.5, 1.5);
}

void glyphSymbol(QPainter &p, const QColor &c)
{
    QPolygonF star;
    const QPointF center(11, 11);
    for (int i = 0; i < 10; ++i) {
        const qreal r = (i % 2 == 0) ? 7.6 : 3.4;
        const qreal a = -1.5707963 + i * 0.6283185;
        star << QPointF(center.x() + r * qCos(a), center.y() + r * qSin(a));
    }
    p.setPen(strokePen(c, 1.2));
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(star);
}

void glyphLine(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.6));
    p.drawLine(QPointF(3.5, 18), QPointF(18.5, 4.5));
    p.setBrush(c);
    p.setPen(Qt::NoPen);
    p.drawEllipse(QPointF(3.5, 18), 1.5, 1.5);
    p.drawEllipse(QPointF(18.5, 4.5), 1.8, 1.8);
}

// ------------------------------------------------ 命令条（原版那一排）的图标
// 原版命令条是「图标 + 个别带 ▾ 的变体菜单」，不放汉字。下面这些是按原版截图
// （深灰线稿、22 px 栅格）描的近似矢量，语义与原版一一对应。

// 指针：经典箭头光标。
void glyphPointer(QPainter &p, const QColor &c)
{
    QPolygonF arrow;
    arrow << QPointF(5.0, 3.0) << QPointF(5.0, 17.5) << QPointF(8.8, 13.8)
          << QPointF(11.4, 19.5) << QPointF(13.8, 18.4) << QPointF(11.2, 12.9)
          << QPointF(16.5, 12.9);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawPolygon(arrow);
}

// 矩形：实心方块（原版「矩形」就是这个）。
void glyphSquare(QPainter &p, const QColor &c)
{
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawRect(QRectF(4.0, 4.0, 14.0, 14.0));
}

// 剪切：剪刀。
void glyphScissors(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(6.4, 16.6), 2.3, 2.3);
    p.drawEllipse(QPointF(12.6, 16.6), 2.3, 2.3);
    p.drawLine(QPointF(8.2, 15.0), QPointF(16.5, 4.5));
    p.drawLine(QPointF(10.8, 15.0), QPointF(2.5, 4.5));
}

// 复制：两张叠放的文档。
void glyphCopyDoc(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(3.5, 3.5, 10.5, 13.0));
    p.drawRect(QRectF(8.0, 6.0, 10.5, 13.0));
}

// 粘贴：写字板 + 里面一张纸。
void glyphPasteDoc(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(4.0, 4.0, 14.0, 15.0));
    p.drawRect(QRectF(8.0, 2.0, 6.0, 3.5));
    p.drawRect(QRectF(7.0, 8.5, 8.0, 8.0));
}

// 后移一层 / 前移一层：两个叠放的方块 + 指向「后 / 前」的小箭头。
void glyphLayer(QPainter &p, const QColor &c, bool toFront)
{
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(3.5, 3.5, 11.0, 11.0));
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawRect(QRectF(9.0, 9.0, 10.0, 10.0));
    // 箭头：前移指右上，后移指左下。
    p.setPen(strokePen(c, 1.5));
    p.setBrush(Qt::NoBrush);
    if (toFront)
        p.drawLine(QPointF(13.0, 19.5), QPointF(19.0, 13.5));
    else
        p.drawLine(QPointF(9.0, 2.5), QPointF(3.0, 8.5));
}

// 撤销：向左弯的箭头。
void glyphUndo(QPainter &p, const QColor &c)
{
    QPainterPath path;
    path.moveTo(16.5, 15.5);
    path.cubicTo(15.5, 7.5, 7.5, 7.0, 6.0, 12.0);
    p.setPen(strokePen(c, 1.6));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    QPolygonF head;
    head << QPointF(3.0, 10.5) << QPointF(9.0, 10.0) << QPointF(6.2, 15.0);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawPolygon(head);
}

// 清除：垃圾桶。
void glyphTrash(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawLine(QPointF(3.5, 6.0), QPointF(18.5, 6.0));
    p.drawLine(QPointF(8.5, 3.5), QPointF(13.5, 3.5));
    p.drawRect(QRectF(5.5, 6.0, 11.0, 12.5));
    p.drawLine(QPointF(9.0, 9.0), QPointF(9.0, 15.5));
    p.drawLine(QPointF(13.0, 9.0), QPointF(13.0, 15.5));
}

// 文字方向：转 90° 的 A（竖排）。
void glyphTextVertical(QPainter &p, const QColor &c)
{
    p.save();
    p.translate(11.0, 11.0);
    p.rotate(90.0);
    p.translate(-11.0, -11.0);
    QFont f(QStringLiteral("DejaVu Sans"));
    f.setPixelSize(16);
    f.setBold(true);
    p.setFont(f);
    p.setPen(c);
    p.drawText(QRectF(1, 1, 20, 20), Qt::AlignCenter, QStringLiteral("A"));
    p.restore();
}

// 镜像（水平）：中间一条竖虚线，左右两个三角形对望。
void glyphMirrorHorizontal(QPainter &p, const QColor &c)
{
    QPen dash = strokePen(c, 1.1);
    dash.setStyle(Qt::DashLine);
    p.setPen(dash);
    p.drawLine(QPointF(11.0, 3.0), QPointF(11.0, 19.0));
    QPolygonF left;
    left << QPointF(3.0, 6.0) << QPointF(9.0, 11.0) << QPointF(3.0, 16.0);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawPolygon(left);
    QPolygonF right;
    right << QPointF(19.0, 6.0) << QPointF(13.0, 11.0) << QPointF(19.0, 16.0);
    p.setPen(strokePen(c, 1.2));
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(right);
}

// 翻转（垂直）：中间一条横虚线，上下两个三角形对望。
void glyphMirrorVertical(QPainter &p, const QColor &c)
{
    QPen dash = strokePen(c, 1.1);
    dash.setStyle(Qt::DashLine);
    p.setPen(dash);
    p.drawLine(QPointF(3.0, 11.0), QPointF(19.0, 11.0));
    QPolygonF top;
    top << QPointF(6.0, 3.0) << QPointF(11.0, 9.0) << QPointF(16.0, 3.0);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawPolygon(top);
    QPolygonF bottom;
    bottom << QPointF(6.0, 19.0) << QPointF(11.0, 13.0) << QPointF(16.0, 19.0);
    p.setPen(strokePen(c, 1.2));
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(bottom);
}

// 对齐：外框 + 中心虚线 + 一个居中对象。
void glyphAlignObjects(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.2));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(3.0, 5.0, 16.0, 12.0));
    QPen dash = strokePen(c, 1.0);
    dash.setStyle(Qt::DashLine);
    p.setPen(dash);
    p.drawLine(QPointF(11.0, 5.0), QPointF(11.0, 17.0));
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawRect(QRectF(8.0, 8.5, 6.0, 5.0));
}

// 导出 PDF：带折角的文档。
void glyphPdfDoc(QPainter &p, const QColor &c)
{
    QPainterPath page;
    page.moveTo(5.0, 2.5);
    page.lineTo(12.5, 2.5);
    page.lineTo(17.0, 7.0);
    page.lineTo(17.0, 19.5);
    page.lineTo(5.0, 19.5);
    page.closeSubpath();
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawPath(page);
    p.drawLine(QPointF(12.5, 2.5), QPointF(12.5, 7.0));
    p.drawLine(QPointF(12.5, 7.0), QPointF(17.0, 7.0));
    p.drawLine(QPointF(7.5, 11.0), QPointF(14.5, 11.0));
    p.drawLine(QPointF(7.5, 14.5), QPointF(14.5, 14.5));
}

// 上下居中：三条横线，中间一条最长（页中心轴）。
void glyphAlignVertical(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.4));
    p.drawLine(QPointF(4.0, 6.0), QPointF(18.0, 6.0));
    p.drawLine(QPointF(2.5, 11.0), QPointF(19.5, 11.0));
    p.drawLine(QPointF(4.0, 16.0), QPointF(18.0, 16.0));
}

void glyphCurve(QPainter &p, const QColor &c)
{
    QPainterPath path;
    path.moveTo(3, 18);
    path.cubicTo(7, 2, 15, 20, 19, 5);
    p.setPen(strokePen(c, 1.6));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
}

void glyphNameTag(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(3, 5, 16, 12));
    p.drawLine(QPointF(5.5, 9), QPointF(16.5, 9));
    p.drawLine(QPointF(5.5, 12.5), QPointF(12.5, 12.5));
}

void glyphQuickNameTag(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(3, 5, 16, 12));
    QPolygonF bolt;
    bolt << QPointF(9, 7) << QPointF(6, 12) << QPointF(11, 12) << QPointF(8, 16);
    p.setBrush(c);
    p.setPen(Qt::NoPen);
    p.drawPolygon(bolt);
}

void glyphExcel(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(3, 4, 16, 14));
    p.drawLine(QPointF(8.4, 4), QPointF(8.4, 18));
    p.drawLine(QPointF(13.8, 4), QPointF(13.8, 18));
    p.drawLine(QPointF(3, 9), QPointF(19, 9));
    p.drawLine(QPointF(3, 13.5), QPointF(19, 13.5));
}

void glyphAi(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.4));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(9.5, 9.5), 5.5, 5.5);
    p.drawLine(QPointF(13.6, 13.6), QPointF(18.5, 18.5));
    p.drawLine(QPointF(7.5, 9.5), QPointF(11.5, 9.5));
    p.drawLine(QPointF(9.5, 7.5), QPointF(9.5, 11.5));
}

void glyphGs1(QPainter &p, const QColor &c)
{
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawRect(QRectF(3.0, 4.0, 0.9, 14.0));
    p.drawRect(QRectF(4.6, 4.0, 0.9, 14.0));
    p.drawRect(QRectF(6.6, 4.0, 1.6, 14.0));
    p.drawRect(QRectF(9.0, 4.0, 0.9, 14.0));
    QFont f(QStringLiteral("DejaVu Sans"));
    f.setPixelSize(7);
    f.setBold(true);
    p.setFont(f);
    p.setPen(c);
    p.drawText(QRectF(11, 5, 9, 13), Qt::AlignCenter, QStringLiteral("GS1"));
}

void glyphPrinter(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.4));
    p.setBrush(Qt::NoBrush);
    // 进纸口露出的纸
    p.drawRect(QRectF(6, 3, 10, 5));
    // 机身
    p.drawRoundedRect(QRectF(3, 8, 16, 8), 1.2, 1.2);
    // 出纸
    p.drawRect(QRectF(6, 13.5, 10, 5.5));
    p.drawLine(QPointF(8, 16), QPointF(14, 16));
}

// 纸张方向（原版 PaintToolbarGroupPage tsbVertical「纸张垂直（纵向）」/
// tsbHorizontal「纸张水平（横向）」，用户 2026-11-17 截图）：竖页轮廓，
// 页内上部一个「^」走纸箭头；横向就是同一枚转 90°（原版横向按钮截图被
// 悬浮窗挡住，未单独取证，按同图标旋转处理）。
void glyphPaperPortrait(QPainter &p, const QColor &c)
{
    p.setPen(strokePen(c, 1.3));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(7.0, 2.5, 8.0, 17.0));
    p.setPen(strokePen(c, 1.7));
    QPainterPath caret;
    caret.moveTo(9.0, 9.2);
    caret.lineTo(11.0, 6.8);
    caret.lineTo(13.0, 9.2);
    p.drawPath(caret);
}

void glyphPaperLandscape(QPainter &p, const QColor &c)
{
    p.save();
    p.translate(11.0, 11.0);
    p.rotate(90.0);
    p.translate(-11.0, -11.0);
    glyphPaperPortrait(p, c);
    p.restore();
}

} // namespace

QPixmap renderObjectIcon(const QString &id, const QColor &stroke, int size)
{
    const int px = size > 0 ? size : 22;
    QPixmap pm(px, px);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.scale(px / 22.0, px / 22.0);
    const QColor c = stroke.isValid() ? stroke : iconStroke();

    if (id == QLatin1String("text")) glyphText(p, c);
    else if (id == QLatin1String("frame")) glyphFrame(p, c);
    else if (id == QLatin1String("barcode")) glyphBarcode(p, c);
    else if (id == QLatin1String("serial")) glyphSerial(p, c);
    else if (id == QLatin1String("datetime")) glyphDateTime(p, c);
    else if (id == QLatin1String("image")) glyphImage(p, c);
    else if (id == QLatin1String("table")) glyphTable(p, c);
    else if (id == QLatin1String("mark")) glyphMark(p, c);
    else if (id == QLatin1String("symbol")) glyphSymbol(p, c);
    else if (id == QLatin1String("line")) glyphLine(p, c);
    else if (id == QLatin1String("valign")) glyphAlignVertical(p, c);
    else if (id == QLatin1String("curve")) glyphCurve(p, c);
    else if (id == QLatin1String("nametag")) glyphNameTag(p, c);
    else if (id == QLatin1String("quicktag")) glyphQuickNameTag(p, c);
    else if (id == QLatin1String("excel")) glyphExcel(p, c);
    else if (id == QLatin1String("ai")) glyphAi(p, c);
    else if (id == QLatin1String("gs1")) glyphGs1(p, c);
    else if (id == QLatin1String("printer")) glyphPrinter(p, c);
    // 命令条那一排（原版图标：线稿、不放汉字）
    else if (id == QLatin1String("pointer")) glyphPointer(p, c);
    else if (id == QLatin1String("square")) glyphSquare(p, c);
    else if (id == QLatin1String("scissors")) glyphScissors(p, c);
    else if (id == QLatin1String("copydoc")) glyphCopyDoc(p, c);
    else if (id == QLatin1String("pastedoc")) glyphPasteDoc(p, c);
    else if (id == QLatin1String("layerback")) glyphLayer(p, c, false);
    else if (id == QLatin1String("layerfront")) glyphLayer(p, c, true);
    else if (id == QLatin1String("undo")) glyphUndo(p, c);
    else if (id == QLatin1String("trash")) glyphTrash(p, c);
    else if (id == QLatin1String("textvertical")) glyphTextVertical(p, c);
    else if (id == QLatin1String("mirrorh")) glyphMirrorHorizontal(p, c);
    else if (id == QLatin1String("mirrorv")) glyphMirrorVertical(p, c);
    else if (id == QLatin1String("alignobjects")) glyphAlignObjects(p, c);
    else if (id == QLatin1String("paperportrait")) glyphPaperPortrait(p, c);
    else if (id == QLatin1String("paperlandscape")) glyphPaperLandscape(p, c);
    else if (id == QLatin1String("pdfdoc")) glyphPdfDoc(p, c);
    else glyphText(p, c);

    p.end();
    return pm;
}

QIcon objectIcon(const QString &id, const QColor &stroke, int size)
{
    return QIcon(renderObjectIcon(id, stroke, size));
}

} // namespace Theme
