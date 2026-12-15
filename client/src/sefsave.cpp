#include "seffile.h"

#include "commandlang.h"
#include "sef_skeletons.h"
#include "sef_templates.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

// .sef 保存（§10.35）。要点（全部来自真实样本取证，勿凭直觉改）：
//   * 页面像素空间 = 「标签长横跨 X × 带宽竖向 Y」，保存是恒等映射 px = mm × 8；
//   * 骨架：导入的工程用 importSef 带回的 root 原样保存；新建的按画布尺寸选
//     Cup cake（38×25）/ MP-2（50×30）内置骨架；
//   * 对象 JSON 整份拷贝真实样本（或导入时的 rawJson）再改数值 —— 原版
//     Newtonsoft 对字段类型挑剔（ShowIndex int、ColumnIndex 数组…），
//     手写最小字段集打不开（生成02f对位框.py 的教训）；
//   * 写 UTF-8 BOM + 单行紧凑 JSON，无结尾换行（与原版文件一致）。

namespace {

constexpr double kDpi = 8.0;            // 顶层 DPI：8 px/mm（原版 Cup cake/MP-2 同值）
constexpr double kSkelToleranceMm = 0.25;

double px(double mm) { return mm * kDpi; }

QJsonObject parseObj(const char *text)
{
    return QJsonDocument::fromJson(QByteArray(text)).object();
}

// System.Drawing.RectangleF 的完整写法（bounds/LastBounds/HandleRect/Cell.Bounds）。
// IsEmpty 按宽定：逐字条目里 \n 的宽是 0，样本里它就是 IsEmpty=true。
void writeRectF(QJsonObject &rect, double x, double y, double w, double h)
{
    QJsonObject location = rect.value(QStringLiteral("Location")).toObject();
    location.insert(QStringLiteral("IsEmpty"), false);
    location.insert(QStringLiteral("X"), x);
    location.insert(QStringLiteral("Y"), y);
    rect.insert(QStringLiteral("Location"), location);
    rect.insert(QStringLiteral("Size"), QStringLiteral("%1, %2").arg(w).arg(h));
    rect.insert(QStringLiteral("X"), x);
    rect.insert(QStringLiteral("Y"), y);
    rect.insert(QStringLiteral("Width"), w);
    rect.insert(QStringLiteral("Height"), h);
    rect.insert(QStringLiteral("Left"), x);
    rect.insert(QStringLiteral("Top"), y);
    rect.insert(QStringLiteral("Right"), x + w);
    rect.insert(QStringLiteral("Bottom"), y + h);
    rect.insert(QStringLiteral("IsEmpty"), w <= 0.0 || h <= 0.0);
}

void writePointF(QJsonObject &point, double x, double y)
{
    point.insert(QStringLiteral("IsEmpty"), false);
    point.insert(QStringLiteral("X"), x);
    point.insert(QStringLiteral("Y"), y);
}

// 剪切框 PathData 重写：路径点在页面 px 空间（bbox≈bounds），DPI 换了要跟着
// bounds 一起缩放——导入时 markPath 已换算成 mm，这里写 mm×kDpi。幂等：8 DPI
// 文件往返数值不变。Points 容器形状（{$type,$values} 包装或裸数组）保持原样，
// Types 原样（点型与 DPI 无关）。
void rewritePathPoints(QJsonObject *pathData, const SymbolPath &path)
{
    if (!pathData || pathData->isEmpty() || !path.isValid())
        return;
    QJsonArray coords;
    for (const QPointF &pt : path.points) {
        QJsonObject p;
        p.insert(QStringLiteral("X"), pt.x() * kDpi);
        p.insert(QStringLiteral("Y"), pt.y() * kDpi);
        coords.append(p);
    }
    const QJsonValue pointsValue = pathData->value(QStringLiteral("Points"));
    if (pointsValue.isObject()) {
        QJsonObject points = pointsValue.toObject();
        points.insert(QStringLiteral("$values"), coords);
        pathData->insert(QStringLiteral("Points"), points);
    } else {
        pathData->insert(QStringLiteral("Points"), coords);
    }
}

// 画布字族 → .sef 字体名：Arial 保留，其余（含默认字体栈）写 Microsoft YaHei，
// 原版打开后 FitFontSize 自己会把字号与排版收敛到位。
QString sefFontName(const QString &family)
{
    if (family.compare(QStringLiteral("Arial"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("Arial");
    return QStringLiteral("Microsoft YaHei");
}

// 对象公共几何（§10.31）：bounds/LastBounds 全套 + Center（中心点）+
// NoRotationBounds 字符串 + 顶层 X/Y；有 PaperAvailableBounds 的顺手按页写掉
//（条码没有这个字段）。pad 来自骨架 ModelJson.Padding（Top/Left/Right/Bottom）。
// 条码旋转（§10.37 反编译定案）：原版 JSON bounds 存的是旋转后的可视包围盒
//（ChangeRotationAngle 改写 Bounds、NoRotationBounds getter 反算未旋转框，
// DrawHelper.cs:78-95 旋转 90/270 交换宽高、0/180 不变）。本工程 boxMm 语义是
// 未旋转框 —— 仅条码按 90/270 同中心对调宽高写 AABB；NoRotationBounds 字符串
// 与 BarcodeOptions 宽高仍写未旋转框（cs:1834-1842 UpdateOptionsByBounds 语义）。
// 文本等其他类型沿用既有约定不动（它们不回写 RotationAngle）。
void setGeometry(QJsonObject &obj, const CanvasItem &item, const QString &pab)
{
    QRectF visualMm = item.boxMm;
    if (item.kind == CanvasKind::Barcode && item.rotationDeg % 180 != 0) {
        const QPointF c = visualMm.center();
        visualMm = QRectF(c.x() - visualMm.height() / 2.0,
                          c.y() - visualMm.width() / 2.0,
                          visualMm.height(), visualMm.width());
    }
    const double x = px(visualMm.left());
    const double y = px(visualMm.top());
    const double w = px(visualMm.width());
    const double h = px(visualMm.height());

    QJsonObject bounds = obj.value(QStringLiteral("bounds")).toObject();
    writeRectF(bounds, x, y, w, h);
    obj.insert(QStringLiteral("bounds"), bounds);

    QJsonObject last = obj.value(QStringLiteral("LastBounds")).toObject();
    writeRectF(last, x, y, w, h);
    obj.insert(QStringLiteral("LastBounds"), last);

    QJsonObject center = obj.value(QStringLiteral("Center")).toObject();
    if (!center.isEmpty()) {
        center.insert(QStringLiteral("IsEmpty"), false);
        center.insert(QStringLiteral("X"), x + w / 2.0);
        center.insert(QStringLiteral("Y"), y + h / 2.0);
        obj.insert(QStringLiteral("Center"), center);
    }

    // NoRotationBounds 字符串 = 未旋转框（原版 NoRotationBounds getter 语义，
    // cs:166-173；旋转条码时与上面的 bounds/AABB 不同）。
    obj.insert(QStringLiteral("NoRotationBounds"),
               QStringLiteral("%1, %2, %3, %4")
                   .arg(px(item.boxMm.left()))
                   .arg(px(item.boxMm.top()))
                   .arg(px(item.boxMm.width()))
                   .arg(px(item.boxMm.height())));
    obj.insert(QStringLiteral("X"), x);
    obj.insert(QStringLiteral("Y"), y);

    if (obj.contains(QStringLiteral("PaperAvailableBounds")) && !pab.isEmpty())
        obj.insert(QStringLiteral("PaperAvailableBounds"), pab);
}

// 逐字 CharacterAttributes（§10.31）：\n 占一条（IsRNChar=true、宽 0）；
// 表格格文本尾带 \u0000 + IsTermChar 条目。原型取对象自己的第一条（保字体），
// 没有才用嵌入模板的。rectPx 是这段文本的框（px）。
void updateTextBody(QJsonObject &obj, const QString &text, const QRectF &rectPx,
                    bool bold, bool italic, bool underline, const QString &family)
{
    const int rows = qMax(1, LabelCanvas::lineCount(text));
    const double pitch = rectPx.height() / rows;        // 行距（样本：Bounds.Height）
    // 行距比 = GDI+ Arial 1.15×96/72（Cup cake 43→66、10kV 326→499.7 两样本一致）；
    // 与字号下拉的移植口径同源（labelcanvas.h kFontSizeLinePitch，§10.43）。
    const double fontSize = pitch / LabelCanvas::kFontSizeLinePitch;   // 自洽值，FitFontSize 会收敛
    const QString fontName = sefFontName(family);

    QFont font(fontName);
    font.setPixelSize(qMax(1, qRound(fontSize)));
    font.setBold(bold);
    font.setItalic(italic);
    font.setUnderline(underline);
    const QFontMetricsF metrics(font);

    static const QJsonObject kTemplateProto =
        parseObj(SefEmbed::kTemplateDrawText)
            .value(QStringLiteral("CharacterAttributes")).toObject()
            .value(QStringLiteral("$values")).toArray().at(0).toObject();

    QJsonObject charAttr = obj.value(QStringLiteral("CharacterAttributes")).toObject();
    QJsonArray oldValues = charAttr.value(QStringLiteral("$values")).toArray();
    const QJsonObject proto =
        oldValues.isEmpty() ? kTemplateProto : oldValues.at(0).toObject();

    QJsonArray values;
    int index = 0;
    int row = 0;
    double penX = rectPx.left();
    for (int i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        const bool isRN = ch == QLatin1Char('\n');
        const bool isTerm = ch == QChar(0);
        const double advance = (isRN || isTerm) ? 0.0 : metrics.horizontalAdvance(ch);

        QJsonObject entry = proto;
        entry.insert(QStringLiteral("Content"), QString(ch));
        entry.insert(QStringLiteral("Index"), index);
        entry.insert(QStringLiteral("IsAutoRNChar"), false);
        entry.insert(QStringLiteral("Row"), row);

        QJsonObject format = entry.value(QStringLiteral("FontFormat")).toObject();
        if (!format.isEmpty()) {
            format.insert(QStringLiteral("FontSize"), fontSize);
            format.insert(QStringLiteral("FontName"), fontName);
            QJsonObject fam = format.value(QStringLiteral("FontFamily")).toObject();
            fam.insert(QStringLiteral("Name"), fontName);
            format.insert(QStringLiteral("FontFamily"), fam);
            format.insert(QStringLiteral("Italic"), italic);
            format.insert(QStringLiteral("Bold"), bold);
            format.insert(QStringLiteral("Underline"), underline);
            entry.insert(QStringLiteral("FontFormat"), format);
        }
        entry.insert(QStringLiteral("FontColor"), QStringLiteral("Black"));
        entry.insert(QStringLiteral("CharSize"),
                     QStringLiteral("%1, %2").arg(advance).arg(pitch));
        entry.insert(QStringLiteral("MarginRight"), 0);
        entry.insert(QStringLiteral("MarginTop"), 0);
        QJsonObject entryBounds = entry.value(QStringLiteral("Bounds")).toObject();
        writeRectF(entryBounds, penX, rectPx.top() + row * pitch, advance, pitch);
        entry.insert(QStringLiteral("Bounds"), entryBounds);
        entry.insert(QStringLiteral("IsTermChar"), isTerm);
        entry.insert(QStringLiteral("IsRNChar"), isRN);
        values.append(entry);

        ++index;
        if (isRN) {
            ++row;
            penX = rectPx.left();
        } else {
            penX += advance;
        }
    }
    charAttr.insert(QStringLiteral("$values"), values);
    obj.insert(QStringLiteral("CharacterAttributes"), charAttr);

    obj.insert(QStringLiteral("Text"), text);
    obj.insert(QStringLiteral("_charRowCount"), rows);
    // 框字段落到这段文本自己的矩形：顶层文本随后 setGeometry 会写同值；
    // 表格格文本只有这里写 —— 导入侧把「格文本 bounds 的并集」当表格框，
    // 留着模板样本的 bounds 会把表格框撑到样本那么大。
    QJsonObject bounds = obj.value(QStringLiteral("bounds")).toObject();
    writeRectF(bounds, rectPx.left(), rectPx.top(), rectPx.width(), rectPx.height());
    obj.insert(QStringLiteral("bounds"), bounds);
    obj.insert(QStringLiteral("X"), rectPx.left());
    obj.insert(QStringLiteral("Y"), rectPx.top());
    obj.insert(QStringLiteral("NoRotationBounds"),
               QStringLiteral("%1, %2, %3, %4")
                   .arg(rectPx.left()).arg(rectPx.top())
                   .arg(rectPx.width()).arg(rectPx.height()));
    obj.insert(QStringLiteral("FitFontSize"), true);
    obj.insert(QStringLiteral("Dirty"), true);
    obj.insert(QStringLiteral("Selected"), false);
    obj.insert(QStringLiteral("InEdit"), false);
    QJsonObject blink = obj.value(QStringLiteral("BlinkCursorPos")).toObject();
    if (!blink.isEmpty()) {
        blink.insert(QStringLiteral("CharIndex"), text.size());
        obj.insert(QStringLiteral("BlinkCursorPos"), blink);
    }
    // 顶层 FontFormat / CurrentFontFormat 跟着字面走（新输入的字用它）。
    for (const QLatin1String key : { QLatin1String("FontFormat"),
                                     QLatin1String("CurrentFontFormat") }) {
        QJsonObject format = obj.value(key).toObject();
        if (format.isEmpty())
            continue;
        format.insert(QStringLiteral("FontSize"), fontSize);
        format.insert(QStringLiteral("FontName"), fontName);
        QJsonObject fam = format.value(QStringLiteral("FontFamily")).toObject();
        fam.insert(QStringLiteral("Name"), fontName);
        format.insert(QStringLiteral("FontFamily"), fam);
        format.insert(QStringLiteral("Italic"), italic);
        format.insert(QStringLiteral("Bold"), bold);
        format.insert(QStringLiteral("Underline"), underline);
        obj.insert(key, format);
    }
}

void updateBarCode(QJsonObject &obj, const CanvasItem &item)
{
    obj.insert(QStringLiteral("Content"), item.text);
    obj.insert(QStringLiteral("OldContent"), item.text);
    // 码制跟着对象走（原版是 ZXing 枚举值：16 = CODE_128、4 = CODE_39，样本是 int）。
    obj.insert(QStringLiteral("BarcodeFormat"), item.barcodeFormat);
    // 「设置」页字段（§10.37；键名 = 反编译 DrawBarCode.cs 86-109 的 PascalCase
    // 属性名，与样本模板 kTemplateDrawBarCode 一致）：Excursion 原版按 96dpi 像素
    // 参与渲染（cs:1074 乘 DPIX/96），mm → px96 回写；RotationAngle 枚举值是度数
    //（DrawObject.cs:164 / RotationAngle.cs）。
    obj.insert(QStringLiteral("Align"), item.barcodeAlign);
    obj.insert(QStringLiteral("CharSize"), item.barcodeCharSize);
    obj.insert(QStringLiteral("Excursion"), item.barcodeExcursionMm * 96.0 / 25.4);
    obj.insert(QStringLiteral("ShowStartEndChars"), item.barcodeShowStartEndChars);
    obj.insert(QStringLiteral("RotationAngle"), item.rotationDeg);
    // BarcodeOptions 与 Hints 里的宽高同步成未旋转框（原版 UpdateOptionsByBounds
    // cs:1834-1842：Width/Height = NoRotationBounds，即未旋转框）；PureBarcode 与
    // Hints.PURE_BARCODE 成对同步（样本两处一致）。
    const double w = px(item.boxMm.width());
    const double h = px(item.boxMm.height());
    QJsonObject options = obj.value(QStringLiteral("BarcodeOptions")).toObject();
    if (!options.isEmpty()) {
        options.insert(QStringLiteral("Width"), w);
        options.insert(QStringLiteral("Height"), h);
        options.insert(QStringLiteral("PureBarcode"), item.barcodePureBarcode);
        QJsonObject hints = options.value(QStringLiteral("Hints")).toObject();
        if (!hints.isEmpty()) {
            hints.insert(QStringLiteral("WIDTH"), w);
            hints.insert(QStringLiteral("HEIGHT"), h);
            hints.insert(QStringLiteral("PURE_BARCODE"), item.barcodePureBarcode);
            options.insert(QStringLiteral("Hints"), hints);
        }
        obj.insert(QStringLiteral("BarcodeOptions"), options);
    }
}

void updateLine(QJsonObject &obj, const CanvasItem &item)
{
    const double x = px(item.boxMm.left());
    const double y = px(item.boxMm.top());
    const double w = px(item.boxMm.width());
    const double h = px(item.boxMm.height());
    // antiDiagonal=false：左上 → 右下；true：左下 → 右上（由拖动方向决定）。
    const QPointF start = item.antiDiagonal ? QPointF(x, y + h) : QPointF(x, y);
    const QPointF end = item.antiDiagonal ? QPointF(x + w, y) : QPointF(x + w, y + h);
    QJsonObject startPoint = obj.value(QStringLiteral("StartPoint")).toObject();
    writePointF(startPoint, start.x(), start.y());
    obj.insert(QStringLiteral("StartPoint"), startPoint);
    QJsonObject endPoint = obj.value(QStringLiteral("EndPoint")).toObject();
    writePointF(endPoint, end.x(), end.y());
    obj.insert(QStringLiteral("EndPoint"), endPoint);
    obj.insert(QStringLiteral("PenWidth"), px(item.strokeMm));
    obj.insert(QStringLiteral("TipText"),
               QStringLiteral("Line Start @ %1-%2, End @ %3-%4")
                   .arg(qRound(start.x())).arg(qRound(start.y()))
                   .arg(qRound(end.x())).arg(qRound(end.y())));
}

void updateRectangle(QJsonObject &obj, const CanvasItem &item)
{
    obj.insert(QStringLiteral("PenWidth"), px(item.strokeMm));
    // 只描边不填色（生成02f对位框.py 同款：FillPattern=0、LineColor=Black）。
    QJsonObject fill = obj.value(QStringLiteral("FillFormat")).toObject();
    if (!fill.isEmpty()) {
        fill.insert(QStringLiteral("FillPattern"), 0);
        fill.insert(QStringLiteral("LineWeight"), px(item.strokeMm));
        obj.insert(QStringLiteral("FillFormat"), fill);
    }
    QJsonObject color = obj.value(QStringLiteral("ColorFormat")).toObject();
    if (!color.isEmpty()) {
        color.insert(QStringLiteral("LineColor"), QStringLiteral("Black"));
        obj.insert(QStringLiteral("ColorFormat"), color);
    }
}

void updateImage(QJsonObject &obj, const CanvasItem &item, QStringList *warnings)
{
    if (item.image.isNull()) {
        *warnings << QStringLiteral("图片（没有位图）");
        return;
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    item.image.save(&buffer, "PNG");
    obj.insert(QStringLiteral("FileData"), QString::fromLatin1(png.toBase64()));
}

// 原生装饰框：SudokuType = "SudokuData" + frames.json 名字（Easy2 →
// "SudokuDataEasy2"）；部件就是 frames.json 的 p/t（0..4 图块单位、Types base64），
// 与样本 DrawDecorativeFrame 逐字段同构。导入的框走 rawJson 保真，不进这里。
void updateDecorativeFrame(QJsonObject &obj, const CanvasItem &item, QStringList *warnings)
{
    const FrameMotif &motif = item.frame;
    if (motif.parts.isEmpty())
        return;
    if (motif.symbolTile) {
        *warnings << QStringLiteral("装饰框（符号花边 %1）").arg(motif.name);
        return;
    }
    obj.insert(QStringLiteral("SudokuType"), QStringLiteral("SudokuData") + motif.name);
    obj.insert(QStringLiteral("IsSudokuMode"), true);
    QJsonArray parts;
    for (const SymbolPath &part : motif.parts) {
        QJsonArray points;
        for (const QPointF &p : part.points) {
            QJsonObject point;
            point.insert(QStringLiteral("$type"),
                         QStringLiteral("System.Drawing.PointF, System.Drawing"));
            point.insert(QStringLiteral("IsEmpty"), p.x() == 0.0 && p.y() == 0.0);
            point.insert(QStringLiteral("X"), p.x());
            point.insert(QStringLiteral("Y"), p.y());
            points.append(point);
        }
        QJsonObject pointsObj;
        pointsObj.insert(QStringLiteral("$type"),
                         QStringLiteral("System.Drawing.PointF[], System.Drawing"));
        pointsObj.insert(QStringLiteral("$values"), points);
        QByteArray types;
        for (int t : part.types)
            types.append(char(quint8(t)));
        QJsonObject typesObj;
        typesObj.insert(QStringLiteral("$type"), QStringLiteral("System.Byte[], mscorlib"));
        typesObj.insert(QStringLiteral("$value"), QString::fromLatin1(types.toBase64()));
        QJsonObject partObj;
        partObj.insert(QStringLiteral("$type"),
                       QStringLiteral("System.Drawing.Drawing2D.PathData, System.Drawing"));
        partObj.insert(QStringLiteral("Points"), pointsObj);
        partObj.insert(QStringLiteral("Types"), typesObj);
        parts.append(partObj);
    }
    QJsonObject datas = obj.value(QStringLiteral("SudokuPathDatas")).toObject();
    datas.insert(QStringLiteral("$values"), parts);
    obj.insert(QStringLiteral("SudokuPathDatas"), datas);
}

// 表格线：StartPoint/EndPoint + HandleRect（线位 ±2px、厚 4px，样本口径）。
QJsonObject makeTableLine(const QJsonObject &proto, bool horizontal, double at,
                          double from, double to)
{
    QJsonObject line = proto;
    line.insert(QStringLiteral("IsHorizontal"), horizontal);
    QJsonObject startPoint = line.value(QStringLiteral("StartPoint")).toObject();
    writePointF(startPoint, horizontal ? from : at, horizontal ? at : from);
    line.insert(QStringLiteral("StartPoint"), startPoint);
    QJsonObject endPoint = line.value(QStringLiteral("EndPoint")).toObject();
    writePointF(endPoint, horizontal ? to : at, horizontal ? at : to);
    line.insert(QStringLiteral("EndPoint"), endPoint);
    QJsonObject handle = line.value(QStringLiteral("HandleRect")).toObject();
    if (horizontal)
        writeRectF(handle, from, at - 2.0, to - from, 4.0);
    else
        writeRectF(handle, at - 2.0, from, 4.0, to - from);
    line.insert(QStringLiteral("HandleRect"), handle);
    return line;
}

void updateTable(QJsonObject &obj, const CanvasItem &item)
{
    const double x = px(item.boxMm.left());
    const double y = px(item.boxMm.top());
    const double w = px(item.boxMm.width());
    const double h = px(item.boxMm.height());
    // 逐行/逐列行高列宽：分数（空 = 均分）累计成边界，格 Bounds、合并区矩形、
    // TableLines* 三处线位全按它写（原版口径：线位即行高列宽的真身，22/22
    // 样本内部线全保留）。
    const QVector<double> xs = tableAxisBoundsMm(item.colFracs, qMax(1, item.cols), x, w);
    const QVector<double> ys = tableAxisBoundsMm(item.rowFracs, qMax(1, item.rows), y, h);

    obj.insert(QStringLiteral("RowNum"), item.rows);
    obj.insert(QStringLiteral("ColumnNum"), item.cols);
    obj.insert(QStringLiteral("PenWidth"), px(item.strokeMm));

    static const QJsonObject kTemplateTable = parseObj(SefEmbed::kTemplateDrawTable);

    // 格原型：对象自己的第一格（保字体等原样字段），没有才用嵌入模板。
    QJsonObject protoCell;
    const QJsonObject oldCells = obj.value(QStringLiteral("Cells")).toObject();
    for (auto it = oldCells.begin(); it != oldCells.end(); ++it) {
        if (!it.key().startsWith(QLatin1Char('$'))) {
            protoCell = it.value().toObject();
            break;
        }
    }
    if (protoCell.isEmpty())
        protoCell = kTemplateTable.value(QStringLiteral("Cells"))
                        .toObject().value(QStringLiteral("0-0")).toObject();

    // Cells = 全格（"行-列" 键）；DrawTexts.$values = 只收非空格（MP-1 5×3 口径）。
    QJsonObject cells;
    QJsonArray drawTexts;
    for (int r = 0; r < item.rows; ++r) {
        for (int c = 0; c < item.cols; ++c) {
            const QString key = QStringLiteral("%1-%2").arg(r).arg(c);
            const QRectF cellRect(xs.at(c), ys.at(r),
                                  xs.at(c + 1) - xs.at(c), ys.at(r + 1) - ys.at(r));
            QJsonObject cell = protoCell;
            cell.insert(QStringLiteral("Key"), key);
            cell.insert(QStringLiteral("RowIndex"), r);
            cell.insert(QStringLiteral("ColumnIndex"), c);
            // §10.42：区内格（含锚格）IsMerged=true + 区 Uuid；未合并格键在、
            // 值空串（A4-7-4 实证：0-0 IsMerged=false MergedCellUuid=''）。
            QString mergedUuid;
            for (const CanvasItem::TableMerge &merge : item.merges) {
                if (merge.span.contains(c, r)) {
                    mergedUuid = merge.uuid;
                    break;
                }
            }
            cell.insert(QStringLiteral("IsMerged"), !mergedUuid.isEmpty());
            cell.insert(QStringLiteral("MergedCellUuid"), mergedUuid);
            cell.insert(QStringLiteral("Selected"), false);
            QJsonObject cellBounds = cell.value(QStringLiteral("Bounds")).toObject();
            writeRectF(cellBounds, cellRect.left(), cellRect.top(),
                       cellRect.width(), cellRect.height());
            cell.insert(QStringLiteral("Bounds"), cellBounds);

            const QString text = item.cellText(r, c);
            // 格文本尾带 \u0000（IsTermChar 条目）——空格就只有这一条（样本口径）。
            QJsonObject cellText = cell.value(QStringLiteral("DrawText")).toObject();
            if (cellText.isEmpty())
                cellText = protoCell.value(QStringLiteral("DrawText")).toObject();
            updateTextBody(cellText, text + QChar(0), cellRect,
                           item.bold, item.italic, item.underline, item.family);
            cell.insert(QStringLiteral("DrawText"), cellText);
            cells.insert(key, cell);
            if (!text.isEmpty())
                drawTexts.append(cellText);
        }
    }
    obj.insert(QStringLiteral("Cells"), cells);
    QJsonObject texts = obj.value(QStringLiteral("DrawTexts")).toObject();
    texts.insert(QStringLiteral("$values"), drawTexts);
    obj.insert(QStringLiteral("DrawTexts"), texts);

    // §10.42 合并区写回（A4-7-4 实证口径）：MergedCells = List<MergedCell>，
    // 每区 $type/Bounds(区矩形)/Cells(区内格完整 TableCell 拷自上面的 Cells)/
    // DrawText(锚文本+\0 贴区矩形重建)/Uuid/Selected=false。所有 DrawTable 都带
    // MergedCells 键（1248 模板扫描 0 反例），无合并时 $values 空也照写。区内部线
    // 照写全内部网格（22/22 在野样本），渲染端才按区跳过内部线段。
    QJsonObject mergedWrapper = obj.value(QStringLiteral("MergedCells")).toObject();
    if (!mergedWrapper.contains(QStringLiteral("$type")))
        mergedWrapper.insert(
            QStringLiteral("$type"),
            QStringLiteral("System.Collections.Generic.List`1[[Supvan.LibCore.DrawObjects.MergedCell, Supvan.LibCore]], mscorlib"));
    QJsonArray mergedValues;
    for (const CanvasItem::TableMerge &merge : item.merges) {
        const QRect &span = merge.span;
        const QRectF regionRect(xs.at(span.x()), ys.at(span.y()),
                                xs.at(span.x() + span.width()) - xs.at(span.x()),
                                ys.at(span.y() + span.height()) - ys.at(span.y()));
        QJsonObject merged;
        merged.insert(QStringLiteral("$type"),
                      QStringLiteral("Supvan.LibCore.DrawObjects.MergedCell, Supvan.LibCore"));
        // Cells = 区内格的完整 TableCell（原样拷自上面的 Cells，含残文）。
        QJsonArray regionCells;
        QJsonObject anchorCell;
        for (int r = span.y(); r < span.y() + span.height(); ++r) {
            for (int c = span.x(); c < span.x() + span.width(); ++c) {
                const QString cellKey = QStringLiteral("%1-%2").arg(r).arg(c);
                const QJsonObject regionCell = cells.value(cellKey).toObject();
                if (regionCell.isEmpty())
                    continue;
                regionCells.append(regionCell);
                if (r == span.y() && c == span.x())
                    anchorCell = regionCell;
            }
        }
        // Bounds 以锚格 Bounds 为底（$type/Location 原结构随拷）再写区矩形 ——
        // writeRectF 起手空对象写不出 $type（A4-7-4 原版 Bounds 带全套派生字段）。
        QJsonObject mergedBounds = anchorCell.value(QStringLiteral("Bounds")).toObject();
        if (mergedBounds.isEmpty())
            mergedBounds = merged.value(QStringLiteral("Bounds")).toObject();
        writeRectF(mergedBounds, regionRect.left(), regionRect.top(),
                   regionRect.width(), regionRect.height());
        merged.insert(QStringLiteral("Bounds"), mergedBounds);
        QJsonObject regionCellsWrapper;
        regionCellsWrapper.insert(
            QStringLiteral("$type"),
            QStringLiteral("System.Collections.Generic.List`1[[Supvan.LibCore.DrawObjects.TableCell, Supvan.LibCore]], mscorlib"));
        regionCellsWrapper.insert(QStringLiteral("$values"), regionCells);
        merged.insert(QStringLiteral("Cells"), regionCellsWrapper);
        // DrawText = 锚格 DrawText 拷贝后按区矩形重建（区域文本 == 锚格文本+\0，
        // A4-7-4 实证：'主干2分支\r001号\x00' == 锚格 1-0；原版 bounds(小写) =
        // 区矩形，updateTextBody 写的就是它）。
        QJsonObject anchorDrawText = anchorCell.value(QStringLiteral("DrawText")).toObject();
        updateTextBody(anchorDrawText,
                       item.cellText(span.y(), span.x()) + QChar(0),
                       regionRect, item.bold, item.italic, item.underline, item.family);
        merged.insert(QStringLiteral("DrawText"), anchorDrawText);
        merged.insert(QStringLiteral("Uuid"), merge.uuid);
        merged.insert(QStringLiteral("Selected"), false);
        mergedValues.append(merged);
    }
    mergedWrapper.insert(QStringLiteral("$values"), mergedValues);
    obj.insert(QStringLiteral("MergedCells"), mergedWrapper);

    // 表格线只写内部线：水平 rows-1 条 + 垂直 cols-1 条（TableLines = 两者合计）。
    QJsonObject protoLine;
    {
        const QJsonArray oldLines =
            obj.value(QStringLiteral("TableLines")).toObject()
                .value(QStringLiteral("$values")).toArray();
        if (!oldLines.isEmpty())
            protoLine = oldLines.at(0).toObject();
        if (protoLine.isEmpty()) {
            const QJsonArray templateLines =
                kTemplateTable.value(QStringLiteral("TableLines")).toObject()
                    .value(QStringLiteral("$values")).toArray();
            if (!templateLines.isEmpty())
                protoLine = templateLines.at(0).toObject();
        }
    }
    QJsonArray horizontal;
    QJsonArray vertical;
    QJsonArray all;
    if (!protoLine.isEmpty()) {
        for (int r = 1; r < item.rows; ++r) {
            const QJsonObject line = makeTableLine(protoLine, true, ys.at(r), x, x + w);
            horizontal.append(line);
            all.append(line);
        }
        for (int c = 1; c < item.cols; ++c) {
            const QJsonObject line = makeTableLine(protoLine, false, xs.at(c), y, y + h);
            vertical.append(line);
            all.append(line);
        }
    }
    QJsonObject hObj = obj.value(QStringLiteral("TableLinesHorizontal")).toObject();
    hObj.insert(QStringLiteral("$values"), horizontal);
    obj.insert(QStringLiteral("TableLinesHorizontal"), hObj);
    QJsonObject vObj = obj.value(QStringLiteral("TableLinesVertical")).toObject();
    vObj.insert(QStringLiteral("$values"), vertical);
    obj.insert(QStringLiteral("TableLinesVertical"), vObj);
    QJsonObject allObj = obj.value(QStringLiteral("TableLines")).toObject();
    allObj.insert(QStringLiteral("$values"), all);
    obj.insert(QStringLiteral("TableLines"), allObj);
}

// §10.40 序号对象正文（无实样 —— JSON 从 DrawText 模板起步补 SN 字段）。字段名
// 按反编译 DrawSerialNumber 属性全表（get_/set_ 原文）：StartValue / EndValue /
// Interval / PrefixContent / SuffixContent / Values / Title / SNStyle / SNIndex；
// SNCount/SNText 是 get-only 计算属性，不写。Text = SNText(SNIndex)（= 原版
// BuildText 输出口径，Length==1 的白条提示行也照原版带上）。Values 是
// List<string>，照样本里 List`1 的序列化样式写 $type + $values（CharacterAttributes
// 同款）。Title 写「序号」：DrawText 样本 Title=「文本」（get-only 展示名同款；
// DrawSerialNumber 的 Title 串原文不可读，属推断）。FitFontSize 布尔 true 已随
// 模板带上（DrawText.json 实证是 true 不是 1）。
void updateSerialBody(QJsonObject &obj, const CanvasItem &item)
{
    updateTextBody(obj, LabelCanvas::serialNumberText(item, item.snIndex),
                   QRectF(px(item.boxMm.left()), px(item.boxMm.top()),
                          px(item.boxMm.width()), px(item.boxMm.height())),
                   item.bold, item.italic, item.underline, item.family);
    obj.insert(QStringLiteral("StartValue"), item.snStart);
    obj.insert(QStringLiteral("EndValue"), item.snEnd);
    obj.insert(QStringLiteral("Interval"), item.snInterval);
    obj.insert(QStringLiteral("PrefixContent"), item.snPrefix);
    obj.insert(QStringLiteral("SuffixContent"), item.snSuffix);
    obj.insert(QStringLiteral("SNStyle"), item.snStyle);
    obj.insert(QStringLiteral("SNIndex"), item.snIndex);
    obj.insert(QStringLiteral("Title"), QStringLiteral("序号"));
    QJsonObject values;
    values.insert(QStringLiteral("$type"),
                  QStringLiteral("System.Collections.Generic.List`1[[System.String, mscorlib]], mscorlib"));
    QJsonArray valueArray;
    for (const QString &value : item.snValues)
        valueArray.append(value);
    values.insert(QStringLiteral("$values"), valueArray);
    obj.insert(QStringLiteral("Values"), values);
}

const char *classNameFor(CanvasKind kind)
{
    switch (kind) {
    case CanvasKind::Text: return "Supvan.LibCore.DrawObjects.DrawText";
    case CanvasKind::Barcode: return "Supvan.LibCore.DrawObjects.DrawBarCode";
    case CanvasKind::Image: return "Supvan.LibCore.DrawObjects.DrawImage";
    case CanvasKind::Line: return "Supvan.LibCore.DrawObjects.DrawLine";
    case CanvasKind::Rect: return "Supvan.LibCore.DrawObjects.DrawRectangle";
    case CanvasKind::Table: return "Supvan.LibCore.DrawObjects.DrawTable";
    case CanvasKind::Frame: return "Supvan.LibCore.DrawObjects.DrawDecorativeFrame";
    case CanvasKind::Symbol: break;
    // B3：原版日期时间对象的类名未取证，按普通文本降级保存。
    case CanvasKind::DateTime: return "Supvan.LibCore.DrawObjects.DrawText";
    // §10.40：序号/标识类名按反编译成员表原文（Supvan.LibCore.DrawObjects）。
    // 标识只有导入的原版 JSON 能保存（新建的在 saveSef 里提前跳过），这个名字
    // 实际不会被用到，留着与 rawClassName 对表。
    case CanvasKind::Serial: return "Supvan.LibCore.DrawObjects.DrawSerialNumber";
    case CanvasKind::Mark: return "Supvan.LibCore.DrawObjects.DrawTagMark";
    // 形状 5 种（2026-12-04）：类名按反编译 DrawObjects 成员表原文（_shape_il）。
    case CanvasKind::RoundRect: return "Supvan.LibCore.DrawObjects.DrawRoundRectangle";
    case CanvasKind::Ellipse: return "Supvan.LibCore.DrawObjects.DrawEllipse";
    case CanvasKind::FillPie: return "Supvan.LibCore.DrawObjects.DrawFillPie";
    case CanvasKind::Triangle: return "Supvan.LibCore.DrawObjects.DrawTriangle";
    case CanvasKind::Arrow: return "Supvan.LibCore.DrawObjects.DrawArrow";
    // 排列文本（2026-12-04）：类名按反编译原文（DrawArrangeText : DrawRectangle）。
    case CanvasKind::ArrangeText: return "Supvan.LibCore.DrawObjects.DrawArrangeText";
    // 线缆标签（2026-12-06）：类名按反编译原文（DrawCableFolded/Wrap/FacePlate/
    // Panel : DrawCable）。新建对象无实样 JSON → saveSef 警告跳过，同排列文本口径。
    case CanvasKind::Cable: return "Supvan.LibCore.DrawObjects.DrawCableFolded";
    // §10.42：三类原版专有对象（剪切框/电力电信标识/字符符号）走 rawJson 保真，
    // 类名用 rawClassName，这里不会被用到。
    case CanvasKind::Raw: break;
    }
    return "";
}

QJsonObject templateFor(CanvasKind kind)
{
    switch (kind) {
    case CanvasKind::Text: { static const QJsonObject o = parseObj(SefEmbed::kTemplateDrawText); return o; }
    case CanvasKind::Barcode: { static const QJsonObject o = parseObj(SefEmbed::kTemplateDrawBarCode); return o; }
    case CanvasKind::Image: { static const QJsonObject o = parseObj(SefEmbed::kTemplateDrawImage); return o; }
    case CanvasKind::Line: { static const QJsonObject o = parseObj(SefEmbed::kTemplateDrawLine); return o; }
    case CanvasKind::Rect: { static const QJsonObject o = parseObj(SefEmbed::kTemplateDrawRectangle); return o; }
    case CanvasKind::Table: { static const QJsonObject o = parseObj(SefEmbed::kTemplateDrawTable); return o; }
    case CanvasKind::Frame: { static const QJsonObject o = parseObj(SefEmbed::kTemplateDrawDecorativeFrame); return o; }
    case CanvasKind::Symbol: break;
    // B3：日期时间对象降级成 DrawText 模板（正文由 switch 里按格式串写）。
    case CanvasKind::DateTime: { static const QJsonObject o = parseObj(SefEmbed::kTemplateDrawText); return o; }
    // §10.40：序号对象没有实样（_sef_samples 无 DrawSerialNumber.json），从
    // DrawText 模板起步（Text/CharacterAttributes/FitFontSize=true 都在里面），
    // SN 字段与 $type 由 saveSef 的 case 里补写。
    case CanvasKind::Serial: { static const QJsonObject o = parseObj(SefEmbed::kTemplateDrawText); return o; }
    // §10.40：标识对象 PathData 无实样模板 —— 新建的没法起步，saveSef 提前跳过。
    case CanvasKind::Mark: break;
    // §10.42：三类原版专有对象（剪切框/电力电信标识/字符符号）无模板 ——
    // rawJson 保真保存，新建无入口。
    case CanvasKind::Raw: break;
    // 形状 5 种（2026-12-04）：_sef_samples 无这五类实样 → 无模板，新建对象
    // 在 saveSef 主循环被 obj.isEmpty() 拦下（「没有样本」警告跳过），文档已注明。
    case CanvasKind::RoundRect: break;
    case CanvasKind::Ellipse: break;
    case CanvasKind::FillPie: break;
    case CanvasKind::Triangle: break;
    case CanvasKind::Arrow: break;
    // 排列文本（2026-12-04）：_sef_samples 无 DrawArrangeText 实样 → 无模板，
    // 新建对象在 saveSef 主循环提前跳过（同 Mark 口径），文档已注明。
    case CanvasKind::ArrangeText: break;
    // 线缆标签（2026-12-06）：_sef_samples 无 DrawCable* 实样 → 无模板，同上。
    case CanvasKind::Cable: break;
    }
    return QJsonObject();
}

// 骨架 ModelJson.Padding（嵌套 JSON 字符串里的对象）→ PaperAvailableBounds 字符串。
QString paperAvailableBounds(const QJsonObject &root, double pageWmm, double pageHmm)
{
    double padTop = 1.0;
    double padLeft = 1.0;
    double padRight = 1.0;
    double padBottom = 1.0;
    const QString modelJson =
        root.value(QStringLiteral("PageModel")).toObject()
            .value(QStringLiteral("ModelJson")).toString();
    if (!modelJson.isEmpty()) {
        const QJsonObject padding =
            QJsonDocument::fromJson(modelJson.toUtf8()).object()
                .value(QStringLiteral("Padding")).toObject();
        padTop = padding.value(QStringLiteral("Top")).toDouble(1.0);
        padLeft = padding.value(QStringLiteral("Left")).toDouble(1.0);
        padRight = padding.value(QStringLiteral("Right")).toDouble(1.0);
        padBottom = padding.value(QStringLiteral("Bottom")).toDouble(1.0);
    }
    return QStringLiteral("%1, %2, %3, %4")
        .arg(px(padLeft)).arg(px(padTop))
        .arg(px(pageWmm - padLeft - padRight)).arg(px(pageHmm - padTop - padBottom));
}

} // namespace

SefSkeletonPick pickSefSkeleton(double pageWidthMm, double pageHeightMm)
{
    SefSkeletonPick pick;
    struct Candidate { double w; double h; const char *name; const char *json; };
    const Candidate candidates[] = {
        { 38.0, 25.0, "Cup cake", SefEmbed::kSkeletonCupCake },
        { 50.0, 30.0, "MP-2", SefEmbed::kSkeletonMp2 },
    };
    for (const Candidate &c : candidates) {
        if (qAbs(pageWidthMm - c.w) <= kSkelToleranceMm &&
            qAbs(pageHeightMm - c.h) <= kSkelToleranceMm) {
            pick.ok = true;
            pick.name = QString::fromLatin1(c.name);
            pick.root = parseObj(c.json);
            return pick;
        }
    }
    for (const Candidate &c : candidates) {
        if (qAbs(pageHeightMm - c.w) <= kSkelToleranceMm &&
            qAbs(pageWidthMm - c.h) <= kSkelToleranceMm) {
            // 坐标朝向已定案：不做转置，让用户先切纸张方向（§10.34）。
            pick.error = QStringLiteral("页面 %1×%2 mm 是 %3 骨架的横竖对调；"
                                        "请先按「纸张横向/纵向」切到 %4×%5，再保存。")
                             .arg(pageWidthMm, 0, 'g', 5).arg(pageHeightMm, 0, 'g', 5)
                             .arg(QString::fromLatin1(c.name))
                             .arg(c.w).arg(c.h);
            return pick;
        }
    }
    pick.error = QStringLiteral("页面 %1×%2 mm 没有对应的 .sef 骨架（当前支持 38×25、50×30）。")
                     .arg(pageWidthMm, 0, 'g', 5).arg(pageHeightMm, 0, 'g', 5);
    return pick;
}

SefSaveResult saveSef(const QString &path, const QJsonObject &rootTemplate,
                      const QVector<CanvasItem> &items, double pageWidthMm, double pageHeightMm)
{
    SefSaveResult result;
    QJsonObject root = rootTemplate;
    if (root.isEmpty()) {
        result.error = QStringLiteral("骨架为空，无法保存");
        return result;
    }
    QJsonArray pages = root.value(QStringLiteral("Pages")).toArray();
    if (pages.isEmpty()) {
        result.error = QStringLiteral("骨架里没有页面，无法保存");
        return result;
    }
    QJsonObject page = pages.at(0).toObject();
    // 页面字段照原版（§10.31 规则②）：PageLength = 画布宽、PageWidth = 0，
    // 其余（Name/ShowIndex/ColumnIndex/PageModel…）骨架里已是原版原样。
    page.insert(QStringLiteral("PageLength"), pageWidthMm);
    page.insert(QStringLiteral("PageWidth"), 0);
    page.insert(QStringLiteral("IsEmpty"), false);

    const QString pab = paperAvailableBounds(root, pageWidthMm, pageHeightMm);
    QJsonArray outItems;
    int nextId = 1;
    int nextZ = 1;
    for (const CanvasItem &item : items) {
        if (item.kind == CanvasKind::Symbol) {
            // DrawSymbol 的 Kata 字体 CharStr 未取证，跳过并在结果里说明。
            result.warnings << QStringLiteral("符号对象（未支持保存）");
            continue;
        }
        if (item.kind == CanvasKind::Mark && item.rawJson.isEmpty()) {
            // §10.40：DrawTagMark 没有实样（PathData/GraphicsPath 序列化未取证），
            // 新建的标识没法从模板起步；导入的原版对象走 rawJson 保真保存。
            result.warnings << QStringLiteral("标识对象（没有样本，未保存）");
            continue;
        }
        if (item.kind == CanvasKind::Raw && item.rawJson.isEmpty()) {
            // §10.42：剪切框/电力电信标识/字符符号只有导入的 rawJson 能保真保存
            //（PathData/字形序列化未取证，新建无入口）；没有 rawJson 没法起步，
            // 同 Mark 口径跳过并说明。
            result.warnings << QStringLiteral("原版专有对象（没有原始 JSON，未保存）");
            continue;
        }
        if (item.kind == CanvasKind::ArrangeText && item.rawJson.isEmpty()) {
            // 排列文本（2026-12-04）：DrawArrangeText 无实样模板（PathData 字形
            // 序列化未取证），新建的没法起步 —— 警告跳过，同 Mark 口径。
            result.warnings << QStringLiteral("排列文本对象（没有样本，未保存）");
            continue;
        }
        if (item.kind == CanvasKind::Cable && item.rawJson.isEmpty()) {
            // 线缆标签（2026-12-06）：DrawCable* 四类无实样模板（DrawTextList
            // 子文本序列化未取证），新建的没法起步 —— 警告跳过，同排列文本口径。
            result.warnings << QStringLiteral("线缆标签对象（没有样本，未保存）");
            continue;
        }
        const bool fromRaw = !item.rawJson.isEmpty();
        QJsonObject obj = fromRaw ? item.rawJson : templateFor(item.kind);
        if (obj.isEmpty()) {
            result.warnings << QStringLiteral("%1（没有样本）").arg(item.rawClassName);
            continue;
        }
        switch (item.kind) {
        case CanvasKind::Text:
            updateTextBody(obj, item.text,
                           QRectF(px(item.boxMm.left()), px(item.boxMm.top()),
                                  px(item.boxMm.width()), px(item.boxMm.height())),
                           item.bold, item.italic, item.underline, item.family);
            break;
        case CanvasKind::DateTime: {
            // B3：日期时间对象按保存那一刻的渲染文本降级成普通文本
            //（原版日期对象的 JSON 结构未取证；导入回来不再实时跳动）。
            updateTextBody(obj, LabelCanvas::formatDateTimeText(item, QDateTime::currentDateTime()),
                           QRectF(px(item.boxMm.left()), px(item.boxMm.top()),
                                  px(item.boxMm.width()), px(item.boxMm.height())),
                           item.bold, item.italic, item.underline, item.family);
            result.warnings << QStringLiteral("日期时间对象按当前时刻降级为文本");
            break;
        }
        case CanvasKind::Barcode:
            updateBarCode(obj, item);
            break;
        case CanvasKind::Table:
            updateTable(obj, item);
            break;
        case CanvasKind::Line:
            updateLine(obj, item);
            break;
        case CanvasKind::Rect:
            updateRectangle(obj, item);
            break;
        case CanvasKind::Image:
            // 导入的图片保真（原 FileData 不重编）；新建的才写 PNG。
            if (!fromRaw)
                updateImage(obj, item, &result.warnings);
            break;
        case CanvasKind::Frame:
            // 导入的框保真（SudokuPathDatas/SudokuType 不重写）；新建的才回写。
            if (!fromRaw)
                updateDecorativeFrame(obj, item, &result.warnings);
            break;
        case CanvasKind::Symbol:
            break;
        // 形状 5 种：无模板（templateFor 空）→ 上面 obj.isEmpty() 已拦截跳过；
        // 走到这里只可能是带 rawJson 的导入对象（当前导入器不生成这五类），
        // 原样保真、只回写几何（同 Mark/Raw 口径）。
        case CanvasKind::RoundRect:
        case CanvasKind::Ellipse:
        case CanvasKind::FillPie:
        case CanvasKind::Triangle:
        case CanvasKind::Arrow:
        // 排列文本：同上，只有导入对象能走到（新建的上面已挡）。
        case CanvasKind::ArrangeText:
            break;
        case CanvasKind::Serial:
            // §10.40：导入的原版序号对象保真（SN 字段不重写，只有几何回写）；
            // 新建的从 DrawText 模板拼装（无实样 → 警告），$type 换成
            // DrawSerialNumber —— 原版按 Json 里的 $type 反序列化，不换会变回文本。
            if (!fromRaw) {
                obj.insert(QStringLiteral("$type"),
                           QStringLiteral("Supvan.LibCore.DrawObjects.DrawSerialNumber, Supvan.LibCore"));
                updateSerialBody(obj, item);
                result.warnings << QStringLiteral("序号对象（无实样，按 DrawText+SN 字段拼装）");
            }
            break;
        case CanvasKind::Mark:
            // 只有 fromRaw 能到这里（新建的上面已挡）；PathData 原样、setGeometry
            // 只回写几何，FillMode 空心语义随原 JSON 保真。
            break;
        case CanvasKind::Raw:
            // §10.42：只有 fromRaw 能到这里（空 rawJson 上面已挡）。PathData/
            // ColorFormat/PathDataB 等随原 JSON 保真，setGeometry 只回写几何。
            // 剪切框例外：PathData 在页面 px 空间（bbox≈bounds），DPI 换了要
            // 跟着缩放（11019-T-1/11019-18-23 是 11.8 DPI，保存恒 8）——导入
            // 时 markPath 已换算成 mm，这里重写。电力电信标识（自有空间
            // 0..240）/字符符号（字库）的路径不动。
            if (item.rawClassName.contains(QLatin1String("DrawShearBox"))) {
                QJsonObject pathData = obj.value(QStringLiteral("PathData")).toObject();
                rewritePathPoints(&pathData, item.markPath);
                obj.insert(QStringLiteral("PathData"), pathData);
                if (item.markPathB.isValid()) {
                    QJsonObject pathDataB = obj.value(QStringLiteral("PathDataB")).toObject();
                    rewritePathPoints(&pathDataB, item.markPathB);
                    obj.insert(QStringLiteral("PathDataB"), pathDataB);
                }
            }
            break;
        }
        // §10.41 共享变量（原版 SaveDrawObjectProperty 的写回语义，只有
        // DrawText/DrawBarCode 有数据源页；rawJson 导入对象同样按 UI 改值覆盖）：
        // IsSharedVariable/SharedVariableType 无条件写；VarElement 仅变量档
        // 非空时输出（原版 null 不序列化 —— kTemplateDrawText 样本无该键），
        // 清回常量档则移除键。
        if (item.kind == CanvasKind::Text || item.kind == CanvasKind::Barcode) {
            obj.insert(QStringLiteral("IsSharedVariable"), item.isSharedVariable);
            obj.insert(QStringLiteral("SharedVariableType"), item.sharedVariableType);
            if (item.varElement.isEmpty())
                obj.remove(QStringLiteral("VarElement"));
            else
                obj.insert(QStringLiteral("VarElement"), item.varElement);
        }
        // 锁定态写回（2026-12-09）：对象级 "Locked"（DrawText.json 实证）。原版
        // 只在 true 时序列化该键；这里统一写（false 也会出现），原版读回语义
        // 一致（JsonSerializer 默认值容忍多余键），文档已注明。
        obj.insert(QStringLiteral("Locked"), item.locked);
        setGeometry(obj, item, pab);
        obj.insert(QStringLiteral("zOrder"), nextZ);
        obj.insert(QStringLiteral("id"), nextId);
        ++nextZ;
        ++nextId;

        QJsonObject entry;
        entry.insert(QStringLiteral("ClassName"),
                     fromRaw ? item.rawClassName : QString::fromLatin1(classNameFor(item.kind)));
        entry.insert(QStringLiteral("Json"), QString::fromUtf8(
            QJsonDocument(obj).toJson(QJsonDocument::Compact)));
        outItems.append(entry);
    }
    page.insert(QStringLiteral("Items"), outItems);
    pages.replace(0, page);
    root.insert(QStringLiteral("Pages"), pages);
    root.insert(QStringLiteral("DPI"), kDpi);

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        result.error = QStringLiteral("写不了 %1：%2").arg(path, file.errorString());
        return result;
    }
    // UTF-8 BOM + 单行紧凑 JSON，无结尾换行（与原版 .sef 字节一致）。
    file.write("\xEF\xBB\xBF");
    file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    file.close();

    result.ok = true;
    return result;
}

// ── 自检 ─────────────────────────────────────────────────────────────
// ① 合成 7 类对象（+1 个应被跳过的符号）→ 保存 → 导入 → 逐项比对；
// ② Cup cake 骨架原样「导入 → 保存 → 导入」，PageModel 必须一字不动。
bool sefSaveSelfTest(const QString &outPath, QString *error)
{
    const auto fail = [error](const QString &what, const QString &detail) {
        if (error)
            *error = QStringLiteral("%1：%2").arg(what, detail);
        return false;
    };
    const QString dir = QFileInfo(outPath).absolutePath();
    QDir().mkpath(dir);
    const QString base = QFileInfo(outPath).completeBaseName();
    const auto sibling = [&]() {
        return QFileInfo(outPath).dir().filePath(base + QStringLiteral("-%1.sef"));
    };

    // ① 合成对象集（38×25 = Cup cake 骨架空间，坐标全部落在页内）。
    QVector<CanvasItem> items;
    {
        CanvasItem text;
        text.kind = CanvasKind::Text;
        text.boxMm = QRectF(2.0, 2.0, 20.0, 8.0);
        text.text = QStringLiteral("硕方\nAB12");
        text.bold = true;
        items.append(text);

        CanvasItem barcode;
        barcode.kind = CanvasKind::Barcode;
        barcode.boxMm = QRectF(24.0, 2.0, 12.0, 8.0);
        barcode.text = QStringLiteral("HR026");
        items.append(barcode);

        CanvasItem rect;
        rect.kind = CanvasKind::Rect;
        rect.boxMm = QRectF(2.0, 12.0, 10.0, 5.0);
        rect.strokeMm = 0.4;
        items.append(rect);

        CanvasItem line;
        line.kind = CanvasKind::Line;
        line.boxMm = QRectF(14.0, 12.0, 6.0, 5.0);
        line.antiDiagonal = true;
        line.strokeMm = 0.3;
        items.append(line);

        CanvasItem table;
        table.kind = CanvasKind::Table;
        table.boxMm = QRectF(2.0, 19.0, 30.0, 5.0);
        table.rows = 2;
        table.cols = 3;
        table.strokeMm = 0.3;
        table.cells = { QStringLiteral("A"), QStringLiteral("B"), QString(),
                        QStringLiteral("D"), QStringLiteral("E"), QStringLiteral("F") };
        items.append(table);

        CanvasItem image;
        image.kind = CanvasKind::Image;
        image.boxMm = QRectF(24.0, 12.0, 12.0, 5.0);
        QImage pixels(8, 8, QImage::Format_ARGB32);
        pixels.fill(0xFF204060);
        image.image = pixels;
        items.append(image);

        // 原生装饰框：部件直接取嵌入模板的 SudokuPathDatas（Easy2）。
        const QJsonArray parts = parseObj(SefEmbed::kTemplateDrawDecorativeFrame)
                                     .value(QStringLiteral("SudokuPathDatas")).toObject()
                                     .value(QStringLiteral("$values")).toArray();
        FrameMotif motif;
        motif.name = QStringLiteral("Easy2");
        for (const QJsonValue &partValue : parts) {
            const QJsonObject partObj = partValue.toObject();
            SymbolPath part;
            const QJsonArray coords = partObj.value(QStringLiteral("Points")).toObject()
                                          .value(QStringLiteral("$values")).toArray();
            for (const QJsonValue &point : coords) {
                const QJsonObject p = point.toObject();
                part.points.push_back(QPointF(p.value(QStringLiteral("X")).toDouble(),
                                              p.value(QStringLiteral("Y")).toDouble()));
            }
            const QByteArray types = QByteArray::fromBase64(
                partObj.value(QStringLiteral("Types")).toObject()
                    .value(QStringLiteral("$value")).toString().toLatin1());
            for (char b : types)
                part.types.push_back(int(quint8(b)));
            if (part.isValid())
                motif.parts.push_back(part);
        }
        CanvasItem frame;
        frame.kind = CanvasKind::Frame;
        frame.boxMm = QRectF(0.0, 0.0, 38.0, 25.0);
        frame.frame = motif;
        items.append(frame);

        CanvasItem symbol;
        symbol.kind = CanvasKind::Symbol;
        symbol.boxMm = QRectF(30.0, 12.0, 4.0, 4.0);
        items.append(symbol);
    }

    const SefSkeletonPick pick = pickSefSkeleton(38.0, 25.0);
    if (!pick.ok)
        return fail(QStringLiteral("骨架选择"), pick.error);
    const SefSaveResult saved = saveSef(outPath, pick.root, items, 38.0, 25.0);
    if (!saved.ok)
        return fail(QStringLiteral("保存"), saved.error);
    if (saved.warnings.size() != 1 || !saved.warnings.first().contains(QStringLiteral("符号")))
        return fail(QStringLiteral("保存"), QStringLiteral("符号应跳过并警告，实际警告：%1")
                                                   .arg(saved.warnings.join(QStringLiteral("、"))));

    // 文件形状：BOM + 单行紧凑 JSON（无换行）。
    {
        QFile file(outPath);
        if (!file.open(QIODevice::ReadOnly))
            return fail(QStringLiteral("回读"), outPath);
        const QByteArray raw = file.readAll();
        if (!raw.startsWith("\xEF\xBB\xBF"))
            return fail(QStringLiteral("回读"), QStringLiteral("缺少 UTF-8 BOM"));
        if (raw.contains('\n') || raw.contains('\r'))
            return fail(QStringLiteral("回读"), QStringLiteral("应为单行紧凑 JSON"));
        if (QJsonDocument::fromJson(raw.mid(3)).isNull())
            return fail(QStringLiteral("回读"), QStringLiteral("不是合法 JSON"));
    }

    const SefImport back = importSef(outPath);
    if (!back.ok)
        return fail(QStringLiteral("往返"), back.error);
    if (back.imported != 7)
        return fail(QStringLiteral("往返"),
                    QStringLiteral("应导入 7 个对象，实际 %1（跳过 %2）")
                        .arg(back.imported).arg(back.skipped.join(QStringLiteral("、"))));
    for (int i = 0; i < back.items.size() && i < items.size(); ++i) {
        const CanvasItem &a = items.at(i);
        const CanvasItem &b = back.items.at(i);
        if (b.kind != a.kind)
            return fail(QStringLiteral("往返"), QStringLiteral("第 %1 项类型不符").arg(i + 1));
        const QRectF &ba = a.boxMm;
        const QRectF &bb = b.boxMm;
        if (qAbs(ba.left() - bb.left()) > 0.01 || qAbs(ba.top() - bb.top()) > 0.01 ||
            qAbs(ba.width() - bb.width()) > 0.01 || qAbs(ba.height() - bb.height()) > 0.01)
            return fail(QStringLiteral("往返"),
                        QStringLiteral("第 %1 项几何 %2,%3,%4,%5 ≠ %6,%7,%8,%9")
                            .arg(i + 1)
                            .arg(bb.left()).arg(bb.top()).arg(bb.width()).arg(bb.height())
                            .arg(ba.left()).arg(ba.top()).arg(ba.width()).arg(ba.height()));
        if ((a.kind == CanvasKind::Text || a.kind == CanvasKind::Barcode) && b.text != a.text)
            return fail(QStringLiteral("往返"), QStringLiteral("第 %1 项文本 %2 ≠ %3")
                                                       .arg(i + 1).arg(b.text, a.text));
        if (a.kind == CanvasKind::Line &&
            (b.antiDiagonal != a.antiDiagonal || qAbs(b.strokeMm - a.strokeMm) > 0.01))
            return fail(QStringLiteral("往返"), QStringLiteral("第 %1 项线条方向/线宽不符").arg(i + 1));
        if (a.kind == CanvasKind::Rect && qAbs(b.strokeMm - a.strokeMm) > 0.01)
            return fail(QStringLiteral("往返"), QStringLiteral("第 %1 项矩形线宽不符").arg(i + 1));
        if (a.kind == CanvasKind::Table) {
            if (b.rows != a.rows || b.cols != a.cols)
                return fail(QStringLiteral("往返"), QStringLiteral("第 %1 项表格 %2×%3 ≠ %4×%5")
                                                           .arg(i + 1).arg(b.rows).arg(b.cols)
                                                           .arg(a.rows).arg(a.cols));
            for (int c = 0; c < a.cells.size(); ++c) {
                if (b.cells.value(c) != a.cells.at(c))
                    return fail(QStringLiteral("往返"),
                                QStringLiteral("第 %1 项表格单元 %2 ≠ %3")
                                    .arg(i + 1).arg(b.cells.value(c), a.cells.at(c)));
            }
        }
        if (a.kind == CanvasKind::Image && b.image.isNull())
            return fail(QStringLiteral("往返"), QStringLiteral("第 %1 项图片没有位图").arg(i + 1));
        if (a.kind == CanvasKind::Frame && b.frame.parts.size() != a.frame.parts.size())
            return fail(QStringLiteral("往返"), QStringLiteral("第 %1 项装饰框部件 %2 ≠ %3")
                                                           .arg(i + 1).arg(b.frame.parts.size())
                                                           .arg(a.frame.parts.size()));
    }

    // ② 骨架往返：空工程保存 → 导入（页 38×25、无对象）。
    const QString emptyPath = sibling().arg(QStringLiteral("empty"));
    const SefSaveResult emptySaved =
        saveSef(emptyPath, pick.root, QVector<CanvasItem>(), 38.0, 25.0);
    if (!emptySaved.ok)
        return fail(QStringLiteral("空工程"), emptySaved.error);
    const SefImport emptyBack = importSef(emptyPath);
    if (!emptyBack.ok)
        return fail(QStringLiteral("空工程"), emptyBack.error);
    if (qAbs(emptyBack.widthMm - 38.0) > 0.01 || qAbs(emptyBack.heightMm - 25.0) > 0.01)
        return fail(QStringLiteral("空工程"), QStringLiteral("页尺寸 %1×%2，应为 38×25")
                                                   .arg(emptyBack.widthMm)
                                                   .arg(emptyBack.heightMm));

    // Cup cake 骨架本体 → 导入 → 原样保存（rawJson 保真路径）→ 再导入比对。
    const QString skeletonPath = sibling().arg(QStringLiteral("skeleton"));
    {
        QFile file(skeletonPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return fail(QStringLiteral("骨架回写"), skeletonPath);
        file.write("\xEF\xBB\xBF");
        file.write(SefEmbed::kSkeletonCupCake);
        file.close();
    }
    const SefImport skeleton = importSef(skeletonPath);
    if (!skeleton.ok)
        return fail(QStringLiteral("骨架导入"), skeleton.error);
    if (skeleton.items.size() != 2)
        return fail(QStringLiteral("骨架导入"), QStringLiteral("Cup cake 应有 2 个文本，实际 %1")
                                                       .arg(skeleton.items.size()));
    const QString rawPath = sibling().arg(QStringLiteral("raw"));
    const SefSaveResult rawSaved =
        saveSef(rawPath, skeleton.root, skeleton.items, 38.0, 25.0);
    if (!rawSaved.ok)
        return fail(QStringLiteral("保真往返"), rawSaved.error);
    const SefImport rawBack = importSef(rawPath);
    if (!rawBack.ok)
        return fail(QStringLiteral("保真往返"), rawBack.error);
    if (rawBack.items.size() != skeleton.items.size())
        return fail(QStringLiteral("保真往返"), QStringLiteral("对象数 %1 ≠ %2")
                                                       .arg(rawBack.items.size())
                                                       .arg(skeleton.items.size()));
    for (int i = 0; i < rawBack.items.size(); ++i) {
        if (rawBack.items.at(i).text != skeleton.items.at(i).text)
            return fail(QStringLiteral("保真往返"),
                        QStringLiteral("第 %1 项文本 %2 ≠ %3")
                            .arg(i + 1).arg(rawBack.items.at(i).text,
                                            skeleton.items.at(i).text));
        const QRectF &a = skeleton.items.at(i).boxMm;
        const QRectF &b = rawBack.items.at(i).boxMm;
        if (qAbs(a.left() - b.left()) > 0.01 || qAbs(a.top() - b.top()) > 0.01 ||
            qAbs(a.width() - b.width()) > 0.01 || qAbs(a.height() - b.height()) > 0.01)
            return fail(QStringLiteral("保真往返"), QStringLiteral("第 %1 项几何不符").arg(i + 1));
    }
    // PageModel 必须原样照抄（§10.31 规则②）。
    const QByteArray pmA = QJsonDocument(
        skeleton.root.value(QStringLiteral("PageModel")).toObject()).toJson(QJsonDocument::Compact);
    const QByteArray pmB = QJsonDocument(
        rawBack.root.value(QStringLiteral("PageModel")).toObject()).toJson(QJsonDocument::Compact);
    if (pmA != pmB)
        return fail(QStringLiteral("保真往返"), QStringLiteral("PageModel 被改动"));

    // ⑤ 条码「设置」页字段 + 旋转（§10.37）：保存 → 落盘字段断言 → 导入逐字段往返。
    // 旋转 90° 时 bounds 应写 AABB（同中心对调宽高）、NoRotationBounds 字符串仍写
    // 未旋转框（原版 ChangeRotationAngle/NoRotationBounds getter 语义）。
    const QString bcPath = sibling().arg(QStringLiteral("bc"));
    {
        CanvasItem barcode;
        barcode.kind = CanvasKind::Barcode;
        barcode.boxMm = QRectF(24.0, 2.0, 12.0, 8.0);
        barcode.text = QStringLiteral("HR026");
        barcode.barcodeFormat = 16;
        barcode.rotationDeg = 90;
        barcode.barcodePureBarcode = true;
        barcode.barcodeExcursionMm = 0.5;
        barcode.barcodeAlign = 2;
        barcode.barcodeCharSize = 2.0;
        barcode.barcodeShowStartEndChars = true;
        const SefSaveResult bcSaved = saveSef(bcPath, pick.root, {barcode}, 38.0, 25.0);
        if (!bcSaved.ok)
            return fail(QStringLiteral("条码设置"), bcSaved.error);

        QFile file(bcPath);
        if (!file.open(QIODevice::ReadOnly))
            return fail(QStringLiteral("条码设置"), bcPath);
        const QJsonObject bcRoot =
            QJsonDocument::fromJson(file.readAll().mid(3)).object();
        file.close();
        const QJsonDocument itemDoc = QJsonDocument::fromJson(
            bcRoot.value(QStringLiteral("Pages")).toArray().at(0).toObject()
                .value(QStringLiteral("Items")).toArray().at(0).toObject()
                .value(QStringLiteral("Json")).toString().toUtf8());
        const QJsonObject bcObj = itemDoc.object();
        if (bcObj.value(QStringLiteral("Align")).toInt() != 2 ||
            qAbs(bcObj.value(QStringLiteral("CharSize")).toDouble() - 2.0) > 1e-6 ||
            qAbs(bcObj.value(QStringLiteral("Excursion")).toDouble()
                 - 0.5 * 96.0 / 25.4) > 1e-6 ||
            !bcObj.value(QStringLiteral("ShowStartEndChars")).toBool() ||
            bcObj.value(QStringLiteral("RotationAngle")).toInt() != 90)
            return fail(QStringLiteral("条码设置"),
                        QStringLiteral("落盘字段不符：Align=%1 CharSize=%2 Excursion=%3 SSE=%4 Rot=%5")
                            .arg(bcObj.value(QStringLiteral("Align")).toInt())
                            .arg(bcObj.value(QStringLiteral("CharSize")).toDouble())
                            .arg(bcObj.value(QStringLiteral("Excursion")).toDouble())
                            .arg(bcObj.value(QStringLiteral("ShowStartEndChars")).toBool())
                            .arg(bcObj.value(QStringLiteral("RotationAngle")).toInt()));
        if (!bcObj.value(QStringLiteral("BarcodeOptions")).toObject()
                 .value(QStringLiteral("PureBarcode")).toBool())
            return fail(QStringLiteral("条码设置"),
                        QStringLiteral("BarcodeOptions.PureBarcode 未落盘"));
        // 框 (24,2,12,8)mm @8dpi → px (192,16,96,64)；旋转 90° AABB = (208,0,64,96)。
        const QJsonObject bcBounds = bcObj.value(QStringLiteral("bounds")).toObject();
        if (qAbs(bcBounds.value(QStringLiteral("X")).toDouble() - 208.0) > 0.01 ||
            qAbs(bcBounds.value(QStringLiteral("Y")).toDouble() - 0.0) > 0.01 ||
            qAbs(bcBounds.value(QStringLiteral("Width")).toDouble() - 64.0) > 0.01 ||
            qAbs(bcBounds.value(QStringLiteral("Height")).toDouble() - 96.0) > 0.01)
            return fail(QStringLiteral("条码设置"),
                        QStringLiteral("旋转 90° bounds 应为 AABB(208,0,64,96)，实际 %1,%2,%3,%4")
                            .arg(bcBounds.value(QStringLiteral("X")).toDouble())
                            .arg(bcBounds.value(QStringLiteral("Y")).toDouble())
                            .arg(bcBounds.value(QStringLiteral("Width")).toDouble())
                            .arg(bcBounds.value(QStringLiteral("Height")).toDouble()));
        if (bcObj.value(QStringLiteral("NoRotationBounds")).toString()
            != QStringLiteral("192, 16, 96, 64"))
            return fail(QStringLiteral("条码设置"),
                        QStringLiteral("NoRotationBounds 应为未旋转框，实际 %1")
                            .arg(bcObj.value(QStringLiteral("NoRotationBounds")).toString()));

        const SefImport bcBack = importSef(bcPath);
        if (!bcBack.ok || bcBack.items.size() != 1)
            return fail(QStringLiteral("条码设置"), bcBack.error);
        const CanvasItem &bci = bcBack.items.first();
        if (bci.barcodeFormat != 16 || bci.rotationDeg != 90 || !bci.barcodePureBarcode ||
            bci.barcodeAlign != 2 || qAbs(bci.barcodeCharSize - 2.0) > 1e-6 ||
            qAbs(bci.barcodeExcursionMm - 0.5) > 0.01 || !bci.barcodeShowStartEndChars ||
            qAbs(bci.boxMm.left() - 24.0) > 0.01 || qAbs(bci.boxMm.top() - 2.0) > 0.01 ||
            qAbs(bci.boxMm.width() - 12.0) > 0.01 || qAbs(bci.boxMm.height() - 8.0) > 0.01)
            return fail(QStringLiteral("条码设置"),
                        QStringLiteral("字段往返不符：fmt=%1 rot=%2 pure=%3 align=%4 char=%5 exc=%6 sse=%7 box=%8,%9,%10,%11")
                            .arg(bci.barcodeFormat)
                            .arg(bci.rotationDeg)
                            .arg(bci.barcodePureBarcode)
                            .arg(bci.barcodeAlign)
                            .arg(bci.barcodeCharSize)
                            .arg(bci.barcodeExcursionMm)
                            .arg(bci.barcodeShowStartEndChars)
                            .arg(bci.boxMm.left()).arg(bci.boxMm.top())
                            .arg(bci.boxMm.width()).arg(bci.boxMm.height()));
    }

    // ⑥ 序号对象（§10.40）：保存 → 落盘 SN 字段断言 → 导入往返。没有实样 ——
    // 这份 st-save-serial.sef 会被 ssh_selftest.py 拉回后用原版 DLL 反序列化验证，
    // 原版拒收即说明拼装字段集有出入（本断言只保本工程自洽）。
    const QString serialPath = sibling().arg(QStringLiteral("serial"));
    {
        CanvasItem serial;
        serial.kind = CanvasKind::Serial;
        serial.boxMm = QRectF(9.0, 20.0, 12.0, 5.0);
        serial.snStyle = 1;
        serial.snInterval = 1.0;
        serial.snIndex = 0;
        serial.snPrefix = QStringLiteral("No.");
        serial.snSuffix = QStringLiteral("#");
        serial.snStart = QStringLiteral("0");
        serial.snEnd = QStringLiteral("999");
        const SefSaveResult serialSaved = saveSef(serialPath, pick.root, {serial}, 38.0, 25.0);
        if (!serialSaved.ok)
            return fail(QStringLiteral("序号设置"), serialSaved.error);
        if (serialSaved.warnings.size() != 1 ||
            !serialSaved.warnings.first().contains(QStringLiteral("序号")))
            return fail(QStringLiteral("序号设置"),
                        QStringLiteral("应带无实样警告，实际：%1")
                            .arg(serialSaved.warnings.join(QStringLiteral("、"))));

        QFile serialFile(serialPath);
        if (!serialFile.open(QIODevice::ReadOnly))
            return fail(QStringLiteral("序号设置"), serialPath);
        const QJsonObject serialRoot = QJsonDocument::fromJson(
            serialFile.readAll().mid(3)).object();
        serialFile.close();
        const QJsonArray serialItems = serialRoot.value(QStringLiteral("Pages")).toArray()
                                           .at(0).toObject()
                                           .value(QStringLiteral("Items")).toArray();
        if (serialItems.size() != 1)
            return fail(QStringLiteral("序号设置"),
                        QStringLiteral("应落 1 个对象，实际 %1").arg(serialItems.size()));
        const QJsonObject serialEntry = serialItems.at(0).toObject();
        if (serialEntry.value(QStringLiteral("ClassName")).toString() !=
            QStringLiteral("Supvan.LibCore.DrawObjects.DrawSerialNumber"))
            return fail(QStringLiteral("序号设置"),
                        QStringLiteral("ClassName 不符：%1")
                            .arg(serialEntry.value(QStringLiteral("ClassName")).toString()));
        const QJsonObject serialObj = QJsonDocument::fromJson(
            serialEntry.value(QStringLiteral("Json")).toString().toUtf8()).object();
        if (serialObj.value(QStringLiteral("$type")).toString() !=
            QStringLiteral("Supvan.LibCore.DrawObjects.DrawSerialNumber, Supvan.LibCore"))
            return fail(QStringLiteral("序号设置"),
                        QStringLiteral("$type 不符：%1")
                            .arg(serialObj.value(QStringLiteral("$type")).toString()));
        const struct { const char *key; const char *want; } serialStrings[] = {
            { "StartValue", "0" },
            { "EndValue", "999" },
            { "PrefixContent", "No." },
            { "SuffixContent", "#" },
            { "Title", "序号" },
        };
        for (const auto &check : serialStrings) {
            const QString got = serialObj.value(QLatin1String(check.key)).toString();
            // want 里有中文（Title=序号）：QLatin1String 会把 UTF-8 字节按 Latin-1
            // 解读成乱码，必须走 fromUtf8。
            if (got != QString::fromUtf8(check.want))
                return fail(QStringLiteral("序号设置"),
                            QStringLiteral("%1 = %2，应 %3")
                                .arg(QLatin1String(check.key), got,
                                     QString::fromUtf8(check.want)));
        }
        if (serialObj.value(QStringLiteral("SNStyle")).toInt() != 1 ||
            serialObj.value(QStringLiteral("SNIndex")).toInt() != 0 ||
            qAbs(serialObj.value(QStringLiteral("Interval")).toDouble() - 1.0) > 1e-9)
            return fail(QStringLiteral("序号设置"), QStringLiteral("SNStyle/SNIndex/Interval 不符"));
        // Text = SNText(0) = Prefix + StartValue + Suffix（5 字符不带白条提示行）。
        if (serialObj.value(QStringLiteral("Text")).toString() != QStringLiteral("No.0#"))
            return fail(QStringLiteral("序号设置"),
                        QStringLiteral("Text = %1，应 No.0#")
                            .arg(serialObj.value(QStringLiteral("Text")).toString()));
        if (!serialObj.value(QStringLiteral("Values")).toObject()
                 .value(QStringLiteral("$values")).toArray().isEmpty())
            return fail(QStringLiteral("序号设置"), QStringLiteral("Values 应为空列表"));

        const SefImport serialBack = importSef(serialPath);
        if (!serialBack.ok)
            return fail(QStringLiteral("序号往返"), serialBack.error);
        if (serialBack.imported != 1 || serialBack.items.first().kind != CanvasKind::Serial)
            return fail(QStringLiteral("序号往返"), QStringLiteral("应导入 1 个序号对象"));
        const CanvasItem &serialBackItem = serialBack.items.first();
        if (serialBackItem.snStyle != 1 || qAbs(serialBackItem.snInterval - 1.0) > 1e-9 ||
            serialBackItem.snIndex != 0 || serialBackItem.snPrefix != QStringLiteral("No.") ||
            serialBackItem.snSuffix != QStringLiteral("#") ||
            serialBackItem.snStart != QStringLiteral("0") ||
            serialBackItem.snEnd != QStringLiteral("999"))
            return fail(QStringLiteral("序号往返"), QStringLiteral("SN 字段往返不符"));
    }

    // ⑦ 共享变量（§10.41）：文本变量档（VarElement='1'）+ 条码常量档往返。
    // 落盘断言：变量档有 VarElement；常量档无 VarElement（原版 null 不序列化），
    // 且无条件写回让 kTemplateDrawBarCode 样本补上 IsSharedVariable/SharedVariableType。
    const QString varPath = sibling().arg(QStringLiteral("var"));
    {
        CanvasItem varText;
        varText.kind = CanvasKind::Text;
        varText.boxMm = QRectF(2.0, 2.0, 20.0, 8.0);
        varText.text = QStringLiteral("TID");
        varText.varElement = QStringLiteral("1");
        CanvasItem varBarcode;
        varBarcode.kind = CanvasKind::Barcode;
        varBarcode.boxMm = QRectF(24.0, 2.0, 12.0, 8.0);
        varBarcode.text = QStringLiteral("HR026");
        const SefSaveResult varSaved =
            saveSef(varPath, pick.root, {varText, varBarcode}, 38.0, 25.0);
        if (!varSaved.ok)
            return fail(QStringLiteral("共享变量"), varSaved.error);

        QFile varFile(varPath);
        if (!varFile.open(QIODevice::ReadOnly))
            return fail(QStringLiteral("共享变量"), varPath);
        const QJsonArray varItems = QJsonDocument::fromJson(varFile.readAll().mid(3)).object()
                                        .value(QStringLiteral("Pages")).toArray()
                                        .at(0).toObject()
                                        .value(QStringLiteral("Items")).toArray();
        varFile.close();
        if (varItems.size() != 2)
            return fail(QStringLiteral("共享变量"),
                        QStringLiteral("应落 2 个对象，实际 %1").arg(varItems.size()));
        const QJsonObject varTextObj = QJsonDocument::fromJson(
            varItems.at(0).toObject().value(QStringLiteral("Json")).toString().toUtf8()).object();
        if (varTextObj.value(QStringLiteral("VarElement")).toString() != QStringLiteral("1"))
            return fail(QStringLiteral("共享变量"),
                        QStringLiteral("文本 VarElement = %1，应 1")
                            .arg(varTextObj.value(QStringLiteral("VarElement"))
                                     .toVariant().toString()));
        if (varTextObj.value(QStringLiteral("IsSharedVariable")).toBool())
            return fail(QStringLiteral("共享变量"), QStringLiteral("文本 IsSharedVariable 应 false"));
        const QJsonObject varBcObj = QJsonDocument::fromJson(
            varItems.at(1).toObject().value(QStringLiteral("Json")).toString().toUtf8()).object();
        if (!varBcObj.contains(QStringLiteral("IsSharedVariable")) ||
            !varBcObj.contains(QStringLiteral("SharedVariableType")))
            return fail(QStringLiteral("共享变量"),
                        QStringLiteral("条码缺无条件写回的 IsSharedVariable/SharedVariableType"));
        if (varBcObj.contains(QStringLiteral("VarElement")))
            return fail(QStringLiteral("共享变量"), QStringLiteral("常量档不应有 VarElement"));

        const SefImport varBack = importSef(varPath);
        if (!varBack.ok || varBack.items.size() != 2)
            return fail(QStringLiteral("共享变量"), varBack.error);
        const CanvasItem &backText = varBack.items.at(0);
        if (backText.varElement != QStringLiteral("1") || backText.isSharedVariable ||
            backText.sharedVariableType != 0)
            return fail(QStringLiteral("共享变量"), QStringLiteral("文本变量字段往返不符"));
        const CanvasItem &backBarcode = varBack.items.at(1);
        if (!backBarcode.varElement.isEmpty() || backBarcode.isSharedVariable ||
            backBarcode.sharedVariableType != 0)
            return fail(QStringLiteral("共享变量"), QStringLiteral("条码常量字段往返不符"));
    }

    // ⑧ §10.42 三类原版专有对象 + 合并区表格：合成 sef（嵌入真身模板作 Items，
    // ClassName 完整）→ 导入 → 保真保存 → 再导入。断言两段：导入解析（Title/
    // 路径/颜色/合并区）+ 第 2、3 趟逐项定点稳定（Raw 的 rawJson 紧凑串逐字节
    // 一致；表格网格/合并区漂移即败）。已知差异不断言：第 1 趟表格框从「格文本
    // bounds 并集（原版带 padding）」收敛到精确格框，第 2 趟起定点。
    {
        struct RawEntry { const char *className; const char *json; };
        const RawEntry rawEntries[] = {
            { "Supvan.LibCore.DrawObjects.DrawShearBox", SefEmbed::kTemplateDrawShearBox },
            { "Supvan.LibCore.DrawObjects.DrawPowerIdentification",
              SefEmbed::kTemplateDrawPowerIdentification },
            { "Supvan.LibCore.DrawObjects.DrawTable", SefEmbed::kTemplateDrawTableMerged },
        };
        QJsonObject mixRoot = pick.root;
        QJsonArray mixItems;
        for (const RawEntry &rawEntry : rawEntries) {
            QJsonObject entry;
            entry.insert(QStringLiteral("ClassName"), QString::fromLatin1(rawEntry.className));
            entry.insert(QStringLiteral("Json"), QString::fromUtf8(rawEntry.json));
            mixItems.append(entry);
        }
        QJsonArray mixPages = mixRoot.value(QStringLiteral("Pages")).toArray();
        QJsonObject mixPage = mixPages.at(0).toObject();
        mixPage.insert(QStringLiteral("Items"), mixItems);
        mixPages.replace(0, mixPage);
        mixRoot.insert(QStringLiteral("Pages"), mixPages);
        const QString mixPath = sibling().arg(QStringLiteral("rawmix"));
        QFile mixFile(mixPath);
        if (!mixFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return fail(QStringLiteral("专有对象合成"), mixPath);
        mixFile.write("\xEF\xBB\xBF");
        mixFile.write(QJsonDocument(mixRoot).toJson(QJsonDocument::Compact));
        mixFile.close();

        const SefImport mixFirst = importSef(mixPath);
        if (!mixFirst.ok || mixFirst.imported != 3)
            return fail(QStringLiteral("专有对象导入"),
                        mixFirst.ok
                            ? QStringLiteral("应导入 3 个对象，实际 %1（跳过 %2）")
                                  .arg(mixFirst.imported)
                                  .arg(mixFirst.skipped.join(QStringLiteral("、")))
                            : mixFirst.error);
        if (mixFirst.items.at(0).kind != CanvasKind::Raw ||
            mixFirst.items.at(1).kind != CanvasKind::Raw ||
            mixFirst.items.at(2).kind != CanvasKind::Table)
            return fail(QStringLiteral("专有对象导入"), QStringLiteral("类型序应为 Raw/Raw/Table"));

        // 剪切框：Title + LineColor=Black（有效）+ FillColor=Transparent（无效）
        // + PathData 解出 + rawJson 整份带回。
        const CanvasItem &shear = mixFirst.items.at(0);
        if (shear.text != QStringLiteral("剪切框") || !shear.markPath.isValid() ||
            !shear.markColorA.isValid() || shear.markColorB.isValid() ||
            shear.rawJson.isEmpty())
            return fail(QStringLiteral("剪切框导入"),
                        QStringLiteral("Title/PathData/ColorFormat 解析不符"));
        // 电力电信标识：PathData 24 点有效、PathDataB = JSON null（→ 无 B 路径）、
        // ColorA/ColorB = Black 有效。
        const CanvasItem &power = mixFirst.items.at(1);
        if (power.text != QStringLiteral("电力电信标识") || !power.markPath.isValid() ||
            power.markPath.points.size() != 24 || power.markPathB.isValid() ||
            !power.markColorA.isValid() || !power.markColorB.isValid() ||
            power.rawJson.isEmpty())
            return fail(QStringLiteral("电力电信标识导入"),
                        QStringLiteral("PathData/PathDataB/ColorA/ColorB 解析不符"));
        // 合并区表格：3×1、一区 rows1-2 列0、uuid 原样、锚文本 = 主干2分支\r001号。
        const CanvasItem &mtable = mixFirst.items.at(2);
        if (mtable.rows != 3 || mtable.cols != 1 || mtable.merges.size() != 1 ||
            mtable.merges.first().span != QRect(0, 1, 1, 2) ||
            mtable.merges.first().uuid !=
                QStringLiteral("8601f0c1-fd97-4f3d-a164-31742da3b51d") ||
            mtable.cellText(1, 0) != QStringLiteral("主干2分支\r001号"))
            return fail(QStringLiteral("合并区导入"),
                        QStringLiteral("3×1/合并区/uuid/锚文本解析不符：rows=%1 cols=%2 merges=%3")
                            .arg(mtable.rows).arg(mtable.cols).arg(mtable.merges.size()));

        // 第 2、3 趟：保真保存 → 导入，逐项定点比对。
        const auto rawDigest = [](const QJsonObject &raw) {
            return QString::fromUtf8(QJsonDocument(raw).toJson(QJsonDocument::Compact));
        };
        const QString mix2Path = sibling().arg(QStringLiteral("rawmix2"));
        const SefSaveResult mix2Saved =
            saveSef(mix2Path, mixFirst.root, mixFirst.items, 38.0, 25.0);
        if (!mix2Saved.ok)
            return fail(QStringLiteral("专有对象保存"), mix2Saved.error);
        if (!mix2Saved.warnings.isEmpty())
            return fail(QStringLiteral("专有对象保存"),
                        QStringLiteral("不应有警告：%1")
                            .arg(mix2Saved.warnings.join(QStringLiteral("、"))));
        const SefImport mixSecond = importSef(mix2Path);
        if (!mixSecond.ok || mixSecond.imported != 3)
            return fail(QStringLiteral("专有对象往返"), mixSecond.error);
        const QString mix3Path = sibling().arg(QStringLiteral("rawmix3"));
        const SefSaveResult mix3Saved =
            saveSef(mix3Path, mixSecond.root, mixSecond.items, 38.0, 25.0);
        if (!mix3Saved.ok)
            return fail(QStringLiteral("专有对象保存"), mix3Saved.error);
        const SefImport mixThird = importSef(mix3Path);
        if (!mixThird.ok || mixThird.imported != 3)
            return fail(QStringLiteral("专有对象往返"), mixThird.error);
        if (mixSecond.items.size() != mixThird.items.size())
            return fail(QStringLiteral("专有对象定点"), QStringLiteral("对象数漂移"));
        for (int i = 0; i < mixThird.items.size(); ++i) {
            const CanvasItem &a = mixSecond.items.at(i);
            const CanvasItem &b = mixThird.items.at(i);
            if (b.kind != a.kind)
                return fail(QStringLiteral("专有对象定点"),
                            QStringLiteral("第 %1 项类型漂移").arg(i + 1));
            if (qAbs(b.boxMm.left() - a.boxMm.left()) > 0.01 ||
                qAbs(b.boxMm.top() - a.boxMm.top()) > 0.01 ||
                qAbs(b.boxMm.width() - a.boxMm.width()) > 0.01 ||
                qAbs(b.boxMm.height() - a.boxMm.height()) > 0.01)
                return fail(QStringLiteral("专有对象定点"),
                            QStringLiteral("第 %1 项几何漂移：%2,%3,%4,%5 ≠ %6,%7,%8,%9")
                                .arg(i + 1)
                                .arg(b.boxMm.left()).arg(b.boxMm.top())
                                .arg(b.boxMm.width()).arg(b.boxMm.height())
                                .arg(a.boxMm.left()).arg(a.boxMm.top())
                                .arg(a.boxMm.width()).arg(a.boxMm.height()));
            if (b.kind == CanvasKind::Raw) {
                if (rawDigest(b.rawJson) != rawDigest(a.rawJson))
                    return fail(QStringLiteral("专有对象定点"),
                                QStringLiteral("第 %1 项 rawJson 漂移").arg(i + 1));
            } else {
                if (b.rows != a.rows || b.cols != a.cols || b.cells != a.cells)
                    return fail(QStringLiteral("专有对象定点"),
                                QStringLiteral("表格网格漂移"));
                if (b.merges.size() != a.merges.size())
                    return fail(QStringLiteral("专有对象定点"),
                                QStringLiteral("合并区数量漂移"));
                for (int m = 0; m < a.merges.size(); ++m) {
                    if (b.merges.at(m).span != a.merges.at(m).span ||
                        b.merges.at(m).uuid != a.merges.at(m).uuid)
                        return fail(QStringLiteral("专有对象定点"),
                                    QStringLiteral("合并区 %1 漂移").arg(m + 1));
                }
            }
        }
    }

    return true;
}
