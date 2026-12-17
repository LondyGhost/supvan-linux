#include "importdoc.h"

#include <QCoreApplication>
#include <QFile>
#include <QFontMetrics>
#include <QMap>
#include <QPainter>
#include <QXmlStreamReader>

#include <cmath>

#if __has_include(<QtPdf/qpdfdocument.h>)
#include <QtPdf/qpdfdocument.h>
#define SUPVAN_HAVE_QTPDF_INCLUDE 1
#endif
#include "xlsxreader.h"

namespace {

// 段落流 → 整版页图（docx 内容导入的落图器）：白底、文本逐段折行下排、
// 内嵌图片按宽度等比缩放插在段落之间。字号 = 页宽的 1/22（正文档），
// 超出页高就新开一页（原版 Word 导入是按 Word 分页的，内容导入没有分页
// 信息，按「装满即分页」近似，文档已注明）。
QImage renderFlowPage(int widthPx, int heightPx)
{
    QImage page(widthPx, heightPx, QImage::Format_RGB32);
    page.fill(Qt::white);
    return page;
}

// OOXML 文本节点里 <w:t> 的合并（一个段落 = 若干 run 的 t 串联）。
QString paragraphText(QXmlStreamReader &xml)
{
    QString text;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement() && xml.name() == QLatin1String("p"))
            break;
        if (xml.isStartElement() && xml.name() == QLatin1String("t"))
            text += xml.readElementText();
        // <w:br/> 段内换行当空格（标签上没有多行语义，不值得保真）。
        if (xml.isStartElement() && xml.name() == QLatin1String("br"))
            text += QLatin1Char(' ');
        if (xml.isStartElement() && xml.name() == QLatin1String("tab"))
            text += QLatin1Char(' ');
    }
    return text;
}

} // namespace

ImportResult importPdfToImages(const QString &path, double dpi)
{
    ImportResult out;
#if !defined(SUPVAN_HAVE_QTPDF) || !defined(SUPVAN_HAVE_QTPDF_INCLUDE)
    Q_UNUSED(path);
    Q_UNUSED(dpi);
    out.error = QCoreApplication::translate("importdoc",
        "本构建未链接 QtPdf，导入PDF 不可用（原版用 Aspose.Pdf，原型还原需要 QtPdf 模块）");
    return out;
#else
    QPdfDocument doc;
    const QPdfDocument::Error err = doc.load(path);
    if (err != QPdfDocument::Error::None) {
        out.error = QCoreApplication::translate("importdoc", "PDF 打开失败（错误码 %1）").arg(int(err));
        return out;
    }
    const int pageCount = doc.pageCount();
    if (pageCount <= 0) {
        out.error = QCoreApplication::translate("importdoc", "PDF 没有页面");
        return out;
    }
    // 原版 JpegDevice 的分辨率来自 Resolution 构造（按页尺寸出图）；原型按
    // dpi 把 PDF 点数（1/72 英寸）换算成像素，200 dpi 与 Word2ImageConverter
    // 的 Resolution=200 同档。
    const double scale = dpi / 72.0;
    for (int i = 0; i < pageCount; ++i) {
        const QSizeF sizePt = doc.pagePointSize(i);
        const int wpx = qMax(1, qRound(sizePt.width() * scale));
        const int hpx = qMax(1, qRound(sizePt.height() * scale));
        QImage page(wpx, hpx, QImage::Format_RGB32);
        page.fill(Qt::white); // 原版 il=535 Graphics.Clear(Color.White)
        QPainter p(&page);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        QPdfDocumentRenderOptions opts;
        const QImage rendered = doc.render(i, QSize(wpx, hpx), opts);
        p.drawImage(0, 0, rendered);
        p.end();
        ImportedPageImage item;
        item.image = page;
        out.pages.append(item);
    }
    out.ok = true;
    return out;
#endif
}

ImportResult importDocxToImages(const QString &path, int pageWidthPx, int pageHeightPx)
{
    ImportResult out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        out.error = QCoreApplication::translate("importdoc", "文件打不开：%1").arg(path);
        return out;
    }
    const QByteArray zip = f.readAll();
    f.close();
    // .docx = ZIP：word/document.xml 是正文、word/_rels/document.xml.rels 是关系
    //（图片 rId → media/ 文件）。老 .doc 不是 ZIP，直接拒（无库，文档已注明）。
    const QByteArray rels = zipEntry(zip, QStringLiteral("word/_rels/document.xml.rels"));
    if (rels.isEmpty()) {
        out.error = QCoreApplication::translate("importdoc",
            "不是 .docx（老 .doc 二进制格式不支持，请先另存为 .docx）");
        return out;
    }
    // rId → media 文件名。
    QMap<QString, QString> mediaByRid;
    {
        QXmlStreamReader xml(rels);
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement() && xml.name() == QLatin1String("Relationship")) {
                const QString type = xml.attributes().value(QLatin1String("Type")).toString();
                if (type.endsWith(QLatin1String("/image"))) {
                    QString target = xml.attributes().value(QLatin1String("Target")).toString();
                    if (target.startsWith(QLatin1Char('/')))
                        target.remove(0, 1);
                    else if (!target.startsWith(QLatin1String("word/")))
                        target.prepend(QStringLiteral("word/"));
                    mediaByRid.insert(xml.attributes().value(QLatin1String("Id")).toString(), target);
                }
            }
        }
    }
    const QByteArray document = zipEntry(zip, QStringLiteral("word/document.xml"));
    if (document.isEmpty()) {
        out.error = QCoreApplication::translate("importdoc", "docx 里没有 word/document.xml");
        return out;
    }

    // 逐段抽（文本段落 + 内嵌图片 rId）。
    struct FlowItem { QString text; QImage image; };
    QVector<FlowItem> items;
    {
        QXmlStreamReader xml(document);
        while (!xml.atEnd()) {
            xml.readNext();
            if (!xml.isStartElement())
                continue;
            if (xml.name() == QLatin1String("p")) {
                const QString text = paragraphText(xml);
                if (!text.trimmed().isEmpty())
                    items.append({ text, QImage() });
            } else if (xml.name() == QLatin1String("blip")) {
                const QString rid = xml.attributes()
                                        .value(QStringLiteral("http://schemas.openxmlformats.org/officeDocument/2006/relationships"),
                                               QLatin1String("embed"))
                                        .toString();
                const QString media = mediaByRid.value(rid);
                if (!media.isEmpty()) {
                    const QByteArray bytes = zipEntry(zip, media);
                    QImage img;
                    img.loadFromData(bytes);
                    if (!img.isNull())
                        items.append({ QString(), img });
                }
            }
        }
    }
    if (items.isEmpty()) {
        out.error = QCoreApplication::translate("importdoc", "docx 里没有可导入的段落或图片");
        return out;
    }

    // 内容重排：字号 = 页宽/22，行高 = 字号×1.45，边距 = 页宽/22。
    const int margin = qMax(8, pageWidthPx / 22);
    const int fontPx = qMax(8, pageWidthPx / 22);
    const int lineH = qRound(fontPx * 1.45);
    const QFont font = QFont(); // 应用默认字族（单色标签口径，不做样式保真）
    QImage page = renderFlowPage(pageWidthPx, pageHeightPx);
    QPainter p(&page);
    p.setFont(font);
    int y = margin;
    auto flushPage = [&]() {
        p.end();
        ImportedPageImage item;
        item.image = page;
        out.pages.append(item);
        page = renderFlowPage(pageWidthPx, pageHeightPx);
        p.begin(&page);
        p.setFont(font);
        y = margin;
    };
    for (const FlowItem &item : items) {
        if (!item.image.isNull()) {
            // 内嵌图片按内容宽等比缩放（不超出内容区高就放本页，放不下翻页）。
            const int maxW = pageWidthPx - margin * 2;
            const int maxH = pageHeightPx - margin * 2;
            QImage scaled = item.image.scaled(maxW, maxH, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            const int drawW = qMin(maxW, scaled.width());
            const int drawH = qMin(maxH, scaled.height());
            if (y + drawH > pageHeightPx - margin && y > margin)
                flushPage();
            p.drawImage(QRect(margin, y, drawW, drawH), scaled);
            y += drawH + lineH / 2;
            continue;
        }
        // 文本段落折行。
        QFontMetrics fm(p.fontMetrics());
        QString rest = item.text;
        while (!rest.isEmpty()) {
            int fit = fm.horizontalAdvance(rest);
            int chars = rest.size();
            const int maxW = pageWidthPx - margin * 2;
            if (fit > maxW) {
                chars = qMax(1, int(maxW / qMax(1.0, double(fm.averageCharWidth()))));
                while (chars > 1 && fm.horizontalAdvance(rest.left(chars)) > maxW)
                    --chars;
            }
            const QString line = rest.left(chars);
            if (y + lineH > pageHeightPx - margin)
                flushPage();
            p.drawText(QRect(margin, y, pageWidthPx - margin * 2, lineH),
                       Qt::AlignLeft | Qt::AlignVCenter, line);
            y += lineH;
            rest = rest.mid(chars);
        }
        y += lineH / 3; // 段距
        if (y + lineH > pageHeightPx - margin)
            flushPage();
    }
    p.end();
    ImportedPageImage item;
    item.image = page;
    out.pages.append(item);
    out.ok = true;
    return out;
}
