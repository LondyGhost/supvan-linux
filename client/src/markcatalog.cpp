#include "markcatalog.h"

#include <QHash>
#include <QStringList>

QStringList markCategoryTitles()
{
    // tagMarkTitles（TagMarkForm .cctor，IL 取证 2026-11-20）：16 类原文顺序。
    return {
        QStringLiteral("安全标志（2025最新版）"),
        QStringLiteral("安全标志（2008旧版）"),
        QStringLiteral("包装储运图示标志"),
        QStringLiteral("常用邮政设备图形符号"),
        QStringLiteral("道路交通标志"),
        QStringLiteral("公共信息标志用图形符号"),
        QStringLiteral("矿山安全标志"),
        QStringLiteral("旅游饭店用公共信息图形符号"),
        QStringLiteral("民用航空公共信息标志用图形符号"),
        QStringLiteral("铁路客运服务图形标志"),
        QStringLiteral("体育"),
        QStringLiteral("通讯"),
        QStringLiteral("电气电子"),
        QStringLiteral("标志"),
        QStringLiteral("动物"),
        QStringLiteral("认证标志"),
    };
}

QVector<MarkCategory> loadMarkCatalog(const QVector<SymbolPath> &symbols)
{
    QVector<MarkCategory> out;
    const QStringList titles = markCategoryTitles();
    // 标题 → c 字段的映射键：原版资源名里「（）」成了「_」（安全标志_2025最新版_）。
    auto resourceCategory = [](const QString &title) {
        QString key = title;
        // 全角括号是 UTF-8 多字节字符，不能写 QLatin1Char（多字节字符常量）。
        key.replace(QStringLiteral("（"), QStringLiteral("_"));
        key.replace(QStringLiteral("）"), QStringLiteral("_"));
        return key;
    };
    // 先按资源序建好索引（symbols.json 就是资源序，不排序保持原样）。
    QHash<QString, QVector<int>> byCategory;
    for (int i = 0; i < symbols.size(); ++i)
        byCategory[symbols.at(i).category].push_back(i);
    for (const QString &title : titles) {
        MarkCategory category;
        category.title = title;
        const QVector<int> &indices = byCategory.value(resourceCategory(title));
        for (int index : indices) {
            const SymbolPath &symbol = symbols.at(index);
            if (symbol.isValid())
                category.symbols.push_back(symbol);
        }
        out.push_back(category);
    }
    return out;
}
