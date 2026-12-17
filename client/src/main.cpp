#include "appicon.h"
#include "barcode.h"
#include "cabledialog.h"
#include "commandlang.h"
#include "importdoc.h"
#include "papercatalog.h"
#include "pagesettingsdialog.h"
#include "pdfexport.h"
#include "mainwindow.h"
#include "newlabeldialog.h"
#include "printbackend.h"
#include "texteffects.h"

#include <QAction>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QCommandLineParser>
#include <QDialog>
#include <QMenuBar>
#include <QPushButton>
#include <QDir>
#include <QElapsedTimer>
#include <QTimer>
#include <QDirIterator>
#include <QMap>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QIcon>
#include <QInputDialog>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPageSize>
#include <QPalette>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPrintDialog>
#include <QResizeEvent>
#include <QPrinter>
#include <QStatusBar>
#include <QTextStream>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QWidget>

#include <cstdio>
#include <cmath>
#include <utility>

namespace {

QVector<LabelText> demoTexts() {
    QVector<LabelText> items;
    LabelText title;
    title.xMm = 6.0;
    title.yMm = 8.0;
    title.text = QStringLiteral("硕方标签编辑器");
    title.pointSize = 16;
    title.bold = true;
    items.push_back(title);
    LabelText subtitle;
    subtitle.xMm = 6.0;
    subtitle.yMm = 20.0;
    subtitle.text = QStringLiteral("Linux 原生原型");
    subtitle.pointSize = 12;
    items.push_back(subtitle);
    return items;
}

// 与画布默认文本框一致的打印内容：页面中央 20×4.5 mm 的框，
// 字高 = 框高 × LabelCanvas::textHeightMmFor()，用来核对「画布位置 = 打印位置」。
// textEffect（§10.45）：--text-effect 解析出的字效，随文本一起进 PDF/命令流。
// §10.46：script/spacing/lineSpacing/wrap 随 A7 四选项进 PDF/命令流。
QVector<LabelText> canvasDemoTexts(const PaperPreset &paper, const QString &text,
                                   int textEffect = 0, int textScript = 0,
                                   double letterSpacingMm = 0.0, double lineSpacing = 1.0,
                                   bool wrapText = true) {
    const double w = qMin(20.0, paper.tapeWidthMm);
    const double h = qMin(4.5, paper.tapeLengthMm);
    const QRectF box((paper.tapeWidthMm - w) / 2.0, (paper.tapeLengthMm - h) / 2.0, w, h);
    const double textMm = LabelCanvas::fittedTextHeightMm(box, text, false, false, false,
                                                          QString(), letterSpacingMm, wrapText);
    // 与画布/textsFromCanvas 同一套折行（§10.46 带字间距/折行关）：超宽先折，
    // 逐行 '\n' 传下去；每行槽高 = 框高 ÷ 显示行数（行距倍率乘上）——字号
    // （折行后的字高）与行槽必须同源，否则纸上折法与屏上不一致。
    const QStringList display = LabelCanvas::displayLinesFor(box, text, false, false, false,
                                                             QString(), letterSpacingMm, wrapText);
    LabelText item;
    item.xMm = box.left();
    // y 传框顶、行距传「框高 ÷ 行数」：与画布逐行槽同一套几何（单行时槽就是整个框高）。
    item.yMm = box.top();
    item.lineHeightMm = box.height() / qMax(1, display.size()) * lineSpacing;
    item.text = display.join(QLatin1Char('\n'));
    item.pointSize = qMax(1, qRound(textMm / 25.4 * 72.0));
    item.bold = false;
    item.textEffect = textEffect;
    item.textScript = textScript;
    item.letterSpacingMm = letterSpacingMm;
    return {item};
}

bool writeTextFile(const QString &path, const QString &content, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = QStringLiteral("无法写入 %1").arg(path);
        return false;
    }
    file.write(content.toUtf8());
    return true;
}

PaperPreset pickDemoPaper(const QVector<PaperPreset> &presets) {
    for (const PaperPreset &p : presets)
        if (p.paperType == 1 && qFuzzyCompare(p.tapeWidthMm, 28.0)) return p;
    for (const PaperPreset &p : presets)
        if (p.paperType == 1) return p;
    if (!presets.isEmpty()) return presets.first();
    PaperPreset fallback;
    fallback.paperType = 1;
    fallback.tapeWidthMm = 80;
    fallback.tapeLengthMm = 50;
    return fallback;
}

int indexOfDemoPaper(const QVector<PaperPreset> &presets) {
    for (int i = 0; i < presets.size(); ++i)
        if (presets.at(i).paperType == 1 && qFuzzyCompare(presets.at(i).tapeWidthMm, 28.0)) return i;
    for (int i = 0; i < presets.size(); ++i)
        if (presets.at(i).paperType == 1) return i;
    return presets.isEmpty() ? -1 : 0;
}

int fail(const char *what, const QString &detail) {
    std::fprintf(stderr, "self-test: %s: %s\n", what, qPrintable(detail));
    return 1;
}

// 无头自检：介质目录 + ZPL/TSPL 生成 + PDF 导出，逐项校验后输出摘要。
int runSelfTest(const QString &pdfPath, const QString &papersPath, const QString &symbolsPath,
                const QString &importSamplesDir = QString()) {
    QString error;
    const QVector<PaperPreset> presets = loadPaperCatalog(papersPath, &error);
    if (presets.isEmpty()) return fail("paper catalog", error);
    if (presets.size() < 100) return fail("paper catalog", QStringLiteral("预设过少：%1").arg(presets.size()));

    // Excel 打印范围：连续打印的行号解析（纯逻辑，真打之前先把语法钉死）。
    {
        QVector<int> rows;
        QString rangeError;
        const auto parse = [&](const QString &spec, int count) {
            return parseExcelPrintRange(spec, count, &rows, &rangeError);
        };
        if (!parse(QString(), 4) || rows != QVector<int>{0, 1, 2, 3})
            return fail("excel range", QStringLiteral("空范围应是全部行"));
        if (!parse(QStringLiteral("1,3,5-6"), 6) || rows != QVector<int>{0, 2, 4, 5})
            return fail("excel range", QStringLiteral("1,3,5-6 解析错"));
        const int rangeCount = rows.size();
        if (!parse(QStringLiteral("2-4，6"), 6) || rows != QVector<int>{1, 2, 3, 5})
            return fail("excel range", QStringLiteral("全角逗号/区间解析错"));
        if (!parse(QStringLiteral("3,1"), 4) || rows != QVector<int>{2, 0})
            return fail("excel range", QStringLiteral("应按输入顺序且去重"));
        if (parse(QStringLiteral("0"), 4) || parse(QStringLiteral("5-3"), 4) || parse(QStringLiteral("9"), 4))
            return fail("excel range", QStringLiteral("越界/倒序应当报错"));
        std::printf("self-test: excel range ok（1,3,5-6 → %d 行）%c", rangeCount, 10);
    }
    {
        ExcelTable table;
        table.headers = QStringList{QStringLiteral("设备名"), QStringLiteral("份数")};
        table.rows = {QStringList{QStringLiteral("A"), QStringLiteral("3")},
                      QStringList{QStringLiteral("B"), QStringLiteral("x")}};
        if (excelRowCopies(table, 0, 1) != 3 || excelRowCopies(table, 1, 2) != 2)
            return fail("excel copies", QStringLiteral("按 Excel 份数列取值错"));
        std::printf("self-test: excel copies ok（3 / 回退 2）%c", 10);
    }
    {
        // .xls（BIFF8）：同一份表的 .xls 与 .xlsx 逐格比对（样例在 samples/）。
        // 缺样例时不判失败（自检要能在没同步 samples 的目录里跑）。
        const QString dir = QFileInfo(papersPath).absolutePath();
        const QString xlsPath = dir + QStringLiteral("/samples/xls-biff8-test.xls");
        const QString xlsxPath = dir + QStringLiteral("/samples/xls-biff8-test.xlsx");
        if (QFileInfo::exists(xlsPath) && QFileInfo::exists(xlsxPath)) {
            const ExcelTable a = readXls(xlsPath);
            const ExcelTable b = readXlsx(xlsxPath);
            if (!a.ok)
                return fail("xls biff8", a.error);
            if (!b.ok)
                return fail("xls biff8", b.error);
            if (a.headers != b.headers || a.rows != b.rows)
                return fail("xls biff8", QStringLiteral(".xls 与 .xlsx 逐格不一致"));
            std::printf("self-test: xls biff8 ok（%d 列 × %d 行，与 .xlsx 逐格一致）%c",
                        int(a.headers.size()), int(a.rows.size()), 10);
        } else {
            std::printf("self-test: xls biff8 skipped（无 samples/xls-biff8-test.xls）%c", 10);
        }
    }
    {
        // decodeTextBytes（「导入TXT」）：UTF-8 直解；GBK 字节（无 BOM、非合法
        // UTF-8）退 GB18030。
        if (decodeTextBytes(QStringLiteral("硕方A").toUtf8()) != QStringLiteral("硕方A"))
            return fail("txt decode", QStringLiteral("UTF-8 直解不一致"));
        // 「硕方」的 GB18030 字节 = cb b6 b7 bd。
        const QByteArray gbk = QByteArray::fromHex("cbb6b7bd");
        if (decodeTextBytes(gbk) != QStringLiteral("硕方"))
            return fail("txt decode", QStringLiteral("GB18030 回退解码不一致"));
        std::printf("self-test: txt decode ok（UTF-8 + GB18030 回退）%c", 10);
    }

    const PaperPreset paper = pickDemoPaper(presets);

    // 用与编辑器相同的一套画布对象做校验：文本 + 条码 + 图片。
    CanvasItem textItem;
    textItem.boxMm = QRectF(4.0, 4.0, 20.0, 5.0);
    textItem.text = QStringLiteral("硕方标签编辑器");
    textItem.bold = true;

    CanvasItem barcodeItem;
    barcodeItem.kind = CanvasKind::Barcode;
    barcodeItem.boxMm = QRectF(3.0, 12.0, 22.0, 8.0);
    barcodeItem.text = QStringLiteral("T51021");
    barcodeItem.barcodeFormat = 16; // ZPL/TSPL 检查按样本验 Code 128（^BCN/"128"），显式指定不靠默认

    CanvasItem imageItem;
    imageItem.kind = CanvasKind::Image;
    imageItem.boxMm = QRectF(16.0, 1.0, 10.0, 5.0);
    imageItem.image = QImage(40, 20, QImage::Format_RGB32);
    imageItem.image.fill(QColor(0x1d, 0x5d, 0xff));

    QVector<LabelText> texts;
    QVector<LabelText> barcodes;
    // imageItem 一并喂进去（A4）：ZPL 应出 ^GFA、TSPL 出注释行。
    for (const LabelText &item : textsFromCanvas({textItem, barcodeItem, imageItem})) {
        if (item.kind == LabelKind::Barcode)
            barcodes.push_back(item);
        else
            texts.push_back(item);
    }
    PdfImage image;
    image.xMm = imageItem.boxMm.left();
    image.yMm = imageItem.boxMm.top();
    image.widthMm = imageItem.boxMm.width();
    image.heightMm = imageItem.boxMm.height();
    image.image = imageItem.image;

    QVector<LabelText> allItems = texts;
    allItems += barcodes;

    const QString zpl = buildZpl(paper, allItems);
    const QString tspl = buildTspl(paper, allItems);

    {
        // 逐行/逐列行高列宽（原型自定模型）：textsFromCanvas 带分数，ZPL/TSPL
        // 的线位与逐行字高按同一套 tableAxisBoundsMm 累计边界。
        CanvasItem tableItem;
        tableItem.kind = CanvasKind::Table;
        tableItem.boxMm = QRectF(2.0, 2.0, 30.0, 20.0);
        tableItem.rows = 2;
        tableItem.cols = 2;
        tableItem.cells = {QStringLiteral("甲"), QString(), QString(), QStringLiteral("乙")};
        tableItem.rowFracs = {0.75, 0.25};
        tableItem.colFracs = {0.25, 0.75};
        const QVector<LabelText> tableTexts = textsFromCanvas({tableItem});
        if (tableTexts.size() != 1 || tableTexts.first().rowFracs != QVector<double>{0.75, 0.25}
            || tableTexts.first().colFracs != QVector<double>{0.25, 0.75})
            return fail("table fracs", QStringLiteral("textsFromCanvas 没把行/列分数带出来"));
        // 边界：横线 y = 2 + 20×0.75 = 17 mm、竖线 x = 2 + 30×0.25 = 9.5 mm；
        // 203 dpi → 136 / 76 dots（与 commandlang 的 qRound 同式）。
        const QString tableZpl = buildZpl(paper, tableTexts);
        if (!tableZpl.contains(QStringLiteral("^FO16,136\n^GB240,1,1,B")))
            return fail("table fracs zpl", QStringLiteral("横线不在 17 mm（136 dots）"));
        if (!tableZpl.contains(QStringLiteral("^FO76,16\n^GB1,160,1,B")))
            return fail("table fracs zpl", QStringLiteral("竖线不在 9.5 mm（76 dots）"));
        if (!tableZpl.contains(QStringLiteral("^FD甲")))
            return fail("table fracs zpl", QStringLiteral("单元文本缺失"));
        const QString tableTspl = buildTspl(paper, tableTexts);
        if (!tableTspl.contains(QStringLiteral("BAR 16,136,240,1"))
            || !tableTspl.contains(QStringLiteral("BAR 76,16,1,160")))
            return fail("table fracs tspl", QStringLiteral("TSPL 线位没按分数"));
    }
    {
        // .sef 往返：非均匀行高列宽经 saveSef（TableLines 线位）→ importSef
        //（线位推分数）应复原；边界 12/18、4/23 mm × 8 px/mm 全是整数像素，无损。
        CanvasItem tableItem;
        tableItem.kind = CanvasKind::Table;
        tableItem.boxMm = QRectF(2.0, 2.0, 30.0, 20.0);
        tableItem.rows = 3;
        tableItem.cols = 2;
        tableItem.cells = QVector<QString>{QStringLiteral("a"), QStringLiteral("b"),
                                           QStringLiteral("c"), QStringLiteral("d"),
                                           QStringLiteral("e"), QStringLiteral("f")};
        tableItem.rowFracs = {0.5, 0.3, 0.2};
        tableItem.colFracs = {0.7, 0.3};
        const SefSkeletonPick pick = pickSefSkeleton(38.0, 25.0);
        if (!pick.ok)
            return fail("sef fracs roundtrip", pick.error);
        const QString path = QDir::tempPath() + QStringLiteral("/supvan-selftest-fracs.sef");
        const SefSaveResult saved = saveSef(path, pick.root, {tableItem}, 38.0, 25.0);
        if (!saved.ok)
            return fail("sef fracs roundtrip", saved.error);
        const SefImport imported = importSef(path);
        QFile::remove(path);
        if (!imported.ok)
            return fail("sef fracs roundtrip", imported.error);
        const CanvasItem *back = nullptr;
        for (const CanvasItem &item : imported.items) {
            if (item.kind == CanvasKind::Table)
                back = &item;
        }
        if (!back || back->rows != 3 || back->cols != 2)
            return fail("sef fracs roundtrip", QStringLiteral("表格没有原样带回来"));
        if (back->rowFracs.size() != 3 || back->colFracs.size() != 2)
            return fail("sef fracs roundtrip",
                        QStringLiteral("TableLines 线位没有还原成行/列分数"));
        const QVector<double> wantRow = {0.5, 0.3, 0.2};
        const QVector<double> wantCol = {0.7, 0.3};
        for (int k = 0; k < 3; ++k)
            if (qAbs(back->rowFracs.at(k) - wantRow.at(k)) > 1e-4)
                return fail("sef fracs roundtrip", QStringLiteral("行分数 %1 走样").arg(k));
        for (int k = 0; k < 2; ++k)
            if (qAbs(back->colFracs.at(k) - wantCol.at(k)) > 1e-4)
                return fail("sef fracs roundtrip", QStringLiteral("列分数 %1 走样").arg(k));
        std::printf("self-test: table fracs + sef roundtrip ok%c", 10);
    }

    const QVector<QPair<QString, QString>> zplChecks = {
        {QStringLiteral("^XA"), QStringLiteral("起始")},
        {QStringLiteral("^FO"), QStringLiteral("字段原点")},
        {QStringLiteral("^A0N"), QStringLiteral("字体")},
        {QStringLiteral("^FD硕方标签编辑器"), QStringLiteral("文本")},
        {QStringLiteral("^BCN,"), QStringLiteral("Code 128 条码")},
        {QStringLiteral("^FDT51021"), QStringLiteral("条码内容")},
        // A4 图片：10×5 mm 框 @203 dpi = 80×40 点，40×20 纯色图灰度 < 128 全黑，
        // 每行 10 字节全 0xFF → ^GFA,400,400,10,FF…（灰度阈值 128、大写 hex）。
        {QStringLiteral("^GFA,400,400,10,"), QStringLiteral("图片 ^GFA 光栅")},
        {QStringLiteral("^FS"), QStringLiteral("字段结束")},
        {QStringLiteral("^PW"), QStringLiteral("打印宽度")},
        {QStringLiteral("^LL"), QStringLiteral("标签长度")},
        {QStringLiteral("^XZ"), QStringLiteral("结束")},
    };
    for (const auto &check : zplChecks)
        if (!zpl.contains(check.first)) return fail("zpl", QStringLiteral("缺少 %1").arg(check.second));

    const QVector<QPair<QString, QString>> tsplChecks = {
        {QStringLiteral("SIZE "), QStringLiteral("尺寸")},
        {QStringLiteral("GAP "), QStringLiteral("间隙")},
        {QStringLiteral("CLS"), QStringLiteral("清屏")},
        {QStringLiteral("TEXT "), QStringLiteral("文本")},
        {QStringLiteral("BARCODE "), QStringLiteral("条码命令")},
        {QStringLiteral("\"T51021\""), QStringLiteral("条码内容")},
        // A4 图片：BITMAP 是二进制指令，文本流里只写注释行。
        {QStringLiteral("; 图片 40x20"), QStringLiteral("TSPL 图片注释")},
        {QStringLiteral("PRINT "), QStringLiteral("打印")},
    };
    for (const auto &check : tsplChecks)
        if (!tspl.contains(check.first)) return fail("tspl", QStringLiteral("缺少 %1").arg(check.second));

    // 条码命令流（§10.50）：九种一维码各出对应指令。这两路都只验脚本形状，
    // 用户没有 ZPL/TSPL 机器，指令是否被真机接受一律未验证。
    {
        const auto barcodeItemFor = [](int format, const char *data) {
            LabelText bc;
            bc.kind = LabelKind::Barcode;
            bc.xMm = 3.0;
            bc.yMm = 3.0;
            bc.widthMm = 22.0;
            bc.heightMm = 8.0;
            bc.barcodeHeightMm = 7.0;
            bc.modulesMm = 20.0;
            bc.text = QString::fromLatin1(data);
            bc.barcodeFormat = format;
            return bc;
        };
#ifdef SUPVAN_HAVE_ZINT
        struct BcCase {
            int format;
            const char *data;
            const char *zpl;  // 期望的 ^B 指令头
            const char *tspl; // 期望的 BARCODE "码制"
        };
        const BcCase barcodeCases[] = {
            { 4, "CODE39-123", "^B3N,", "\"39\"" },
            { 8, "CODE93ABC", "^BAN,", "\"93\"" },
            { 16, "0123456789", "^BCN,", "\"128\"" },
            { 2, "A123456B", "^BKN,", "\"CODABAR\"" },
            { 256, "12345678901234", "^B2N,", "\"ITF14\"" },
            { 16384, "036000291452", "^BUN,", "\"UPCA\"" },
            { 32768, "01234565", "^B9N,", "\"UPCE\"" },
            { 64, "12345670", "^B8N,", "\"EAN8\"" },
            { 128, "5901234123457", "^BEN,", "\"EAN13\"" },
        };
        for (const BcCase &c : barcodeCases) {
            const LabelText bc = barcodeItemFor(c.format, c.data);
            const QString z = buildZpl(paper, {bc});
            const QString t = buildTspl(paper, {bc});
            if (!z.contains(QLatin1String(c.zpl)))
                return fail("barcode zpl",
                            QStringLiteral("码制 %1 没有 %2：%3")
                                .arg(c.format).arg(QLatin1String(c.zpl)).arg(z));
            if (!t.contains(QLatin1String(c.tspl)))
                return fail("barcode tspl",
                            QStringLiteral("码制 %1 没有 %2：%3")
                                .arg(c.format).arg(QLatin1String(c.tspl)).arg(t));
        }
        // TSPL 只有 14 位的 ITF14，没有通用 ITF：8 位必须如实跳过，不能当别的码制打。
        if (!buildTspl(paper, {barcodeItemFor(256, "12345678")})
                 .contains(QStringLiteral("跳过")))
            return fail("barcode tspl", QStringLiteral("非 14 位 ITF 应跳过而不是换码制"));
#endif
    }

    // 多行文本：Alt+Enter 换的行在 ZPL/TSPL 里要出两行字段，行距 = 画布槽高（lineHeightMm）。
    {
        LabelText two;
        two.text = QStringLiteral("一\n二");
        two.xMm = 2.0;
        two.yMm = 3.0;
        two.pointSize = qRound(3.0 / 25.4 * 72.0);
        two.lineHeightMm = 5.0;
        const int xDots = qRound(2.0 / 25.4 * 203);
        const QString first = QStringLiteral(",%1").arg(qRound(3.0 / 25.4 * 203));
        const QString second = QStringLiteral(",%1").arg(qRound(8.0 / 25.4 * 203));
        const QString zpl2 = buildZpl(paper, {two});
        if (!zpl2.contains(QStringLiteral("^FO%1").arg(xDots) + first) ||
            !zpl2.contains(QStringLiteral("^FO%1").arg(xDots) + second))
            return fail("zpl", QStringLiteral("多行文本没有按行槽出两个 ^FO：%1").arg(zpl2));
        if (zpl2.count(QStringLiteral("^FD")) != 2)
            return fail("zpl", QStringLiteral("多行文本的 ^FD 不是两行"));
        const QString tspl2 = buildTspl(paper, {two});
        if (!tspl2.contains(QStringLiteral("TEXT %1").arg(xDots) + first) ||
            !tspl2.contains(QStringLiteral("TEXT %1").arg(xDots) + second))
            return fail("tspl", QStringLiteral("多行文本没有按行槽出两个 TEXT：%1").arg(tspl2));
    }

    // 符号库（symbols.json）：可选的第三方矢量符号数据，用 --symbols 指定。
    int symbolCount = 0;
    int symbolCategoryCount = 0;
    {
        QString symbolError;
        const QVector<SymbolPath> catalog = loadSymbolCatalog(symbolsPath, &symbolError);
        symbolCount = catalog.size();
        if (catalog.size() < 3000)
            return fail("symbols", QStringLiteral("符号库只有 %1 条：%2")
                                       .arg(catalog.size()).arg(symbolError));
        QStringList categories;
        for (const SymbolPath &s : catalog) {
            if (!categories.contains(s.category))
                categories << s.category;
        }
        symbolCategoryCount = categories.size();
        if (categories.size() < 50)
            return fail("symbols", QStringLiteral("符号分类只有 %1 组").arg(categories.size()));
        const SymbolPath &sample = catalog.first();
        const QPainterPath path = symbolPath(sample);
        if (path.elementCount() < 3 || sample.bounds().isEmpty())
            return fail("symbols", QStringLiteral("样例符号「%1/%2」没解出路径")
                                       .arg(sample.category, sample.name));
        // 符号进 PDF（矢量路径）；ZPL/TSPL 没有矢量路径，命令流里如实写一行。
        LabelText sym;
        sym.kind = LabelKind::Symbol;
        sym.xMm = 2.0;
        sym.yMm = 2.0;
        sym.widthMm = 12.0;
        sym.heightMm = 12.0;
        sym.symbol = sample;
        if (!buildZpl(paper, {sym}).contains(QStringLiteral("不进 ZPL 命令流")))
            return fail("zpl", QStringLiteral("符号在 ZPL 里没有说明"));
        if (!buildTspl(paper, {sym}).contains(QStringLiteral("不进 TSPL 命令流")))
            return fail("tspl", QStringLiteral("符号在 TSPL 里没有说明"));
    }

    // 线条 / 矩形 / 表格：ZPL 出 ^GD / ^GB，TSPL 出 DIAGONAL / BOX / BAR。
    {
        LabelText line;
        line.kind = LabelKind::Line;
        line.xMm = 2.0; line.yMm = 3.0; line.widthMm = 10.0; line.heightMm = 4.0; line.strokeMm = 0.3;
        LabelText rect;
        rect.kind = LabelKind::Rect;
        rect.xMm = 2.0; rect.yMm = 10.0; rect.widthMm = 12.0; rect.heightMm = 6.0;
        LabelText table;
        table.kind = LabelKind::Table;
        table.xMm = 2.0; table.yMm = 18.0; table.widthMm = 20.0; table.heightMm = 8.0;
        table.rows = 2; table.cols = 2;
        table.cells = {QStringLiteral("A"), QString(), QString(), QStringLiteral("D")};
        const QString zpl3 = buildZpl(paper, {line, rect, table});
        if (!zpl3.contains(QStringLiteral("^GD")) || !zpl3.contains(QStringLiteral("^GB")))
            return fail("zpl", QStringLiteral("线条/矩形没有出 ^GD/^GB"));
        if (!zpl3.contains(QStringLiteral("^FDA^FS")) || !zpl3.contains(QStringLiteral("^FDD^FS")))
            return fail("zpl", QStringLiteral("表格单元文本没有出 ^FD"));
        const QString tspl3 = buildTspl(paper, {line, rect, table});
        if (!tspl3.contains(QStringLiteral("DIAGONAL")) || !tspl3.contains(QStringLiteral("BOX ")) ||
            !tspl3.contains(QStringLiteral("BAR ")))
            return fail("tspl", QStringLiteral("线条/矩形/表格没有出 DIAGONAL/BOX/BAR"));
    }

    // Code 128B：T51021 = 起始符 + 6 个数据符 + 校验位 + 终止符 = 8×11 + 13 个模块。
    bool encodable = false;
    const QString modules = code128bModules(QStringLiteral("T51021"), &encodable);
    if (!encodable) return fail("barcode", QStringLiteral("T51021 无法编码"));
    if (modules.size() != 101)
        return fail("barcode", QStringLiteral("模块数 %1，应为 101").arg(modules.size()));
    // 中文不在 Code 128B 的字符集内，必须拒绝而不是编出错误图案。
    if (code128bModules(QStringLiteral("硕方")).size() != 0)
        return fail("barcode", QStringLiteral("中文应被拒绝"));

    // 条码「设置」页渲染公式（§10.37 反编译 DrawBarCode.cs:1071-1117）：
    // 字基准 = 12px96 × CharSize = 3.175 mm/倍；框高 > 基准且非 PureBarcode 才画
    // 人识读行（条高扣 基准+Excursion）；PureBarcode 或框高 ≤ 基准 → 条占满框。
    {
        const double kBase = 12.0 * 25.4 / 96.0; // 3.175
        if (qAbs(LabelCanvas::barcodeHrtHeightMmEx(9.0, 1.0, 0.0, false) - kBase) > 1e-9)
            return fail("barcode", QStringLiteral("Ex 公式：字基准高应为 3.175mm"));
        if (qAbs(LabelCanvas::barcodeBarHeightMmEx(9.0, 1.0, 0.0, false) - (9.0 - kBase)) > 1e-9)
            return fail("barcode", QStringLiteral("Ex 公式：条高应为 框高−3.175mm"));
        if (LabelCanvas::barcodeHrtHeightMmEx(9.0, 1.0, 0.0, true) != 0.0 ||
            qAbs(LabelCanvas::barcodeBarHeightMmEx(9.0, 1.0, 0.0, true) - 9.0) > 1e-9)
            return fail("barcode", QStringLiteral("Ex 公式：PureBarcode 应条占满框"));
        if (LabelCanvas::barcodeHrtHeightMmEx(3.0, 1.0, 0.0, false) != 0.0)
            return fail("barcode", QStringLiteral("Ex 公式：框高≤字基准应不画人识读行"));
        if (qAbs(LabelCanvas::barcodeHrtHeightMmEx(9.0, 2.0, 0.5, false) - (2.0 * kBase + 0.5)) > 1e-9)
            return fail("barcode", QStringLiteral("Ex 公式：CharSize/Excursion 未按基准叠加"));
    }

    // 输出一致性：条码模块宽、条高与字符行都要与画布几何同源，而不是各写一套默认值。
    {
        const double mmPerModule = barcodes.first().modulesMm / modules.size();
        const int zplMod = qRound(mmPerModule / 25.4 * 203);
        if (!zpl.contains(QStringLiteral("^BY%1,2,").arg(zplMod)))
            return fail("zpl", QStringLiteral("缺少 ^BY%1（模块宽应为 框宽/模块数 = %2 mm）")
                                          .arg(zplMod).arg(mmPerModule, 0, 'f', 3));
        const int barDots = qRound(barcodes.first().barcodeHeightMm / 25.4 * 203);
        if (!zpl.contains(QStringLiteral("^BCN,%1,N,N,N,A").arg(barDots)))
            return fail("zpl", QStringLiteral("^BC 未按画布条高 %1 点且不自带字符行").arg(barDots));
        // 字符行：条码内容应出现两次（第一次在 ^BC 的 ^FD，第二次在独立的 ^A0N 字段）。
        const int dataCount = zpl.count(QStringLiteral("^FDT51021"));
        if (dataCount != 2)
            return fail("zpl", QStringLiteral("人眼可读字符行未单独输出：^FDT51021 出现 %1 次").arg(dataCount));
        if (barcodes.first().barcodeHrtMm <= 0.0)
            return fail("zpl", QStringLiteral("人眼可读行字高没有从画布几何传入"));

        // TSPL：窄条 = 模块点数，宽条 = 4 倍；字符行用 TEXT 1 单独出。
        const int narrow = qBound(1, zplMod, 10);
        const int wide = qMin(40, narrow * 4);
        if (!tspl.contains(QStringLiteral("\"128\",%1,").arg(barDots)) ||
            !tspl.contains(QStringLiteral(",0,%1,%2,\"T51021\"").arg(narrow).arg(wide)))
            return fail("tspl", QStringLiteral("BARCODE 窄/宽条未按画布模块宽：期望 %1/%2")
                                             .arg(narrow).arg(wide));

        // TSPL 文本字号：TSS24 只能整倍缩放，倍率必须由 pointSize 换算，
        // 不再是原来写死的 1 倍。这里按同一式子算出期望值再比对。
        const int expectedScale =
            qBound(1, qRound(texts.first().pointSize / 72.0 * 203 / 24.0), 10);
        if (!tspl.contains(QStringLiteral("\"TSS24.BF2\",0,%1,%1,").arg(expectedScale)))
            return fail("tspl", QStringLiteral("文本字号未按 pointSize 换算（应为 %1 倍 TSS24）")
                                     .arg(expectedScale));
    }

    if (!exportPdfFromPaper(paper, texts, barcodes, {image}, pdfPath, &error))
        return fail("pdf", error);

    QFile pdf(pdfPath);
    if (!pdf.open(QIODevice::ReadOnly)) return fail("pdf read", pdfPath);
    const QByteArray head = pdf.read(5);
    const qint64 pdfBytes = pdf.size();
    if (head != "%PDF-") return fail("pdf", QStringLiteral("缺少 PDF 头"));
    if (pdfBytes < 1024) return fail("pdf", QStringLiteral("文件过小"));
    pdf.seek(0);
    const QByteArray content = pdf.readAll();
    if (!content.contains("/Image"))
        return fail("pdf", QStringLiteral("没有嵌入图片对象"));

    const QFileInfo info(pdfPath);
    const QString zplPath = info.dir().filePath(info.completeBaseName() + QStringLiteral(".zpl"));
    const QString tsplPath = info.dir().filePath(info.completeBaseName() + QStringLiteral(".tspl"));
    if (!writeTextFile(zplPath, zpl, &error)) return fail("zpl write", error);
    if (!writeTextFile(tsplPath, tspl, &error)) return fail("tspl write", error);

    // §12 输出页 = 画布页（2026-11-03）：不浪费版 78×25 在 papers.json 里没有同尺寸预设，
    // 早先输出直接取下拉框当前预设（40 mm 宽），78 mm 宽的对象整片被裁。
    // 这里走真实的 MainWindow::exportPdfTo，再从 PDF 的 /MediaBox 量回毫米。
    QString nowasteDetail;
    {
        const QVector<LabelTile> tiles = noWasteTiles();
        if (tiles.isEmpty()) return fail("nowaste", QStringLiteral("没有不浪费版耗材"));
        const LabelTile &tile = tiles.first();
        MainWindow window(presets, papersPath);
        const QColor canvasColor =
            tile.canvasColor.isValid() ? tile.canvasColor : tile.paperColor;
        window.openWithPaper(tile.sizeText, tile.widthMm, tile.heightMm, canvasColor,
                             tile.rounded, tile.foldAtMm, tile.cornerRadiusMm, tile.drawBorder,
                             tile.noWastePaper ? qMax(1.0, tile.widthMm - tile.tailLengthMm) : -1.0);
        const double wMm = window.pageWidthMm();
        const double hMm = window.pageHeightMm();
        if (qAbs(wMm - tile.widthMm) > 0.01 || qAbs(hMm - tile.heightMm) > 0.01)
            return fail("nowaste page", QStringLiteral("画布页 %1×%2，应为 %3×%4")
                                            .arg(wMm).arg(hMm).arg(tile.widthMm).arg(tile.heightMm));

        const QString nwPath =
            info.dir().filePath(info.completeBaseName() + QStringLiteral("-nowaste.pdf"));

        // 从 PDF 的 /MediaBox 量回毫米（PDF 单位是 1/72 英寸）。
        const auto mediaBoxMm = [](const QString &path, double *w, double *h,
                                   QString *err) -> bool {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) {
                *err = QStringLiteral("打不开 %1").arg(path);
                return false;
            }
            const QByteArray bytes = file.readAll();
            const int boxAt = bytes.indexOf("/MediaBox");
            if (boxAt < 0) {
                *err = QStringLiteral("PDF 没有 /MediaBox");
                return false;
            }
            const int close = bytes.indexOf("]", boxAt);
            QByteArray boxText = bytes.mid(boxAt, close - boxAt);
            boxText.replace('[', ' ');
            boxText.replace(']', ' ');
            QVector<double> vals;
            for (const QByteArray &tok : boxText.simplified().split(' ')) {
                bool ok = false;
                const double v = tok.toDouble(&ok);
                if (ok) vals.push_back(v);
            }
            if (vals.size() < 4) {
                *err = QStringLiteral("/MediaBox 解析失败");
                return false;
            }
            *w = vals.at(2) * 25.4 / 72.0;
            *h = vals.at(3) * 25.4 / 72.0;
            return true;
        };

        if (!window.exportPdfTo(nwPath, &error)) return fail("nowaste pdf", error);
        double boxW = 0.0;
        double boxH = 0.0;
        if (!mediaBoxMm(nwPath, &boxW, &boxH, &error)) return fail("nowaste pdf", error);
        if (qAbs(boxW - tile.widthMm) > 0.35 || qAbs(boxH - tile.heightMm) > 0.35)
            return fail("nowaste pdf", QStringLiteral("PDF 页面 %1×%2 mm，画布是 %3×%4 mm")
                                          .arg(boxW, 0, 'f', 2).arg(boxH, 0, 'f', 2)
                                          .arg(tile.widthMm).arg(tile.heightMm));

        // 转 90° 之后页面必须变成「带宽 × 页长」（25×78），不是原样的 78×25。
        const QString rotPath =
            info.dir().filePath(info.completeBaseName() + QStringLiteral("-nowaste-rot90.pdf"));
        if (!window.exportPdfTo(rotPath, &error, 90)) return fail("nowaste rot pdf", error);
        double rotW = 0.0;
        double rotH = 0.0;
        if (!mediaBoxMm(rotPath, &rotW, &rotH, &error)) return fail("nowaste rot pdf", error);
        if (qAbs(rotW - tile.heightMm) > 0.35 || qAbs(rotH - tile.widthMm) > 0.35)
            return fail("nowaste rot pdf", QStringLiteral("转 90° 后页面 %1×%2 mm，应为 %3×%4 mm")
                                               .arg(rotW, 0, 'f', 2).arg(rotH, 0, 'f', 2)
                                               .arg(tile.heightMm).arg(tile.widthMm));

        nowasteDetail = QStringLiteral("不浪费版 %1×%2 mm，PDF 页面 %3×%4 mm，转 90° 后 %5×%6 mm")
                            .arg(tile.widthMm).arg(tile.heightMm)
                            .arg(boxW, 0, 'f', 2).arg(boxH, 0, 'f', 2)
                            .arg(rotW, 0, 'f', 2).arg(rotH, 0, 'f', 2);
    }

    // 画布文本对象的交互路径（合成事件，不等于真机输入栈核验）。
    QString canvasDetail;
    if (!LabelCanvas::selfTest(&canvasDetail)) return fail("canvas text", canvasDetail);

    // 设置对话框（2026-12-05，PageSettingsForm 反编译实装）：无头构造 →
    // 改页边距/方向/拼接/页长 → 断言写回副本、连续纸启停、页长范围 20..120。
    QString settingsDetail;
    {
        // 目录里挑一条 50×30 模切纸（paperType 1）做写回对照。
        PaperPreset diecut;
        diecut.paperType = 1;
        diecut.tapeWidthMm = 50.0;
        diecut.tapeLengthMm = 30.0;
        PageSettingsDialog setter(presets, diecut, 50.0, 30.0);
        // 模切纸：长度/自动禁用、值 = TapeLength。
        if (setter.lengthEnabled())
            return fail("settings diecut-auto", QStringLiteral("模切纸「长度/自动」应禁用"));
        // 改页边距（0.2..(Tape−2)/2）与拼接四值 → 写回副本。
        PaperPadding pad;
        pad.top = 1.5;
        pad.bottom = 2.0;
        pad.left = 0.5;
        pad.right = 3.0;
        setter.applyPaddingForTest(pad);
        setter.applySpacingForTest(2, 1.0, 3, 0.4);
        const PaperPreset &out = setter.values();
        if (qAbs(out.padding.top - 1.5) > 1e-6 || qAbs(out.padding.left - 0.5) > 1e-6 ||
            qAbs(out.padding.right - 3.0) > 1e-6 || qAbs(out.padding.bottom - 2.0) > 1e-6)
            return fail("settings padding", QStringLiteral("页边距写回不符：%1/%2/%3/%4")
                                                      .arg(out.padding.top)
                                                      .arg(out.padding.bottom)
                                                      .arg(out.padding.left)
                                                      .arg(out.padding.right));
        if (out.vCount != 2 || out.hCount != 3 ||
            qAbs(out.vSpaceMm - 1.0) > 1e-6 || qAbs(out.hSpaceMm - 0.4) > 1e-6)
            return fail("settings spell", QStringLiteral("拼接写回不符：V%1×%2mm H%3×%4mm")
                                              .arg(out.vCount).arg(out.vSpaceMm)
                                              .arg(out.hCount).arg(out.hSpaceMm));
        // 连续纸（paperType 0）：长度/自动可用，页长夹取 20..120。
        PaperPreset continuous;
        continuous.paperType = 0;
        continuous.tapeWidthMm = 25.0;
        continuous.tapeLengthMm = 35.0;
        PageSettingsDialog contDialog(presets, continuous, 25.0, 35.0);
        if (!contDialog.lengthEnabled())
            return fail("settings continuous-auto", QStringLiteral("连续纸「长度/自动」应可用"));
        contDialog.applyLengthForTest(500.0);
        if (qAbs(contDialog.pageLengthMm() - 120.0) > 1e-6)
            return fail("settings length-clamp", QStringLiteral("页长 500 应夹到 120，实 %1")
                                                     .arg(contDialog.pageLengthMm()));
        settingsDetail = QStringLiteral("边距/拼接/页长夹取 ok");
    }

    // 管理/锁定/剪切框（2026-12-09，七项实装的自检）：无 GUI 核对 ——
    // 1) 锁定 = lockSelection 后 locked 置位、删除被拒、解锁还原；
    // 2) 剪切框 = addShearBox 落 Raw 桶带 shearBoxKind、锁定后拖不动由
    //    事件路径保证（无头不模拟鼠标，核对字段与删除拦截）；
    // 3) .sef 往返带 Locked：锁定 → 保存 → 导入回来仍是锁定。
    QString manageDetail = QStringLiteral("skipped");
    {
        MainWindow win(presets, papersPath);
        win.openWithPaper(QStringLiteral("自检"), 50.0, 30.0);
        win.setSelfTestMode(true);
        LabelCanvas *canvas = win.canvasForTest();
        if (!canvas)
            return fail("manage canvas", QStringLiteral("画布不可用"));
        canvas->addText(QRectF(2, 2, 20, 6), QStringLiteral("锁定我"));
        canvas->selectItem(0);
        if (!canvas->lockSelection() || !canvas->itemLocked(0))
            return fail("manage lock", QStringLiteral("lockSelection 未置位"));
        if (!canvas->hasSelection())
            return fail("manage lock-select", QStringLiteral("锁定后选择集不应清空"));
        // 锁定对象删除被拒（removeSelection 由菜单走，Key 拦截在画布；这里
        // 直接核对锁定态字段本身）。
        if (!canvas->unlockSelection() || canvas->itemLocked(0))
            return fail("manage unlock", QStringLiteral("unlockSelection 未还原"));
        // 重新锁定 + .sef 往返（Locked 写回/读回）。
        canvas->lockSelection();
        canvas->addShearBox(QRectF(26, 8, 18, 14), 2);
        const int shearIndex = canvas->texts().size() - 1;
        if (canvas->texts().at(shearIndex).kind != CanvasKind::Raw ||
            canvas->texts().at(shearIndex).shearBoxKind != 2)
            return fail("manage shear", QStringLiteral("addShearBox 未落 Raw/shearBoxKind"));
        const QString manageSef = info.dir().filePath(
            info.completeBaseName() + QStringLiteral("-manage.sef"));
        const SefSkeletonPick pick = pickSefSkeleton(50.0, 30.0);
        if (!pick.ok)
            return fail("manage sef-skeleton", pick.error);
        const SefSaveResult saved =
            saveSef(manageSef, pick.root, canvas->texts(), 50.0, 30.0);
        if (!saved.ok)
            return fail("manage sef-save", saved.error);
        const SefImport back = importSef(manageSef);
        if (!back.ok)
            return fail("manage sef-import", back.error);
        // 文本对象（index 0）锁定态必须回来；剪切框对象无模板（rawJson 空）
        // → 导入后是占位 Raw，锁定字段同样读回（saveSef 统一写 Locked）。
        if (back.items.isEmpty() || !back.items.first().locked)
            return fail("manage sef-locked", QStringLiteral("Locked 没有往返回来"));
        manageDetail = QStringLiteral("锁定/解锁/剪切框/sef-Locked ok");
    }

    // 导入 Word/PDF（2026-12-09）：importdoc 两函数直测（不经对话框）——
    // 远端自检造最小 t.pdf/t.docx，样例目录经 runSelfTest 的 importSamplesDir
    // 传入；缺省（空）写「skipped」不断言失败。
    QString importDetail = QStringLiteral("skipped");
    if (!importSamplesDir.isEmpty()) {
        const QString pdfPath = importSamplesDir + QStringLiteral("/t.pdf");
        const QString docxPath = importSamplesDir + QStringLiteral("/t.docx");
        QString summary;
        const ImportResult pdf = importPdfToImages(pdfPath, 200.0);
        if (!pdf.ok)
            return fail("import pdf", pdf.error);
        if (pdf.pages.size() != 2)
            return fail("import pdf-pages", QStringLiteral("PDF 应 2 页，实 %1")
                                                .arg(pdf.pages.size()));
        if (pdf.pages.at(0).image.isNull() || pdf.pages.at(0).image.size().isEmpty())
            return fail("import pdf-image", QStringLiteral("PDF 第 1 页图是空的"));
        summary += QStringLiteral("pdf 2 页 %1x%2")
                       .arg(pdf.pages.at(0).image.width())
                       .arg(pdf.pages.at(0).image.height());
        const ImportResult docx =
            importDocxToImages(docxPath, 8 * 36, 8 * 25); // 36×25mm@8px/mm
        if (!docx.ok)
            return fail("import docx", docx.error);
        if (docx.pages.isEmpty())
            return fail("import docx-pages", QStringLiteral("docx 应出 ≥1 页"));
        summary += QStringLiteral(" · docx %1 页").arg(docx.pages.size());
        importDetail = summary;
    }

    // 排列文本（2026-12-04）：无头直插 → 字形几何 + 出口核对（详情见下）。
    QString arrangeDetail;

    // 多页模型（2026-12-04）：在主窗口上走实装入口（不弹对话框的几项），
    // 核对页名/页数/复制到/应用到/切页清撤销/多页 PDF 页数。
    QString pagesDetail;
    {
        MainWindow pageWindow(presets, papersPath);
        pageWindow.setSelfTestMode(true);
        pageWindow.openWithPaper(QStringLiteral("T51021"), 38.0, 25.0, Qt::white, false,
                                 -1.0, -1.0, true, -1.0);
        if (pageWindow.pageCount() != 1 || pageWindow.pageName(0) != QStringLiteral("布局页1"))
            return fail("pages new", QStringLiteral("初始应为单页「布局页1」，实 %1 页「%2」")
                                        .arg(pageWindow.pageCount()).arg(pageWindow.pageName(0)));
        // 单页时右键菜单的删除两项禁用（IL 0x0600012c：Pages.Count > 1 才可用）。
        {
            QMenu *menu = pageWindow.buildPagesMenuForTest();
            if (menu->actions().at(2)->isEnabled() || menu->actions().at(3)->isEnabled())
                return fail("pages menu-disabled1", QStringLiteral("单页时删除两项应禁用"));
            delete menu;
        }
        pageWindow.addDemoText(QStringLiteral("第1页"));
        pageWindow.createNewSubPage();
        if (pageWindow.pageCount() != 2 || pageWindow.pageName(1) != QStringLiteral("布局页2") ||
            pageWindow.openedPageIndex() != 1)
            return fail("pages create", QStringLiteral("新建单页：%1 页「%2」当前 %3")
                                            .arg(pageWindow.pageCount()).arg(pageWindow.pageName(1))
                                            .arg(pageWindow.openedPageIndex()));
        pageWindow.addDemoText(QStringLiteral("第2页"));
        // 复制到·后续页：当前是最后一页 → 没有目标页，页数不变。
        pageWindow.copySelectionToFollowPages();
        if (pageWindow.pageCount() != 2)
            return fail("pages copy", QStringLiteral("复制到后续页不该变页数"));
        pageWindow.createNewSubPage();
        if (pageWindow.pageCount() != 3 || pageWindow.pageName(2) != QStringLiteral("布局页3"))
            return fail("pages create3", QStringLiteral("第三页名不对：「%1」").arg(pageWindow.pageName(2)));
        // 复制到·其他页：第 3 页选区 → 第 1、2 页各追加 1 个。
        pageWindow.addDemoText(QStringLiteral("第3页"));
        pageWindow.copySelectionToOtherPages();
        // 应用到·其他页：第 3 页文字写回第 1、2 页同索引对象。
        pageWindow.applyToOtherPages();

        QString pagesErr;
        QString pagesPdf = QDir::temp().filePath(QStringLiteral("supvan-pages-selftest.pdf"));
        if (!pageWindow.exportPdfTo(pagesPdf, &pagesErr))
            return fail("pages pdf", pagesErr);
        QFile pagesFile(pagesPdf);
        if (!pagesFile.open(QIODevice::ReadOnly))
            return fail("pages pdf", QStringLiteral("读不回 %1").arg(pagesPdf));
        const QByteArray pdfBytes = pagesFile.readAll();
        pagesFile.close();
        int pageObjects = 0;
        int at = pdfBytes.indexOf("/Type /Page");
        while (at >= 0) {
            // 只数 /Page（不数 /Pages 根节点）。
            const QByteArray tail = pdfBytes.mid(at + 11, 1);
            if (tail != "s")
                ++pageObjects;
            at = pdfBytes.indexOf("/Type /Page", at + 1);
        }
        if (pageObjects != 3)
            return fail("pages pdf", QStringLiteral("3 页应出 3 张 PDF 页，实 %1 张").arg(pageObjects));
        // 删后续页：当前在第 3 页，之后没页 → 不变；切到第 2 页删后续 → 只剩 2 页。
        if (!pageWindow.subPageTabBar())
            return fail("pages tabs", QStringLiteral("没有页签条"));
        pageWindow.subPageTabBar()->setCurrentIndex(1);
        if (pageWindow.openedPageIndex() != 1 ||
            pageWindow.pageName(1) != QStringLiteral("布局页2"))
            return fail("pages switch", QStringLiteral("点第 2 个页签没切过去：当前 %1")
                                         .arg(pageWindow.openedPageIndex()));
        // 页签条（资源实证）：单页也显示；右键菜单项集照 IL 0x0600012c + 资源。
        if (pageWindow.subPageTabBar()->isHidden())
            return fail("pages tabs-visible", QStringLiteral("单页时页签条不该隐藏"));
        {
            QMenu *menu = pageWindow.buildPagesMenuForTest();
            const QList<QAction *> acts = menu->actions();
            if (acts.size() != 4 || !acts.at(1)->isSeparator())
                return fail("pages menu", QStringLiteral("右键菜单应为 3 项 + 1 分隔线，实 %1 项")
                                              .arg(acts.size()));
            if (acts.at(0)->text() != QStringLiteral("添加新页(&A)") ||
                acts.at(2)->text() != QStringLiteral("删除页(&D)") ||
                acts.at(3)->text() != QStringLiteral("删除后续页(&F)"))
                return fail("pages menu-text", QStringLiteral("右键菜单文案不对：%1 / %2 / %3")
                                                .arg(acts.at(0)->text(), acts.at(2)->text(),
                                                     acts.at(3)->text()));
            if (!acts.at(2)->isEnabled() || !acts.at(3)->isEnabled())
                return fail("pages menu-enabled", QStringLiteral("多页时删除两项应可用"));
            delete menu;
        }
        // 删后续页 = DeleteAfterSubPages（IL 0x06000136）：删当前页 + 之后全部。
        pageWindow.deleteAfterSubPages();
        if (pageWindow.pageCount() != 1 ||
            pageWindow.openedPageIndex() != 0 ||
            pageWindow.pageName(0) != QStringLiteral("布局页1"))
            return fail("pages delete-after",
                        QStringLiteral("从第 2 页删后续：应剩 1 页「布局页1」，实 %1 页，当前 %2")
                            .arg(pageWindow.pageCount()).arg(pageWindow.openedPageIndex()));
        // 多页后右键菜单删除两项变可用；最后一页「删除后续页」也删当前页（IL 无前置）。
        pageWindow.createNewSubPage();
        {
            QMenu *menu = pageWindow.buildPagesMenuForTest();
            if (!menu->actions().at(2)->isEnabled() || !menu->actions().at(3)->isEnabled())
                return fail("pages menu-enabled2", QStringLiteral("多页后删除两项应可用"));
            delete menu;
        }
        pageWindow.deleteAfterSubPages(); // 当前 = 第 2 页（最后一页）→ 删当前页，回单页
        if (pageWindow.pageCount() != 1)
            return fail("pages delete-after-last",
                        QStringLiteral("最后一页删后续应连当前页一起删，实 %1 页").arg(pageWindow.pageCount()));
        // 删当前页：先再建一页，删它 → 回单页。
        pageWindow.createNewSubPage();
        pageWindow.deleteCurrentSubPage();
        if (pageWindow.pageCount() != 1 || pageWindow.pageName(0) != QStringLiteral("布局页1"))
            return fail("pages delete-current",
                        QStringLiteral("删当前页后：%1 页，当前「%2」")
                            .arg(pageWindow.pageCount()).arg(pageWindow.pageName(0)));
        // 删空自动新建：再删唯一一页 → 自动补一页。
        pageWindow.deleteCurrentSubPage();
        if (pageWindow.pageCount() != 1)
            return fail("pages delete-empty",
                        QStringLiteral("删空应自动补页，实 %1 页").arg(pageWindow.pageCount()));
        pagesDetail = QStringLiteral("%1 页，PDF %2 张，删页/删后续(含末页)/补页/右键菜单 ok")
                          .arg(3).arg(pageObjects);
    }

    // 排列文本（2026-12-04）：无头直插 → 字形几何 + 四出口（画布字形、PDF 张数、
    // ZPL/TSPL 注释行、.sef 警告跳过）。
    {
        MainWindow arrangeWindow(presets, papersPath);
        arrangeWindow.setSelfTestMode(true);
        arrangeWindow.openWithPaper(QStringLiteral("T51021"), 38.0, 25.0, Qt::white, false,
                                    -1.0, -1.0, true, -1.0);
        arrangeWindow.insertArrangeTextForTest();
        LabelCanvas *cv = arrangeWindow.canvasForTest();
        const QVector<CanvasItem> items = cv->texts();
        if (items.size() != 1 || items.at(0).kind != CanvasKind::ArrangeText)
            return fail("arrange insert", QStringLiteral("插入后应恰有 1 个排列文本对象，实 %1 个")
                                                    .arg(items.size()));
        const CanvasItem &it = items.at(0);
        if (!it.arrangeGlyph.isValid() || it.arrangeGlyph.points.size() < 12)
            return fail("arrange glyph", QStringLiteral("字形轮廓没落上（点数 %1）")
                                             .arg(it.arrangeGlyph.points.size()));
        if (it.text != QStringLiteral("ABCD1234"))
            return fail("arrange text", QStringLiteral("对象文本应为默认 ABCD1234，实「%1」").arg(it.text));
        if (it.arrange.showBaseline)
            return fail("arrange baseline", QStringLiteral("落对象后基准线应关（原版 FormClosing ShowPath=false）"));
        // 字形框 ≈ 对象框（Zoom 拉满）：误差 0.5mm 内。
        QRectF glyphBox = it.arrangeGlyph.bounds();
        const QRectF expect(it.boxMm.left() * 8.0, it.boxMm.top() * 8.0,
                            it.boxMm.width() * 8.0, it.boxMm.height() * 8.0);
        if (std::abs(glyphBox.left() - expect.left()) > 4.0 ||
            std::abs(glyphBox.top() - expect.top()) > 4.0 ||
            std::abs(glyphBox.right() - expect.right()) > 4.0 ||
            std::abs(glyphBox.bottom() - expect.bottom()) > 4.0)
            return fail("arrange zoom", QStringLiteral("字形应铺满对象框：glyph %1,%2 %3x%4 vs box %5,%6 %7x%8")
                                             .arg(glyphBox.left()).arg(glyphBox.top())
                                             .arg(glyphBox.width()).arg(glyphBox.height())
                                             .arg(expect.left()).arg(expect.top())
                                             .arg(expect.width()).arg(expect.height()));
        // 四出口：PDF 出 1 张且含字形；ZPL/TSPL 出注释行。
        QString err;
        const QString pdf = QDir::temp().filePath(QStringLiteral("supvan-arrange-selftest.pdf"));
        const QVector<LabelText> outs = textsFromCanvas(cv->texts());
        if (outs.size() != 1 || outs.at(0).kind != LabelKind::ArrangeText)
            return fail("arrange funnel", QStringLiteral("导出漏斗应带出 1 个 ArrangeText"));
        PdfPageContent arrangeContent;
        arrangeContent.texts = outs;
        if (!exportPdfPagesFromPaper(arrangeWindow.outputPaperForTest(), {arrangeContent},
                                     pdf, &err, 0))
            return fail("arrange pdf", err);
        const QString zpl = buildZpl(arrangeWindow.outputPaperForTest(), outs);
        if (!zpl.contains(QStringLiteral("^FX排列文本「ABCD1234」")))
            return fail("arrange zpl", QStringLiteral("ZPL 注释行不对：\n%1").arg(zpl));
        const QString tspl = buildTspl(arrangeWindow.outputPaperForTest(), outs);
        if (!tspl.contains(QStringLiteral("; 排列文本「ABCD1234」")))
            return fail("arrange tspl", QStringLiteral("TSPL 注释行不对：\n%1").arg(tspl));
        arrangeDetail = QStringLiteral("字形 %1 点，PDF/ZPL/TSPL/对齐 ok")
                            .arg(it.arrangeGlyph.points.size());
    }

    // 线缆标签（2026-12-06）：无头直插 → 四式格几何（BuildCableLayouts 毫米版）
    // + 导出漏斗逐格出文本（ZPL 旋转码/TSPL 旋转参数）+ .sef 警告跳过。
    QString cableDetail;
    {
        MainWindow cableWindow(presets, papersPath);
        cableWindow.setSelfTestMode(true);
        cableWindow.openWithPaper(QStringLiteral("T51021"), 38.0, 25.0, Qt::white, false,
                                  -1.0, -1.0, true, -1.0);
        LabelCanvas *cv = cableWindow.canvasForTest();
        const QRectF area = cv->printableRectMm();
        // ① 对折 AAAA：2 格 + 轴（直径 4mm → 轴 4mm），格文本 AA。
        CableValue folded;
        folded.style = 0;
        folded.layout = 0; // AAAA
        folded.cableSizeMm = 4.0;
        folded.unit = 1; // 直径
        cv->addCable(QRectF(2.0, 6.0, 30.0, 10.0), folded);
        {
            const LabelCanvas::CableLayoutGeom geom =
                LabelCanvas::cableLayoutGeom(folded, QRectF(2.0, 6.0, 30.0, 10.0));
            if (geom.cells.size() != 2)
                return fail("cable folded-cells",
                            QStringLiteral("对折应 2 格，实 %1").arg(geom.cells.size()));
            const double axis = 4.0; // 直径口径：轴 = size
            const double side = (30.0 - axis) / 2.0;
            if (qAbs(geom.cells.at(0).boxMm.width() - side) > 1e-6 ||
                qAbs(geom.cells.at(1).boxMm.left() - (2.0 + side + axis)) > 1e-6)
                return fail("cable folded-geom",
                            QStringLiteral("对折格宽/位置不符：side=%1 left1=%2")
                                .arg(geom.cells.at(0).boxMm.width())
                                .arg(geom.cells.at(1).boxMm.left()));
            if (geom.cells.at(0).rotationDeg != 0 || geom.cells.at(1).rotationDeg != 0)
                return fail("cable folded-rot", QStringLiteral("AAAA 横排应 0°"));
        }
        // ② 对折 AAAAV：A 格 270°、B 格 90°。
        {
            CableValue v = folded;
            v.layout = 1; // AAAAV
            const LabelCanvas::CableLayoutGeom geom =
                LabelCanvas::cableLayoutGeom(v, QRectF(2.0, 6.0, 30.0, 10.0));
            if (geom.cells.at(0).rotationDeg != 270 || geom.cells.at(1).rotationDeg != 90)
                return fail("cable foldedv-rot", QStringLiteral("AAAAV 应 A=270° B=90°"));
        }
        // ③ 缠绕：直径 2mm → 周长 6.28mm；块宽 ≈ 高×0.7+0.25；270° 竖排。
        CableValue wrap;
        wrap.style = 1;
        wrap.cableSizeMm = 2.0;
        wrap.unit = 1;
        wrap.repeatText = true;
        wrap.styleFull = true;
        {
            const QRectF box(1.0, 5.0, 30.0, 8.0);
            const LabelCanvas::CableLayoutGeom geom = LabelCanvas::cableLayoutGeom(wrap, box);
            const double blockMm = 8.0 * 0.7 + 0.25;
            const int want = qMax(1, int(30.0 / blockMm));
            if (geom.cells.size() != want)
                return fail("cable wrap-cells", QStringLiteral("缠绕应 %1 格，实 %2")
                                                     .arg(want).arg(geom.cells.size()));
            for (const LabelCanvas::CableCell &cell : geom.cells) {
                if (cell.rotationDeg != 270)
                    return fail("cable wrap-rot", QStringLiteral("缠绕块应 270° 竖排"));
                if (cell.text != QStringLiteral("ABC"))
                    return fail("cable wrap-text", QStringLiteral("缠绕块文本应为 ABC"));
            }
        }
        // ④ 面板：块数 3 → 3 格 + 2 条分割线；端口默认竖排。
        CableValue plate;
        plate.style = 2;
        plate.blockCount = 3;
        plate.splitStyle = 1; // 点线
        {
            const QRectF box(1.0, 5.0, 30.0, 8.0);
            const LabelCanvas::CableLayoutGeom geom = LabelCanvas::cableLayoutGeom(plate, box);
            if (geom.cells.size() != 3 || geom.splitLines.size() != 2)
                return fail("cable plate", QStringLiteral("面板应 3 格 2 线，实 %1 格 %2 线")
                                               .arg(geom.cells.size()).arg(geom.splitLines.size()));
            if (qAbs(geom.cells.at(0).boxMm.width() - 10.0) > 1e-6)
                return fail("cable plate-width", QStringLiteral("面板格宽应 10mm，实 %1")
                                                     .arg(geom.cells.at(0).boxMm.width()));
            if (geom.cells.at(0).text != QStringLiteral("1"))
                return fail("cable plate-text", QStringLiteral("面板块文本应为序号 1..N"));
        }
        // ⑤ 导出漏斗：缠绕对象 → 每格一个文本对象（270° 旋转进 ZPL/TSPL）。
        cv->addCable(QRectF(2.0, 16.0, 30.0, 6.0), wrap);
        const QVector<LabelText> outs = textsFromCanvas(cv->texts());
        // 对折 2 格 + 缠绕 N 格。
        if (outs.size() < 4)
            return fail("cable funnel", QStringLiteral("导出漏斗应 ≥4 个文本格，实 %1")
                                            .arg(outs.size()));
        bool sawRotated = false;
        for (const LabelText &lt : outs) {
            if (lt.rotationDeg == 270)
                sawRotated = true;
        }
        if (!sawRotated)
            return fail("cable rotated", QStringLiteral("漏斗里应有 270° 旋转块（缠绕）"));
        QString err;
        const QString pdf = QDir::temp().filePath(QStringLiteral("supvan-cable-selftest.pdf"));
        PdfPageContent cableContent;
        cableContent.texts = outs;
        if (!exportPdfPagesFromPaper(cableWindow.outputPaperForTest(), {cableContent},
                                     pdf, &err, 0))
            return fail("cable pdf", err);
        const QString zpl = buildZpl(cableWindow.outputPaperForTest(), outs);
        if (!zpl.contains(QLatin1String("^A0B,"))) // 270° = B 朝向码
            return fail("cable zpl", QStringLiteral("ZPL 应含 ^A0B（270° 块）：\n%1").arg(zpl));
        const QString tspl = buildTspl(cableWindow.outputPaperForTest(), outs);
        if (!tspl.contains(QStringLiteral(",270,")))
            return fail("cable tspl", QStringLiteral("TSPL 应含 270° 旋转参数：\n%1").arg(tspl));
        // ⑥ .sef 保存：新建对象警告跳过（同排列文本口径）。
        SefSkeletonPick pick = pickSefSkeleton(38.0, 25.0);
        if (!pick.ok)
            return fail("cable sef-pick", QStringLiteral("38×25 应有 Cup cake 骨架"));
        const QString sef = QDir::temp().filePath(QStringLiteral("supvan-cable-selftest.sef"));
        const SefSaveResult saved =
            saveSef(sef, pick.root, cv->texts(), 38.0, 25.0);
        if (!saved.ok)
            return fail("cable sef", saved.error);
        if (saved.warnings.isEmpty())
            return fail("cable sef-warn", QStringLiteral("新建线缆标签应警告跳过（无实样模板）"));
        bool cableWarned = false;
        for (const QString &w : saved.warnings) {
            if (w.contains(QStringLiteral("线缆标签")))
                cableWarned = true;
        }
        if (!cableWarned)
            return fail("cable sef-warn2", QStringLiteral("警告应点名线缆标签：%1")
                                                .arg(saved.warnings.join(QStringLiteral("、"))));
        cableDetail = QStringLiteral("对折/缠绕/面板格几何 + 漏斗 %1 格 + ZPL/TSPL 旋转 ok")
                          .arg(outs.size());
    }

    // 条码码制（§10.36/§10.50）：九种一维码的模块串形状、位数/字符集拒绝、
    // 码制表与分发。装了 libzint 时编码器就是原版那套（ZintBarcodeGenerator.cs）。
    {
        // 内置表仍然单测（没有 libzint 的构建靠它，且它不在 zint 路径上）；
        // 注意内置 CODE39 是 3:1 宽窄比（191 模块），libzint 是原版的 2:1（155）。
        bool ok = false;
        const QString m39Builtin = code39Modules(QStringLiteral("0123456789"), &ok);
        if (!ok || m39Builtin.size() != 191
            || !m39Builtin.startsWith(QLatin1String("100010111011101")))
            return fail("barcode code39 builtin",
                        QStringLiteral("内置 CODE39 表不对：len=%1").arg(m39Builtin.size()));
        if (code128bModules(QStringLiteral("HR026"), &ok).isEmpty() || !ok)
            return fail("barcode code128 builtin", QStringLiteral("内置 CODE128 编不了 HR026"));

        bool badOk = true;
        code39Modules(QStringLiteral("中"), &badOk);
        if (badOk)
            return fail("barcode code39 charset", QStringLiteral("非法字符没有被拒绝"));

#ifdef SUPVAN_HAVE_ZINT
        // libzint 路径：模块数 = 位图宽 ÷ px/module。EAN/UPC 比 symbol->width
        // 多出来的就是标准静区（原版同样把含静区的位图拉进框里）。
        struct Expect {
            const char *data;
            int format;
            int modules;
            const char *what;
        };
        const Expect expectations[] = {
            { "0123456789", 4, 155, "CODE39" },
            { "ABC123", 8, 91, "CODE93" },
            { "HR026", 16, 90, "CODE128(B)" },
            { "1234", 16, 57, "CODE128(C 子集)" },
            { "A1234B", 2, 62, "Codabar" },
            { "12345678", 256, 81, "ITF" },
            { "5901234123457", 128, 113, "EAN-13(含静区 9+9)" },
            { "1234567", 64, 81, "EAN-8(含静区 7+7)" },
            { "03600029145", 16384, 113, "UPC-A(含静区 9+9)" },
            { "01234565", 32768, 67, "UPC-E(含静区 8+8)" },
        };
        for (const Expect &e : expectations) {
            bool eok = false;
            const QString modules = barcodeModules(QString::fromLatin1(e.data), e.format, &eok);
            if (!eok || modules.size() != e.modules)
                return fail("barcode modules",
                            QStringLiteral("%1 模块数应 %2，实 %3（ok=%4）")
                                .arg(QLatin1String(e.data))
                                .arg(e.modules)
                                .arg(modules.size())
                                .arg(eok));
        }
        // EAN-13 只给 12 位时由 zint 补校验位，结果必须与 13 位写法逐模块一致。
        bool ok12 = false;
        bool ok13 = false;
        const QString ean12 = barcodeModules(QStringLiteral("590123412345"), 128, &ok12);
        const QString ean13 = barcodeModules(QStringLiteral("5901234123457"), 128, &ok13);
        if (!ok12 || !ok13 || ean12 != ean13)
            return fail("barcode ean13 check digit",
                        QStringLiteral("12 位与 13 位（含校验位）结果不一致"));

        // 位数/字符集：必须在进 zint 前被拒（zint 自己对位数很宽容）。
        struct Reject {
            const char *data;
            int format;
        };
        const Reject rejects[] = {
            { "12345", 128 },   // EAN-13 位数不对
            { "ABC", 128 },     // EAN-13 非数字
            { "123", 256 },     // ITF 奇数位
            { "1234", 2 },      // Codabar 缺 A/B/C/D 起止
            { "123456", 16384 }, // UPC-A 位数不对
        };
        for (const Reject &r : rejects) {
            QString why;
            if (barcodeDataValid(QString::fromLatin1(r.data), r.format, &why))
                return fail("barcode reject",
                            QStringLiteral("码制 %1 的 \"%2\" 应被拒但没有")
                                .arg(r.format)
                                .arg(QLatin1String(r.data)));
        }
#endif

        // 码制目录 = 反编译 BarcodeFormatVO.GetList() 的 13 项，逐项对表
        //（顺序/显示名/ZXing 值；2026-11-18 订正：+CODE93(8)、+AztecCode(4096)，
        // 删错记的 CODE-11/UPC-2-digit，"QR Code" → "QR CODE"）。
        static const int kZx[13] = { 4, 8, 16, 2, 256, 16384, 32768, 64, 128,
                                     2048, 32, 4096, 1024 };
        static const char *const kNm[13] = {
            "CODE39", "CODE93", "CODE128", "Codabar", "ITF", "UPC-A", "UPC-E",
            "EAN-8", "EAN-13", "QR CODE", "Data Matrix", "AztecCode", "PDF417",
        };
        const QVector<BarcodeTypeInfo> &cat = barcodeTypeCatalog();
        if (cat.size() != 13)
            return fail("barcode catalog",
                        QStringLiteral("码制表应 13 项，实 %1 项").arg(cat.size()));
        for (int i = 0; i < 13; ++i) {
            if (cat.at(i).zxing != kZx[i]
                || QLatin1String(cat.at(i).name) != QLatin1String(kNm[i]))
                return fail("barcode catalog",
                            QStringLiteral("第 %1 项应 %2/%3，实 %4/%5")
                                .arg(i + 1).arg(QLatin1String(kNm[i])).arg(kZx[i])
                                .arg(QLatin1String(cat.at(i).name)).arg(cat.at(i).zxing));
        }
        // 支持位：九种一维码全出墨；2D 四种按用户决定不做。
#ifdef SUPVAN_HAVE_ZINT
        static const int kLinear[9] = { 4, 8, 16, 2, 256, 16384, 32768, 64, 128 };
        for (const int f : kLinear)
            if (!barcodeTypeSupported(f))
                return fail("barcode support",
                            QStringLiteral("一维码制 %1 应支持，实为不支持").arg(f));
#else
        if (!barcodeTypeSupported(16) || !barcodeTypeSupported(4)
            || barcodeTypeSupported(8))
            return fail("barcode support", QStringLiteral("无 zint 构建的支持位不对"));
#endif
        if (barcodeTypeSupported(2048) || barcodeTypeSupported(32)
            || barcodeTypeSupported(4096) || barcodeTypeSupported(1024))
            return fail("barcode support", QStringLiteral("2D 码制不应支持"));

        bool okDispatch = false;
        const QString m39Dispatch = barcodeModules(QStringLiteral("0123456789"), 4, &okDispatch);
        if (!okDispatch || m39Dispatch.isEmpty())
            return fail("barcode dispatch", QStringLiteral("按码制分发取不到 CODE39"));
#ifndef SUPVAN_HAVE_ZINT
        if (m39Dispatch != code39Modules(QStringLiteral("0123456789")))
            return fail("barcode dispatch", QStringLiteral("按码制分发结果与直编不一致"));
#endif
    }

    // .sef 保存往返（§10.35）：合成 7 类对象 → 保存 → 导入 → 逐项比对；
    // 再把 Cup cake 骨架原样走「导入 → 保存 → 导入」，PageModel 必须一字不动。
    const QString sefSavePath =
        info.dir().filePath(info.completeBaseName() + QStringLiteral("-save.sef"));
    QString sefSaveError;
    if (!sefSaveSelfTest(sefSavePath, &sefSaveError)) return fail("sef save", sefSaveError);

    // 程序图标：原版 app.ico 的三帧必须真的加载进来（窗口/任务栏都用它）。
    const QIcon programIcon = appIcon();
    QStringList iconSizes;
    for (const QSize &size : programIcon.availableSizes())
        iconSizes << QStringLiteral("%1x%2").arg(size.width()).arg(size.height());
    if (iconSizes.isEmpty())
        return fail("app icon", QStringLiteral("app.ico 没有加载到任何尺寸"));

    QTextStream out(stdout);
    out << "self-test: ok"
        << " papers=" << presets.size()
        << " paper=" << paper.label()
        << " pdf=" << pdfPath << " pdf_bytes=" << pdfBytes
        << " zpl=" << zplPath << " zpl_bytes=" << zpl.size()
        << " tspl=" << tsplPath << " tspl_bytes=" << tspl.size()
        << " output=" << nowasteDetail
        << " canvas=" << canvasDetail
        << " pages=" << pagesDetail
        << " arrange=" << arrangeDetail
        << " cable=" << cableDetail
        << " import=" << importDetail
        << " manage=" << manageDetail
        << " settings=" << settingsDetail
        << " icon=" << iconSizes.join(',')
        << " symbols=" << symbolCount << " symbol_cats=" << symbolCategoryCount
        << " sef_save=" << sefSavePath
        << "\n";
    out.flush();
    return 0;
}

} // namespace

// --text-effect：数字 0-7 或字效项名（§10.45：无效果/渐阴影/阴影/水平/轮廓线/
// 包围线/文字外框/颜色翻转）。解析不了回 0（无效果）。
int demoTextEffect(const QString &spec)
{
    bool ok = false;
    const int number = spec.toInt(&ok);
    if (ok && number >= 0 && number < textEffectCount())
        return number;
    for (int effect = 0; effect < textEffectCount(); ++effect) {
        if (textEffectName(effect) == spec)
            return effect;
    }
    return 0;
}

// --text-script（§10.46）：数字 0/1/2 或 无/上标/下标。解析不了回 0（无）。
int demoTextScript(const QString &spec)
{
    bool ok = false;
    const int number = spec.toInt(&ok);
    if (ok && number >= 0 && number <= 2)
        return number;
    if (spec == QStringLiteral("上标"))
        return 1;
    if (spec == QStringLiteral("下标"))
        return 2;
    return 0;
}

// --menu-dump：递归打印菜单树（文本核对《菜单对照表.md》；隐藏项本就不渲染）。
static void dumpMenuTree(QMenu *menu, const QString &prefix)
{
    for (QAction *action : menu->actions()) {
        if (action->isSeparator()) {
            std::printf("%s──\n", qPrintable(prefix));
            continue;
        }
        const QString text = QString(action->text()).remove(QLatin1Char('&'));
        if (action->menu()) {
            std::printf("%s[子菜单] %s\n", qPrintable(prefix), qPrintable(text));
            dumpMenuTree(action->menu(), prefix + QStringLiteral("　"));
        } else {
            std::printf("%s%s%s\n", qPrintable(prefix), qPrintable(text),
                        action->isEnabled() ? QString() : QStringLiteral("（禁用）"));
        }
    }
}

int main(int argc, char **argv) {
    bool headless = false;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QLatin1String("--export-pdf") || arg == QLatin1String("--self-test") ||
            arg == QLatin1String("--export-zpl") || arg == QLatin1String("--export-tspl") ||
            arg == QLatin1String("--print-tcp") || arg == QLatin1String("--print-cups") ||
            arg == QLatin1String("--print-raster-shot") || arg == QLatin1String("--dump-icons") ||
            arg == QLatin1String("--symbol-shot") || arg == QLatin1String("--symbol-dialog-shot") ||
            arg == QLatin1String("--sef-scan") || arg == QLatin1String("--xlsx-dump") ||
            arg == QLatin1String("--sef-rewrite") ||
            arg == QLatin1String("--excel-dialog-shot") || arg == QLatin1String("--barcode-dialog-shot") ||
            arg == QLatin1String("--datetime-dialog-shot") ||
            arg == QLatin1String("--serial-dialog-shot") || arg == QLatin1String("--mark-dialog-shot") ||
            arg == QLatin1String("--table-dialog-shot") || arg == QLatin1String("--menu-dump") ||
            arg == QLatin1String("--datasource-dialog-shot") ||
            arg == QLatin1String("--window-grab") ||
            arg == QLatin1String("--grab-clean"))
            headless = true;
    }
    if (headless && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("supvan"));
    // 程序图标 = 原版 SupvanEditor 的 app.ico（16/32/48 三帧编进可执行文件）。
    // 窗口、任务栏、对话框都跟着它走。
    app.setWindowIcon(appIcon());
    app.setDesktopFileName(QStringLiteral("supvan"));
    app.setStyle(QStringLiteral("Fusion"));
    // 整个 UI 是原版的浅色外观，调色板必须钉死成浅色，不能跟目标机的系统主题走。
    // CatOS 深色模式下平台主题给 Fusion 一套「浅字」调色板：样式表只定了浅底、
    // 没写字色的控件（对象面板标签、停靠栏标题、菜单等）就成了浅底白字——
    // 用户 2026-11-17 截图里对象面板文字看不见就是这个原因。
    {
        QPalette light;
        light.setColor(QPalette::Window, QColor(0xf0, 0xf2, 0xf5));
        light.setColor(QPalette::WindowText, QColor(0x1f, 0x23, 0x28));
        light.setColor(QPalette::Base, Qt::white);
        light.setColor(QPalette::AlternateBase, QColor(0xf5, 0xf6, 0xf8));
        light.setColor(QPalette::Text, QColor(0x1f, 0x23, 0x28));
        light.setColor(QPalette::Button, QColor(0xf7, 0xf9, 0xfb));
        light.setColor(QPalette::ButtonText, QColor(0x1f, 0x23, 0x28));
        light.setColor(QPalette::BrightText, Qt::white);
        light.setColor(QPalette::ToolTipBase, QColor(0xff, 0xff, 0xe1));
        light.setColor(QPalette::ToolTipText, QColor(0x1f, 0x23, 0x28));
        light.setColor(QPalette::Highlight, QColor(0xc8, 0xe0, 0xf4));
        light.setColor(QPalette::HighlightedText, QColor(0x12, 0x45, 0x6b));
        light.setColor(QPalette::PlaceholderText, QColor(0x9a, 0xa1, 0xaa));
        light.setColor(QPalette::Disabled, QPalette::WindowText, QColor(0xa0, 0xa6, 0xae));
        light.setColor(QPalette::Disabled, QPalette::Text, QColor(0xa0, 0xa6, 0xae));
        light.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0xa0, 0xa6, 0xae));
        app.setPalette(light);
    }
    QFont appFont;
    appFont.setFamilies({QStringLiteral("Noto Sans CJK SC"),
                         QStringLiteral("Source Han Sans SC"),
                         QStringLiteral("WenQuanYi Zen Hei"),
                         QStringLiteral("Microsoft YaHei"),
                         QStringLiteral("DejaVu Sans")});
    appFont.setPixelSize(12);
    app.setFont(appFont);
    // 悬浮说明（tooltip）必须显式给一条样式：只要程序里设过任何样式表，Qt 就走
    // QStyleSheetStyle 画 tooltip，默认那套「浅黄底 + 黑字 + 边框」不再生效，
    // 结果是一个白色无边框的空框（用户 2026-11-06 反馈「白色、无边、无字」）。
    app.setStyleSheet(QStringLiteral(
        "QMainWindow { background:#f0f2f5; }"
        "QMenuBar { background:#f7f9fb; }"
        "QStatusBar { background:#f0f2f5; }"
        "QToolTip { color:#1f2328; background-color:#ffffe1; border:1px solid #8a8a8a;"
        " padding:3px 6px; }"));
    // 样式表只管到文字与边框，底色再走调色板兜一层（有些平台下 QTipLabel 用
    // ToolTipBase 画底，样式表里那条 background-color 不生效）。
    {
        QPalette tipPalette = QToolTip::palette();
        tipPalette.setColor(QPalette::ToolTipBase, QColor(0xff, 0xff, 0xe1));
        tipPalette.setColor(QPalette::ToolTipText, QColor(0x1f, 0x23, 0x28));
        QToolTip::setPalette(tipPalette);
    }

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Supvan 标签编辑器 Qt 6 原生原型（技术纵切片）"));
    parser.addHelpOption();
    const QCommandLineOption papersOption(QStringLiteral("papers"),
                                          QStringLiteral("介质目录 JSON 路径。"),
                                          QStringLiteral("path"), QStringLiteral("papers.json"));
    // 符号库：可选的外部 JSON（按需加载）。
    const QCommandLineOption symbolsOption(QStringLiteral("symbols"),
                                           QStringLiteral("符号库 JSON 路径。"),
                                           QStringLiteral("path"), QStringLiteral("symbols.json"));
    // 装饰框库：原版 templates 里 5 套内置花边导出的 JSON。
    const QCommandLineOption framesOption(QStringLiteral("frames"),
                                          QStringLiteral("装饰框库 JSON 路径。"),
                                          QStringLiteral("path"), QStringLiteral("frames.json"));
    const QCommandLineOption pdfOption(QStringLiteral("export-pdf"),
                                       QStringLiteral("无头导出 PDF。"), QStringLiteral("path"));
    const QCommandLineOption zplOption(QStringLiteral("export-zpl"),
                                       QStringLiteral("无头导出 ZPL。"), QStringLiteral("path"));
    const QCommandLineOption tsplOption(QStringLiteral("export-tspl"),
                                        QStringLiteral("无头导出 TSPL。"), QStringLiteral("path"));
    const QCommandLineOption tcpOption(QStringLiteral("print-tcp"),
                                       QStringLiteral("通过 TCP 发送 ZPL (host:port)。"), QStringLiteral("target"));
    const QCommandLineOption cupsOption(QStringLiteral("print-cups"),
                                        QStringLiteral("通过 CUPS raw 队列发送 TSPL。"), QStringLiteral("queue"));
    const QCommandLineOption selfTestOption(QStringLiteral("self-test"),
                                            QStringLiteral("无头自检并校验 PDF/ZPL/TSPL。"), QStringLiteral("pdfPath"));
    const QCommandLineOption dialogOption(QStringLiteral("dialog-preview"),
                                          QStringLiteral("启动时直接打开新建标签对话框（界面核对用）。"));
    const QCommandLineOption dialogCategoryOption(QStringLiteral("dialog-category"),
                                                  QStringLiteral("弹窗启动时选中的分类（如「02F线缆标签」）。"),
                                                  QStringLiteral("name"));
    const QCommandLineOption topOption(QStringLiteral("always-on-top"),
                                       QStringLiteral("窗口置顶（界面截图取证用）。"));
    const QCommandLineOption maximizeOption(QStringLiteral("maximize"),
                                            QStringLiteral("启动时最大化窗口（与 1920×1040 截图对齐用）。"));
    const QCommandLineOption paperIndexOption(QStringLiteral("paper-index"),
                                              QStringLiteral("启动时选中第 n 个介质预设（界面截图取证用）。"),
                                              QStringLiteral("n"));
    const QCommandLineOption tileOption(QStringLiteral("tile"),
                                        QStringLiteral("按「常用标签」第 n 项建立画布，等同弹窗里选中后点确定（截图取证用）。"),
                                        QStringLiteral("n"));
    const QCommandLineOption tileCategoryOption(QStringLiteral("tile-category"),
                                                QStringLiteral("与 --tile 搭配，指定分类（如「02F线缆标签」）。"),
                                                QStringLiteral("name"));
    const QCommandLineOption textDemoOption(QStringLiteral("text-demo"),
                                            QStringLiteral("建好画布后在页面中央放一个文本框（截图取证用）。"),
                                            QStringLiteral("text"));
    const QCommandLineOption textStyleOption(QStringLiteral("text-style"),
                                             QStringLiteral("与 --text-demo 搭配，b/i/u/m 组合设置"
                                                            "加粗倾斜下划线与翻转（m=水平镜像，原版「翻转」）。"),
                                             QStringLiteral("style"));
    const QCommandLineOption textEffectOption(
        QStringLiteral("text-effect"),
        QStringLiteral("与 --text-demo 搭配，给文本套字效（§10.45）：0-7 或项名"
                       "（无效果/渐阴影/阴影/水平/轮廓线/包围线/文字外框/颜色翻转）。"),
        QStringLiteral("effect"));
    const QCommandLineOption textScriptOption(
        QStringLiteral("text-script"),
        QStringLiteral("与 --text-demo 搭配，给文本套上下标（§10.46）：0/1/2 或"
                       " 无/上标/下标。"),
        QStringLiteral("script"));
    const QCommandLineOption textSpacingOption(
        QStringLiteral("text-spacing"),
        QStringLiteral("与 --text-demo 搭配，给文本设字间距（§10.46，mm，如 0.4）。"),
        QStringLiteral("mm"));
    const QCommandLineOption textLspacingOption(
        QStringLiteral("text-lspacing"),
        QStringLiteral("与 --text-demo 搭配，给文本设行间距倍率（§10.46，如 1.5）。"),
        QStringLiteral("ratio"));
    const QCommandLineOption textWrapOption(
        QStringLiteral("text-wrap"),
        QStringLiteral("与 --text-demo 搭配，开关自动换行（§10.46）：on/off，"
                       "off = 只按显式换行、整行缩字装框宽。"),
        QStringLiteral("on|off"));
    // C1 真机取证：一张 50×30 五格测试标（字距/行距/折行/上下标/竖排）。
    const QCommandLineOption a7PrintTestOption(
        QStringLiteral("a7-print-test"),
        QStringLiteral("铺 50×30 的 A7 五项测试标，配 --print-once / --print-raster-shot 用。"));
    const QCommandLineOption barcodeDemoOption(QStringLiteral("barcode-demo"),
                                               QStringLiteral("建好画布后插入一个 Code 128 条码（截图取证用）。"),
                                               QStringLiteral("data"));
    const QCommandLineOption imageDemoOption(QStringLiteral("image-demo"),
                                             QStringLiteral("建好画布后插入一张图片（截图取证用）。"),
                                             QStringLiteral("path"));
    // 取一张现成的位图，按与画布相同的毫米坐标画进 PDF（核对图片位置是否一致）。
    const QCommandLineOption pdfImageOption(QStringLiteral("pdf-image"),
                                             QStringLiteral("--export-pdf 时把该图片按 --image-demo 的位置画进 PDF。"),
                                             QStringLiteral("path"));
    // 一套互不遮挡的取证版面（文本 + 图片 + 条码），GUI 与 PDF 用同一组毫米框。
    const QCommandLineOption emptyTextOption(QStringLiteral("empty-text"),
                                             QStringLiteral("建好画布后在页面中央双击空白：空文本框 + 编辑态（取证用）。"));
    const QCommandLineOption demoLayoutOption(QStringLiteral("demo-layout"),
                                              QStringLiteral("画布上摆好文本/图片/条码（传图片路径），用于截图与 PDF 对照。"),
                                              QStringLiteral("image"));
    // 取证用：走一遍复制/粘贴/对齐，画面与状态栏都是真实操作的结果。
    const QCommandLineOption demoEditOpsOption(QStringLiteral("demo-edit-ops"),
                                               QStringLiteral("截图用：新建文本 → 复制 → 粘贴 → 右对齐。"));
    // 取证用：一张页上摆文本/矩形/线条/表格/转 90° 文本/镜像文本（命令条那批对象）。
    const QCommandLineOption shapeDemoOption(QStringLiteral("shape-demo"),
                                             QStringLiteral("截图用：摆一套线条/矩形/表格/文字方向/镜像。"));
    // 取证用（2026-12-04）：页上并排摆形状 5 种（圆角矩形/椭圆/三角形/圆形/直角箭头）。
    const QCommandLineOption shapesDemoOption(QStringLiteral("shapes-demo"),
                                              QStringLiteral("截图用：摆形状 5 种（圆角矩形/椭圆/三角形/圆形/直角箭头）。"));
    // 取证用：页面上摆几个原版符号库里的符号。
    const QCommandLineOption symbolDemoOption(QStringLiteral("symbol-demo"),
                                              QStringLiteral("截图用：摆几个原版符号库的符号。"));
    // 取证用：把一条装饰框铺满可打印区（默认「特殊边框|17」，可传「分类|名称」）。
    const QCommandLineOption frameDemoOption(QStringLiteral("frame-demo"),
                                             QStringLiteral("截图用：装饰框铺满标签四周（空=内置样式1，builtin:N，或 分类|名称）。"),
                                             QStringLiteral("spec"), QStringLiteral(""));
    // 取证：命令条每个按钮的图标/文字/变体菜单（确认那一排是图标而不是汉字）。
    const QCommandLineOption uiMetricsOption(QStringLiteral("ui-metrics"),
                                             QStringLiteral("打印命令条按钮的图标/文字/菜单后退出。"));
    // 取证：把命令条那一排单独存成 PNG（和原版截图逐图标比对）。
    const QCommandLineOption barShotOption(QStringLiteral("bar-shot"),
                                           QStringLiteral("保存命令条截图后退出。"),
                                           QStringLiteral("path"));
    // 取证：把命令条第一个按钮的悬浮说明渲染出来存 PNG（检查有没有字、有没有边框）。
    const QCommandLineOption tooltipShotOption(QStringLiteral("tooltip-shot"),
                                               QStringLiteral("保存命令条悬浮说明截图后退出。"),
                                               QStringLiteral("path"));
    // 取证用：把选中对象按可打印区对齐（left/center/right/top/bottom/vcenter）。
    const QCommandLineOption alignDemoOption(QStringLiteral("align-demo"),
                                             QStringLiteral("截图用：按可打印区对齐选中对象。"),
                                             QStringLiteral("dir"));
    // 取证用：纸张方向切换（landscape/portrait）。走功能区「横向/纵向」同一条
    // setPaperOrientation 路（对象坐标不动）；配 --window-grab 截核对图。
    const QCommandLineOption orientDemoOption(QStringLiteral("demo-orient"),
                                              QStringLiteral("截图用：切纸张方向（landscape/portrait）。"),
                                              QStringLiteral("dir"));
    // 输出位置取证：按当前画布（含 --tile / --barcode-demo 等）导出 PDF 后直接退出。
    const QCommandLineOption canvasPdfOption(QStringLiteral("canvas-pdf"),
                                              QStringLiteral("按当前画布页尺寸导出 PDF 并退出（核对打印位置）。"),
                                              QStringLiteral("path"));
    // A4 命令流取证：按当前画布（含图片 → ZPL ^GFA / TSPL 注释行）导出打印命令流。
    // 与 GUI「导出打印命令」同一条 canvasTexts() 路径，份数用 --copies。
    const QCommandLineOption exportCommandsOption(QStringLiteral("export-commands"),
                                                  QStringLiteral("按当前画布导出 ZPL/TSPL 命令流（后缀 .tspl 走 TSPL）并退出。"),
                                                  QStringLiteral("path"));
    // 页面朝向：0（默认）横向页，与画布同向；90/270 出竖页，给 25 mm 宽的标签机。
    const QCommandLineOption rotatePrintOption(QStringLiteral("rotate-print"),
                                               QStringLiteral("导出 PDF 时整页旋转的角度（0/90/270）。"),
                                               QStringLiteral("deg"), QStringLiteral("0"));
    // 字体菜单取证：把功能区「字体」下拉展开、量出高度并存一张图后退出。
    // 目标机没有 xdotool/wtype，点不开菜单，所以由程序自己弹。
    const QCommandLineOption fontMenuShotOption(QStringLiteral("font-menu-shot"),
                                                 QStringLiteral("展开「字体」下拉并截图后退出。"),
                                                 QStringLiteral("path"));
    // 打印设置取证：把「打印设置」窗口弹出来截一张后退出。
    const QCommandLineOption printSettingsShotOption(QStringLiteral("print-settings-shot"),
                                                     QStringLiteral("截取「打印设置」窗口后退出。"),
                                                     QStringLiteral("path"));
    // 打印光栅取证：把「打印设置 → 确定」真正会送给 supvan-hid 的 8 px/mm 单色图存下来。
    const QCommandLineOption printRasterShotOption(QStringLiteral("print-raster-shot"),
                                                   QStringLiteral("保存打印光栅 PNG 后退出（不连打印机）。"),
                                                   QStringLiteral("path"));
    // 画布取证：把画布控件本身存成 PNG（页面左上角 = 控件内容原点 + (32,30)）。
    const QCommandLineOption canvasGrabOption(QStringLiteral("canvas-grab"),
                                              QStringLiteral("保存画布控件截图后退出。"),
                                              QStringLiteral("path"));
    // 图标安装：把矢量图标按各尺寸写成 PNG（hicolor 目录用），同一份矢量保证和窗口图标一致。
    // 取证：把符号库里的一条（分类|名称）渲染成 artifacts/symbol-shot.png（和 GDI+ 参考图对表）。
    const QCommandLineOption symbolShotOption(QStringLiteral("symbol-shot"),
                                              QStringLiteral("渲染一个符号到 PNG 后退出。"),
                                              QStringLiteral("分类|名称"));
    // 取证：抓画布前先清掉选中框（选框会盖在文字上，像素比对会受影响）。
    const QCommandLineOption grabCleanOption(QStringLiteral("grab-clean"),
                                             QStringLiteral("抓画布前清除选择（配 --canvas-grab）。"));
    // 打开原版工程：--open-sef 工程.sef（可配 --canvas-grab / --canvas-pdf 取证）。
    const QCommandLineOption openSefOption(QStringLiteral("open-sef"),
                                           QStringLiteral("打开原版 .sef 工程后继续（可配取证开关）。"),
                                           QStringLiteral("path"));
    // Excel：把表读出来打印（验证读取器）。
    const QCommandLineOption xlsxDumpOption(QStringLiteral("xlsx-dump"),
                                            QStringLiteral("读表格（.xlsx/.xls/.csv）并打印表头/行数后退出。"),
                                            QStringLiteral("path"));
    // Excel：把表第 N 行（默认 0）填进当前画布上绑了列的对象（配 --open-sef 用）。
    const QCommandLineOption excelBindOption(QStringLiteral("excel-bind"),
                                             QStringLiteral("按行填充绑定对象：path[#row]。"),
                                             QStringLiteral("path[#row]"));
    // 取证：整个主窗口截图。
    const QCommandLineOption windowGrabOption(QStringLiteral("window-grab"),
                                              QStringLiteral("保存整个主窗口截图后退出。"),
                                              QStringLiteral("path"));
    // 取证：帮助菜单探针。按文本触发「帮助(&H)」里的菜单项（如 --menu-probe 检查更新），
    // 弹出的模态窗逐张截图后自动关闭（半切深度调整的两连窗会先后各截一张），随后退出。
    // 与既有 dialog-shot 的差别：走真实 QAction 触发路径，覆盖对话框内 exec() 与
    // QMessageBox 分支（2026-12-03 帮助菜单族实装的自检入口）。
    const QCommandLineOption menuProbeOption(
        QStringLiteral("menu-probe"),
        QStringLiteral("触发帮助菜单指定项并对弹出模态窗截图后退出。"),
        QStringLiteral("item"));
    const QCommandLineOption menuProbeOutOption(
        QStringLiteral("menu-probe-out"),
        QStringLiteral("探针截图输出路径（多张自动加 -2/-3 后缀）。"),
        QStringLiteral("path"),
        QStringLiteral("/tmp/menu-probe.png"));
    // 取证：「新建多页」对话框截图（rea 实测 260×99 布点核对）。
    const QCommandLineOption multiPageShotOption(
        QStringLiteral("multipage-shot"),
        QStringLiteral("截取「新建多页」对话框后退出。"),
        QStringLiteral("path"));
    // 排列文本（2026-12-04）：直插对象后抓整窗（预览/画布字形核对）。
    const QCommandLineOption arrangeShotOption(
        QStringLiteral("arrange-shot"),
        QStringLiteral("插入排列文本对象后截取整窗后退出。"),
        QStringLiteral("path"));
    // 线缆标签（2026-12-06）：直插对象后抓整窗（格几何/轴/分割线核对）。
    const QCommandLineOption cableShotOption(
        QStringLiteral("cable-shot"),
        QStringLiteral("插入线缆标签对象后截取整窗后退出。"),
        QStringLiteral("path"));
    const QCommandLineOption menuProbeAcceptOption(
        QStringLiteral("menu-probe-accept"),
        QStringLiteral("稳定期对模态 QDialog 调 accept()（=确定/OK），默认 close()（=取消）；"
                       "用于推进两连窗与触发确定分支。"));
    // 取证：「Excel 数据绑定」对话框截图。
    const QCommandLineOption excelDialogShotOption(QStringLiteral("excel-dialog-shot"),
                                                   QStringLiteral("截取「Excel 数据绑定」对话框后退出。"),
                                                   QStringLiteral("xlsx"));
    // Excel：整表自动分配（对象从上到下 ← 表头从左到右），并填第 N 行。
    const QCommandLineOption excelAutoOption(QStringLiteral("excel-auto"),
                                             QStringLiteral("整表自动按上下顺序分配：path[#row]。"),
                                             QStringLiteral("path[#row]"));
    // Excel 连续打印取证：按「Excel打印范围」逐行出光栅（每行一张 PNG）+ 一个多页 PDF。
    // 不碰打印机；需要画布上已经有绑定（先 --open-sef + --excel-auto 或 --bind）。
    const QCommandLineOption excelPrintPreviewOption(
        QStringLiteral("excel-print-preview"),
        QStringLiteral("逐行生成打印光栅和多页 PDF：path[#range]，输出到 --excel-print-dir。"),
        QStringLiteral("path[#range]"));
    const QCommandLineOption excelPrintDirOption(
        QStringLiteral("excel-print-dir"),
        QStringLiteral("--excel-print-preview 的输出目录（默认 artifacts）。"),
        QStringLiteral("dir"));
    // 真打（无确认框）：path[#range[#copies]]，走与「打印设置 → 确定」同一条 HID 链路。
    // 配 SUPVAN_HID 指向替身脚本，可在没有打印机时验证逐行循环与 supvan-hid 参数。
    const QCommandLineOption printExcelOption(
        QStringLiteral("print-excel"),
        QStringLiteral("按 Excel 逐行真打印：path[#range[#copies|excel]]（需要打印机或替身 supvan-hid）。"),
        QStringLiteral("path[#range[#copies|excel]]"));
    // 真打（单张）：把当前画布直接打一张，对位/试打用（不需要表格）。
    const QCommandLineOption printOnceOption(
        QStringLiteral("print-once"),
        QStringLiteral("把当前画布打一张（配 --open-sef / --paper-index 用）。"));
    // 耗材复位策略：auto（默认，看介质有没有尾巴）| every | first | never
    const QCommandLineOption rehomeOption(
        QStringLiteral("rehome"),
        QStringLiteral("耗材复位策略：auto（默认）/ every / first / never。"),
        QStringLiteral("mode"));
    // 耗材类型声明（原版 DoPrint 的 SET_MAT(26)）：off（默认）/ auto（按介质 PaperType）/ 1 / 2 / 3
    const QCommandLineOption setMatOption(
        QStringLiteral("set-mat"),
        QStringLiteral("打印前发 SET_MAT(26)：off（默认）/ auto / 1(连续) / 2(间隙) / 3(卡贴)。"),
        QStringLiteral("code"));
    // A3 份数：--export-zpl/--export-tspl/--print-tcp/--print-cups 命令流，以及
    // --print-once 光栅直打，都用这一个份数（ZPL >1 才写 ^PQ；TSPL 恒写 PRINT n,1）。
    // GUI 的份数走打印设置对话框。
    const QCommandLineOption copiesOption(
        QStringLiteral("copies"),
        QStringLiteral("打印份数（默认 1；配 --print-once 或 --export-zpl/--export-tspl/"
                       "--print-tcp/--print-cups）。"),
        QStringLiteral("n"));
    // Excel：把画布上第 N 个对象绑到某列：--bind 0:设备名（可重复，配 --open-sef 用）。
    const QCommandLineOption bindOption(QStringLiteral("bind"),
                                        QStringLiteral("绑定第 N 个对象到某列：index:列名。"),
                                        QStringLiteral("index:column"));
    // 回归：把目录下所有 .sef 都导一遍，打印统计（1248 个模板当样本集）。
    const QCommandLineOption sefScanOption(QStringLiteral("sef-scan"),
                                           QStringLiteral("批量导入目录下的 .sef 并打印统计后退出。"),
                                           QStringLiteral("dir"));
    // §10.42 回归：--sef-rewrite <输入.sef>#<输出.sef> 导入再保真保存，
    // 供字段 diff（预期差异仅 id/zOrder 顺序化 + MergedCell.Cells 内格 bounds）。
    const QCommandLineOption sefRewriteOption(
        QStringLiteral("sef-rewrite"),
        QStringLiteral("导入再保存一个 .sef：输入路径#输出路径。"),
        QStringLiteral("in#out"));
    // 取证：打开「插入符号」窗口截图后退出。
    const QCommandLineOption symbolDialogShotOption(QStringLiteral("symbol-dialog-shot"),
                                                    QStringLiteral("截取「插入符号」窗口后退出。"),
                                                    QStringLiteral("path"));
    // 取证：打开「条码」对话框截图后退出（§10.36，与原版截图对表）。
    const QCommandLineOption barcodeDialogShotOption(QStringLiteral("barcode-dialog-shot"),
                                                     QStringLiteral("截取「条码」对话框后退出。"),
                                                     QStringLiteral("path"));
    // 取证：打开「表格属性」对话框截图后退出（TableForm 对表；自动建一个
    // 3×4 表格并选中，再弹窗）。
    const QCommandLineOption tableDialogShotOption(QStringLiteral("table-dialog-shot"),
                                                   QStringLiteral("截取「表格属性」对话框后退出。"),
                                                   QStringLiteral("path"));
    // 取证：打印全部菜单树（核对《菜单对照表.md》；隐藏项不渲染所以不出现）。
    const QCommandLineOption menuDumpOption(QStringLiteral("menu-dump"),
                                            QStringLiteral("打印全部菜单树后退出。"));
    // 取证：打开「日期和时间」对话框截图后退出（B3，与用户 2026-11-19 截图对表）。
    const QCommandLineOption dateTimeDialogShotOption(QStringLiteral("datetime-dialog-shot"),
                                                      QStringLiteral("截取「日期和时间」对话框后退出。"),
                                                      QStringLiteral("path"));
    // 取证：打开「序号」/「标识」对话框截图后退出（§10.40，与原版截图对表）。
    const QCommandLineOption serialDialogShotOption(QStringLiteral("serial-dialog-shot"),
                                                    QStringLiteral("截取「序号」对话框后退出。"),
                                                    QStringLiteral("path"));
    const QCommandLineOption markDialogShotOption(QStringLiteral("mark-dialog-shot"),
                                                  QStringLiteral("截取「标识」对话框后退出。"),
                                                  QStringLiteral("path"));
    // §10.41：开「数据源」对话框截图后退出（常量档 + 变量档各一张）。
    const QCommandLineOption dataSourceDialogShotOption(QStringLiteral("datasource-dialog-shot"),
                                                        QStringLiteral("截取「数据源」对话框后退出。"),
                                                        QStringLiteral("path"));
    const QCommandLineOption dumpIconsOption(QStringLiteral("dump-icons"),
                                             QStringLiteral("把程序图标各尺寸 PNG 写到目录后退出。"),
                                             QStringLiteral("dir"));
    parser.addOption(papersOption);
    parser.addOption(symbolsOption);
    parser.addOption(framesOption);
    parser.addOption(pdfOption);
    parser.addOption(zplOption);
    parser.addOption(tsplOption);
    parser.addOption(tcpOption);
    parser.addOption(cupsOption);
    parser.addOption(selfTestOption);
    parser.addOption(dialogOption);
    parser.addOption(dialogCategoryOption);
    parser.addOption(topOption);
    parser.addOption(maximizeOption);
    parser.addOption(paperIndexOption);
    parser.addOption(tileOption);
    parser.addOption(tileCategoryOption);
    parser.addOption(textDemoOption);
    parser.addOption(textStyleOption);
    parser.addOption(textEffectOption);
    parser.addOption(textScriptOption);
    parser.addOption(textSpacingOption);
    parser.addOption(textLspacingOption);
    parser.addOption(textWrapOption);
    parser.addOption(a7PrintTestOption);
    parser.addOption(barcodeDemoOption);
    parser.addOption(imageDemoOption);
    parser.addOption(pdfImageOption);
    parser.addOption(emptyTextOption);
    parser.addOption(demoLayoutOption);
    parser.addOption(demoEditOpsOption);
    parser.addOption(shapeDemoOption);
    parser.addOption(shapesDemoOption);
    parser.addOption(symbolDemoOption);
    parser.addOption(frameDemoOption);
    parser.addOption(uiMetricsOption);
    parser.addOption(barShotOption);
    parser.addOption(tooltipShotOption);
    parser.addOption(alignDemoOption);
    parser.addOption(orientDemoOption);
    parser.addOption(canvasPdfOption);
    parser.addOption(exportCommandsOption);
    parser.addOption(rotatePrintOption);
    parser.addOption(fontMenuShotOption);
    parser.addOption(printSettingsShotOption);
    parser.addOption(printRasterShotOption);
    parser.addOption(canvasGrabOption);
    parser.addOption(dumpIconsOption);
    parser.addOption(symbolShotOption);
    parser.addOption(symbolDialogShotOption);
    parser.addOption(barcodeDialogShotOption);
    parser.addOption(tableDialogShotOption);
    parser.addOption(menuDumpOption);
    parser.addOption(dateTimeDialogShotOption);
    parser.addOption(serialDialogShotOption);
    parser.addOption(markDialogShotOption);
    parser.addOption(dataSourceDialogShotOption);
    parser.addOption(openSefOption);
    parser.addOption(sefScanOption);
    parser.addOption(sefRewriteOption);
    parser.addOption(xlsxDumpOption);
    parser.addOption(excelBindOption);
    parser.addOption(windowGrabOption);
    parser.addOption(menuProbeOption);
    parser.addOption(multiPageShotOption);
    parser.addOption(arrangeShotOption);
    parser.addOption(cableShotOption);
    parser.addOption(menuProbeOutOption);
    parser.addOption(menuProbeAcceptOption);
    parser.addOption(excelDialogShotOption);
    parser.addOption(excelAutoOption);
    parser.addOption(excelPrintPreviewOption);
    parser.addOption(excelPrintDirOption);
    parser.addOption(printExcelOption);
    parser.addOption(printOnceOption);
    parser.addOption(rehomeOption);
    parser.addOption(setMatOption);
    parser.addOption(bindOption);
    parser.addOption(grabCleanOption);
    parser.addOption(copiesOption);
    parser.process(app);

    // 单实例（自定，2026-12-02 用户要求；原版编辑器是否单实例未取证——随机的
    // DNP Information 托盘程序另有 SingleInstanceManager，与本编辑器无关）：
    // 正常 GUI 启动时若已有实例在跑，连上它的本地 socket 发一句「raise」把那扇
    // 窗提到前台，本次启动直接退出（rc 0，启动器不报错）。socket 名带登录名
    // （/tmp 下的 Unix socket），多用户同机互不干扰；崩溃残留的 socket 文件
    // 监听前清掉，不挡下次启动。
    // 豁免：无头取证模式（--self-test / --export-* / 各类截图）要能与 GUI 并存；
    // --dialog-preview 是独立取证窗；--print-once / --print-excel / --canvas-pdf /
    // --export-commands / --excel-print-preview 是「跑完就退」的命令行操作，
    // 编辑器开着时照常执行，不能被「提前台」吞掉。
    QLocalServer instanceServer;
    const bool enforceSingleInstance =
        !headless && !parser.isSet(dialogOption) && !parser.isSet(printOnceOption)
        && !parser.isSet(printExcelOption) && !parser.isSet(canvasPdfOption)
        && !parser.isSet(exportCommandsOption) && !parser.isSet(excelPrintPreviewOption);
    if (enforceSingleInstance) {
        QByteArray userName = qgetenv("USER");
        if (userName.isEmpty())
            userName = qgetenv("LOGNAME");
        if (userName.isEmpty())
            userName = QByteArrayLiteral("user");
        const QString instanceKey = QStringLiteral("supvan-%1")
                                        .arg(QString::fromLatin1(userName));
        QLocalSocket probe;
        probe.connectToServer(instanceKey);
        if (probe.waitForConnected(500)) {
            // 已有实例：通知它提窗，本次到此为止。
            probe.write(QByteArrayLiteral("raise\n"));
            probe.waitForBytesWritten(500);
            probe.disconnectFromServer();
            return 0;
        }
        // 没有活实例：清残留后监听；监听失败不拦启动，降级成多实例（提一句）。
        QLocalServer::removeServer(instanceKey);
        if (!instanceServer.listen(instanceKey))
            std::fprintf(stderr, "single-instance: 监听失败（%s），按多实例继续%c",
                         qPrintable(instanceServer.errorString()), 10);
    }

    const QString papersPath = parser.value(papersOption);

    if (parser.isSet(selfTestOption))
        return runSelfTest(parser.value(selfTestOption), papersPath,
                           parser.value(symbolsOption),
                           qEnvironmentVariable("SUPVAN_IMPORT_SAMPLES"));

    QString error;
    const QVector<PaperPreset> presets = loadPaperCatalog(papersPath, &error);
    if (presets.isEmpty() && (parser.isSet(pdfOption) || parser.isSet(zplOption) ||
                              parser.isSet(tsplOption) || parser.isSet(tcpOption) || parser.isSet(cupsOption))) {
        std::fprintf(stderr, "paper catalog: %s\n", qPrintable(error));
        return 2;
    }
    PaperPreset paper = pickDemoPaper(presets);
    if (parser.isSet(textDemoOption) || parser.isSet(demoLayoutOption)) {
        // 取证：与 02F 第 0 项（T51021，25mm*38mm+40mm）的画布一致，页面 38×25 mm。
        paper.tapeWidthMm = 38.0;
        paper.tapeLengthMm = 25.0;
    }
    if (parser.isSet(shapesDemoOption)) {
        // 2026-12-04：形状 5 种取证与 applyShapesDemo 同一块 38×25 页。
        paper.tapeWidthMm = 38.0;
        paper.tapeLengthMm = 25.0;
    }
    QVector<LabelText> texts;
    QVector<LabelText> barcodes;
    QVector<PdfImage> images;
    if (parser.isSet(demoLayoutOption)) {
        // 与 MainWindow::applyDemoLayout() 同一组毫米框：GUI 截图与 PDF 才能逐项对照。
        CanvasItem textItem;
        textItem.boxMm = QRectF(2.0, 1.0, 23.0, 5.0);
        textItem.text = QStringLiteral("硕方 T51021");

        CanvasItem barcodeItem;
        barcodeItem.kind = CanvasKind::Barcode;
        barcodeItem.boxMm = QRectF(3.0, 11.5, 28.0, 9.0);
        barcodeItem.text = QStringLiteral("T51021");

        for (const LabelText &item : textsFromCanvas({textItem, barcodeItem})) {
            if (item.kind == LabelKind::Barcode)
                barcodes.push_back(item);
            else
                texts.push_back(item);
        }

        const QImage image(parser.value(demoLayoutOption));
        if (!image.isNull()) {
            PdfImage img;
            img.xMm = 26.5;
            img.yMm = 1.0;
            img.widthMm = 9.5;
            // 与画布 addImage() 一样按位图比例定高，超出页高时压回页内。
            img.heightMm = qMin(paper.tapeLengthMm - img.yMm,
                                9.5 * image.height() / qMax(1, image.width()));
            img.image = image;
            images.push_back(img);
        }
    } else if (parser.isSet(shapesDemoOption)) {
        // 2026-12-04：与 MainWindow::applyShapesDemo() 同一组毫米框，无头核对
        // 形状 5 种的 PDF / ZPL / TSPL 出口。
        const struct { CanvasKind kind; QRectF box; } shapes[] = {
            { CanvasKind::RoundRect, QRectF(2.0, 3.0, 7.0, 6.0) },
            { CanvasKind::Ellipse, QRectF(11.0, 3.0, 8.0, 6.0) },
            { CanvasKind::Triangle, QRectF(21.0, 3.0, 6.0, 6.0) },
            { CanvasKind::FillPie, QRectF(29.0, 3.0, 6.0, 6.0) },
            { CanvasKind::Arrow, QRectF(2.0, 13.0, 18.0, 6.0) },
        };
        QVector<CanvasItem> shapeItems;
        for (const auto &s : shapes) {
            CanvasItem item;
            item.kind = s.kind;
            item.boxMm = s.box;
            item.strokeMm = 0.3;
            shapeItems.push_back(item);
        }
        for (const LabelText &item : textsFromCanvas(shapeItems))
            texts.push_back(item);
    } else {
        texts = parser.isSet(textDemoOption)
                    ? canvasDemoTexts(paper, parser.value(textDemoOption),
                                      parser.isSet(textEffectOption)
                                          ? demoTextEffect(parser.value(textEffectOption))
                                          : 0,
                                      parser.isSet(textScriptOption)
                                          ? demoTextScript(parser.value(textScriptOption))
                                          : 0,
                                      parser.isSet(textSpacingOption)
                                          ? parser.value(textSpacingOption).toDouble()
                                          : 0.0,
                                      parser.isSet(textLspacingOption)
                                          ? parser.value(textLspacingOption).toDouble()
                                          : 1.0,
                                      parser.isSet(textWrapOption)
                                          ? parser.value(textWrapOption) != QLatin1String("off")
                                          : true)
                    : demoTexts();
        if (parser.isSet(barcodeDemoOption)) {
            LabelText bc;
            bc.kind = LabelKind::Barcode;
            bc.text = parser.value(barcodeDemoOption);
            bc.xMm = 3.0;
            bc.yMm = 11.5;
            bc.barcodeHeightMm = LabelCanvas::barcodeBarHeightMm(9.0);
            bc.modulesMm = 28.0;
            bc.barcodeHrtMm = LabelCanvas::barcodeHrtHeightMm(9.0);
            bc.barcodeHrtXMm = LabelCanvas::barcodeHrtOffsetXMm(bc.text, 9.0, 28.0);
            barcodes.push_back(bc);
        }
        if (parser.isSet(pdfImageOption)) {
            PdfImage img;
            img.xMm = 2.0;
            img.yMm = 1.5;
            img.widthMm = 16.0;
            img.heightMm = 8.0;
            img.image = QImage(parser.value(pdfImageOption));
            if (img.image.isNull()) {
                std::fprintf(stderr, "image: %s\n", qPrintable(parser.value(pdfImageOption)));
                return 2;
            }
            images.push_back(img);
        }
    }

    if (parser.isSet(pdfOption)) {
        // 与「文件 > 导出 PDF」同一条路径：毫米坐标直接落到纸面上。
        const int rotate = parser.value(rotatePrintOption).toInt();
        if (!exportPdfFromPaper(paper, texts, barcodes, images, parser.value(pdfOption), &error, rotate)) {
            std::fprintf(stderr, "pdf: %s\n", qPrintable(error));
            return 3;
        }
        std::fprintf(stdout, "exported %s\n", qPrintable(QFileInfo(parser.value(pdfOption)).absoluteFilePath()));
        return 0;
    }
    QVector<LabelText> allItems = texts;
    allItems += barcodes;
    // A3 份数：没给 --copies 时按 1（toInt 对空串返回 0，夹回 1）。
    const int cliCopies = qBound(1, parser.value(copiesOption).toInt(), 9999);
    if (parser.isSet(zplOption)) {
        if (!writeTextFile(parser.value(zplOption), buildZpl(paper, allItems, 203, cliCopies), &error)) {
            std::fprintf(stderr, "zpl: %s\n", qPrintable(error));
            return 3;
        }
        std::fprintf(stdout, "exported %s\n", qPrintable(QFileInfo(parser.value(zplOption)).absoluteFilePath()));
        return 0;
    }
    if (parser.isSet(tsplOption)) {
        if (!writeTextFile(parser.value(tsplOption), buildTspl(paper, allItems, 203, cliCopies), &error)) {
            std::fprintf(stderr, "tspl: %s\n", qPrintable(error));
            return 3;
        }
        std::fprintf(stdout, "exported %s\n", qPrintable(QFileInfo(parser.value(tsplOption)).absoluteFilePath()));
        return 0;
    }
    if (parser.isSet(tcpOption)) {
        const QStringList parts = parser.value(tcpOption).split(QLatin1Char(':'));
        const quint16 port = parts.size() > 1 ? static_cast<quint16>(parts.at(1).toUShort()) : 9100;
        if (!printRawTcp(parts.first(), port, buildZpl(paper, allItems, 203, cliCopies).toUtf8(), &error)) {
            std::fprintf(stderr, "tcp: %s\n", qPrintable(error));
            return 4;
        }
        std::fprintf(stdout, "sent zpl to %s\n", qPrintable(parser.value(tcpOption)));
        return 0;
    }
    if (parser.isSet(cupsOption)) {
        if (!printRawCups(parser.value(cupsOption), buildTspl(paper, allItems, 203, cliCopies).toUtf8(), &error)) {
            std::fprintf(stderr, "cups: %s\n", qPrintable(error));
            return 4;
        }
        std::fprintf(stdout, "submitted to %s\n", qPrintable(parser.value(cupsOption)));
        return 0;
    }

    const bool alwaysOnTop = parser.isSet(topOption);

    // 主窗口先起来；「文件 > 新建」再弹出选择耗材的窗口。
    MainWindow window(presets, papersPath);
    window.setSymbolsPath(parser.value(symbolsOption));
    window.setFramesPath(parser.value(framesOption));
    if (parser.isSet(paperIndexOption))
        window.selectPaperPreset(parser.value(paperIndexOption).toInt());
    if (parser.isSet(shapesDemoOption)) {
        // 2026-12-04：形状 5 种取证版面按 38×25 页摆（与无头通道同一组框）。
        window.openWithPaper(QStringLiteral("T51021"), 38.0, 25.0, Qt::white, false,
                             -1.0, -1.0, true, -1.0);
    }
    if (parser.isSet(tileOption)) {
        const QString category = parser.isSet(tileCategoryOption)
                                     ? parser.value(tileCategoryOption)
                                     : QStringLiteral("常用标签");
        const QVector<LabelTile> tiles = labelTilesFor(category);
        const int tileIndex = parser.value(tileOption).toInt();
        if (tileIndex >= 0 && tileIndex < tiles.size()) {
            const LabelTile &tile = tiles.at(tileIndex);
            const QColor canvasColor = tile.canvasColor.isValid() ? tile.canvasColor : tile.paperColor;
            window.openWithPaper(tile.sizeText, tile.widthMm, tile.heightMm,
                                 canvasColor, tile.rounded,
                                 tile.foldAtMm, tile.cornerRadiusMm, tile.drawBorder,
                                 tile.noWastePaper ? qMax(1.0, tile.widthMm - tile.tailLengthMm) : -1.0);
        }
    }
    const bool dialogPreview = parser.isSet(dialogOption);

    if (alwaysOnTop && !dialogPreview)
        window.setWindowFlag(Qt::WindowStaysOnTopHint, true);

    if (dialogPreview) {
        // 界面核对：单独显示「新建标签」弹窗。
        NewLabelDialog chooser;
        if (parser.isSet(dialogCategoryOption))
            chooser.selectCategory(parser.value(dialogCategoryOption));
        if (alwaysOnTop)
            chooser.setWindowFlag(Qt::WindowStaysOnTopHint, true);
        chooser.show();
        chooser.raise();
        chooser.activateWindow();
        return app.exec();
    }

    if (parser.isSet(maximizeOption))
        window.showMaximized();
    else
        window.show();
    window.raise();
    window.activateWindow();
    if (enforceSingleInstance) {
        // 后来者连进来就是一句「raise」（写完即断开）：把主窗从最小化恢复、
        // 提到前台。连接本身即意图；进来的 socket 用完即回收。
        // 最大化状态不被 showNormal 打回普通态：只清「最小化」位再 show()。
        QObject::connect(&instanceServer, &QLocalServer::newConnection, &window,
                         [&window, &instanceServer] {
                             while (QLocalSocket *client = instanceServer.nextPendingConnection()) {
                                 QObject::connect(client, &QLocalSocket::disconnected,
                                                  client, &QLocalSocket::deleteLater);
                                 window.setWindowState(window.windowState()
                                                       & ~Qt::WindowMinimized);
                                 window.show();
                                 window.raise();
                                 window.activateWindow();
                             }
                         });
    }
    if (parser.isSet(textDemoOption)) {
        window.addDemoText(parser.value(textDemoOption));
        if (parser.isSet(textStyleOption))
            window.applyDemoFormat(parser.value(textStyleOption));
        if (parser.isSet(textEffectOption))
            window.applyDemoEffect(demoTextEffect(parser.value(textEffectOption)));
        // A7 其余项（§10.46）：上下标/字间距/行间距/自动换行，逐项套。
        if (parser.isSet(textScriptOption))
            window.applyDemoTextScript(demoTextScript(parser.value(textScriptOption)));
        if (parser.isSet(textSpacingOption)) {
            bool ok = false;
            const double mm = parser.value(textSpacingOption).toDouble(&ok);
            if (ok && mm >= 0.0)
                window.applyDemoLetterSpacing(mm);
        }
        if (parser.isSet(textLspacingOption)) {
            bool ok = false;
            const double ratio = parser.value(textLspacingOption).toDouble(&ok);
            if (ok && ratio > 0.0)
                window.applyDemoLineSpacing(ratio);
        }
        if (parser.isSet(textWrapOption))
            window.applyDemoWrapText(parser.value(textWrapOption) != QLatin1String("off"));
    }
    if (parser.isSet(a7PrintTestOption))
        window.applyA7PrintTest();
    if (parser.isSet(barcodeDemoOption))
        window.addDemoBarcode(parser.value(barcodeDemoOption));
    if (parser.isSet(imageDemoOption))
        window.addDemoImage(parser.value(imageDemoOption));
    if (parser.isSet(demoLayoutOption))
        window.applyDemoLayout(parser.value(demoLayoutOption));
    if (parser.isSet(emptyTextOption))
        window.addDemoEmptyText();
    if (parser.isSet(demoEditOpsOption))
        window.applyDemoEditOps();
    if (parser.isSet(alignDemoOption))
        window.applyDemoAlign(parser.value(alignDemoOption));
    if (parser.isSet(shapeDemoOption))
        window.applyShapeDemo();
    if (parser.isSet(shapesDemoOption))
        window.applyShapesDemo();
    if (parser.isSet(symbolDemoOption))
        window.applySymbolDemo();
    if (parser.isSet(frameDemoOption))
        window.applyFrameDemo(parser.value(frameDemoOption));
    if (parser.isSet(xlsxDumpOption)) {
        const ExcelTable table = readExcelTable(parser.value(xlsxDumpOption));
        if (!table.ok) {
            std::fprintf(stderr, "xlsx-dump: %s%c", qPrintable(table.error), 10);
            return 2;
        }
        std::printf("xlsx-dump: 工作表「%s」表头 %d 列、数据 %d 行%c",
                    qPrintable(table.sheetName), table.headers.size(), table.rows.size(), 10);
        std::printf("xlsx-dump-headers: %s%c", qPrintable(table.headers.join(QStringLiteral(" | "))), 10);
        for (int i = 0; i < qMin(3, table.rows.size()); ++i)
            std::printf("xlsx-dump-row%d: %s%c", i + 1,
                        qPrintable(table.rows.at(i).join(QStringLiteral(" | "))), 10);
        return 0;
    }
    if (parser.isSet(sefScanOption)) {
        const QString dir = parser.value(sefScanOption);
        QDirIterator it(dir, {QStringLiteral("*.sef"), QStringLiteral("*.set")}, QDir::Files,
                        QDirIterator::Subdirectories);
        int files = 0;
        int okFiles = 0;
        int objects = 0;
        QMap<QString, int> skipCounts;
        QStringList failures;
        while (it.hasNext()) {
            const QString path = it.next();
            ++files;
            const SefImport imported = importSef(path);
            if (!imported.ok) {
                failures << QStringLiteral("%1(%2)").arg(QFileInfo(path).fileName(), imported.error);
                continue;
            }
            ++okFiles;
            objects += imported.imported;
            for (const QString &s2 : imported.skipped)
                skipCounts[s2] += 1;
        }
        QStringList skipList;
        for (auto i2 = skipCounts.begin(); i2 != skipCounts.end(); ++i2)
            skipList << (i2.value() > 1 ? QStringLiteral("%1（%2 次）").arg(i2.key()).arg(i2.value())
                                        : i2.key());
        std::printf("sef-scan: 文件 %d，成功 %d，对象合计 %d%c", files, okFiles, objects, 10);
        std::printf("sef-scan-skip: %s%c", qPrintable(skipList.join(QStringLiteral("、"))), 10);
        if (!failures.isEmpty())
            std::printf("sef-scan-fail: %s%c", qPrintable(failures.mid(0, 5).join(QStringLiteral("、"))), 10);
        return 0;
    }
    // §10.42 回归：导入 → 保真保存（root 整份照抄 + setGeometry），在 window
    // 出现之前退出。字段 diff 用外部脚本对输入/输出做。
    if (parser.isSet(sefRewriteOption)) {
        const QString spec = parser.value(sefRewriteOption);
        const int hash = spec.indexOf(QLatin1Char('#'));
        if (hash <= 0 || hash + 1 >= spec.size()) {
            std::fprintf(stderr, "sef-rewrite: 参数要是 <输入.sef>#<输出.sef>%c", 10);
            return 2;
        }
        const QString inPath = spec.left(hash);
        const QString outPath = spec.mid(hash + 1);
        const SefImport imported = importSef(inPath);
        if (!imported.ok) {
            std::fprintf(stderr, "sef-rewrite: %s%c", qPrintable(imported.error), 10);
            return 2;
        }
        // 页尺寸同 openSefFile 的口径（画布一律横放），但没有介质兜底：
        // 模板读不出两个边就报错退出，不猜。
        double widthMm = imported.widthMm;
        double heightMm = imported.heightMm;
        if (widthMm <= 0.1 && heightMm > 0.1) {
            widthMm = heightMm;
            heightMm = 0.0;
        }
        if (widthMm < heightMm)
            std::swap(widthMm, heightMm);
        if (widthMm <= 0.1 || heightMm <= 0.1) {
            std::fprintf(stderr, "sef-rewrite: 页面尺寸读不出来（%s）%c", qPrintable(inPath), 10);
            return 2;
        }
        const SefSaveResult saved =
            saveSef(outPath, imported.root, imported.items, widthMm, heightMm);
        if (!saved.ok) {
            std::fprintf(stderr, "sef-rewrite: %s%c", qPrintable(saved.error), 10);
            return 2;
        }
        std::printf("sef-rewrite: %s -> %s%c",
                    qPrintable(QFileInfo(inPath).fileName()),
                    qPrintable(QFileInfo(outPath).fileName()), 10);
        std::printf("sef-rewrite-page: %s%c",
                    qPrintable(QStringLiteral("%1 mm x %2 mm")
                                   .arg(widthMm, 0, 'g', 5).arg(heightMm, 0, 'g', 5)), 10);
        std::printf("sef-rewrite-objects: %d%c", imported.imported, 10);
        for (const QString &w : saved.warnings)
            std::printf("sef-rewrite-warn: %s%c", qPrintable(w), 10);
        return 0;
    }
    if (parser.isSet(openSefOption)) {
        QString report;
        if (!window.openSefFile(parser.value(openSefOption), &report)) {
            std::fprintf(stderr, "open-sef: %s%c", qPrintable(report), 10);
            return 2;
        }
        std::printf("open-sef: %s%c", qPrintable(report), 10);
    }
    // 方向钩子必须在 --open-sef 之后：.sef 导入会强制横放，先切就白切。
    if (parser.isSet(orientDemoOption))
        window.setPaperOrientation(parser.value(orientDemoOption) == QLatin1String("landscape"));
    if (parser.isSet(bindOption)) {
        int bound = 0;
        for (const QString &spec : parser.values(bindOption)) {
            const int index = spec.section(QLatin1Char(':'), 0, 0).toInt();
            const QString column = spec.section(QLatin1Char(':'), 1);
            QString value;
            // 先把列名记上；如果有表格，值由后面的 --excel-bind 填。
            if (window.bindCanvasItem(index, column, value))
                ++bound;
            else
                std::fprintf(stderr, "bind: 第 %d 个对象绑定失败%c", index, 10);
        }
        std::printf("bind: 绑了 %d 个对象%c", bound, 10);
    }
    if (parser.isSet(excelAutoOption)) {
        const QString spec = parser.value(excelAutoOption);
        const QString path = spec.section(QLatin1Char('#'), 0, 0);
        const int rowIndex = spec.contains(QLatin1Char('#'))
                                 ? spec.section(QLatin1Char('#'), 1, 1).toInt()
                                 : 0;
        const ExcelTable table = readExcelTable(path);
        if (!table.ok) {
            std::fprintf(stderr, "excel-auto: %s%c", qPrintable(table.error), 10);
            return 2;
        }
        const int bound = window.autoBindExcel(table, rowIndex);
        std::printf("excel-auto: 按上下顺序绑了 %d 个对象（表头 %d 列），填第 %d 行%c", bound,
                    int(table.headers.size()), rowIndex + 1, 10);
        if (bound < table.headers.size())
            std::fprintf(stderr, "excel-auto: 画布上只有 %d 个对象，%d 列没地方放%c", bound,
                         int(table.headers.size()) - bound, 10);
    }
    if (parser.isSet(excelBindOption)) {
        const QString spec = parser.value(excelBindOption);
        const QString path = spec.section(QLatin1Char('#'), 0, 0);
        const int rowIndex = spec.contains(QLatin1Char('#'))
                                 ? spec.section(QLatin1Char('#'), 1, 1).toInt()
                                 : 0;
        const ExcelTable table = readExcelTable(path);
        if (!table.ok) {
            std::fprintf(stderr, "excel-bind: %s%c", qPrintable(table.error), 10);
            return 2;
        }
        const int filled = window.applyExcelRow(table, rowIndex);
        std::printf("excel-bind: 第 %d 行填了 %d 个绑定对象%c", rowIndex + 1, filled, 10);
    }
    // A4 命令流（含图片）：按画布导出 ZPL/TSPL，走 GUI「导出打印命令」同一条
    // canvasTexts() 路径（图片 → ZPL ^GFA / TSPL 注释行），份数取 --copies。
    // --export-zpl/--export-tspl 是另一条 demo 通道（不读画布、不带图片）。
    if (parser.isSet(exportCommandsOption)) {
        window.setPrintCopies(cliCopies);
        QString error;
        const QString summary = window.exportCommandsTo(parser.value(exportCommandsOption), &error);
        if (!error.isEmpty()) {
            std::fprintf(stderr, "export-commands: %s%c", qPrintable(error), 10);
            return 3;
        }
        std::printf("export-commands: %s%c", qPrintable(summary), 10);
        return 0;
    }
    if (parser.isSet(excelPrintPreviewOption)) {
        // path[#range]：range 省略 = 全部数据行；范围语法与打印设置里一致（1,3,5-12）。
        const QString spec = parser.value(excelPrintPreviewOption);
        const QString path = spec.section(QLatin1Char('#'), 0, 0);
        const QString range = spec.contains(QLatin1Char('#')) ? spec.section(QLatin1Char('#'), 1)
                                                              : QString();
        const ExcelTable table = readExcelTable(path);
        if (!table.ok) {
            std::fprintf(stderr, "excel-print-preview: %s%c", qPrintable(table.error), 10);
            return 2;
        }
        // 表记到窗口上，重绑一次当前行让预览与「真打那一行」完全同源。
        window.setExcelTable(table, path);
        const QString outDir = parser.isSet(excelPrintDirOption)
                                   ? parser.value(excelPrintDirOption)
                                   : QStringLiteral("artifacts");
        const QString report = window.dumpExcelPrintPreview(range, outDir);
        std::printf("excel-print-preview: %s%c", qPrintable(report), 10);
        if (!report.contains(QStringLiteral("行 →")))
            return 2;
        return 0;
    }
    if (parser.isSet(rehomeOption)) {
        const QString mode = parser.value(rehomeOption).trimmed().toLower();
        const int value = mode == QLatin1String("every") ? 0
                          : mode == QLatin1String("first") ? 1
                          : mode == QLatin1String("never") ? 2
                                                           : -1;
        if (mode != QLatin1String("auto") && value < 0) {
            std::fprintf(stderr, "rehome: auto|every|first|never，收到「%s」%c",
                         qPrintable(mode), 10);
            return 2;
        }
        window.setRehomeMode(value);
        std::printf("rehome: 策略 %s（生效值 %d）\n", qPrintable(mode), window.effectiveRehomeMode());
    }
    if (parser.isSet(setMatOption)) {
        const QString spec = parser.value(setMatOption).trimmed().toLower();
        int code = 0;
        if (spec != QLatin1String("off") && !spec.isEmpty()) {
            if (spec == QLatin1String("auto")) {
                code = -1;
            } else {
                bool ok = false;
                code = spec.toInt(&ok);
                if (!ok || code < 1 || code > 3) {
                    std::fprintf(stderr, "set-mat: off|auto|1|2|3，收到「%s」%c",
                                 qPrintable(spec), 10);
                    return 2;
                }
            }
        }
        window.setSetMatCode(code);
        std::printf("set-mat: %s（PaperType %d → 类型码 %d）\n",
                    code == 0 ? "不发"
                              : (code < 0 ? "auto" : "指定"),
                    window.currentPaperType(),
                    code > 0 ? code
                             : MainWindow::materialCodeForPaperType(window.currentPaperType()));
    }
    if (parser.isSet(printOnceOption)) {
        // A3 份数：--copies 也作用于单张直打（光栅链路与「打印设置 → 确定」同一份
        // printSettings_.copies；不给就还是 1）。
        if (parser.isSet(copiesOption))
            window.setPrintCopies(cliCopies);
        QString printError;
        if (!window.printOnce(&printError)) {
            std::fprintf(stderr, "print-once: %s%c", qPrintable(printError), 10);
            return 3;
        }
        std::printf("print-once: 已打 %d 份%c", cliCopies, 10);
        return 0;
    }
    if (parser.isSet(printExcelOption)) {
        // 真打：path[#range[#copies]]。没有打印机时把 SUPVAN_T50PNG 指向替身脚本，
        // 就能验证「逐行循环 + 每行一份光栅 + supvan-hid 参数」这一整条链路。
        const QString spec = parser.value(printExcelOption);
        const QStringList parts = spec.split(QLatin1Char('#'));
        const QString path = parts.value(0);
        const QString range = parts.size() > 1 ? parts.at(1) : QString();
        // 第三段：数字 = 每行几份；excel = 按表里的「份数」列；省略 = 用默认份数。
        const QString copiesText = parts.size() > 2 ? parts.at(2).trimmed() : QString();
        const int copies = copiesText.compare(QLatin1String("excel"), Qt::CaseInsensitive) == 0
                               ? -1
                               : copiesText.toInt();
        const ExcelTable table = readExcelTable(path);
        if (!table.ok) {
            std::fprintf(stderr, "print-excel: %s%c", qPrintable(table.error), 10);
            return 2;
        }
        window.setExcelTable(table, path);
        QString printError;
        if (!window.printExcelRange(range, copies, &printError)) {
            std::fprintf(stderr, "print-excel: %s%c", qPrintable(printError), 10);
            return 3;
        }
        std::printf("print-excel: 已逐行打印（范围「%s」%s）%c", qPrintable(range),
                    copies > 0 ? qPrintable(QStringLiteral("，每行 %1 份").arg(copies))
                    : copies < 0 ? "，份数按表里的「份数」列" : "",
                    10);
        return 0;
    }
    if (parser.isSet(symbolShotOption)) {
        const QString spec = parser.value(symbolShotOption);
        std::printf("symbol-shot: %s\n",
                    qPrintable(window.dumpSymbolShot(spec, QStringLiteral("artifacts/symbol-shot.png"))));
        return 0;
    }
    if (parser.isSet(symbolDialogShotOption)) {
        std::printf("symbol-dialog: %s\n",
                    qPrintable(window.dumpSymbolDialogShot(parser.value(symbolDialogShotOption))));
        return 0;
    }
    if (parser.isSet(barcodeDialogShotOption)) {
        std::printf("barcode-dialog: %s\n",
                    qPrintable(window.dumpBarcodeDialogShot(parser.value(barcodeDialogShotOption))));
        return 0;
    }
    if (parser.isSet(tableDialogShotOption)) {
        std::printf("table-dialog: %s\n",
                    qPrintable(window.dumpTablePropertyShot(parser.value(tableDialogShotOption))));
        return 0;
    }
    if (parser.isSet(menuDumpOption)) {
        for (QAction *top : window.menuBar()->actions()) {
            if (!top->menu())
                continue;
            std::printf("## %s\n",
                        qPrintable(QString(top->menu()->title()).remove(QLatin1Char('&'))));
            dumpMenuTree(top->menu(), QStringLiteral("　"));
        }
        return 0;
    }
    if (parser.isSet(dateTimeDialogShotOption)) {
        std::printf("datetime-dialog: %s\n",
                    qPrintable(window.dumpDateTimeDialogShot(parser.value(dateTimeDialogShotOption))));
        return 0;
    }
    if (parser.isSet(serialDialogShotOption)) {
        std::printf("serial-dialog: %s\n",
                    qPrintable(window.dumpSerialDialogShot(parser.value(serialDialogShotOption))));
        return 0;
    }
    if (parser.isSet(markDialogShotOption)) {
        std::printf("mark-dialog: %s\n",
                    qPrintable(window.dumpMarkDialogShot(parser.value(markDialogShotOption))));
        return 0;
    }
    if (parser.isSet(dataSourceDialogShotOption)) {
        std::printf("datasource-dialog: %s\n",
                    qPrintable(window.dumpDataSourceDialogShot(
                        parser.value(dataSourceDialogShotOption))));
        return 0;
    }
    if (parser.isSet(barShotOption)) {
        std::printf("bar-shot: %s\n",
                    qPrintable(window.dumpCommandBarShot(parser.value(barShotOption))));
        return 0;
    }
    if (parser.isSet(tooltipShotOption)) {
        const QString path = parser.value(tooltipShotOption);
        auto *bar = window.findChild<QFrame *>(QStringLiteral("commandBar"));
        QWidget *anchor = bar ? bar->findChild<QToolButton *>() : nullptr;
        const QPoint at = anchor ? anchor->mapToGlobal(QPoint(anchor->width() / 2, anchor->height()))
                                 : QPoint(400, 400);
        QToolTip::showText(at, QStringLiteral("指针：选择 / 移动 / 拖角改大小"), anchor);
        QApplication::processEvents();
        QApplication::processEvents();
        QString saved = QStringLiteral("没有出现 tooltip 窗口");
        for (QWidget *w : QApplication::topLevelWidgets()) {
            if (w->isVisible() && w->inherits("QTipLabel")) {
                const QPixmap pix = w->grab();
                saved = pix.save(path, "PNG")
                            ? QStringLiteral("已存 %1（%2×%3 px）").arg(path).arg(pix.width()).arg(pix.height())
                            : QStringLiteral("写入失败 %1").arg(path);
            }
        }
        QToolTip::hideText();
        std::printf("tooltip-shot: %s\n", qPrintable(saved));
        return 0;
    }
    if (parser.isSet(uiMetricsOption)) {
        std::printf("ui-metrics: %s\n", qPrintable(window.dumpUiMetrics()));
        return 0;
    }
    if (parser.isSet(fontMenuShotOption)) {
        std::printf("font-menu: %s\n", qPrintable(window.dumpFontMenu(parser.value(fontMenuShotOption))));
        return 0;
    }
    if (parser.isSet(printSettingsShotOption)) {
        std::printf("print-settings: %s\n",
                    qPrintable(window.dumpPrintSettings(parser.value(printSettingsShotOption))));
        return 0;
    }
    if (parser.isSet(dumpIconsOption)) {
        const QString dir = parser.value(dumpIconsOption);
        QDir().mkpath(dir);
        QStringList written;
        const QIcon icon = appIcon();
        for (int px : {16, 22, 24, 32, 48, 64, 128, 256}) {
            const QString path =
                QDir(dir).filePath(QStringLiteral("supvan-%1.png").arg(px));
            if (icon.pixmap(px, px).save(path, "PNG"))
                written << path;
            else
                std::fprintf(stderr, "icon %d failed\n", px);
        }
        std::printf("dump-icons: %d 个尺寸 → %s\n", int(written.size()), qPrintable(dir));
        return written.isEmpty() ? 1 : 0;
    }
    if (parser.isSet(windowGrabOption)) {
        std::printf("window-grab: %s%c",
                    qPrintable(window.dumpWindowShot(parser.value(windowGrabOption))), 10);
        return 0;
    }
    if (parser.isSet(excelDialogShotOption)) {
        const QString out = QDir(QStringLiteral("artifacts")).filePath(QStringLiteral("ui-excel-dialog.png"));
        std::printf("excel-dialog-shot: %s\n",
                    qPrintable(window.dumpExcelDialogShot(parser.value(excelDialogShotOption), out)));
        return 0;
    }
    if (parser.isSet(canvasGrabOption)) {
        std::printf("canvas-grab: %s\n",
                    qPrintable(window.dumpCanvasShot(parser.value(canvasGrabOption),
                                                     parser.isSet(grabCleanOption))));
        return 0;
    }
    if (parser.isSet(arrangeShotOption)) {
        // 排列文本（2026-12-04）：直插默认对象（铺满可打印区），延时抓整窗。
        const QString outPath = parser.value(arrangeShotOption);
        window.insertArrangeTextForTest();
        auto *poll = new QTimer(&app);
        poll->setInterval(120);
        int tries = 0;
        QObject::connect(poll, &QTimer::timeout, [&app, &window, outPath, poll, &tries] {
            if (++tries < 8)
                return;
            poll->stop();
            const QPixmap pm = window.grab();
            if (pm.save(outPath))
                std::printf("arrange-shot: %s %dx%d px\n", qPrintable(outPath),
                            pm.width(), pm.height());
            else
                std::printf("arrange-shot: 保存失败 %s\n", qPrintable(outPath));
            app.quit();
        });
        poll->start();
        return app.exec();
    }
    if (parser.isSet(cableShotOption)) {
        // 线缆标签（2026-12-06）：直插对折默认对象，延时抓整窗。
        const QString outPath = parser.value(cableShotOption);
        CableValue v;
        v.style = 0; // 对折 AAAA 直径 4
        window.insertCableForTest(v);
        auto *poll = new QTimer(&app);
        poll->setInterval(120);
        int tries = 0;
        QObject::connect(poll, &QTimer::timeout, [&app, &window, outPath, poll, &tries] {
            if (++tries < 8)
                return;
            poll->stop();
            const QPixmap pm = window.grab();
            if (pm.save(outPath))
                std::printf("cable-shot: %s %dx%d px\n", qPrintable(outPath),
                            pm.width(), pm.height());
            else
                std::printf("cable-shot: 保存失败 %s\n", qPrintable(outPath));
            app.quit();
        });
        poll->start();
        return app.exec();
    }
    if (parser.isSet(printRasterShotOption)) {
        const QString rasterInfo = window.dumpPrintRaster(parser.value(printRasterShotOption));
        std::printf("print-raster: %s\n", qPrintable(rasterInfo));
        return 0;
    }
    if (parser.isSet(canvasPdfOption)) {
        const QString outPath = parser.value(canvasPdfOption);
        const int rotate = parser.value(rotatePrintOption).toInt();
        QString pdfError;
        if (!window.exportPdfTo(outPath, &pdfError, rotate)) {
            std::fprintf(stderr, "canvas pdf: %s\n", qPrintable(pdfError));
            return 2;
        }
        const double w = rotate % 180 ? window.pageHeightMm() : window.pageWidthMm();
        const double h = rotate % 180 ? window.pageWidthMm() : window.pageHeightMm();
        std::printf("canvas-pdf: %s page=%.2fx%.2f mm rotate=%d\n", qPrintable(outPath),
                    w, h, rotate);
        return 0;
    }
    if (parser.isSet(multiPageShotOption)) {
        // 「新建多页」对话框：延时触发（exec 会进嵌套事件循环），轮询到它可见后抓图。
        const QString outPath = parser.value(multiPageShotOption);
        auto *poll = new QTimer(&app);
        poll->setInterval(120);
        const auto started = new QElapsedTimer;
        started->start();
        QObject::connect(poll, &QTimer::timeout, &app, [&app, poll, outPath, started] {
            QWidget *modal = QApplication::activeModalWidget();
            if (modal && modal->windowTitle() == QStringLiteral("新建多页") &&
                started->elapsed() > 400) {
                poll->stop();
                const QPixmap pix = modal->grab();
                std::printf("multipage-shot: 「%s」 %dx%d px %s\n",
                            qPrintable(modal->windowTitle()), pix.width(), pix.height(),
                            pix.save(outPath, "PNG") ? qPrintable(outPath) : "写入失败");
                std::fflush(stdout);
                modal->close();
                app.exit(0);
            }
        });
        poll->start();
        QTimer::singleShot(300, &app, [&window] { window.createNewMultiPage(); });
        return app.exec();
    }
    if (parser.isSet(menuProbeOption)) {
        const QString wanted = parser.value(menuProbeOption);
        const QString outBase = parser.value(menuProbeOutOption);
        const bool acceptMode = parser.isSet(menuProbeAcceptOption);
        QMenu *helpMenu = nullptr;
        const auto menuBarActions = window.menuBar()->actions();
        for (QAction *menuAction : menuBarActions) {
            QMenu *menu = menuAction->menu();
            if (menu && QString(menu->title()).remove(QLatin1Char('&'))
                              .startsWith(QStringLiteral("帮助"))) {
                helpMenu = menu;
                break;
            }
        }
        QAction *target = nullptr;
        if (helpMenu) {
            for (QAction *action : helpMenu->actions()) {
                if (action->isSeparator() || action->menu())
                    continue;                    // 分隔线与「语言」子菜单不探
                if (QString(action->text()).remove(QLatin1Char('&'))
                        .section(QLatin1Char('('), 0, 0) == wanted) {
                    target = action;
                    break;
                }
            }
        }
        if (!target) {
            std::fprintf(stderr, "menu-probe: 帮助菜单里没有「%s」\n", qPrintable(wanted));
            return 2;
        }

        // 状态机：300ms 后 trigger()（对 exec() 模态窗，trigger 内部即嵌套事件循环，
        // 下面的轮询定时器照常触发）；每 120ms 扫一遍顶层可见模态窗（offscreen 下
        // activeModalWidget 对层叠模态不切换——网口对话框上再弹报错框时仍报对话框，
        // 故改扫 topLevelWidgets 取创建序最后的一个，即最上层）；新模态窗抓图存档
        // （标题+尺寸去重，重复弹回不重截）、稳定 500ms 后按 accept 模式推进
        // （见下面升级链与 singleShot 说明）；触发后连续 6s 无模态窗（须大于同步
        // 联网探测/超时的最长阻塞）即收工。lastModal 用 QPointer：栈上对话框析构后
        // 自动清空，两连窗复用同一栈址也不会把第二窗误认成第一窗。
        const auto pickModal = [&window]() -> QWidget * {
            QWidget *top = nullptr;
            const auto tops = QApplication::topLevelWidgets();
            for (QWidget *w : tops) {
                if (w->isVisible() && w != &window && w->windowModality() != Qt::NonModal)
                    top = w;                 // 创建序最后一个可见模态窗 = 最上层
            }
            return top;
        };
        int shots = 0;
        int stableMs = 0;
        int idleMs = 0;
        int clicks = 0;                      // 当前模态窗已推进次数（换窗清零）
        bool advPending = false;             // 已排一次推进（新 singleShot timer）
        bool triggered = false;
        QPointer<QWidget> lastModal;
        QList<QPair<QString, QSize>> seen;   // 已截图的「标题+尺寸」
        QTimer poll;
        poll.setInterval(120);
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            if (!triggered)
                return;
            QWidget *modal = pickModal();
            if (modal) {
                idleMs = 0;
                if (modal != lastModal) {
                    lastModal = modal;
                    stableMs = 0;
                    const QPair<QString, QSize> key(modal->windowTitle(),
                                                    modal->size());
                    if (seen.contains(key))
                        return;              // 重复弹回：不截图，clicks 不清零，
                                             // 升级链跨层叠窗继续计数直至收尾
                    seen.append(key);
                    ++shots;
                    clicks = 0;              // 真正的新窗才重新计数
                    if (shots > 8) {         // 兜底：异常循环时不无限截图
                        std::fprintf(stderr, "menu-probe: 截图超过 8 张，提前收工\n");
                        poll.stop();
                        app.exit(4);
                        return;
                    }
                    const QFileInfo info(outBase);
                    const QString path =
                        shots == 1
                            ? outBase
                            : info.dir().filePath(QStringLiteral("%1-%2.%3")
                                                      .arg(info.completeBaseName())
                                                      .arg(shots)
                                                      .arg(info.suffix()));
                    const QPixmap pix = modal->grab();
                    const QString saved = pix.save(path, "PNG")
                                              ? QStringLiteral("已存 %1").arg(path)
                                              : QStringLiteral("写入失败 %1").arg(path);
                    std::printf("menu-probe: 模态窗 #%d 「%s」 %s（%dx%d px）%c",
                                shots, qPrintable(modal->windowTitle()), qPrintable(saved),
                                pix.width(), pix.height(), 10);
                } else {
                    stableMs += poll.interval();
                    if (stableMs < 500)
                        return;
                    stableMs = 0;
                    if (!acceptMode) {
                        modal->close();      // 默认 = 取消；exec 随之返回
                        return;
                    }
                    // accept 模式升级链：点第一个 QPushButton（QDialog 按钮默认
                    // autoDefault，等价点「确定」/「设置」，走真实 handler 含校验/
                    // 保存）×2 → accept() → close()，保证无 handler 的确定钮与
                    // 再弹框流程都能收尾。
                    // 推进必须用「每次新建的 singleShot timer」执行：UNIX 分发器
                    // 会压制「正在自己槽里」的 timer 再触发（poll 槽里 click 阻塞在
                    // 层叠 QMessageBox 的嵌套循环时，poll 自身不再触发 → 死锁到看门狗）。
                    if (advPending)
                        return;
                    advPending = true;
                    QTimer::singleShot(0, &app, [&]() {
                        advPending = false;
                        QWidget *current = pickModal();
                        if (!current)
                            return;
                        QDialog *dialog = qobject_cast<QDialog *>(current);
                        QPushButton *button =
                            dialog ? dialog->findChildren<QPushButton *>().value(0)
                                   : nullptr;
                        ++clicks;
                        if (clicks <= 2 && button)
                            button->click();
                        else if (dialog && clicks <= 3)
                            dialog->accept();
                        else
                            current->close();
                    });
                }
            } else {
                idleMs += poll.interval();
                if (idleMs >= 6000) {
                    std::printf("menu-probe: 完成，共 %d 张截图%c", shots, 10);
                    poll.stop();
                    app.quit();
                }
            }
        });
        QTimer::singleShot(300, &app, [&] {
            std::printf("menu-probe: 触发「%s」%c", qPrintable(target->text()), 10);
            triggered = true;
            target->trigger();
        });
        QTimer::singleShot(45000, &app, [&app] {
            std::fprintf(stderr, "menu-probe: 超时（45s）\n");
            app.exit(3);
        });
        poll.start();
        const int probeRc = app.exec();
        return probeRc;
    }
    return app.exec();
}
