#pragma once

#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

// 导入 Word / 导入 PDF（2026-12-09）＝ 原版两入口的同构还原：
//   原版 ImportWord_Click（74 IL）：OpenFileDialog（多选）→ Word2ImageConverter
//     （Aspose.Words，200 DPI）按页存 PNG → 逐张 CreateNewSubPage → 每页一个
//     DrawImage（ZoomPicture 缩放）→ 回第一页；
//   原版 ImportPDF_Click（79 IL）：OpenFileDialog（多选）→ Aspose.Pdf 逐页
//     JpegDevice 渲染 → 白底重绘 → 缩放到 PaperAvailableBounds → 每页一个
//     DrawImage → 回第一页。
// 原型产物同构（每页一张整版位图、逐页建子页插图），渲染源不同（文档已注明）：
//   - PDF：Qt6::Pdf 的 QPdfDocument 逐页渲染（原版 Aspose.Pdf 是 Windows .NET 库）；
//   - Word：构建机无 Aspose.Words/LibreOffice → 只解析 .docx（zip+XML）按内容
//     重排（文本段落 + 内嵌图片，段落间空行分页标记不吃）——是「内容导入」，
//     不是原版的「版面渲染」，产物不同质，菜单提示与文档均已注明。.doc 老格式
//     无库，不支持。
// 全部图片统一走 CanvasItem::Image 出口（画布 paintImageItem / PDF / ZPL ^GFA /
// TSPL 注释行既有链路），不新增对象类型。

// 导入结果：每页一张整版图（已按目标框拉伸的原始像素）。
struct ImportedPageImage {
    QImage image;
};

struct ImportResult {
    bool ok = false;
    QString error;
    QVector<ImportedPageImage> pages;
};

// PDF 逐页渲染（SUPVAN_HAVE_QTPDF 编译期开关；未链 QtPdf 返回 error）。
// dpi 控制位图清晰度：200 与原版 Word2ImageConverter.Resolution 同档；
// 白底（原版 il=535 Graphics.Clear(Color.White) 同口径）。
ImportResult importPdfToImages(const QString &path, double dpi = 200.0);

// .docx 内容导入：解 ZIP（zlib，同 xlsxreader 口径）读 word/document.xml，
// 按段落抽文本与内嵌图片（media/ 关系映射），文本画到白底页图上。
// 段落样式（字号/字体/颜色）不还原——单色标签口径，文档已注明。
ImportResult importDocxToImages(const QString &path, int pageWidthPx, int pageHeightPx);
