#include "framecatalog.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QTransform>

QVector<FrameMotif> loadFrameCatalog(const QString &path, QString *error)
{
    QVector<FrameMotif> out;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("打不开装饰框库 %1").arg(path);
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
    for (const QJsonValue &value : doc.array()) {
        const QJsonObject obj = value.toObject();
        FrameMotif motif;
        motif.name = obj.value(QStringLiteral("name")).toString();
        const QJsonArray parts = obj.value(QStringLiteral("parts")).toArray();
        for (const QJsonValue &partValue : parts) {
            const QJsonObject partObj = partValue.toObject();
            SymbolPath part;
            part.category = motif.name;
            part.name = motif.name;
            const QJsonArray coords = partObj.value(QStringLiteral("p")).toArray();
            for (int i = 0; i + 1 < coords.size(); i += 2)
                part.points.push_back(QPointF(coords.at(i).toDouble(), coords.at(i + 1).toDouble()));
            for (const QJsonValue &t : partObj.value(QStringLiteral("t")).toArray())
                part.types.push_back(t.toInt());
            if (part.isValid())
                motif.parts.push_back(part);
        }
        if (motif.isValid())
            out.push_back(motif);
    }
    return out;
}

FrameMotif symbolFrameMotif(const SymbolPath &symbol)
{
    FrameMotif motif;
    motif.name = QStringLiteral("%1/%2").arg(symbol.category, symbol.name);
    if (symbol.isValid()) {
        motif.parts.push_back(symbol);
        motif.symbolTile = true;
        motif.motifMm = 4.0;
    }
    return motif;
}

namespace {

// 把一个部件（单元路径）画进目标矩形：等比、居中。尺寸取部件自己的单元大小 × unitPx。
void drawPart(QPainter &painter, const SymbolPath &part, const QRectF &targetPx,
              const QColor &color)
{
    drawSymbol(painter, part, targetPx, color);
}

} // namespace

void drawFrame(QPainter &painter, const FrameMotif &motif, const QRectF &boxPx, double unitPx,
               const QColor &color)
{
    if (!motif.isValid() || boxPx.isEmpty() || unitPx <= 0.0)
        return;

    // 符号花边：一个部件在四边重复（左右两边转 90°）。
    if (motif.symbolTile) {
        const SymbolPath &part = motif.parts.first();
        const QRectF b = part.bounds();
        // 目标边长：motifMm > 0 时按它把图案压到固定大小（边长 = motifMm），否则用单元大小。
        double w = qMax(1.0, b.width() * unitPx);
        double h = qMax(1.0, b.height() * unitPx);
        if (motif.motifMm > 0.0 && b.width() > 0.0 && b.height() > 0.0) {
            const double target = motif.motifMm * unitPx;
            const double k = qMax(b.width(), b.height());
            w = b.width() / k * target;
            h = b.height() / k * target;
        }
        painter.save();
        // 上下边：正放，沿 x 均匀铺满
        const int nx = qMax(1, int(qRound(boxPx.width() / w)));
        const double pitchX = boxPx.width() / nx;
        for (int i = 0; i < nx; ++i) {
            const double cx = boxPx.left() + pitchX * (i + 0.5);
            drawPart(painter, part, QRectF(cx - w / 2, boxPx.top(), w, h), color);
            painter.save();
            painter.translate(cx, boxPx.bottom() - h / 2);
            painter.rotate(180.0);
            drawPart(painter, part, QRectF(-w / 2, -h / 2, w, h), color);
            painter.restore();
        }
        // 左右边：转 90°，沿 y 均匀铺满（去掉与角上重复的首尾各一个）
        const int ny = qMax(1, int(qRound(boxPx.height() / h)));
        const double pitchY = boxPx.height() / ny;
        for (int i = 0; i < ny; ++i) {
            const double cy = boxPx.top() + pitchY * (i + 0.5);
            painter.save();
            painter.translate(boxPx.left() + h / 2, cy);
            painter.rotate(90.0);
            drawPart(painter, part, QRectF(-w / 2, -h / 2, w, h), color);
            painter.restore();
            painter.save();
            painter.translate(boxPx.right() - h / 2, cy);
            painter.rotate(270.0);
            drawPart(painter, part, QRectF(-w / 2, -h / 2, w, h), color);
            painter.restore();
        }
        painter.restore();
        return;
    }

    // 内置样式：8 个部件。0 左上角 1 上 2 右上角 3 左 4 右 5 左下角 6 下 7 右下角。
    if (motif.parts.size() < 8)
        return;
    const auto sizePx = [unitPx](const SymbolPath &part) {
        const QRectF b = part.bounds();
        return QSizeF(qMax(1.0, b.width() * unitPx), qMax(1.0, b.height() * unitPx));
    };
    painter.save();
    const QSizeF lt = sizePx(motif.parts.at(0));
    const QSizeF rt = sizePx(motif.parts.at(2));
    const QSizeF lb = sizePx(motif.parts.at(5));
    const QSizeF rb = sizePx(motif.parts.at(7));

    // 四个角：右上 / 左下 / 右下 分别镜像
    drawPart(painter, motif.parts.at(0), QRectF(boxPx.left(), boxPx.top(), lt.width(), lt.height()), color);
    painter.save();
    painter.translate(boxPx.right(), boxPx.top());
    painter.scale(-1.0, 1.0);
    drawPart(painter, motif.parts.at(2), QRectF(0, 0, rt.width(), rt.height()), color);
    painter.restore();
    painter.save();
    painter.translate(boxPx.left(), boxPx.bottom());
    painter.scale(1.0, -1.0);
    drawPart(painter, motif.parts.at(5), QRectF(0, 0, lb.width(), lb.height()), color);
    painter.restore();
    painter.save();
    painter.translate(boxPx.right(), boxPx.bottom());
    painter.scale(-1.0, -1.0);
    drawPart(painter, motif.parts.at(7), QRectF(0, 0, rb.width(), rb.height()), color);
    painter.restore();

    // 上下边：沿 x 重复（角件之间）
    const double x0 = boxPx.left() + qMax(lt.width(), lb.width());
    const double x1 = boxPx.right() - qMax(rt.width(), rb.width());
    if (x1 > x0) {
        const QSizeF top = sizePx(motif.parts.at(1));
        const int nx = qMax(1, int(qRound((x1 - x0) / qMax(1.0, top.width()))));
        const double pitch = (x1 - x0) / nx;
        for (int i = 0; i < nx; ++i) {
            const double cx = x0 + pitch * (i + 0.5);
            drawPart(painter, motif.parts.at(1),
                     QRectF(cx - top.width() / 2, boxPx.top(), top.width(), top.height()), color);
            painter.save();
            painter.translate(cx, boxPx.bottom());
            painter.scale(1.0, -1.0);
            const QSizeF bottom = sizePx(motif.parts.at(6));
            drawPart(painter, motif.parts.at(6),
                     QRectF(-bottom.width() / 2, -bottom.height(), bottom.width(), bottom.height()),
                     color);
            painter.restore();
        }
    }
    // 左右边：沿 y 重复
    const double y0 = boxPx.top() + qMax(lt.height(), rt.height());
    const double y1 = boxPx.bottom() - qMax(lb.height(), rb.height());
    if (y1 > y0) {
        const QSizeF left = sizePx(motif.parts.at(3));
        const int ny = qMax(1, int(qRound((y1 - y0) / qMax(1.0, left.height()))));
        const double pitch = (y1 - y0) / ny;
        for (int i = 0; i < ny; ++i) {
            const double cy = y0 + pitch * (i + 0.5);
            drawPart(painter, motif.parts.at(3),
                     QRectF(boxPx.left(), cy - left.height() / 2, left.width(), left.height()), color);
            painter.save();
            painter.translate(boxPx.right(), cy);
            painter.scale(-1.0, 1.0);
            const QSizeF right = sizePx(motif.parts.at(4));
            drawPart(painter, motif.parts.at(4),
                     QRectF(-right.width(), -right.height() / 2, right.width(), right.height()), color);
            painter.restore();
        }
    }
    painter.restore();
}
