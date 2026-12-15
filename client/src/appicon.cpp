#include "appicon.h"

#include <QColor>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>
#include <QVector>

// 程序图标用矢量多边形绘制，任意尺寸都由 QPainter 重绘，避免小位图放大后发糊。
// 轮廓按 48×48 参考网格整理，缩放到 16–256 px 时边缘保持干净。
namespace {

constexpr double kIconUnits = 48.0; // 矢量坐标的参考边长

struct IconShape {
    int r, g, b;
    QVector<QPointF> points;
};

QVector<IconShape> iconShapes()
{
    QVector<IconShape> shapes;
    // red
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(15.00, 0.00), QPointF(14.00, 0.00), QPointF(14.00, 14.00), QPointF(0.00, 14.00), QPointF(0.00, 47.00), QPointF(4.00, 47.00), QPointF(4.00, 46.00), QPointF(8.00, 46.00), QPointF(8.00, 45.00), QPointF(11.00, 45.00), QPointF(11.00, 44.00), QPointF(13.00, 44.00), QPointF(13.00, 43.00), QPointF(15.00, 43.00), QPointF(15.00, 42.00), QPointF(17.00, 42.00), QPointF(17.00, 41.00), QPointF(19.00, 41.00), QPointF(19.00, 40.00), QPointF(20.00, 40.00), QPointF(20.00, 39.00), QPointF(21.00, 39.00), QPointF(21.00, 38.00), QPointF(22.00, 38.00), QPointF(22.00, 37.00), QPointF(23.00, 37.00), QPointF(23.00, 36.00), QPointF(24.00, 36.00), QPointF(24.00, 34.00), QPointF(25.00, 34.00), QPointF(25.00, 31.00), QPointF(24.00, 31.00), QPointF(24.00, 28.00), QPointF(23.00, 28.00), QPointF(23.00, 27.00), QPointF(22.00, 27.00), QPointF(22.00, 25.00), QPointF(21.00, 25.00), QPointF(21.00, 23.00), QPointF(20.00, 23.00), QPointF(20.00, 21.00), QPointF(19.00, 21.00), QPointF(19.00, 11.00), QPointF(20.00, 11.00), QPointF(20.00, 9.00), QPointF(21.00, 9.00), QPointF(21.00, 7.00), QPointF(22.00, 7.00), QPointF(22.00, 6.00), QPointF(23.00, 6.00), QPointF(23.00, 5.00), QPointF(24.00, 5.00), QPointF(24.00, 4.00), QPointF(26.00, 4.00), QPointF(26.00, 3.00), QPointF(27.00, 3.00), QPointF(27.00, 2.00), QPointF(29.00, 2.00), QPointF(29.00, 1.00), QPointF(30.00, 1.00), QPointF(30.00, 0.00), QPointF(15.00, 0.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(45.00, 0.00), QPointF(44.00, 0.00), QPointF(44.00, 1.00), QPointF(43.00, 1.00), QPointF(43.00, 5.00), QPointF(48.00, 5.00), QPointF(48.00, 0.00), QPointF(45.00, 0.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(41.00, 1.00), QPointF(40.00, 1.00), QPointF(40.00, 2.00), QPointF(37.00, 2.00), QPointF(37.00, 5.00), QPointF(42.00, 5.00), QPointF(42.00, 1.00), QPointF(41.00, 1.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(36.00, 3.00), QPointF(35.00, 3.00), QPointF(35.00, 4.00), QPointF(33.00, 4.00), QPointF(33.00, 5.00), QPointF(36.00, 5.00), QPointF(36.00, 3.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(30.00, 6.00), QPointF(29.00, 6.00), QPointF(29.00, 7.00), QPointF(28.00, 7.00), QPointF(28.00, 8.00), QPointF(27.00, 8.00), QPointF(27.00, 9.00), QPointF(26.00, 9.00), QPointF(26.00, 10.00), QPointF(25.00, 10.00), QPointF(25.00, 11.00), QPointF(30.00, 11.00), QPointF(30.00, 6.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(32.00, 6.00), QPointF(31.00, 6.00), QPointF(31.00, 11.00), QPointF(36.00, 11.00), QPointF(36.00, 6.00), QPointF(32.00, 6.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(38.00, 6.00), QPointF(37.00, 6.00), QPointF(37.00, 11.00), QPointF(42.00, 11.00), QPointF(42.00, 6.00), QPointF(38.00, 6.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(44.00, 6.00), QPointF(43.00, 6.00), QPointF(43.00, 11.00), QPointF(48.00, 11.00), QPointF(48.00, 6.00), QPointF(44.00, 6.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(26.00, 12.00), QPointF(25.00, 12.00), QPointF(25.00, 17.00), QPointF(30.00, 17.00), QPointF(30.00, 12.00), QPointF(26.00, 12.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(32.00, 12.00), QPointF(31.00, 12.00), QPointF(31.00, 17.00), QPointF(36.00, 17.00), QPointF(36.00, 12.00), QPointF(32.00, 12.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(38.00, 12.00), QPointF(37.00, 12.00), QPointF(37.00, 17.00), QPointF(42.00, 17.00), QPointF(42.00, 12.00), QPointF(38.00, 12.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(44.00, 12.00), QPointF(43.00, 12.00), QPointF(43.00, 17.00), QPointF(48.00, 17.00), QPointF(48.00, 12.00), QPointF(44.00, 12.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(24.00, 13.00), QPointF(23.00, 13.00), QPointF(23.00, 16.00), QPointF(24.00, 16.00), QPointF(24.00, 13.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(26.00, 18.00), QPointF(25.00, 18.00), QPointF(25.00, 20.00), QPointF(26.00, 20.00), QPointF(26.00, 22.00), QPointF(27.00, 22.00), QPointF(27.00, 23.00), QPointF(30.00, 23.00), QPointF(30.00, 18.00), QPointF(26.00, 18.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(32.00, 18.00), QPointF(31.00, 18.00), QPointF(31.00, 23.00), QPointF(36.00, 23.00), QPointF(36.00, 18.00), QPointF(32.00, 18.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(38.00, 18.00), QPointF(37.00, 18.00), QPointF(37.00, 23.00), QPointF(42.00, 23.00), QPointF(42.00, 18.00), QPointF(38.00, 18.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(44.00, 18.00), QPointF(43.00, 18.00), QPointF(43.00, 23.00), QPointF(48.00, 23.00), QPointF(48.00, 18.00), QPointF(44.00, 18.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(29.00, 24.00), QPointF(28.00, 24.00), QPointF(28.00, 26.00), QPointF(29.00, 26.00), QPointF(29.00, 29.00), QPointF(30.00, 29.00), QPointF(30.00, 24.00), QPointF(29.00, 24.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(32.00, 24.00), QPointF(31.00, 24.00), QPointF(31.00, 29.00), QPointF(36.00, 29.00), QPointF(36.00, 24.00), QPointF(32.00, 24.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(38.00, 24.00), QPointF(37.00, 24.00), QPointF(37.00, 29.00), QPointF(42.00, 29.00), QPointF(42.00, 24.00), QPointF(38.00, 24.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(44.00, 24.00), QPointF(43.00, 24.00), QPointF(43.00, 29.00), QPointF(48.00, 29.00), QPointF(48.00, 24.00), QPointF(44.00, 24.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(30.00, 30.00), QPointF(29.00, 30.00), QPointF(29.00, 35.00), QPointF(30.00, 35.00), QPointF(30.00, 30.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(32.00, 30.00), QPointF(31.00, 30.00), QPointF(31.00, 35.00), QPointF(36.00, 35.00), QPointF(36.00, 30.00), QPointF(32.00, 30.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(38.00, 30.00), QPointF(37.00, 30.00), QPointF(37.00, 35.00), QPointF(42.00, 35.00), QPointF(42.00, 30.00), QPointF(38.00, 30.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(44.00, 30.00), QPointF(43.00, 30.00), QPointF(43.00, 35.00), QPointF(46.00, 35.00), QPointF(46.00, 34.00), QPointF(47.00, 34.00), QPointF(47.00, 33.00), QPointF(48.00, 33.00), QPointF(48.00, 30.00), QPointF(44.00, 30.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(29.00, 36.00), QPointF(28.00, 36.00), QPointF(28.00, 38.00), QPointF(27.00, 38.00), QPointF(27.00, 40.00), QPointF(26.00, 40.00), QPointF(26.00, 41.00), QPointF(30.00, 41.00), QPointF(30.00, 36.00), QPointF(29.00, 36.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(32.00, 36.00), QPointF(31.00, 36.00), QPointF(31.00, 41.00), QPointF(36.00, 41.00), QPointF(36.00, 36.00), QPointF(32.00, 36.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(38.00, 36.00), QPointF(37.00, 36.00), QPointF(37.00, 41.00), QPointF(40.00, 41.00), QPointF(40.00, 40.00), QPointF(41.00, 40.00), QPointF(41.00, 39.00), QPointF(42.00, 39.00), QPointF(42.00, 36.00), QPointF(38.00, 36.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(44.00, 36.00), QPointF(43.00, 36.00), QPointF(43.00, 37.00), QPointF(44.00, 37.00), QPointF(44.00, 36.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(26.00, 42.00), QPointF(25.00, 42.00), QPointF(25.00, 47.00), QPointF(30.00, 47.00), QPointF(30.00, 42.00), QPointF(26.00, 42.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(32.00, 42.00), QPointF(31.00, 42.00), QPointF(31.00, 47.00), QPointF(34.00, 47.00), QPointF(34.00, 46.00), QPointF(35.00, 46.00), QPointF(35.00, 45.00), QPointF(36.00, 45.00), QPointF(36.00, 42.00), QPointF(32.00, 42.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(38.00, 42.00), QPointF(37.00, 42.00), QPointF(37.00, 43.00), QPointF(38.00, 43.00), QPointF(38.00, 42.00)}});
    shapes.push_back({0xCC, 0x00, 0x00, {QPointF(23.00, 43.00), QPointF(22.00, 43.00), QPointF(22.00, 44.00), QPointF(21.00, 44.00), QPointF(21.00, 45.00), QPointF(19.00, 45.00), QPointF(19.00, 46.00), QPointF(18.00, 46.00), QPointF(18.00, 47.00), QPointF(24.00, 47.00), QPointF(24.00, 43.00), QPointF(23.00, 43.00)}});
    // navy
    shapes.push_back({0x0A, 0x16, 0x60, {QPointF(14.00, 1.00), QPointF(13.00, 1.00), QPointF(13.00, 2.00), QPointF(12.00, 2.00), QPointF(12.00, 3.00), QPointF(11.00, 3.00), QPointF(11.00, 4.00), QPointF(10.00, 4.00), QPointF(10.00, 5.00), QPointF(9.00, 5.00), QPointF(9.00, 6.00), QPointF(8.00, 6.00), QPointF(8.00, 7.00), QPointF(7.00, 7.00), QPointF(7.00, 8.00), QPointF(6.00, 8.00), QPointF(6.00, 9.00), QPointF(5.00, 9.00), QPointF(5.00, 10.00), QPointF(4.00, 10.00), QPointF(4.00, 11.00), QPointF(3.00, 11.00), QPointF(3.00, 12.00), QPointF(2.00, 12.00), QPointF(2.00, 13.00), QPointF(1.00, 13.00), QPointF(1.00, 14.00), QPointF(14.00, 14.00), QPointF(14.00, 1.00)}});
    return shapes;
}

QPixmap renderIcon(int px)
{
    QPixmap pm(px, px);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(px / kIconUnits, px / kIconUnits);
    for (const IconShape &shape : iconShapes()) {
        QPainterPath path;
        path.setFillRule(Qt::OddEvenFill);
        for (const QPointF &pt : shape.points)
            path.lineTo(pt);
        path.closeSubpath();
        p.fillPath(path, QColor(shape.r, shape.g, shape.b));
    }
    p.end();
    return pm;
}

} // namespace

QIcon appIcon()
{
    QIcon icon;
    for (int px : {16, 22, 24, 32, 48, 64, 128, 256})
        icon.addPixmap(renderIcon(px));
    return icon;
}
