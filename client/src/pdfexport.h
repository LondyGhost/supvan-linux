#pragma once

#include "commandlang.h"
#include "papercatalog.h"

#include <QImage>
#include <QString>
#include <QVector>

class QPainter;

// PDF 导出用的图片对象：画布毫米框 + 位图。
struct PdfImage {
    double xMm = 0;
    double yMm = 0;
    double widthMm = 0;
    double heightMm = 0;
    QImage image;
};

// 按纸面尺寸（mm）导出 PDF：文本、条码、图片都用画布上的毫米坐标，
// 不套任何边距，打印出来与画布上看到的位置一致。
// 条码用与画布相同码制的模块串（CODE128/CODE39，§10.36）、条高与人眼可读行偏移绘制。
// rotationDeg：0 = 页面与画布同向（78×25）；90/270 = 整页转 90°，页面变 25×78，
// 用于 25 mm 宽的标签机（机头只有 25 mm，横向页进不去）。
bool exportPdfFromPaper(const PaperPreset &paper, const QVector<LabelText> &texts,
                        const QVector<LabelText> &barcodes, const QVector<PdfImage> &images,
                        const QString &path, QString *error, int rotationDeg = 0);

// 连续打印用：同一页尺寸，一页一组对象（Excel 每一行一页），导出一个多页 PDF。
// 逐行核对时不必一张张存文件，页数/每页内容都在这一个文件里。
struct PdfPageContent {
    QVector<LabelText> texts;
    QVector<LabelText> barcodes;
    QVector<PdfImage> images;
};

bool exportPdfPagesFromPaper(const PaperPreset &paper, const QVector<PdfPageContent> &pages,
                             const QString &path, QString *error, int rotationDeg = 0);

// 把同一批对象画到任意已经开好的 QPainter 上（系统打印、PDF 导出共用）。
// pxPerMm = 设备像素 / 毫米；页面原点是 (0, 0)。
// 之前 Ctrl+P 走的是另一段「只画一个标题」的代码，这个函数就是那处的修复。
void paintLabelToPage(QPainter &painter, const PaperPreset &paper,
                      const QVector<LabelText> &items,
                      const QVector<LabelText> &barcodes,
                      const QVector<PdfImage> &images,
                      double pxPerMm);

// 同上，但整页转 90°/270°：标签机机头只有 25 mm 宽，横向页（78×25）进不去，
// 只能把内容转到 25×78 的竖页里。rotationDeg=90 是顺时针，页面变成
// (tapeLengthMm 宽 × tapeWidthMm 高)，原点仍在左上角。
void paintLabelToPageRotated(QPainter &painter, const PaperPreset &paper,
                             const QVector<LabelText> &items,
                             const QVector<LabelText> &barcodes,
                             const QVector<PdfImage> &images,
                             double pxPerMm, int rotationDeg);
