#include "seffile.h"

#include "commandlang.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QMap>
#include <QRegularExpression>

namespace {

// 原版 bounds（像素）→ 毫米矩形。
QRectF boundsToMm(const QJsonObject &obj, double pxPerMm)
{
    const QJsonObject bounds = obj.value(QStringLiteral("bounds")).toObject();
    if (bounds.isEmpty())
        return QRectF();
    const double k = 1.0 / pxPerMm;
    return QRectF(bounds.value(QStringLiteral("X")).toDouble() * k,
                  bounds.value(QStringLiteral("Y")).toDouble() * k,
                  bounds.value(QStringLiteral("Width")).toDouble() * k,
                  bounds.value(QStringLiteral("Height")).toDouble() * k);
}

QPointF pointMm(const QJsonObject &obj, double pxPerMm)
{
    const double k = 1.0 / pxPerMm;
    return QPointF(obj.value(QStringLiteral("X")).toDouble() * k,
                   obj.value(QStringLiteral("Y")).toDouble() * k);
}

QString kindName(const QString &className)
{
    const int dot = className.lastIndexOf(QLatin1Char('.'));
    return dot >= 0 ? className.mid(dot + 1) : className;
}

// PathData（System.Drawing.Drawing2D.PathData）解码（§10.42，Mark 分支同款
// 三兼容抽出来复用）：Points = PointF[]（包一层 {"$type":…,"$values":[…]}，
// 元素 {X,Y}）；Types = byte[]，样本里是 {"$type":"System.Byte[], mscorlib",
// "$value":"base64"}，兼容 $values 数字数组与裸 base64 串。category/name 由
// 调用方填；读不出有效路径返回 false。
bool decodePathData(const QJsonObject &pathData, SymbolPath *out)
{
    if (!out || pathData.isEmpty())
        return false;
    SymbolPath path;
    const QJsonValue pointsValue = pathData.value(QStringLiteral("Points"));
    QJsonArray coords;
    if (pointsValue.isObject())
        coords = pointsValue.toObject().value(QStringLiteral("$values")).toArray();
    else if (pointsValue.isArray())
        coords = pointsValue.toArray();
    for (const QJsonValue &point : coords) {
        const QJsonObject p = point.toObject();
        path.points.push_back(QPointF(p.value(QStringLiteral("X")).toDouble(),
                                      p.value(QStringLiteral("Y")).toDouble()));
    }
    const QJsonValue typesValue = pathData.value(QStringLiteral("Types"));
    QByteArray typeBytes;
    if (typesValue.isObject()) {
        const QJsonObject typesObj = typesValue.toObject();
        if (typesObj.contains(QStringLiteral("$value")))
            typeBytes = QByteArray::fromBase64(
                typesObj.value(QStringLiteral("$value")).toString().toLatin1());
        else {
            const QJsonArray typeArray =
                typesObj.value(QStringLiteral("$values")).toArray();
            for (const QJsonValue &t : typeArray)
                typeBytes.append(char(quint8(t.toInt())));
        }
    } else if (typesValue.isArray()) {
        const QJsonArray typeArray = typesValue.toArray();
        for (const QJsonValue &t : typeArray)
            typeBytes.append(char(quint8(t.toInt())));
    } else if (typesValue.isString()) {
        typeBytes = QByteArray::fromBase64(typesValue.toString().toLatin1());
    }
    for (char b : typeBytes)
        path.types.push_back(int(quint8(b)));
    if (!path.isValid())
        return false;
    *out = path;
    return true;
}

// System.Drawing 颜色名 → QColor（ColorFormat/ColorA/ColorB 存的是名字串）。
// 已知名按原版调色板；"Transparent" → 无效 QColor（渲染端跳过填充）；
// 未知名 → 黑（保守）。非字符串（缺字段/null）也归黑。
QColor colorFromName(const QJsonValue &value)
{
    const QString name = value.toString();
    if (name.compare(QLatin1String("Transparent"), Qt::CaseInsensitive) == 0)
        return QColor();
    if (name.compare(QLatin1String("Red"), Qt::CaseInsensitive) == 0)
        return QColor(0xFF, 0x00, 0x00);
    if (name.compare(QLatin1String("Yellow"), Qt::CaseInsensitive) == 0)
        return QColor(0xFF, 0xFF, 0x00);
    if (name.compare(QLatin1String("White"), Qt::CaseInsensitive) == 0)
        return QColor(0xFF, 0xFF, 0xFF);
    if (name.compare(QLatin1String("Blue"), Qt::CaseInsensitive) == 0)
        return QColor(0x00, 0x00, 0xFF);
    if (name.compare(QLatin1String("Green"), Qt::CaseInsensitive) == 0)
        return QColor(0x00, 0x80, 0x00);
    return QColor(Qt::black);
}

} // namespace

SefImport importSef(const QString &path)
{
    SefImport result;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        result.error = QStringLiteral("打不开 %1").arg(path);
        return result;
    }
    const QByteArray raw = file.readAll();
    file.close();
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (doc.isNull() || !doc.isObject()) {
        result.error = QStringLiteral("不是合法的 .sef JSON：%1").arg(parseError.errorString());
        return result;
    }
    const QJsonObject root = doc.object();
    // 整份根 JSON 带回去：保存时照抄（§10.35 规则②：导入的工程保存保真）。
    result.root = root;
    result.pxPerMm = root.value(QStringLiteral("DPI")).toDouble(8.0);
    if (result.pxPerMm < 0.5 || result.pxPerMm > 200.0)
        result.pxPerMm = 8.0; // 异常值兜底
    const QJsonArray pages = root.value(QStringLiteral("Pages")).toArray();
    if (pages.isEmpty()) {
        result.error = QStringLiteral("工程里没有页面");
        return result;
    }
    const QJsonObject page = pages.first().toObject();
    result.pageName = page.value(QStringLiteral("Name")).toString();
    result.heightMm = page.value(QStringLiteral("PageLength")).toDouble();
    result.widthMm = page.value(QStringLiteral("PageWidth")).toDouble();
    // PageWidth 常写成 0；这时从 PageModel.Text 里读尺寸
    //（原版那个字段形如「42.3mm*25mm」+ 换行 + 名称，这里只取数字）。
    {
        const QString sizeText =
            root.value(QStringLiteral("PageModel")).toObject().value(QStringLiteral("Text")).toString();
        // 只取数字：原版格式是「42.3mm*25mm」这种，中间没有空格。
        static const QRegularExpression sizeRe(
            QStringLiteral("([0-9]+(?:\\.[0-9]+)?)mm[*×x]([0-9]+(?:\\.[0-9]+)?)"));
        const QRegularExpressionMatch match = sizeRe.match(sizeText);
        // 以 PageModel 里的「Wmm*Hmm」为准：PageLength 有时是走纸方向另有含义
        // （23001 校准证：PageLength=42，而标签实际是 42.3×25 mm）。
        if (match.hasMatch()) {
            // PageModel.Text 里的两个数是「标签的两个边长」（23001 是 42.3mm*25mm，
            // 02F 线缆是 25mm*38mm+40mm——旗形的 38 是旗面长、25 是带宽）。
            // 画布一律横放：大的一边当宽、小的一边当高。
            const double a = match.captured(1).toDouble();
            const double b = match.captured(2).toDouble();
            result.widthMm = qMax(a, b);
            result.heightMm = qMin(a, b);
        } else {
            // §10.42 第二口径：多数系统模板 Text 为空，尺寸真身在
            // PageModel.ModelJson（内嵌 JSON 串）的 TapeLength/TapeWidth
            //（A4-7-4 210×297、11019-T-1 360×160、11019-18-23 220×160、
            // KT5301 50×30 四样实证；TapeLength 与页面 PageLength 同值，
            // 是走纸边，不一定是长边——A4 的 TapeWidth 297 > TapeLength 210）。
            // 画布一律横放：大的一边当宽、小的一边当高。
            const QJsonObject model = QJsonDocument::fromJson(
                root.value(QStringLiteral("PageModel"))
                    .toObject()
                    .value(QStringLiteral("ModelJson"))
                    .toString()
                    .toUtf8()).object();
            const double len = model.value(QStringLiteral("TapeLength")).toDouble();
            const double wid = model.value(QStringLiteral("TapeWidth")).toDouble();
            if (len > 0.1 && wid > 0.1) {
                result.widthMm = qMax(len, wid);
                result.heightMm = qMin(len, wid);
            }
        }
    }

    QMap<QString, int> skipped;
    // 待解码对象队列：(完整类名, 对象 JSON)。DrawGroup 的子对象展开进同一队列
    //（§10.47，B5：子对象与顶层 DrawObject 同构、坐标同为页面绝对 px——
    // 11019-T-1 实证：组 bounds X354/Y454，子项 X240/Y180，各自独立）。
    QVector<QPair<QString, QJsonObject>> pending;
    for (const QJsonValue &itemValue : page.value(QStringLiteral("Items")).toArray()) {
        const QJsonObject entry = itemValue.toObject();
        const QString fullClassName = entry.value(QStringLiteral("ClassName")).toString();
        QJsonParseError itemError{};
        const QJsonObject obj = QJsonDocument::fromJson(
                                    entry.value(QStringLiteral("Json")).toString().toUtf8(),
                                    &itemError)
                                    .object();
        if (obj.isEmpty()) {
            ++skipped[kindName(fullClassName) + QStringLiteral("（Json 解析失败）")];
            continue;
        }
        pending.push_back({fullClassName, obj});
    }
    // 导入的每个 DrawGroup 分配一个组号（从 1 递增；嵌套组会得到自己的新号）。
    int importGroupCounter = 0;
    // 子项在 pending 里的下标区间 → 组号（展开时记录，解码子项时读取）。
    struct GroupSpan {
        int first;
        int second;
        int third;
    };
    QVector<GroupSpan> groupSpans;
    for (int qi = 0; qi < pending.size(); ++qi) {
        const QString fullClassName = pending.at(qi).first;
        const QString className = kindName(fullClassName);
        const QJsonObject obj = pending.at(qi).second;
        int childGroupId = 0;
        if (className == QLatin1String("DrawGroup")) {
            // §10.47：DrawGroup 展开为扁平子项（不保留容器），子项打同一组号，
            // 导入后仍作为整组参与选中/移动；保存时天然扁平写回。
            const QJsonArray childs = obj.value(QStringLiteral("Childs"))
                                          .toObject()
                                          .value(QStringLiteral("$values"))
                                          .toArray();
            int added = 0;
            const int gid = ++importGroupCounter;
            for (const QJsonValue &childValue : childs) {
                const QJsonObject child = childValue.toObject();
                QString childType = child.value(QStringLiteral("$type")).toString();
                const int comma = childType.indexOf(QLatin1Char(','));
                if (comma >= 0)
                    childType = childType.left(comma);
                if (kindName(childType).isEmpty())
                    continue;
                pending.push_back({childType, child});
                ++added;
            }
            if (added == 0)
                ++skipped[className];
            // 组号记到「本组第一个子项在队列里的下标」映射：子项解码时读取。
            // 简单起见用区间：第一个子项下标 = qi+1（若本组有子项入队），
            // 通过 groupSpans 记录 [start, end) → gid。
            if (added > 0)
                groupSpans.push_back({int(pending.size()) - added, int(pending.size()), gid});
            continue;
        }
        for (const GroupSpan &span : groupSpans)
            if (qi >= span.first && qi < span.second)
                childGroupId = span.third;
        const double k = 1.0 / result.pxPerMm;
        CanvasItem item;
        item.groupId = childGroupId;
        // 数据绑定字段对所有类型都通用（原版对象的 DataColumn/DataColumnName）。
        item.dataColumn = obj.value(QStringLiteral("DataColumn")).toString();
        item.dataColumnName = obj.value(QStringLiteral("DataColumnName")).toString();
        if (className == QLatin1String("DrawText")) {
            item.kind = CanvasKind::Text;
            item.boxMm = boundsToMm(obj, result.pxPerMm);
            item.text = obj.value(QStringLiteral("Text")).toString();
            item.text.remove(QChar(0));
            const QJsonObject font = obj.value(QStringLiteral("FontFormat")).toObject();
            item.bold = font.value(QStringLiteral("Bold")).toBool();
            item.italic = font.value(QStringLiteral("Italic")).toBool();
            item.underline = font.value(QStringLiteral("Underline")).toBool();
            item.rotationDeg = obj.value(QStringLiteral("RotationAngle")).toInt();
            // §10.41 共享变量三字段（数据源页只给 DrawText/DrawBarCode/DrawRfid，
            // 本工程没有 RFID；其余类型字段留在 rawJson 里保真即可）。
            // VarElement '1'..'9' = 数据源「变量」；缺省（原版 null 不输出）= 常量。
            item.varElement = obj.value(QStringLiteral("VarElement")).toString();
            item.isSharedVariable = obj.value(QStringLiteral("IsSharedVariable")).toBool();
            item.sharedVariableType = obj.value(QStringLiteral("SharedVariableType")).toInt(0);
            if (item.text.trimmed().isEmpty() || item.boxMm.isEmpty()) {
                ++skipped[className];
                continue;
            }
        } else if (className == QLatin1String("DrawBarCode")) {
            item.kind = CanvasKind::Barcode;
            item.boxMm = boundsToMm(obj, result.pxPerMm);
            item.text = obj.value(QStringLiteral("Content")).toString();
            // 码制：原版对象 JSON 的 BarcodeFormat（ZXing 枚举值，样本 16 = CODE_128）。
            // 缺字段/非法值 → 原版 .NET 反序列化落在属性初始值 CODE_39(4)
            //（反编译 DrawBarCode.cs：BarcodeFormat { get; set; } = BarcodeFormat.CODE_39）。
            const QJsonValue fmt = obj.value(QStringLiteral("BarcodeFormat"));
            item.barcodeFormat = fmt.isString() ? fmt.toString().toInt() : fmt.toInt(4);
            if (item.barcodeFormat <= 0)
                item.barcodeFormat = 4;
            // 「设置」页字段（§10.37，反编译 DrawBarCode.cs 86-109 属性初始值）：
            // Align=1 居中 / CharSize=1f / Excursion=0f / ShowStartEndChars=false。
            item.rotationDeg = obj.value(QStringLiteral("RotationAngle")).toInt();
            item.barcodeAlign = obj.value(QStringLiteral("Align")).toInt(1);
            item.barcodeCharSize = obj.value(QStringLiteral("CharSize")).toDouble(1.0);
            if (item.barcodeCharSize <= 0.0)
                item.barcodeCharSize = 1.0;
            // Excursion 原版按 96dpi 像素参与渲染（cs:1074 乘 DPIX/96），换算成 mm 存。
            item.barcodeExcursionMm =
                obj.value(QStringLiteral("Excursion")).toDouble(0.0) * 25.4 / 96.0;
            item.barcodeShowStartEndChars =
                obj.value(QStringLiteral("ShowStartEndChars")).toBool();
            // PureBarcode 在 BarcodeOptions 里（cs:385/1072 的用法）。
            item.barcodePureBarcode = obj.value(QStringLiteral("BarcodeOptions"))
                                          .toObject()
                                          .value(QStringLiteral("PureBarcode"))
                                          .toBool();
            // §10.41 共享变量三字段（同 DrawText 分支；kTemplateDrawBarCode 样本
            // 缺这两字段 → 缺省 false/0，与原版反序列化初始值一致）。
            item.varElement = obj.value(QStringLiteral("VarElement")).toString();
            item.isSharedVariable = obj.value(QStringLiteral("IsSharedVariable")).toBool();
            item.sharedVariableType = obj.value(QStringLiteral("SharedVariableType")).toInt(0);
            // 原版 JSON bounds 存的是旋转后的可视包围盒（ChangeRotationAngle 改写
            // Bounds、NoRotationBounds getter 反算未旋转框，DrawHelper.cs:78-95
            // 90/270 对调宽高、0/180 不变）；本工程 boxMm 是未旋转框 —— 还原。
            if (item.rotationDeg % 180 != 0 && !item.boxMm.isEmpty()) {
                const QPointF c = item.boxMm.center();
                item.boxMm = QRectF(c.x() - item.boxMm.height() / 2.0,
                                    c.y() - item.boxMm.width() / 2.0,
                                    item.boxMm.height(), item.boxMm.width());
            }
            if (item.text.isEmpty() || item.boxMm.isEmpty()) {
                ++skipped[className];
                continue;
            }
        } else if (className == QLatin1String("DrawImage")) {
            const QString data = obj.value(QStringLiteral("FileData")).toString();
            if (data.isEmpty()) {
                ++skipped[QStringLiteral("DrawImage（没有内嵌位图）")];
                continue;
            }
            const QImage image = QImage::fromData(QByteArray::fromBase64(data.toLatin1()));
            if (image.isNull()) {
                ++skipped[className];
                continue;
            }
            item.kind = CanvasKind::Image;
            item.boxMm = boundsToMm(obj, result.pxPerMm);
            item.image = image;
        } else if (className == QLatin1String("DrawLine")) {
            const QPointF start = pointMm(obj.value(QStringLiteral("StartPoint")).toObject(),
                                          result.pxPerMm);
            const QPointF end = pointMm(obj.value(QStringLiteral("EndPoint")).toObject(),
                                        result.pxPerMm);
            item.kind = CanvasKind::Line;
            item.boxMm = QRectF(start, end).normalized();
            item.antiDiagonal =
                (end.x() - start.x()) * (end.y() - start.y()) < 0.0;
            item.strokeMm = qMax(0.1, obj.value(QStringLiteral("PenWidth")).toDouble(2.0) * k);
        } else if (className == QLatin1String("DrawRectangle") ||
                   className == QLatin1String("DrawRoundRectangle")) {
            item.kind = CanvasKind::Rect;
            item.boxMm = boundsToMm(obj, result.pxPerMm);
            item.strokeMm = qMax(0.1, obj.value(QStringLiteral("PenWidth")).toDouble(1.0) * k);
        } else if (className == QLatin1String("DrawDecorativeFrame")) {
            item.kind = CanvasKind::Frame;
            item.boxMm = boundsToMm(obj, result.pxPerMm);
            // .sef 里就带着 8 个花边部件，直接还原成 FrameMotif。
            FrameMotif motif;
            motif.name = obj.value(QStringLiteral("SudokuType")).toString();
            const QJsonArray parts =
                obj.value(QStringLiteral("SudokuPathDatas")).toObject()
                    .value(QStringLiteral("$values")).toArray();
            for (const QJsonValue &partValue : parts) {
                const QJsonObject partObj = partValue.toObject();
                SymbolPath part;
                part.category = motif.name;
                part.name = motif.name;
                const QJsonArray coords =
                    partObj.value(QStringLiteral("Points")).toObject()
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
            if (!motif.isValid()) {
                ++skipped[className];
                continue;
            }
            item.frame = motif;
        } else if (className == QLatin1String("DrawTable")) {
            // Cells 是 "行-列" 键的字典，每格里一个 DrawText。
            const QJsonObject cells = obj.value(QStringLiteral("Cells")).toObject();
            int rows = 0;
            int cols = 0;
            QVector<QPair<QPair<int, int>, QString>> texts;
            QRectF tableBox = boundsToMm(obj, result.pxPerMm);
            for (auto it = cells.begin(); it != cells.end(); ++it) {
                if (it.key().startsWith(QLatin1Char('$')))
                    continue;
                const QJsonObject cell = it.value().toObject();
                const int row = cell.value(QStringLiteral("RowIndex")).toInt();
                const int col = cell.value(QStringLiteral("ColumnIndex")).toInt();
                rows = qMax(rows, row + 1);
                cols = qMax(cols, col + 1);
                const QJsonObject cellText = cell.value(QStringLiteral("DrawText")).toObject();
                QString text = cellText.value(QStringLiteral("Text")).toString();
                text.remove(QChar(0));
                texts.push_back({{row, col}, text});
                const QRectF cellBounds = boundsToMm(cellText, result.pxPerMm);
                if (tableBox.isEmpty() && !cellBounds.isEmpty())
                    tableBox = cellBounds;
                else if (!cellBounds.isEmpty())
                    tableBox = tableBox.united(cellBounds);
            }
            if (rows == 0 || cols == 0) {
                ++skipped[className];
                continue;
            }
            item.kind = CanvasKind::Table;
            item.boxMm = tableBox;
            item.rows = rows;
            item.cols = cols;
            item.strokeMm = qMax(0.1, obj.value(QStringLiteral("PenWidth")).toDouble(1.0) * k);
            item.cells = QVector<QString>(rows * cols);
            for (const auto &pair : texts) {
                const int i = pair.first.first * cols + pair.first.second;
                if (i >= 0 && i < item.cells.size())
                    item.cells[i] = pair.second;
            }
            // 逐行/逐列行高列宽（原型自定模型的还原口）：原版保存端把内部线
            // 全量写进 TableLinesHorizontal/Vertical（22/22 在野样本，合并区
            // 内部线也保留），条数与 rows-1/cols-1 一致时按线位推每行/列分数
            //（线位相对盒顶/左取比例，行高 = 相邻线差）；条数不符（异常档）
            // 不设分数 = 均分回退。
            {
                const auto readFracs = [&](const char *linesKey, bool horizontal,
                                           int n) -> QVector<double> {
                    const QJsonArray lines = obj.value(QLatin1String(linesKey))
                                                 .toObject()
                                                 .value(QStringLiteral("$values")).toArray();
                    if (lines.size() != n - 1 || tableBox.height() <= 0.0
                        || tableBox.width() <= 0.0)
                        return {};
                    QVector<double> cuts;
                    for (const QJsonValue &v : lines) {
                        const QJsonObject line = v.toObject();
                        const double atMm = line.value(QStringLiteral("StartPoint"))
                                                .toObject()
                                                .value(horizontal ? QStringLiteral("Y")
                                                                  : QStringLiteral("X"))
                                                .toDouble()
                                            / result.pxPerMm;
                        const double f = horizontal
                                             ? (atMm - tableBox.top())
                                                   / tableBox.height()
                                             : (atMm - tableBox.left())
                                                   / tableBox.width();
                        if (f <= 0.0 || f >= 1.0
                            || (!cuts.isEmpty() && f <= cuts.last() + 1e-6))
                            return {};
                        cuts.push_back(f);
                    }
                    QVector<double> fracs(n);
                    double prev = 0.0;
                    for (int r = 0; r < n - 1; ++r) {
                        fracs[r] = cuts.at(r) - prev;
                        prev = cuts.at(r);
                    }
                    fracs[n - 1] = 1.0 - prev;
                    return fracs;
                };
                item.rowFracs = readFracs("TableLinesHorizontal", true, rows);
                item.colFracs = readFracs("TableLinesVertical", false, cols);
            }
            // §10.42 合并区（MergedCells = List<MergedCell>）：span 取区内格的
            // RowIndex/ColumnIndex min/max（不用区 Bounds 除网格，防舍入）；锚 =
            // 左上格；uuid 原样带回（保存时回写 MergedCell.Uuid）。覆盖格文本
            // 已按普通格收进 cells（残文），拆分后能复原；合并区内部线照写
            //（22/22 在野样本：原版合并区内部线在 TableLines* 里全保留，渲染端
            // 才按区跳过）。
            const QJsonValue mergedValue = obj.value(QStringLiteral("MergedCells"));
            QJsonArray mergedArray;
            if (mergedValue.isObject())
                mergedArray = mergedValue.toObject().value(QStringLiteral("$values")).toArray();
            else if (mergedValue.isArray())
                mergedArray = mergedValue.toArray();
            for (const QJsonValue &mergedEntry : mergedArray) {
                const QJsonObject merged = mergedEntry.toObject();
                const QJsonValue regionCellsValue = merged.value(QStringLiteral("Cells"));
                QJsonArray regionCells;
                if (regionCellsValue.isObject())
                    regionCells = regionCellsValue.toObject()
                                      .value(QStringLiteral("$values")).toArray();
                else if (regionCellsValue.isArray())
                    regionCells = regionCellsValue.toArray();
                int r0 = 1 << 30;
                int r1 = -1;
                int c0 = 1 << 30;
                int c1 = -1;
                for (const QJsonValue &cellValue : regionCells) {
                    const QJsonObject cell = cellValue.toObject();
                    const int cr = cell.value(QStringLiteral("RowIndex")).toInt();
                    const int cc = cell.value(QStringLiteral("ColumnIndex")).toInt();
                    r0 = qMin(r0, cr);
                    r1 = qMax(r1, cr);
                    c0 = qMin(c0, cc);
                    c1 = qMax(c1, cc);
                }
                if (r1 < r0 || c1 < c0)
                    continue;
                CanvasItem::TableMerge merge;
                merge.span = QRect(c0, r0, c1 - c0 + 1, r1 - r0 + 1);
                merge.uuid = merged.value(QStringLiteral("Uuid")).toString();
                item.merges.push_back(merge);
            }
        } else if (className == QLatin1String("DrawSerialNumber")) {
            // §10.40：序号对象（原版 DrawSerialNumber）。渲染文本不读 JSON 的
            // Text —— 画布/导出统一按 SN 字段现算（= 原版 BuildText 口径）；
            // 字段名按反编译属性全表，缺省 = .ctor 默认（SNStyle=1、Interval=1、
            // SNIndex=0；StartValue/EndValue 原版默认是混淆串不可读 → 本工程
            // "0"/"999"）。整份 JSON 在下面统一带回（保存保真）。
            item.kind = CanvasKind::Serial;
            item.boxMm = boundsToMm(obj, result.pxPerMm);
            const QJsonObject serialFont = obj.value(QStringLiteral("FontFormat")).toObject();
            item.bold = serialFont.value(QStringLiteral("Bold")).toBool();
            item.italic = serialFont.value(QStringLiteral("Italic")).toBool();
            item.underline = serialFont.value(QStringLiteral("Underline")).toBool();
            item.rotationDeg = obj.value(QStringLiteral("RotationAngle")).toInt();
            item.snStyle = obj.value(QStringLiteral("SNStyle")).toInt(1);
            item.snInterval = obj.value(QStringLiteral("Interval")).toDouble(1.0);
            item.snIndex = obj.value(QStringLiteral("SNIndex")).toInt(0);
            item.snPrefix = obj.value(QStringLiteral("PrefixContent")).toString();
            item.snSuffix = obj.value(QStringLiteral("SuffixContent")).toString();
            item.snStart = obj.value(QStringLiteral("StartValue")).toString();
            item.snEnd = obj.value(QStringLiteral("EndValue")).toString();
            // Values（List<string>）：Newtonsoft 的 List`1 序列化是
            // {"$type":…,"$values":[…]}（样本 CharacterAttributes 同款）；兼容裸数组。
            const QJsonValue valuesValue = obj.value(QStringLiteral("Values"));
            QJsonArray valueArray;
            if (valuesValue.isObject())
                valueArray = valuesValue.toObject().value(QStringLiteral("$values")).toArray();
            else if (valuesValue.isArray())
                valueArray = valuesValue.toArray();
            for (const QJsonValue &value : valueArray)
                item.snValues.push_back(value.toString());
            if (item.boxMm.isEmpty()) {
                ++skipped[className];
                continue;
            }
        } else if (className == QLatin1String("DrawTagMark")) {
            // §10.40：标识对象（原版 DrawTagMark）。PathData（System.Drawing.
            // Drawing2D.PathData）：Points = PointF[]（包一层 {"$type":…,"$values":
            // […]}，元素 {X,Y}）；Types = byte[]，样本里 byte[] 的序列化是
            // {"$type":"System.Byte[], mscorlib","$value":"base64"}（
            // DrawDecorativeFrame.json 实证），兼容 $values 数字数组与裸 base64 串。
            // 读不出有效路径就跳过并计数（warning 走 skipped 汇总）。
            item.kind = CanvasKind::Mark;
            item.boxMm = boundsToMm(obj, result.pxPerMm);
            // FillMode：TagMarkForm「空心填充」复选框 chkFillMode.Checked ? 1 : 0
            //（IL 实证 tagmark-il2 282）；Draw 里 ==0 → FillPath 实心，否则描边
            // → 空心 = ≠0。
            item.markHollow = obj.value(QStringLiteral("FillMode")).toInt(0) != 0;
            const QJsonObject pathData = obj.value(QStringLiteral("PathData")).toObject();
            SymbolPath mark;
            mark.category = QStringLiteral("标识");
            mark.name = obj.value(QStringLiteral("Title")).toString();
            const QJsonValue pointsValue = pathData.value(QStringLiteral("Points"));
            QJsonArray coords;
            if (pointsValue.isObject())
                coords = pointsValue.toObject().value(QStringLiteral("$values")).toArray();
            else if (pointsValue.isArray())
                coords = pointsValue.toArray();
            for (const QJsonValue &point : coords) {
                const QJsonObject p = point.toObject();
                mark.points.push_back(QPointF(p.value(QStringLiteral("X")).toDouble(),
                                              p.value(QStringLiteral("Y")).toDouble()));
            }
            const QJsonValue typesValue = pathData.value(QStringLiteral("Types"));
            QByteArray typeBytes;
            if (typesValue.isObject()) {
                const QJsonObject typesObj = typesValue.toObject();
                if (typesObj.contains(QStringLiteral("$value")))
                    typeBytes = QByteArray::fromBase64(
                        typesObj.value(QStringLiteral("$value")).toString().toLatin1());
                else {
                    const QJsonArray typeArray =
                        typesObj.value(QStringLiteral("$values")).toArray();
                    for (const QJsonValue &t : typeArray)
                        typeBytes.append(char(quint8(t.toInt())));
                }
            } else if (typesValue.isArray()) {
                const QJsonArray typeArray = typesValue.toArray();
                for (const QJsonValue &t : typeArray)
                    typeBytes.append(char(quint8(t.toInt())));
            } else if (typesValue.isString()) {
                typeBytes = QByteArray::fromBase64(typesValue.toString().toLatin1());
            }
            for (char b : typeBytes)
                mark.types.push_back(int(quint8(b)));
            if (!mark.isValid() || item.boxMm.isEmpty()) {
                ++skipped[QStringLiteral("DrawTagMark（PathData 读不出有效路径）")];
                continue;
            }
            item.markPath = mark;
        } else if (className == QLatin1String("DrawShearBox")) {
            // §10.42 剪切框（原版 DrawShearBox）：PathData = 页面 px 坐标的矩形
            // 路径（bbox≈bounds，恒等映射）；颜色在 ColorFormat（名字串）——
            // A 描边 = LineColor、B 填充 = FillColor（样本 Transparent → 不填充）。
            // 路径读不出有效数据时按 Mark 口径 skip（rawJson 里也没有可用路径）。
            item.kind = CanvasKind::Raw;
            item.boxMm = boundsToMm(obj, result.pxPerMm);
            item.text = obj.value(QStringLiteral("Title")).toString();
            item.strokeMm = qMax(0.1, obj.value(QStringLiteral("PenWidth")).toDouble(1.0) * k);
            SymbolPath pathA;
            if (decodePathData(obj.value(QStringLiteral("PathData")).toObject(), &pathA)) {
                // 路径点在页面 px（bbox≈bounds，恒等映射）——换算成 mm 存进
                // 模型，保存时按新 DPI 重写 PathData（11.8 模板往返后路径才
                // 能跟着 bounds 一起缩放）。渲染只看相对形状（bbox→boxMm
                // 独立轴拉伸），存 mm 不影响。
                for (QPointF &pt : pathA.points)
                    pt *= k;
                pathA.category = QStringLiteral("剪切框");
                pathA.name = item.text;
                item.markPath = pathA;
            }
            const QJsonObject colorFormat = obj.value(QStringLiteral("ColorFormat")).toObject();
            item.markColorA = colorFromName(colorFormat.value(QStringLiteral("LineColor")));
            item.markColorB = colorFromName(colorFormat.value(QStringLiteral("FillColor")));
            if (!item.markPath.isValid() || item.boxMm.isEmpty()) {
                ++skipped[QStringLiteral("DrawShearBox（PathData 读不出有效路径）")];
                continue;
            }
        } else if (className == QLatin1String("DrawPowerIdentification")) {
            // §10.42 电力电信标识（原版 DrawPowerIdentification）：路径点在自有
            // 空间（约 0..240，同一路径数据被不同 bounds 拉伸，非等比）——渲染
            // 统一「路径∪bbox → boxMm 独立轴拉伸」。A = PathData（描边）、
            // B = PathDataB（填充，可为 JSON null，bp-03-3 实证）；颜色 = 顶层
            // ColorA/ColorB 名串（ColorB 恒黑，先 B 后 A 防红描边被盖）。
            item.kind = CanvasKind::Raw;
            item.boxMm = boundsToMm(obj, result.pxPerMm);
            item.text = obj.value(QStringLiteral("Title")).toString();
            item.strokeMm = qMax(0.1, obj.value(QStringLiteral("PenWidth")).toDouble(1.0) * k);
            SymbolPath pathA;
            if (decodePathData(obj.value(QStringLiteral("PathData")).toObject(), &pathA)) {
                pathA.category = QStringLiteral("电力电信标识");
                pathA.name = item.text;
                item.markPath = pathA;
            }
            if (!obj.value(QStringLiteral("PathDataB")).isNull()) {
                SymbolPath pathB;
                if (decodePathData(obj.value(QStringLiteral("PathDataB")).toObject(), &pathB)) {
                    pathB.category = QStringLiteral("电力电信标识");
                    pathB.name = item.text;
                    item.markPathB = pathB;
                }
            }
            item.markColorA = colorFromName(obj.value(QStringLiteral("ColorA")));
            item.markColorB = colorFromName(obj.value(QStringLiteral("ColorB")));
            if (!item.markPath.isValid() || item.boxMm.isEmpty()) {
                ++skipped[QStringLiteral("DrawPowerIdentification（PathData 读不出有效路径）")];
                continue;
            }
        } else if (className == QLatin1String("DrawSymbol")) {
            // §10.42 字符符号（原版 DrawSymbol）：字形数据在安装机的
            // Kata Symbol.ttf（SymbolPath 字段是安装机绝对路径，不随安装包
            // 分发）→ 不解码字形，画布画占位框（虚线 + Title + CharStr，
            // CharStr 从 rawJson 取）；rawJson 整份带回，保存时只改几何。
            item.kind = CanvasKind::Raw;
            item.boxMm = boundsToMm(obj, result.pxPerMm);
            item.text = obj.value(QStringLiteral("Title")).toString();
            if (item.boxMm.isEmpty()) {
                ++skipped[className];
                continue;
            }
        } else {
            ++skipped[className];
            continue;
        }

        if (item.boxMm.isEmpty() && item.kind != CanvasKind::Line)
            item.boxMm.setSize(QSizeF(1.0, 1.0));
        // 整份带上原对象 JSON：保存时拷贝再改数值（§10.35 保真往返）。
        // ClassName 也要完整回写 —— 原版按「Supvan.LibCore.DrawObjects.Xxx」找类型。
        item.rawJson = obj;
        item.rawClassName = fullClassName;
        // 锁定态（2026-12-09）：对象级 "Locked" 字段实证（DrawText.json 顶层），
        // 原版 false 省略该键 —— toBool() 缺省即 false，语义一致。
        item.locked = obj.value(QStringLiteral("Locked")).toBool();
        result.items.push_back(item);
    }
    for (auto it = skipped.begin(); it != skipped.end(); ++it)
        result.skipped << QStringLiteral("%1×%2").arg(it.key()).arg(it.value());
    result.imported = result.items.size();
    result.ok = true;
    return result;
}
