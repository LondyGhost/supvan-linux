#include "pdfexport.h"

#include "barcode.h"
#include "commandlang.h"
#include "labelcanvas.h"
#include "texteffects.h"

#include <QFont>
#include <QPageSize>
#include <QPainter>
#include <QPrinter>
#include <QRectF>
#include <QStringList>

namespace {

// 画布上「字高 = 框高 × 0.7」（LabelCanvas::kTextHeightRatio），
// 所以逐行槽高 = 字高 ÷ 0.7。命令行直出、没有画布框信息时用它反推单行槽高。
constexpr double kFontToSlot = 1.0 / 0.7;

// 纸面字体：与画布相同的 CJK 字体族，粗/斜/下划线按画布对象来，
// 像素大小由调用方按纸面 dpi 从毫米换算。
// family 非空时排在最前面（画布上选过字体的对象），缺字仍回落到默认栈。
// letterSpacingPx（§10.46）：字间距（绝对间距，px = mm × pxPerMm），0 = 不设。
QFont paperFont(int pixelSize, bool bold, bool italic, bool underline,
                const QString &family = QString(), double letterSpacingPx = 0.0)
{
    QFont f;
    QStringList families;
    if (!family.isEmpty())
        families << family;
    families << QStringLiteral("Noto Sans CJK SC")
             << QStringLiteral("Source Han Sans SC")
             << QStringLiteral("WenQuanYi Zen Hei")
             << QStringLiteral("Microsoft YaHei")
             << QStringLiteral("DejaVu Sans");
    f.setFamilies(families);
    f.setPixelSize(pixelSize);
    f.setBold(bold);
    f.setItalic(italic);
    f.setUnderline(underline);
    if (letterSpacingPx != 0.0)
        f.setLetterSpacing(QFont::AbsoluteSpacing, letterSpacingPx);
    return f;
}

// 线条 / 矩形 / 表格 / 形状 5 种：画布 paintLine/paintRectShape/paintTable/
// paintRoundRectShape… 的纸面版（毫米 → 设备像素）。

// 圆角矩形圆角半径：原版 DrawRoundRectangle.Radius 属性默认 10（px@8dpi）
// = 1.25 mm（REA 实证；与画布 kRoundRectRadiusMm 同源）。
constexpr double kRoundRectRadiusMm = 1.25;

// 排列文本（2026-12-04）：字形轮廓（原版 mm×8 坐标）→ 纸面 px 描边。
// 原版 Draw 是 Fill+Draw 同色，原型单色描边口径与画布一致。
static void labelArrangeText(QPainter &painter, const LabelText &item, double pxPerMm)
{
    const SymbolPath &glyph = item.arrangeGlyph;
    if (!glyph.isValid())
        return;
    QTransform t;
    t.scale(pxPerMm / 8.0, pxPerMm / 8.0);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(Qt::black, qMax(0.2, item.strokeMm) * pxPerMm, Qt::SolidLine,
                        Qt::FlatCap));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(symbolPath(glyph) * t);
    painter.restore();
}

void labelShape(QPainter &painter, const LabelText &item, double pxPerMm)
{
    const double x = item.xMm * pxPerMm;
    const double y = item.yMm * pxPerMm;
    const double w = qMax(0.0, item.widthMm) * pxPerMm;
    const double h = qMax(0.0, item.heightMm) * pxPerMm;
    const double stroke = qMax(0.2, item.strokeMm) * pxPerMm;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    // 线型：原版 LineStyle 0..5 ↔ Qt::PenStyle 数值一致（表格属性对话框写回；
    // ZPL/TSPL 命令流不带线型）。
    painter.setPen(QPen(Qt::black, stroke,
                        Qt::PenStyle(qBound(0, item.lineStyle, 5)), Qt::FlatCap));
    if (item.kind == LabelKind::Line) {
        if (item.antiDiagonal)
            painter.drawLine(QPointF(x, y + h), QPointF(x + w, y));
        else
            painter.drawLine(QPointF(x, y), QPointF(x + w, y + h));
    } else if (item.kind == LabelKind::Rect) {
        painter.drawRect(QRectF(x + stroke / 2.0, y + stroke / 2.0, w - stroke, h - stroke));
    } else if (item.kind == LabelKind::RoundRect) {
        // 圆角矩形（2026-12-04）：全框不内缩（笔居中），r = min(1.25mm,
        // (W−pw)/2, (H−pw)/2)，r > 0 才圆角（与画布 paintRoundRectShape 同式）。
        const double rad = qBound(0.0, kRoundRectRadiusMm * pxPerMm,
                                  qMin((w - stroke) / 2.0, (h - stroke) / 2.0));
        if (rad > 0.0)
            painter.drawRoundedRect(QRectF(x, y, w, h), rad, rad);
        else
            painter.drawRect(QRectF(x, y, w, h));
    } else if (item.kind == LabelKind::Ellipse || item.kind == LabelKind::FillPie) {
        // 椭圆 / 圆形（DrawEllipse / DrawFillPie）：内缩 pw/2 的轮廓
        //（圆形按 BuildGraphicPath 口径只描轮廓，与画布同式）。
        painter.drawEllipse(QRectF(x + stroke / 2.0, y + stroke / 2.0,
                                   w - stroke, h - stroke));
    } else if (item.kind == LabelKind::Triangle) {
        // 三角形：内缩 max(0, pw/2)，顶点朝上（与画布 paintTriangleShape 同式）。
        const double inset = qMax(0.0, stroke / 2.0);
        const QRectF g(x + inset, y + inset, w - 2.0 * inset, h - 2.0 * inset);
        QPolygonF tri;
        tri << QPointF(g.left() + g.width() / 2.0, g.top())
            << QPointF(g.left(), g.bottom())
            << QPointF(g.right(), g.bottom());
        painter.drawPolygon(tri);
    } else if (item.kind == LabelKind::Arrow) {
        // 直角箭头：0° 分支 7 点开口折线，内缩 max(1, pw/2)（与画布同式；
        // 90/180/270 分支不做，文档已注明）。
        const double inset = qMax(1.0, stroke / 2.0);
        const QRectF g(x + inset, y + inset, w - 2.0 * inset, h - 2.0 * inset);
        const double cy = g.center().y();
        const double sixth = g.height() / 6.0;
        QPolygonF arrow;
        arrow << QPointF(g.left(), cy - sixth)
              << QPointF(g.left() + g.width() / 2.0, cy - sixth)
              << QPointF(g.left() + g.width() / 2.0, g.top())
              << QPointF(g.right(), cy)
              << QPointF(g.left() + g.width() / 2.0, g.bottom())
              << QPointF(g.left() + g.width() / 2.0, cy + sixth)
              << QPointF(g.left(), cy + sixth);
        painter.drawPolyline(arrow);
    } else {
        const int rows = qMax(1, item.rows);
        const int cols = qMax(1, item.cols);
        painter.drawRect(QRectF(x + stroke / 2.0, y + stroke / 2.0, w - stroke, h - stroke));
        // 逐行/逐列行高列宽：分数空 = 均分（与画布同一套 tableAxisBoundsMm）。
        const QVector<double> xs = tableAxisBoundsMm(item.colFracs, cols, x, w);
        const QVector<double> ys = tableAxisBoundsMm(item.rowFracs, rows, y, h);
        for (int c = 1; c < cols; ++c) {
            const double cx = xs.at(c);
            painter.drawLine(QPointF(cx, y), QPointF(cx, y + h));
        }
        for (int r = 1; r < rows; ++r) {
            const double cy = ys.at(r);
            painter.drawLine(QPointF(x, cy), QPointF(x + w, cy));
        }
        // 单元文本：字高 = 所在行行高 × 0.5，左对齐垂直居中（与画布 paintTable 同源）。
        painter.setPen(Qt::black);
        for (int r = 0; r < rows; ++r) {
            const double rowHmm = ys.at(r + 1) - ys.at(r);
            painter.setFont(paperFont(qMax(1, qRound(rowHmm * 0.5 * pxPerMm)),
                                      false, false, false));
            for (int c = 0; c < cols; ++c) {
                const QString text = item.cellText(r, c);
                if (text.isEmpty())
                    continue;
                const QRectF cell(xs.at(c), ys.at(r),
                                  xs.at(c + 1) - xs.at(c), ys.at(r + 1) - ys.at(r));
                painter.drawText(cell.adjusted(2, 0, -2, 0), Qt::AlignLeft | Qt::AlignVCenter, text);
            }
        }
    }
    painter.restore();
}

} // namespace

void paintLabelToPage(QPainter &painter, const PaperPreset &paper,
                      const QVector<LabelText> &items,
                      const QVector<LabelText> &barcodes,
                      const QVector<PdfImage> &images,
                      double pxPerMm)
{
    const QRectF page(0.0, 0.0,
                      paper.tapeWidthMm * pxPerMm,
                      paper.tapeLengthMm * pxPerMm);
    painter.fillRect(page, Qt::white);

    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::black);
    for (const LabelText &item : items) {
        // A4 图片：PDF 用单独的 PdfImage 通道画（images 参数），LabelText 里的
        // Image 只是占位——末尾的 else 会兜底画成文本，这里必须先跳过。
        if (item.kind == LabelKind::Image)
            continue;
        // 装饰框：沿框四边铺花边（1 单元 ≈ 1 mm → unitPx = pxPerMm）。
        if (item.kind == LabelKind::Frame) {
            drawFrame(painter, item.frame,
                      QRectF(page.left() + item.xMm * pxPerMm, page.top() + item.yMm * pxPerMm,
                             qMax(0.1, item.widthMm) * pxPerMm,
                             qMax(0.1, item.heightMm) * pxPerMm),
                      pxPerMm, Qt::black);
            continue;
        }
        // 符号：原版符号库的路径，等比缩放进框里画。
        if (item.kind == LabelKind::Symbol) {
            const QRectF boxPx(page.left() + item.xMm * pxPerMm, page.top() + item.yMm * pxPerMm,
                               qMax(0.1, item.widthMm) * pxPerMm,
                               qMax(0.1, item.heightMm) * pxPerMm);
            if (item.symbolStroke) {
                // §10.42 Raw 的 A 路径（描边）：点已预映射到毫米框（原版是
                // 拉伸非等比，等比缩放会走样），按毫米坐标直出，线宽 strokeMm。
                painter.save();
                painter.translate(boxPx.left(), boxPx.top());
                painter.scale(pxPerMm, pxPerMm);
                QPen pen(Qt::black, qMax(0.5, item.strokeMm * pxPerMm));
                pen.setCapStyle(Qt::RoundCap);
                pen.setJoinStyle(Qt::RoundJoin);
                painter.setPen(pen);
                painter.setBrush(Qt::NoBrush);
                painter.drawPath(symbolPath(item.symbol));
                painter.restore();
            } else {
                drawSymbol(painter, item.symbol, boxPx, Qt::black);
            }
            continue;
        }
        // 线条 / 矩形 / 表格 / 形状 5 种：几何形状，不走文本那条路。
        if (item.kind == LabelKind::Line || item.kind == LabelKind::Rect ||
            item.kind == LabelKind::Table || item.kind == LabelKind::RoundRect ||
            item.kind == LabelKind::Ellipse || item.kind == LabelKind::FillPie ||
            item.kind == LabelKind::Triangle || item.kind == LabelKind::Arrow) {
            labelShape(painter, item, pxPerMm);
            continue;
        }
        // 排列文本（2026-12-04）：字形轮廓路径，同画布一套数据。
        if (item.kind == LabelKind::ArrangeText) {
            labelArrangeText(painter, item, pxPerMm);
            continue;
        }
        if (item.text.isEmpty())
            continue;
        const double textMm = item.pointSize / 72.0 * 25.4;
        // 字间距（§10.46）：像素间距 = mm × pxPerMm，与字号同一把纸面尺。
        // 注意间距不走 QFont 属性——Qt 的 PDF 引擎把 AbsoluteSpacing 的
        // device px 按 ~1/100 inch 落盘（实测放大 pxPerMm×0.254 ≈ 12 倍），
        // 绘制时经 drawSlotText 逐字符定位（与画布 raster 同一套几何）。
        QFont font = paperFont(qMax(1, qRound(textMm * pxPerMm)),
                               item.bold, item.italic, item.underline, item.family);
        const double letterSpacingPx = item.letterSpacingMm * pxPerMm;
        // 逐行排布，和画布同一套几何：每行占一个「文本框高 ÷ 行数」大的槽，
        // 行在槽里左对齐、垂直居中（画布 paintTextItem 就是这么画的）。
        // lineHeightMm = 0（命令行直出、没有画布框信息）时按画布同一比例反推单行槽高。
        // 行间距（§10.46）经 lineHeightMm 携带（textsFromCanvas 已乘倍率），这里不用再乘。
        const QStringList lines = item.text.split(QLatin1Char('\n'));
        const double slotMm = item.lineHeightMm > 0.0 ? item.lineHeightMm : textMm * kFontToSlot;
        const double clipGrowMm = slotMm * 0.4;
        // 框宽：有画布框信息就用它（和画布一样裁在框内），否则按页面剩余宽度（老口径）。
        const double boxWMm = item.widthMm > 0.0 ? item.widthMm : qMax(0.1, paper.tapeWidthMm - item.xMm);
        const double boxHMm = item.heightMm > 0.0 ? item.heightMm : slotMm * lines.size();
        const QRectF itemBox(page.left() + item.xMm * pxPerMm, page.top() + item.yMm * pxPerMm,
                             boxWMm * pxPerMm, boxHMm * pxPerMm);
        painter.save();
        // 文字方向 / 镜像 / 翻转：绕框中心，和画布同一套变换。
        if (item.rotationDeg || item.mirrorH || item.mirrorV) {
            painter.translate(itemBox.center());
            if (item.rotationDeg)
                painter.rotate(item.rotationDeg);
            painter.scale(item.mirrorH ? -1.0 : 1.0, item.mirrorV ? -1.0 : 1.0);
            painter.translate(-itemBox.center());
        }
        QVector<QRectF> lineRects;
        lineRects.reserve(lines.size());
        for (int i = 0; i < lines.size(); ++i)
            lineRects << QRectF(page.left() + item.xMm * pxPerMm,
                                page.top() + (item.yMm + i * slotMm) * pxPerMm,
                                boxWMm * pxPerMm,
                                slotMm * pxPerMm);
        // 上下标（§10.46）：与画布同一套渲染级变换——字缩 0.6，行槽压到 0.6 倍高，
        // 上标贴原槽顶、下标贴原槽底（槽位与度量不变）。
        if (item.textScript != 0) {
            QFont small = font;
            small.setPixelSize(qMax(4, qRound(font.pixelSize() * 0.6)));
            font = small;
            QVector<QRectF> scriptRects;
            scriptRects.reserve(lineRects.size());
            for (const QRectF &rect : lineRects) {
                const double h = rect.height() * 0.6;
                scriptRects << QRectF(rect.left(),
                                      item.textScript == 1 ? rect.top()
                                                           : rect.bottom() - h,
                                      rect.width(), h);
            }
            lineRects = scriptRects;
        }
        painter.setFont(font);
        if (item.textEffect == 0) {
            // 无效果：维持旧的逐行裁剪口径（底部放宽 40% 槽高防下伸部被裁）。
            // 字间距（§10.46）经 drawSlotText 逐字符定位（PDF 引擎对
            // AbsoluteSpacing 的换算错基准，见上面 font 处的注释）。
            for (int i = 0; i < lines.size(); ++i) {
                if (lines.at(i).isEmpty())
                    continue; // 空行不落墨，但下面的行仍按槽位偏移
                painter.setClipRect(lineRects.at(i).adjusted(0, 0, 0, clipGrowMm * pxPerMm));
                drawSlotText(painter, font, lineRects.at(i), lines.at(i), letterSpacingPx);
                painter.setClipping(false);
            }
        } else {
            // 字效（§10.45）：与画布同一套 helper。影子偏移随槽高（≈15%）走、
            // 描边按画布同款物理粗细（1 px ≈ 画布 kPxPerMm ≈ 12 px/mm）。
            const double slotPx = slotMm * pxPerMm;
            drawTextWithEffect(painter, painter.font(), lines, lineRects, itemBox,
                               item.textEffect, qMax(1.0, slotPx * 0.15),
                               qMax(1.0, pxPerMm / 12.0), letterSpacingPx);
        }
        painter.restore();
    }

    for (const LabelText &bc : barcodes) {
        bool ok = false;
        // 按码制取模块串（§10.36/§10.50）：九种一维码都出墨；2D 不出墨。
        const QString modules = barcodeModules(bc.text, bc.barcodeFormat, &ok);
        if (!ok || modules.isEmpty())
            continue;
        const double x0 = page.left() + bc.xMm * pxPerMm;
        const double y0 = page.top() + bc.yMm * pxPerMm;
        // 条高/人识读行走原版公式 Ex 字段（§10.37，带设置页字段）；老调用方
        // 没填 Ex（=0）时回退旧公式字段，行为与从前一致。
        const bool haveEx = bc.barcodeBarExMm > 0.0 || bc.barcodeHrtExMm > 0.0;
        const double barHMm = haveEx ? bc.barcodeBarExMm : bc.barcodeHeightMm;
        const double hrtHMm = haveEx ? bc.barcodeHrtExMm : bc.barcodeHrtMm;
        const double barH = barHMm * pxPerMm;
        const double mw = bc.modulesMm > 0.0 ? bc.modulesMm * pxPerMm / modules.size() : 0.0;
        if (mw <= 0.0 || barH <= 0.0)
            continue;

        painter.save();
        // 文字方向 / 镜像：条码也算「对象」，绕框中心与画布同变换。
        if (bc.rotationDeg || bc.mirrorH || bc.mirrorV) {
            const QRectF box(page.left() + bc.xMm * pxPerMm, page.top() + bc.yMm * pxPerMm,
                             qMax(0.1, bc.widthMm) * pxPerMm, qMax(0.1, bc.heightMm) * pxPerMm);
            painter.translate(box.center());
            if (bc.rotationDeg)
                painter.rotate(bc.rotationDeg);
            painter.scale(bc.mirrorH ? -1.0 : 1.0, bc.mirrorV ? -1.0 : 1.0);
            painter.translate(-box.center());
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::black);
        painter.setRenderHint(QPainter::Antialiasing, false);
        for (int i = 0; i < modules.size(); ++i) {
            if (modules.at(i) != QLatin1Char('1'))
                continue;
            painter.drawRect(QRectF(x0 + i * mw, y0, mw, barH));
        }
        painter.setBrush(Qt::NoBrush);

        // 人眼可读行：画布底部那行字符，打印同样要有，位置按画布算出的偏移。
        if (hrtHMm > 0.0) {
            // 文本（原版 cs:1089-1093）：显示起始/终止字符仅对 CODE39 包 *。
            QString text = bc.text;
            if (bc.barcodeShowStartEnd && bc.barcodeFormat == 4 && !text.isEmpty())
                text = QStringLiteral("*") + text + QStringLiteral("*");
            if (!text.isEmpty()) {
                const double emMm = 3.387 * qMax(0.1, bc.barcodeCharSize);
                const double emPx = emMm * pxPerMm;
                // 字符顶部（原版 cs:1103）：框底 − 1.1×字基准(3.175mm×CharSize)。
                const double topMm = haveEx
                                         ? bc.heightMm - 1.1 * 3.175 * qMax(0.1, bc.barcodeCharSize)
                                         : bc.barcodeHeightMm;
                QFont f = paperFont(qMax(1, qRound(haveEx ? emPx : hrtHMm * pxPerMm * 0.8)),
                                    false, false, false);
                f.setFamily(QStringLiteral("DejaVu Sans Mono"));
                painter.setRenderHint(QPainter::TextAntialiasing, true);
                painter.setPen(Qt::black);
                painter.setFont(f);
                if (haveEx && bc.barcodeAlign > 2) {
                    // 分散（原版 cs:1104-1111）：逐字符均分条码宽，每槽居中。
                    const double slotW = bc.modulesMm * pxPerMm / text.size();
                    for (int i = 0; i < text.size(); ++i)
                        painter.drawText(QRectF(x0 + slotW * i, y0 + topMm * pxPerMm,
                                                slotW, emPx * 1.2),
                                         Qt::AlignHCenter | Qt::AlignTop, text.at(i));
                } else {
                    static const Qt::Alignment kAlign[3] = {
                        Qt::AlignLeft, Qt::AlignHCenter, Qt::AlignRight
                    };
                    const Qt::Alignment ha = haveEx
                        ? kAlign[qBound(0, bc.barcodeAlign, 2)]
                        : Qt::AlignLeft;
                    const double xoffMm = haveEx ? 0.0 : bc.barcodeHrtXMm;
                    painter.drawText(QRectF(x0 + xoffMm * pxPerMm, y0 + topMm * pxPerMm,
                                            bc.modulesMm * pxPerMm,
                                            (haveEx ? emPx * 1.2 : hrtHMm * pxPerMm)),
                                     ha | Qt::AlignTop, text);
                }
            }
        }
        painter.restore();
    }

    // 图片对象：按画布上的毫米框等比绘制位图。
    for (const PdfImage &img : images) {
        if (img.image.isNull())
            continue;
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter.drawImage(QRectF(page.left() + img.xMm * pxPerMm,
                                 page.top() + img.yMm * pxPerMm,
                                 img.widthMm * pxPerMm,
                                 img.heightMm * pxPerMm),
                          img.image);
    }
}

bool exportPdfFromPaper(const PaperPreset &paper, const QVector<LabelText> &items,
                        const QVector<LabelText> &barcodes,
                        const QVector<PdfImage> &images,
                        const QString &path, QString *error, int rotationDeg)
{
    PdfPageContent page;
    page.texts = items;
    page.barcodes = barcodes;
    page.images = images;
    return exportPdfPagesFromPaper(paper, {page}, path, error, rotationDeg);
}

bool exportPdfPagesFromPaper(const PaperPreset &paper, const QVector<PdfPageContent> &pages,
                             const QString &path, QString *error, int rotationDeg)
{
    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(path);
    const bool turned = (rotationDeg % 180) != 0;
    const double pageW = turned ? paper.tapeLengthMm : paper.tapeWidthMm;
    const double pageH = turned ? paper.tapeWidthMm : paper.tapeLengthMm;
    // ExactMatch：默认的 FuzzyMatch 会把 25×38 这类尺寸吸附到页面数据库里
    // 某个"差不多"的标准页（实测吸附成 25.75×37.04 mm），标签尺寸必须原样。
    printer.setPageSize(QPageSize(QSizeF(pageW, pageH), QPageSize::Millimeter,
                                   QString(), QPageSize::ExactMatch));
    // 纸面 = 整页：不要 Qt 的默认页边距。
    printer.setFullPage(true);

    QPainter painter;
    if (!painter.begin(&printer)) {
        if (error) *error = QStringLiteral("无法开始 PDF 绘制");
        return false;
    }
    // 毫米 → 版面像素用打印机的真实分辨率，不套任何边距、不缩放。
    const double pxPerMm = printer.resolution() / 25.4;
    for (int i = 0; i < pages.size(); ++i) {
        if (i > 0)
            printer.newPage();
        const PdfPageContent &page = pages.at(i);
        paintLabelToPageRotated(painter, paper, page.texts, page.barcodes, page.images,
                                pxPerMm, rotationDeg);
    }
    painter.end();
    return true;
}

void paintLabelToPageRotated(QPainter &painter, const PaperPreset &paper,
                             const QVector<LabelText> &items,
                             const QVector<LabelText> &barcodes,
                             const QVector<PdfImage> &images,
                             double pxPerMm, int rotationDeg)
{
    const int deg = ((rotationDeg % 360) + 360) % 360;
    if (deg == 0) {
        paintLabelToPage(painter, paper, items, barcodes, images, pxPerMm);
        return;
    }
    const double wPx = paper.tapeWidthMm * pxPerMm;
    const double hPx = paper.tapeLengthMm * pxPerMm;
    painter.save();
    if (deg == 90) {
        // 顺时针：画布 (x,y) → 纸面 (hPx − y, x)，页面变成 hPx 宽 × wPx 高。
        painter.translate(hPx, 0.0);
        painter.rotate(90.0);
    } else if (deg == 270) {
        // 逆时针：画布 (x,y) → 纸面 (y, wPx − x)。
        painter.translate(0.0, wPx);
        painter.rotate(-90.0);
    }
    paintLabelToPage(painter, paper, items, barcodes, images, pxPerMm);
    painter.restore();
}
