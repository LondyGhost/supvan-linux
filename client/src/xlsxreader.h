#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

// 一份表格数据：表头 + 若干行。
//
// 原版用 EPPlus/NPOI 读 xls/xlsx，把对象绑到列上（对象字段 DataColumn/DataColumnName），
// 打印时按行替换（打印设置里的 Excel打印范围 / Excel打印份数）。这里只做**读取**这一半：
//   - `.xlsx`：自己解 ZIP（zlib inflate）+ QXmlStreamReader 读 worksheet/sharedStrings，
//     不引第三方库；
//   - `.csv/.txt`：逗号/分号/制表符分隔的纯文本兜底（原版没有，但省得你为了试功能去另存）。
struct ExcelTable {
    bool ok = false;
    QString error;
    QString sheetName;
    QStringList headers;             // 第一行当表头：原版就是按这个中文名绑定 DataColumn 的
    QVector<QStringList> rows;       // 数据行（与 headers 等长，缺的补空串）

    int columnIndex(const QString &header) const;
};

ExcelTable readXlsx(const QString &path);
ExcelTable readXls(const QString &path);   // .xls（老式 BIFF8，自解 OLE2 + 记录流）
ExcelTable readCsv(const QString &path);

// 按后缀挑一个读法（.xlsx → readXlsx，.xls → readXls，其它 → readCsv）。
ExcelTable readExcelTable(const QString &path);

// 最小 ZIP 读取（xlsxreader.cpp 匿名 namespace 里的实现，2026-12-09 起给
// .docx 导入复用——.docx 同样是个 ZIP）。name 精确匹配中央目录条目；找到返回
// 解压后的全部字节，找不到返回空 QByteArray。
QByteArray zipEntry(const QByteArray &zip, const QString &name);

// 「Excel打印范围」文本 → 0 基行号（按数据行算，不含表头）。
//   空 = 全部数据行；"1" / "1,3,5-12" / "2-4,7" 这类写法与原版同语法。
// 越界、倒序区间、非数字都会写 error 并返回 false——连续打印宁可停下也别乱打。
bool parseExcelPrintRange(const QString &text, int rowCount, QVector<int> *rows, QString *error);

// 「打印份数按照Excel设置的份数」：从表里找一列份数（份数/打印份数/数量/张数/copies/qty），
// 取这一行的整数份数，夹在 1..9999。没有这一列或值不是数字时用 fallback。
int excelRowCopies(const ExcelTable &table, int rowIndex, int fallback);
