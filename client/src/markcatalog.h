#pragma once

#include "symbolcatalog.h"

#include <QString>
#include <QVector>

// 「标识」对话框的数据源：复用 symbols.json 的矢量路径
// （{c,n,f,o,p,t}，c=分类、n=名称、p/t=路径点与类型），按分类分组。
//
// 分类标题是 16 类固定顺序；symbols.json 的 c 字段把「（」「）」换成了「_」
//（例：安全标志（2025最新版）→ 安全标志_2025最新版_），按同一规则对上。
struct MarkCategory {
    QString title;               // 对话框里显示的分类标题（tagMarkTitles 原文）
    QVector<SymbolPath> symbols; // 该分类下的符号（保持资源顺序，不排序）
};

// 16 类分类标题（.cctor 原文顺序；不变）。
QStringList markCategoryTitles();

// 从符号库里挑出标识分类：标题按上面那条替换规则匹配 c 字段；
// 某分类下路径无效的符号跳过；分类一个不缺时返回 16 项（含空分类）。
QVector<MarkCategory> loadMarkCatalog(const QVector<SymbolPath> &symbols);
