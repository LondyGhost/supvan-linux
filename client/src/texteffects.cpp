#include "texteffects.h"

#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainterPath>

// §10.45 字效：菜单项名是原版实证（2026-11-25 用户截图 + REA 字符串表
// 0x701003cc–0x701004a8）；各项的视觉语义按名字合理重构（原版效果长什么样
// 没有截图），文档 §10.45 已注明「未取证」。画布、PDF、打印光栅共用。

QString textEffectName(int effect)
{
    switch (effect) {
    case int(TextEffect::GradShadow):   return QStringLiteral("渐阴影");
    case int(TextEffect::Shadow):       return QStringLiteral("阴影");
    case int(TextEffect::Horizontal):   return QStringLiteral("水平");
    case int(TextEffect::Outline):      return QStringLiteral("轮廓线");
    case int(TextEffect::SurroundLine): return QStringLiteral("包围线");
    case int(TextEffect::OuterFrame):   return QStringLiteral("文字外框");
    case int(TextEffect::Invert):       return QStringLiteral("颜色翻转");
    case int(TextEffect::None):
    default:                            return QStringLiteral("无效果");
    }
}

namespace {

// 单行文字按「槽内左对齐 + 垂直居中」摆好后的基线原点，与
// drawText(slot, AlignLeft|AlignVCenter) 同口径（fm.height 居中、fm.ascent 基线）。
// 供要走 QPainterPath 的效果（渐阴影/轮廓线）定位，落点与普通文本一致。
QPointF lineOrigin(const QFontMetricsF &fm, const QRectF &slot)
{
    const qreal baselineY = slot.top() + (slot.height() - fm.height()) / 2.0 + fm.ascent();
    return QPointF(slot.left(), baselineY);
}

} // namespace

void drawSlotText(QPainter &painter, const QFont &font, const QRectF &slot,
                  const QString &line, double letterSpacingPx)
{
    if (letterSpacingPx <= 0.0 || line.size() < 2) {
        // 无间距（或单字符，间距无处安放）与老路径完全同一套。
        painter.drawText(slot, Qt::AlignLeft | Qt::AlignVCenter, line);
        return;
    }
    // 字间距逐字符定位：advance 用同一字体度量，字符间加固定间距——与画布
    // raster 的 QFont::AbsoluteSpacing 行为等价（glyph advance 不变、字符间
    // 加距离），但不再依赖引擎对 AbsoluteSpacing 的单位换算（PDF 引擎错基
    // 准会放大 ~12 倍）。基线与 drawText 槽内居中同口径。
    const QFontMetricsF fm(font);
    const QPointF base = lineOrigin(fm, slot);
    qreal x = base.x();
    for (int k = 0; k < line.size(); ++k) {
        painter.drawText(QPointF(x, base.y()), QString(line.at(k)));
        x += fm.horizontalAdvance(line.at(k)) + letterSpacingPx;
    }
}

// addText 的带间距版（阴影/轮廓走 path 的效果）：spacing > 0 时逐字符入径。
void addSlotTextPath(QPainterPath &path, const QFont &font, const QRectF &slot,
                     const QString &line, double letterSpacingPx)
{
    const QFontMetricsF fm(font);
    const QPointF base = lineOrigin(fm, slot);
    if (letterSpacingPx <= 0.0 || line.size() < 2) {
        path.addText(base, font, line);
        return;
    }
    qreal x = base.x();
    for (int k = 0; k < line.size(); ++k) {
        path.addText(QPointF(x, base.y()), font, QString(line.at(k)));
        x += fm.horizontalAdvance(line.at(k)) + letterSpacingPx;
    }
}

void drawTextWithEffect(QPainter &painter, const QFont &font,
                        const QStringList &lines, const QVector<QRectF> &lineRects,
                        const QRectF &blockRect, int effect,
                        double shadowPx, double strokeWidthPx,
                        double letterSpacingPx)
{
    const int count = qMin(lines.size(), lineRects.size());
    if (count <= 0)
        return;

    painter.save();
    painter.setFont(font);
    painter.setRenderHint(QPainter::Antialiasing, true);

    // 每行裁剪槽：阴影/描边允许越出槽一点，但不越过整块的外扩边界。
    const qreal slack = qMax(shadowPx, strokeWidthPx) + 1.0;
    const QRectF blockSlack = blockRect.adjusted(-slack, -slack, slack, slack);

    switch (effect) {
    case int(TextEffect::GradShadow):
    case int(TextEffect::Shadow):
    case int(TextEffect::Horizontal): {
        // 灰影偏移族：先影子后正文。渐阴影 = 影子带纵向渐变（上深下浅淡出）；
        // 阴影 = 实灰、右下偏移；水平 = 实灰、只向右偏。（视觉语义重构，未取证）
        QPointF offset(shadowPx, shadowPx);
        bool gradient = false;
        if (effect == int(TextEffect::Horizontal)) {
            offset = QPointF(shadowPx, 0.0);
        } else if (effect == int(TextEffect::GradShadow)) {
            gradient = true;
        }
        const QFontMetricsF fm(font);
        for (int i = 0; i < count; ++i) {
            const QString &line = lines.at(i);
            if (line.isEmpty())
                continue;
            const QRectF slot = lineRects.at(i);
            painter.save();
            painter.setClipRect(slot.intersected(blockRect)
                                    .adjusted(-slack, -slack, slack, slack));
            QPainterPath shadowPath;
            addSlotTextPath(shadowPath, font, slot, line, letterSpacingPx);
            shadowPath.translate(offset);
            if (gradient) {
                QLinearGradient grad(blockRect.topLeft(), blockRect.bottomLeft());
                grad.setColorAt(0.0, QColor(0x60, 0x60, 0x60));
                grad.setColorAt(1.0, QColor(0xc8, 0xc8, 0xc8, 0));
                painter.fillPath(shadowPath, QBrush(grad));
            } else {
                painter.fillPath(shadowPath, QColor(0x80, 0x80, 0x80));
            }
            painter.setPen(Qt::black);
            drawSlotText(painter, font, slot, line, letterSpacingPx);
            painter.restore();
        }
        break;
    }
    case int(TextEffect::Outline): {
        // 轮廓线：空心白填 + 黑描边（视觉语义重构，未取证）。
        const QFontMetricsF fm(font);
        QPen strokePen(Qt::black, strokeWidthPx);
        strokePen.setJoinStyle(Qt::RoundJoin);
        for (int i = 0; i < count; ++i) {
            const QString &line = lines.at(i);
            if (line.isEmpty())
                continue;
            const QRectF slot = lineRects.at(i);
            painter.save();
            painter.setClipRect(slot.intersected(blockRect)
                                    .adjusted(-slack, -slack, slack, slack));
            QPainterPath path;
            addSlotTextPath(path, font, slot, line, letterSpacingPx);
            painter.setPen(strokePen);
            painter.setBrush(Qt::white);
            painter.drawPath(path);
            painter.restore();
        }
        break;
    }
    case int(TextEffect::SurroundLine): {
        // 包围线：实心字 + 每行墨迹外包一圈方框（视觉语义重构，未取证）。
        const QFontMetricsF fm(font);
        for (int i = 0; i < count; ++i) {
            const QString &line = lines.at(i);
            if (line.isEmpty())
                continue;
            const QRectF slot = lineRects.at(i);
            painter.save();
            painter.setClipRect(slot.intersected(blockRect)
                                    .adjusted(-slack, -slack, slack, slack));
            painter.setPen(Qt::black);
            drawSlotText(painter, font, slot, line, letterSpacingPx);
            // 行墨迹框：字符串包围盒（相对基线原点）平移到该行基线，再外扩一点
            // 当框与字的间距；带字间距时包围盒补上字符间的间距（PDF 侧字体
            // 不带 spacing 属性，fm 量不到）。
            QRectF box = fm.boundingRect(line).translated(lineOrigin(fm, slot));
            if (letterSpacingPx > 0.0 && line.size() >= 2)
                box.setRight(box.right() + (line.size() - 1) * letterSpacingPx);
            box.adjust(-strokeWidthPx * 2, -strokeWidthPx * 2,
                       strokeWidthPx * 2, strokeWidthPx * 2);
            painter.setPen(QPen(Qt::black, strokeWidthPx));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(box);
            painter.restore();
        }
        break;
    }
    case int(TextEffect::OuterFrame): {
        // 文字外框：整块文本框外围一圈矩形（视觉语义重构，未取证）。
        for (int i = 0; i < count; ++i) {
            const QString &line = lines.at(i);
            if (line.isEmpty())
                continue;
            const QRectF slot = lineRects.at(i);
            painter.save();
            painter.setClipRect(slot.intersected(blockRect)
                                    .adjusted(-slack, -slack, slack, slack));
            painter.setPen(Qt::black);
            drawSlotText(painter, font, slot, line, letterSpacingPx);
            painter.restore();
        }
        painter.setPen(QPen(Qt::black, strokeWidthPx));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(blockRect.adjusted(-strokeWidthPx, -strokeWidthPx,
                                            strokeWidthPx, strokeWidthPx));
        break;
    }
    case int(TextEffect::Invert): {
        // 颜色翻转：整块黑底、文字反白（视觉语义重构，未取证）。
        painter.setClipRect(blockRect);
        painter.fillRect(blockRect, Qt::black);
        painter.setPen(Qt::white);
        for (int i = 0; i < count; ++i) {
            const QString &line = lines.at(i);
            if (line.isEmpty())
                continue;
            drawSlotText(painter, font, lineRects.at(i), line, letterSpacingPx);
        }
        break;
    }
    case int(TextEffect::None):
    default:
        // 无效果：与旧渲染完全同一套（逐行槽裁剪、左对齐垂直居中）。
        painter.setPen(Qt::black);
        for (int i = 0; i < count; ++i) {
            const QString &line = lines.at(i);
            if (line.isEmpty())
                continue;
            const QRectF slot = lineRects.at(i);
            painter.setClipRect(slot);
            drawSlotText(painter, font, slot, line, letterSpacingPx);
        }
        break;
    }

    painter.restore();
}
