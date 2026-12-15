#pragma once

#include "symbolcatalog.h"

#include <QColor>
#include <QRectF>
#include <QString>
#include <QVector>

class QPainter;

// 装饰框：原版 `Supvan.LibCore.DrawObjects.DrawDecorativeFrame` 的模型。
//
// 原版的「装饰框」不是插一张图，而是一个**沿着标签四边铺花边的对象**：
// `SudokuPathDatas` 是 8 个单元路径 —— 0 左上角、1 上边、2 右上角、3 左边、
// 4 右边、5 左下角、6 下边、7 右下角（与那 8 个 SudokuPathData* 属性一一对应），
// 单元坐标 1 单位 ≈ 1 mm（从 `.sef` 模板实测：Easy2 的角件 4×4、边件 2×2）。
// 画的时候角件放四角、边件沿边重复，就得到「贴满标签四周」的那种装饰。
//
// 内置样式直接来自原版安装目录 `templates/**/*.sef` 里真实用到的 5 套定义；
// 另外补了一条「拿符号库里的符号当花边」（原版那种星形花边的数据不在安装包里，
// 属于自定义/未取证，所以给用户一条能自己凑出来的路）。
struct FrameMotif {
    QString name;
    QVector<SymbolPath> parts; // 8 个（内置样式）或 1 个（符号花边）
    bool symbolTile = false;   // true = 单个符号，四边都重复它（左右边转 90°）
    // 符号花边时每个图案的目标边长（mm）；0 = 用符号自己的单元大小。
    // 花边是「小图案密排」的观感（用户截图里那颗星约 4 mm），所以默认压到 4 mm。
    double motifMm = 0.0;

    bool isValid() const { return !parts.isEmpty(); }
};

// 读 frames.json（内置样式）。失败返回空并写 error。
QVector<FrameMotif> loadFrameCatalog(const QString &path, QString *error);

// 用符号库里的一条符号当花边。
FrameMotif symbolFrameMotif(const SymbolPath &symbol);

// 把装饰框画进 boxPx：unitPx = 1 个单位（≈1 mm）对应多少像素。
void drawFrame(QPainter &painter, const FrameMotif &motif, const QRectF &boxPx, double unitPx,
               const QColor &color = QColor(0, 0, 0));
