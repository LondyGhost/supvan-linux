#pragma once

#include <QColor>
#include <QPainterPath>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector>

class QPainter;

// 符号库的一条记录：GDI+ GraphicsPath 风格的「点数组 + 点类型数组」。
//
// 数据文件 `symbols.json` 是 {c,n,f,o,p,t} 数组：c=分类、n=名称、f=填充模式、
// o=偏移、p=交替的 x,y 坐标、t=PathPointType。仓库不附带这份第三方素材，
// 运行时用 --symbols 指定自己合法持有的文件；缺失时符号面板为空，其余功能可用。
struct SymbolPath {
    QString category;
    QString name;
    QVector<QPointF> points; // 符号自己的坐标系（约 0..500，不是毫米）
    QVector<int> types;      // GDI+ PathPointType：0=起点 1=直线 3=贝塞尔，0x80=子路径闭合
    bool winding = false;    // true = Winding 填充，false = Alternate（偶奇）

    bool isValid() const { return !points.isEmpty() && points.size() == types.size(); }
    QRectF bounds() const;
};

// 读 symbols.json。失败时返回空并写 error（调用方决定怎么提示）。
QVector<SymbolPath> loadSymbolCatalog(const QString &path, QString *error);

// 点 + 类型 → QPainterPath：贝塞尔按 GDI+ 的分组还原（一个 3 后面跟两个控制点），
// 类型高位 0x80 表示该点子路径闭合。
QPainterPath symbolPath(const SymbolPath &symbol);

// 把符号等比缩放着色画进 boxPx：保持宽高比、在框里居中。
void drawSymbol(QPainter &painter, const SymbolPath &symbol, const QRectF &boxPx,
                const QColor &color = QColor(0, 0, 0));
