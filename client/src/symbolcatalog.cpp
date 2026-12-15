#include "symbolcatalog.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QPainter>

QRectF SymbolPath::bounds() const
{
    if (points.isEmpty())
        return QRectF();
    // 不能用 QRectF::united() 累加零尺寸的框：点落在原点时那个框 isNull()，
    // united() 会当成「没有框」直接返回另一个，结果 bounds 是空的（符号画不出来）。
    double minX = points.first().x();
    double maxX = minX;
    double minY = points.first().y();
    double maxY = minY;
    for (const QPointF &p : points) {
        minX = qMin(minX, p.x());
        maxX = qMax(maxX, p.x());
        minY = qMin(minY, p.y());
        maxY = qMax(maxY, p.y());
    }
    return QRectF(minX, minY, maxX - minX, maxY - minY);
}

QVector<SymbolPath> loadSymbolCatalog(const QString &path, QString *error)
{
    QVector<SymbolPath> out;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("打不开符号库 %1").arg(path);
        return out;
    }
    const QByteArray raw = file.readAll();
    file.close();
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (doc.isNull() || !doc.isArray()) {
        if (error)
            *error = QStringLiteral("解析 %1 失败：%2").arg(path, parseError.errorString());
        return out;
    }
    const QJsonArray array = doc.array();
    out.reserve(array.size());
    for (const QJsonValue &value : array) {
        const QJsonObject obj = value.toObject();
        SymbolPath symbol;
        symbol.category = obj.value(QStringLiteral("c")).toString();
        symbol.name = obj.value(QStringLiteral("n")).toString();
        symbol.winding = obj.value(QStringLiteral("f")).toString() == QLatin1String("W");
        const QJsonArray coords = obj.value(QStringLiteral("p")).toArray();
        const QJsonArray types = obj.value(QStringLiteral("t")).toArray();
        symbol.points.reserve(coords.size() / 2);
        for (int i = 0; i + 1 < coords.size(); i += 2)
            symbol.points.push_back(QPointF(coords.at(i).toDouble(), coords.at(i + 1).toDouble()));
        symbol.types.reserve(types.size());
        for (const QJsonValue &t : types)
            symbol.types.push_back(t.toInt());
        if (symbol.isValid())
            out.push_back(symbol);
    }
    return out;
}

QPainterPath symbolPath(const SymbolPath &symbol)
{
    QPainterPath path;
    path.setFillRule(symbol.winding ? Qt::WindingFill : Qt::OddEvenFill);
    const int count = qMin(symbol.points.size(), symbol.types.size());
    int i = 0;
    while (i < count) {
        const QPointF point = symbol.points.at(i);
        const int type = symbol.types.at(i);
        const int kind = type & 0x07;
        const bool close = type & 0x80;
        if (kind == 0) { // 子路径起点
            path.moveTo(point);
            if (close)
                path.closeSubpath();
            ++i;
        } else if (kind == 1) { // 直线
            path.lineTo(point);
            if (close)
                path.closeSubpath();
            ++i;
        } else if (kind == 3) {
            // GDI+ 的三次贝塞尔：连续三个 type=3 的点，前两个是控制点、第三个是终点
            // （曲线起点是上一个点）。终点上的 0x80 表示这条子路径闭合。
            if (i + 2 < count) {
                path.cubicTo(symbol.points.at(i), symbol.points.at(i + 1), symbol.points.at(i + 2));
                if (symbol.types.at(i + 2) & 0x80)
                    path.closeSubpath();
                i += 3;
            } else {
                path.lineTo(point);
                ++i;
            }
        } else {
            path.moveTo(point);
            ++i;
        }
    }
    return path;
}

void drawSymbol(QPainter &painter, const SymbolPath &symbol, const QRectF &boxPx,
                const QColor &color)
{
    if (!symbol.isValid() || boxPx.isEmpty())
        return;
    const QRectF bounds = symbol.bounds();
    if (bounds.width() <= 0.0 && bounds.height() <= 0.0)
        return;
    // 等比缩放到框里并居中（符号自己的坐标 → 目标框）。
    const double scale = qMin(bounds.width() > 0.0 ? boxPx.width() / bounds.width() : 1e9,
                              bounds.height() > 0.0 ? boxPx.height() / bounds.height() : 1e9);
    const double w = bounds.width() * scale;
    const double h = bounds.height() * scale;
    painter.save();
    painter.translate(boxPx.center().x() - w / 2.0 - bounds.left() * scale,
                      boxPx.center().y() - h / 2.0 - bounds.top() * scale);
    painter.scale(scale, scale);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawPath(symbolPath(symbol));
    painter.restore();
}
