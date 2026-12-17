#include "mainwindow.h"

#include "arrangetextdialog.h"
#include "barcode.h"
#include "barcodedialog.h"
#include "cabledialog.h"
#include "chromaticprintdialog.h"
#include "commandlang.h"
#include "datetimedialog.h"
#include "datasourcedialog.h"
#include "newlabeldialog.h"
#include "pagesettingsdialog.h"
#include "pdfexport.h"
#include "printbackend.h"
#include "printsettingsdialog.h"
#include "excelbinddialog.h"
#include "scriptsdialog.h"
#include "templatestoragedialog.h"
#include "importdoc.h"
#include "seffile.h"
#include "symboldialog.h"
#include "markdialog.h"
#include "serialdialog.h"
#include "tablepropertydialog.h"
#include "texteffects.h"

#include <QCursor>
#include <QDialog>
#include <QMenu>
#include <QSettings>
#include "ribbon.h"
#include "theme.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QDockWidget>
#include <QDate>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QImage>
#include <QIntValidator>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QUuid>
#include <QNetworkRequest>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPixmap>
#include <QPrintDialog>
#include <QPrintPreviewDialog>
#include <QProcess>
#include <QPrinter>
#include <QProgressDialog>
#include <QPushButton>
#include <QScreen>
#include <QStringConverter>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QTransform>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include <functional>

namespace {

// 打印到「25 mm 宽」的标签机时整页转多少度。
// 真机是「25 mm 宽、沿走纸 38/78 mm」，而画布是横向页，驱动只给竖页，
// 所以内容必须转 90°。转 90（顺时针）还是 270（逆时针）取决于机器把标签的哪一头
// 当起点，没有真机量过——打一张不对就改成 270。
constexpr int kLabelPrintRotationDeg = 90;

// 字号列表：69 档，显示单位 mm（截图里的「9」= 9 mm）。内部值和应用换算
// 都走 LabelCanvas::kFontSizeLinePitch 那套（.sef FontFormat 口径）。
constexpr double kFontSizeTable[] = {
    2.0, 2.5, 3.0, 3.5, 4.0, 4.5, 5.0, 5.5, 6.0, 6.5, 7.0, 7.5, 8.0, 8.5, 9.0, 9.5,
    10.0, 12.0, 14.0, 15.0, 16.0, 18.0, 20.0, 22.0, 24.0, 25.0, 26.0, 28.0, 30.0,
    32.0, 34.0, 35.0, 36.0, 38.0, 40.0, 42.0, 44.0, 45.0, 46.0, 48.0, 50.0, 52.0,
    54.0, 55.0, 56.0, 58.0, 60.0, 62.0, 64.0, 65.0, 66.0, 68.0, 70.0, 72.0, 74.0,
    80.0, 100.0, 110.0, 120.0, 130.0, 140.0, 160.0, 180.0, 200.0, 250.0, 300.0,
    400.0, 500.0, 600.0,
};
constexpr int kFontSizeCount = int(sizeof(kFontSizeTable) / sizeof(kFontSizeTable[0]));
static_assert(kFontSizeCount == 69, "原版字号表应为 69 档");

// 介质预设的 matColor：证据里是 6 位十六进制（如 "FDF150"）。
// GeneralShape::DrawPaper 在没有 backgroundImg 时就用它填纸面；缺省为白色。
QColor paperMatColor(const PaperPreset &paper)
{
    const QString spec = paper.matColor.trimmed();
    if (spec.size() == 6) {
        const QColor color(QStringLiteral("#") + spec);
        if (color.isValid())
            return color;
    }
    return QColor(255, 255, 255);
}

QFont uiFont(int pixelSize, bool bold = false, bool italic = false, bool underline = false)
{
    QFont f;
    f.setFamilies({QStringLiteral("Noto Sans CJK SC"),
                   QStringLiteral("Source Han Sans SC"),
                   QStringLiteral("WenQuanYi Zen Hei"),
                   QStringLiteral("Microsoft YaHei"),
                   QStringLiteral("DejaVu Sans")});
    f.setPixelSize(pixelSize);
    f.setBold(bold);
    f.setItalic(italic);
    f.setUnderline(underline);
    return f;
}

QVector<LabelText> demoTexts()
{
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
    subtitle.text = QStringLiteral("Linux 原生移植");
    subtitle.pointSize = 12;
    items.push_back(subtitle);
    return items;
}

bool writeTextFile(const QString &path, const QString &content, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = QStringLiteral("无法写入 %1").arg(path);
        return false;
    }
    file.write(content.toUtf8());
    return true;
}

QToolButton *makeToolButton(QWidget *parent, const QString &glyph, const QString &iconId,
                            const QString &tip, int size)
{
    auto *button = new QToolButton(parent);
    button->setAutoRaise(true);
    button->setToolTip(tip);
    button->setFixedSize(size, size);
    if (!iconId.isEmpty()) {
        button->setIcon(Theme::objectIcon(iconId, Theme::iconStroke(), size - 6));
        button->setIconSize(QSize(size - 6, size - 6));
    } else {
        button->setText(glyph);
        button->setFont(uiFont(13));
    }
    return button;
}

// §10.42 Raw：路径点从路径空间预映射到 boxMm 毫米空间（独立轴拉伸 = 原版
// 口径，同一路径数据被不同 bounds 拉出不同形状）。PDF 的 drawSymbol 只做
// 等比缩放，把拉伸先做进点数据，等比就成了恒等映射。
SymbolPath symbolPathMappedToBox(const SymbolPath &src, const QRectF &boxMm)
{
    SymbolPath out = src;
    if (!src.isValid() || boxMm.width() <= 0.0 || boxMm.height() <= 0.0)
        return out;
    const QRectF bounds = src.bounds();
    if (bounds.width() <= 0.0 || bounds.height() <= 0.0)
        return out;
    for (QPointF &pt : out.points) {
        pt = QPointF(boxMm.left() + (pt.x() - bounds.left()) * boxMm.width() / bounds.width(),
                     boxMm.top() + (pt.y() - bounds.top()) * boxMm.height() / bounds.height());
    }
    return out;
}

} // namespace

// 画布对象 → 打印/命令用的 LabelText。
// 字号按「文本框高度 × 0.7」换算成毫米，再折成磅（1 pt = 1/72 in），
// 这样 PDF、ZPL、TSPL 三处用的都是同一套位置与字高。图片对象按 A4 进命令流
//（ZPL 出 ^GFA、TSPL 写注释；PDF 走单独的 PdfImage 通道，在 labelParts 拦截）。
QVector<LabelText> textsFromCanvas(const QVector<CanvasItem> &items, int serialRowOffset)
{
    QVector<LabelText> out;
    out.reserve(items.size());
    const QDateTime now = QDateTime::currentDateTime();
    for (const CanvasItem &src : items) {
        // IsPrinted（表格属性「是否打印」，cbPrint）：false 的对象不进打印/
        // 导出漏斗（PDF、栅格、ZPL/TSPL 都经这里）。.sef 保存直接吃
        // canvas_->texts()，对象不丢，只是不打印。
        if (!src.printed)
            continue;
        // B3 日期时间对象按当前时刻降级成普通文本（渲染文本是算出来的，
        // 命令流/PDF 只认静态文本；导出后它就是导出那一刻的时间，不再跳动）。
        CanvasItem item = src;
        if (item.kind == CanvasKind::DateTime) {
            item.kind = CanvasKind::Text;
            item.text = LabelCanvas::formatDateTimeText(src, now);
        }
        // §10.40 序号对象：渲染文本 = SNText(SNIndex + 行偏移)，与画布 paintTextItem
        // 的 Serial 分支同源（折行/槽高走下面文本对象同一条路，无角标）；此后按普通文本出。
        if (item.kind == CanvasKind::Serial) {
            item.kind = CanvasKind::Text;
            item.text = LabelCanvas::serialNumberText(src, src.snIndex + serialRowOffset);
        }
        // A4 图片对象：位图挂在 LabelText::image 上随命令流出。
        if (item.kind == CanvasKind::Image) {
            LabelText t;
            t.kind = LabelKind::Image;
            t.xMm = item.boxMm.left();
            t.yMm = item.boxMm.top();
            t.widthMm = item.boxMm.width();
            t.heightMm = item.boxMm.height();
            t.image = item.image;
            out.push_back(t);
            continue;
        }
        LabelText t;
        t.text = item.text;
        if (item.kind == CanvasKind::Barcode) {
            t.kind = LabelKind::Barcode;
            t.xMm = item.boxMm.left();
            t.yMm = item.boxMm.top();
            t.widthMm = item.boxMm.width();
            t.heightMm = item.boxMm.height();
            t.rotationDeg = item.rotationDeg;
            t.mirrorH = item.mirrorH;
            t.mirrorV = item.mirrorV;
            t.barcodeFormat = item.barcodeFormat;
            // 条条高度、人眼可读行字高/偏移与画布同一套式子（LabelCanvas::paintBarcode），
            // 打印件底部那行字和屏上位置一致，也不再丢失。
            t.barcodeHeightMm = LabelCanvas::barcodeBarHeightMm(item.boxMm.height());
            t.modulesMm = item.boxMm.width();
            t.barcodeHrtMm = LabelCanvas::barcodeHrtHeightMm(item.boxMm.height());
            t.barcodeHrtXMm = LabelCanvas::barcodeHrtOffsetXMm(item.text, item.boxMm.height(),
                                                              item.boxMm.width());
            // 原版公式一套（§10.37，PDF 消费）：带「设置」页字段；ZPL/TSPL 仍走旧字段。
            t.barcodePure = item.barcodePureBarcode;
            t.barcodeExcursionMm = item.barcodeExcursionMm;
            t.barcodeAlign = item.barcodeAlign;
            t.barcodeCharSize = item.barcodeCharSize;
            t.barcodeShowStartEnd = item.barcodeShowStartEndChars;
            t.barcodeBarExMm = LabelCanvas::barcodeBarHeightMmEx(
                item.boxMm.height(), item.barcodeCharSize, item.barcodeExcursionMm,
                item.barcodePureBarcode);
            t.barcodeHrtExMm = LabelCanvas::barcodeHrtHeightMmEx(
                item.boxMm.height(), item.barcodeCharSize, item.barcodeExcursionMm,
                item.barcodePureBarcode);
            out.push_back(t);
            continue;
        }
        // 装饰框：8 部件花边，PDF 直接画（ZPL/TSPL 没有矢量路径）。
        if (item.kind == CanvasKind::Frame) {
            t.kind = LabelKind::Frame;
            t.xMm = item.boxMm.left();
            t.yMm = item.boxMm.top();
            t.widthMm = item.boxMm.width();
            t.heightMm = item.boxMm.height();
            t.frame = item.frame;
            out.push_back(t);
            continue;
        }
        // 符号：原版符号库的路径，PDF 直接画（ZPL/TSPL 没有矢量路径）。
        if (item.kind == CanvasKind::Symbol) {
            t.kind = LabelKind::Symbol;
            t.xMm = item.boxMm.left();
            t.yMm = item.boxMm.top();
            t.widthMm = item.boxMm.width();
            t.heightMm = item.boxMm.height();
            t.symbol = item.symbol;
            out.push_back(t);
            continue;
        }
        // §10.40 标识对象：矢量路径，与符号同一通道（PDF 直接画；ZPL/TSPL 没有
        // 矢量路径）。原版 FillMode≠0 的空心描边在打印链未实现（笔宽未取证）——
        // 导出恒实心；画布上空心显示正常（paintMarkItem）。
        if (item.kind == CanvasKind::Mark) {
            t.kind = LabelKind::Symbol;
            t.xMm = item.boxMm.left();
            t.yMm = item.boxMm.top();
            t.widthMm = item.boxMm.width();
            t.heightMm = item.boxMm.height();
            t.symbol = item.markPath;
            out.push_back(t);
            continue;
        }
        // §10.42 Raw（剪切框/电力电信标识/字符符号）：B 实心 + A 描边两件，
        // 与画布 paintRawItem 同序；点预映射到毫米框（原版拉伸非等比，见
        // symbolPathMappedToBox）。DrawSymbol 无路径（字形在 Kata Symbol.ttf
        // 不随分发）→ 整个跳过（不降级成 Title 文本）。ZPL/TSPL 仍自动落
        // 「不进命令流」注释。
        if (item.kind == CanvasKind::Raw) {
            if (!item.markPathB.isValid() && !item.markPath.isValid())
                continue;
            if (item.markPathB.isValid()) {
                LabelText b;
                b.kind = LabelKind::Symbol;
                b.xMm = item.boxMm.left();
                b.yMm = item.boxMm.top();
                b.widthMm = item.boxMm.width();
                b.heightMm = item.boxMm.height();
                b.symbol = symbolPathMappedToBox(item.markPathB, item.boxMm);
                b.symbol.name = item.text;
                out.push_back(b);
            }
            if (item.markPath.isValid()) {
                LabelText a;
                a.kind = LabelKind::Symbol;
                a.xMm = item.boxMm.left();
                a.yMm = item.boxMm.top();
                a.widthMm = item.boxMm.width();
                a.heightMm = item.boxMm.height();
                a.symbol = symbolPathMappedToBox(item.markPath, item.boxMm);
                a.symbol.name = item.text;
                a.symbolStroke = true;
                a.strokeMm = item.strokeMm;
                out.push_back(a);
            }
            continue;
        }
        // 线条 / 矩形 / 表格 / 形状 5 种：几何形状，导出侧只认框与线宽（表格另带单元内容）。
        if (item.kind == CanvasKind::Line || item.kind == CanvasKind::Rect ||
            item.kind == CanvasKind::Table || item.kind == CanvasKind::RoundRect ||
            item.kind == CanvasKind::Ellipse || item.kind == CanvasKind::FillPie ||
            item.kind == CanvasKind::Triangle || item.kind == CanvasKind::Arrow) {
            switch (item.kind) {
            case CanvasKind::Line: t.kind = LabelKind::Line; break;
            case CanvasKind::Rect: t.kind = LabelKind::Rect; break;
            case CanvasKind::Table: t.kind = LabelKind::Table; break;
            case CanvasKind::RoundRect: t.kind = LabelKind::RoundRect; break;
            case CanvasKind::Ellipse: t.kind = LabelKind::Ellipse; break;
            case CanvasKind::FillPie: t.kind = LabelKind::FillPie; break;
            case CanvasKind::Triangle: t.kind = LabelKind::Triangle; break;
            case CanvasKind::Arrow: t.kind = LabelKind::Arrow; break;
            default: t.kind = LabelKind::Rect; break;
            }
            t.xMm = item.boxMm.left();
            t.yMm = item.boxMm.top();
            t.widthMm = item.boxMm.width();
            t.heightMm = item.boxMm.height();
            t.strokeMm = item.strokeMm;
            t.lineStyle = item.lineStyle;
            t.antiDiagonal = item.antiDiagonal;
            t.rows = item.rows;
            t.cols = item.cols;
            t.cells = item.cells;
            t.rowFracs = item.rowFracs;
            t.colFracs = item.colFracs;
            out.push_back(t);
            continue;
        }
        // 排列文本（2026-12-04）：字形轮廓 + 文本随对象走（PDF 出口消费；
        // ZPL/TSPL 出口只写注释行，同形状先例）。
        if (item.kind == CanvasKind::ArrangeText) {
            t.kind = LabelKind::ArrangeText;
            t.xMm = item.boxMm.left();
            t.yMm = item.boxMm.top();
            t.widthMm = item.boxMm.width();
            t.heightMm = item.boxMm.height();
            t.strokeMm = item.strokeMm;
            t.text = item.text;
            t.arrangeText = item.text;
            t.arrangeGlyph = item.arrangeGlyph;
            out.push_back(t);
            continue;
        }
        // 线缆标签（2026-12-06）：格几何 = cableLayoutGeom（BuildCableLayouts
        // 毫米版），格子铺成文本对象（PDF 逐格画；ZPL/TSPL 每格一行注释）。
        if (item.kind == CanvasKind::Cable) {
            const LabelCanvas::CableLayoutGeom geom =
                LabelCanvas::cableLayoutGeom(item.cable, item.boxMm);
            for (const LabelCanvas::CableCell &cell : geom.cells) {
                LabelText c;
                c.kind = LabelKind::Text;
                c.xMm = cell.boxMm.left();
                c.yMm = cell.boxMm.top();
                c.widthMm = cell.boxMm.width();
                c.heightMm = cell.boxMm.height();
                c.text = cell.text;
                // 原版 FitBounds/FitFontSize → 字高吃满格（取格短边 × 0.7）。
                c.pointSize = qMax(1, qRound(qMin(cell.boxMm.width(), cell.boxMm.height()) *
                                             0.7 / 25.4 * 72.0));
                c.bold = true; // 原版 MeasureTextHeight 用 FontStyle.Bold
                c.lineHeightMm = cell.boxMm.height();
                c.rotationDeg = cell.rotationDeg;
                out.push_back(c);
            }
            continue;
        }
        // A2 折行：显示行 = 折行后的行（超宽的显式行再按词边界折），文本带 '\n'
        // 逐行传下去，行距 = 框高 ÷ 显示行数，字号 = fittedTextHeightMm——
        // 三个数与画布 paintTextItem 同源，屏上纸上同一套折法。
        // §10.46：折行关/字间距随对象字段进量宽；行间距乘进 lineHeightMm
        //（行槽 y = i × 槽高 × lineSpacing，经行距携带到 PDF/ZPL/TSPL）。
        const QStringList display = LabelCanvas::displayLinesFor(
            item.boxMm, item.text, item.bold, item.italic, item.underline, item.family,
            item.letterSpacingMm, item.wrapText);
        const double heightMm = LabelCanvas::fittedTextHeightMm(
            item.boxMm, item.text, item.bold, item.italic, item.underline, item.family,
            item.letterSpacingMm, item.wrapText);
        const int lines = qMax(1, display.size());
        t.text = display.join(QLatin1Char('\n'));
        t.xMm = item.boxMm.left();
        // y 传「画布文本框的顶边」，行距传「框高 ÷ 行数」：PDF/ZPL/TSPL 按同一套行槽排，
        // 屏幕和纸上才是同一个位置（此前传的是字顶，实测打印比画布低约 0.9 mm）。
        t.yMm = item.boxMm.top();
        t.widthMm = item.boxMm.width();
        t.heightMm = item.boxMm.height();
        t.lineHeightMm = item.boxMm.height() / lines * item.lineSpacing;
        t.pointSize = qMax(1, qRound(heightMm / 25.4 * 72.0));
        t.bold = item.bold;
        t.italic = item.italic;
        t.underline = item.underline;
        t.family = item.family;
        t.textEffect = item.textEffect;
        t.textScript = item.textScript;
        t.letterSpacingMm = item.letterSpacingMm;
        t.rotationDeg = item.rotationDeg;
        t.mirrorH = item.mirrorH;
        t.mirrorV = item.mirrorV;
        out.push_back(t);
    }
    return out;
}

MainWindow::MainWindow(QVector<PaperPreset> presets, const QString &papersPath, QWidget *parent)
    : QMainWindow(parent), presets_(std::move(presets)), papersPath_(papersPath)
{
    fallback_.paperType = 1;
    fallback_.tapeWidthMm = 40.0;
    fallback_.tapeLengthMm = 30.0;

    setWindowTitle(QStringLiteral("硕方标签编辑软件"));
    // 原版截图窗口为 1920×1040（1920×1080 屏幕上最大化后的工作区高度）。
    resize(1920, 1040);
    // 菜单栏 23 px：与截图一致，也决定画布标尺的纵向起点。
    menuBar()->setFixedHeight(23);

    buildMenus();
    buildRibbon();
    // 视图·工具栏面板显隐（QSettings → 功能区组）：buildMenus 时 ribbon_ 还没建，
    // 在这里统一应用。
    applyToolbarPanelSettings();

    auto *central = new QWidget(this);
    auto *column = new QVBoxLayout(central);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(buildCommandBar());
    canvas_ = new LabelCanvas(central);
    // 视图开关落画布（QSettings）：标签尺寸默认开、网格默认关、GridLinesWidth=59
    //（原版 DrawArea ctor 默认值；DPI=8 → 间距 59/8 mm）。
    {
        QSettings viewSettings(QStringLiteral("DNP"), QStringLiteral("supvan"));
        canvas_->setShowLabelSize(
            viewSettings.value(QStringLiteral("view/labelSize"), true).toBool());
        canvas_->setShowGrid(
            viewSettings.value(QStringLiteral("view/grid"), false).toBool());
        canvas_->setGridLinesWidth(
            viewSettings.value(QStringLiteral("view/gridWidth"), 59).toInt());
    }
    connect(canvas_, &LabelCanvas::selectionChanged, this, &MainWindow::syncTextFormatButtons);
    connect(canvas_, &LabelCanvas::toolChanged, this, &MainWindow::syncCommandBarTools);
    // Ctrl+滚轮缩放：画布发起的缩放同步状态栏百分比下拉与滑轨。
    connect(canvas_, &LabelCanvas::zoomChanged, this, &MainWindow::setZoom);
    // B3：双击日期时间对象 → 弹「日期和时间」对话框编辑。
    connect(canvas_, &LabelCanvas::dateTimeEditRequested, this, &MainWindow::insertDateTimeObject);
    // §10.40：双击序号对象 → 弹「序号」对话框编辑。
    connect(canvas_, &LabelCanvas::serialEditRequested, this, &MainWindow::insertSerialObject);
    // 排列文本（2026-12-04）：双击排列文本对象 → 弹对话框重排（原型扩展）。
    connect(canvas_, &LabelCanvas::arrangeTextEditRequested, this,
            [this](int index) { editArrangeTextObject(index); });
    connect(canvas_, &LabelCanvas::cableEditRequested, this,
            [this](int index) { insertCableObject(index); });
    // 「属性」入口（2026-12-09）：双击非文本对象 = 弹各自属性对话框
    //（ShowDrawObjectProperty 分发还原）；编辑/管理菜单「属性」走同一实现。
    connect(canvas_, &LabelCanvas::objectPropertyRequested, this,
            [this](int index) { showObjectProperty(index); });
    // 锁定对象的无效操作（Delete 键等）：状态栏提示（statusMessage 原文）。
    connect(canvas_, &LabelCanvas::statusMessage, this,
            [this](const QString &text) { status(text, 3000); });
    column->addWidget(canvas_, 1);
    // 多页（2026-12-04）：页签条钉在画布下方（资源实证 tabSubPages.Dock=Bottom、
    // MinimumSize 高 26、无 Visible=False → 单页也显示「布局页1」）。
    // 切换页签 = 存当前页 → 载入目标页；右键 = pagesMenu（见 buildPagesMenu）。
    pageTabBar_ = new QTabBar(central);
    pageTabBar_->setObjectName(QStringLiteral("tabSubPages"));
    pageTabBar_->setExpanding(false);
    pageTabBar_->setDrawBase(false);
    pageTabBar_->setMinimumHeight(26);
    connect(pageTabBar_, &QTabBar::currentChanged, this, [this](int index) {
        if (index >= 0 && index < pages_.size() && index != openedPageIndex_)
            switchToPage(index);
    });
    pageTabBar_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(pageTabBar_, &QWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) { showPagesMenu(pos); });
    column->addWidget(pageTabBar_);
    resetPages();
    setCentralWidget(central);

    auto *objectDock = new QDockWidget(QStringLiteral("对象"), this);
    objectDock->setObjectName(QStringLiteral("objectDock"));
    objectDock->setWidget(buildObjectPanel());
    // 按截图：对象面板 201 px + 分隔条 6 px，画布控件左边缘落在 x=207。
    objectDock->setFixedWidth(201);
    objectDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
    addDockWidget(Qt::LeftDockWidgetArea, objectDock);

    auto *pageDock = new QDockWidget(QStringLiteral("页面"), this);
    pageDock->setObjectName(QStringLiteral("pageDock"));
    pageDock->setWidget(buildPagePanel());
    // 画面板 344 px + 分隔条 6 px：画布控件右边缘落在 x=1570，灰色视口 1331 px 宽。
    pageDock->setFixedWidth(344);
    pageDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
    addDockWidget(Qt::RightDockWidgetArea, pageDock);

    buildStatusBar();

    paperIndex_ = 0;
    for (int i = 0; i < presets_.size(); ++i) {
        if (presets_.at(i).paperType == 1 && qAbs(presets_.at(i).tapeWidthMm - 40.0) < 0.6) {
            paperIndex_ = i;
            break;
        }
    }
    if (paperCombo_) {
        paperCombo_->blockSignals(true);
        paperCombo_->setCurrentIndex(paperIndex_);
        paperCombo_->blockSignals(false);
    }
    applyPaperIndex(paperIndex_);
    setZoom(100);

    status(presets_.isEmpty()
               ? QStringLiteral("介质目录为空：%1").arg(papersPath_)
               : QStringLiteral("介质预设 %1 项 · 来源 %2 · 格式与设备协议待样例/真机验证")
                     .arg(presets_.size())
                     .arg(QFileInfo(papersPath_).fileName()),
           0);
}

void MainWindow::openWithPaper(const QString &sizeText, double widthMm, double heightMm,
                               const QColor &paperColor, bool hasBackgroundImage,
                               double foldAtMm, double cornerRadiusMm, bool drawBorder,
                               double outlineBodyMm)
{
    // 新建/换纸 = 换了一份工程：.sef 保存状态清空（存过的路径也不该再覆盖）。
    currentSefPath_.clear();
    sefRootJson_ = QJsonObject();
    printCancelRequested_ = false;
    pageWidthMm_ = widthMm > 0.1 ? widthMm : 40.0;
    pageHeightMm_ = heightMm > 0.1 ? heightMm : 40.0;
    if (canvas_) {
        canvas_->setPaper(sizeText, widthMm, heightMm);
        if (cornerRadiusMm >= 0.0)
            canvas_->setPaperShape(paperColor, cornerRadiusMm, drawBorder);
        else
            canvas_->setPaperStyle(paperColor, hasBackgroundImage);
        if (outlineBodyMm > 0.0)
            canvas_->setPaperOutline(LabelCanvas::PaperOutline::NoWasteCable, outlineBodyMm);
        canvas_->setFoldLine(foldAtMm);
    }
    // 新建/换纸 = 新工程：多页回到单页「布局页1」（2026-12-04）。
    resetPages();

    // 右侧「页面」面板跟着走：本地 papers.json 里有同尺寸预设就选中它，
    // 没有（截图里的 50mm*30mm 就不在 207 条预设里）就只显示所选耗材尺寸。
    int match = -1;
    for (int i = 0; i < presets_.size(); ++i) {
        const PaperPreset &preset = presets_.at(i);
        if (qAbs(preset.tapeWidthMm - widthMm) < 0.6 && qAbs(preset.tapeLengthMm - heightMm) < 0.6) {
            match = i;
            break;
        }
    }
    if (paperCombo_) {
        paperCombo_->blockSignals(true);
        paperCombo_->setCurrentIndex(match);
        paperCombo_->blockSignals(false);
    }
    if (match >= 0)
        paperIndex_ = match;
    if (sizeLabel_) {
        const QString base = QStringLiteral("宽度 %1 mm × 长度 %2 mm")
                                 .arg(widthMm, 0, 'g', 5)
                                 .arg(heightMm, 0, 'g', 5);
        sizeLabel_->setText(match >= 0
                                ? base + QStringLiteral("\nPaperType %1").arg(presets_.at(match).paperType)
                                : base + QStringLiteral("\n耗材 %1（本地预设无此项）").arg(sizeText));
    }

    status(QStringLiteral("已新建 %1（%2 × %3 mm）")
               .arg(sizeText)
               .arg(widthMm)
               .arg(heightMm),
           5000);
    syncOrientationButtons();
}

void MainWindow::selectPaperPreset(int index)
{
    if (index < 0 || index >= presets_.size())
        return;
    paperIndex_ = index;
    if (paperCombo_) {
        paperCombo_->blockSignals(true);
        paperCombo_->setCurrentIndex(index);
        paperCombo_->blockSignals(false);
    }
    applyPaperIndex(index);
}

void MainWindow::buildMenus()
{
    auto add = [this](QMenu *menu, const QString &text, const QString &shortcut, auto fn) {
        QAction *action = menu->addAction(text);
        if (!shortcut.isEmpty())
            action->setShortcut(QKeySequence(shortcut));
        connect(action, &QAction::triggered, this, fn);
    };
    // 原版有、原型未实现的项：挂菜单 + 状态栏提示（用户 2026-12-01 裁决②），
    // 不自造对话框、不静默吞掉点击。
    auto tip = [this](QMenu *menu, const QString &text, const QString &message) {
        QAction *action = menu->addAction(text);
        connect(action, &QAction::triggered, this, [this, message] { status(message, 4000); });
    };

    // 文件菜单（2026-12-02 对齐《菜单对照表.md》文件(&F) 节）：可见项逐条照抄
    // 资源原文（含助记符与「...」）；导入图片分支（资源 Visible=False）连同其
    // 子项不渲染；Ctrl+E 的导出本机文件同样是隐藏项，不绑快捷键。
    QMenu *file = menuBar()->addMenu(QStringLiteral("文件(&F)"));
    add(file, QStringLiteral("新建(&N)"), QStringLiteral("Ctrl+N"), [this] { newLabel(); });
    add(file, QStringLiteral("打开(&O)"), QStringLiteral("Ctrl+O"), [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("打开工程"), QString(),
            QStringLiteral("硕方工程 (*.sef *.set);;所有文件 (*)"));
        if (path.isEmpty())
            return;
        QString report;
        if (!openSefFile(path, &report)) {
            QMessageBox::warning(this, QStringLiteral("打开工程"), report);
            return;
        }
        status(QStringLiteral("已打开 %1：%2").arg(QFileInfo(path).fileName(), report), 8000);
    });
    QMenu *import = file->addMenu(QStringLiteral("导入(&I)"));
    // 导入Excel / 导入TXT / 导入本机文件：菜单文案为原版原文（A 组本轮实装三项；
    // 挂接行为是原型自定，见各实现注释）。
    add(import, QStringLiteral("导入Excel"), QString(), [this] { importExcelFile(); });
    // 导入Word（2026-12-09）：.docx 内容导入（原版 = Aspose.Words 整版渲染，
    // 构建机无此引擎 → 口径降级见 importdoc.h；.doc 不支持）。
    add(import, QStringLiteral("导入Word"), QString(), [this] { importWordFile(); });
    add(import, QStringLiteral("导入TXT"), QString(), [this] { importTxtFile(); });
    add(import, QStringLiteral("导入本机文件"), QString(), [this] { importLocalFile(); });
    // 导入PDF（2026-12-09）：Qt6::Pdf 逐页渲染 → 每页一个图片对象（原版 =
    // Aspose.Pdf，渲染源换了，产物同构；未链 QtPdf 时状态栏提示）。
    add(import, QStringLiteral("导入PDF"), QString(), [this] { importPdfFile(); });
    add(file, QStringLiteral("保存(&S)"), QStringLiteral("Ctrl+S"), [this] { saveLabel(); });
    add(file, QStringLiteral("另存为(&A)..."), QString(), [this] { saveLabelAs(); });
    // 存储模板到打印机（2026-12-09 实装）：frmPrintProtocolTemplateSetting
    // 「模板存储」对话框按反编译布点还原；确定后设备下发无真机 → 状态栏
    // 报告参数并注明未验证。
    add(file, QStringLiteral("存储模板到打印机"), QString(), [this] { storeTemplateToPrinter(); });
    // 编辑脚本（2026-12-09 实装）：frmPrintScriptSetting「脚本设置」对话框
    // 布点+packageScript 逐行还原；.zpl 协议字节流占位（未验证）。
    add(file, QStringLiteral("编辑脚本"), QString(), [this] { editPrintScript(); });
    file->addSeparator();
    // 「设置(&M)...」= tsmPageSettings_Click → PageSettingsForm「材料选项」
    //（2026-12-05 反编译取证后实装，openPageSettings）。
    add(file, QStringLiteral("设置(&M)..."), QString(), [this] { openPageSettings(); });
    // 打印预览：菜单文案原版原文；Qt 侧用 QPrintPreviewDialog 接打印同一套绘制体
    //（原版是 WPF 预览窗体，外观不照搬）。
    add(file, QStringLiteral("打印预览(&P)..."), QString(), [this] { printPreview(); });
    // 资源 13 条快捷键里没有 Ctrl+P（2026-12-01 裁决：去掉自造快捷键）。
    add(file, QStringLiteral("打印(&P)..."), QString(), [this] { openPrintSettings(); });
    // 多色打印（2026-12-09 实装）：tsmPrintChromatic_Click 的分色统计 + 执行窗
    //（frmOEMPrintCrt）还原；分色下发无设备 → 对话框注明未验证。
    add(file, QStringLiteral("多色打印(&Q)..."), QString(), [this] { printChromatic(); });
    file->addSeparator();
    QMenu *recent = file->addMenu(QStringLiteral("最近的文件(&L)"));
    recentMenu_ = recent;
    rebuildRecentMenu();
    file->addSeparator();
    add(file, QStringLiteral("退出(&X)"), QString(), [this] { close(); });

    QMenu *edit = menuBar()->addMenu(QStringLiteral("编辑(&E)"));    // 2026-12-01 原版截图（编辑菜单展开）逐项。顺序、助记键、快捷键照截图；
    // 三条可见分隔线按资源补齐（全选后/删除后/替换后，2026-12-01 裁决③）。
    // 重做(R) 与下面的替换(R) 助记键都是 R，原版就是这样。
    add(edit, QStringLiteral("撤销(&U)"), QStringLiteral("Ctrl+Z"), [this] {
        const bool done = canvas_ && canvas_->undo();
        status(done ? QStringLiteral("已撤销") : QStringLiteral("没有可撤销的操作"), 2000);
    });
    add(edit, QStringLiteral("重做(&R)"), QStringLiteral("Ctrl+Y"), [this] {
        const bool done = canvas_ && canvas_->redo();
        status(done ? QStringLiteral("已重做") : QStringLiteral("没有可重做的操作"), 2000);
    });
    add(edit, QStringLiteral("全选(&A)"), QStringLiteral("Ctrl+A"), [this] {
        if (!canvas_)
            return;
        canvas_->selectAll();
        syncTextFormatButtons();
        status(QStringLiteral("已全选 %1 个对象").arg(canvas_->selectionCount()), 2000);
    });
    // 分隔线为资源实证（toolStripSeparator2，全选之后）。
    edit->addSeparator();
    add(edit, QStringLiteral("复制(&C)"), QStringLiteral("Ctrl+C"), [this] {
        const bool done = canvas_ && canvas_->copySelection();
        status(done ? QStringLiteral("已复制") : QStringLiteral("先在画布上选中一个对象"), 2000);
    });
    add(edit, QStringLiteral("剪切(&T)"), QStringLiteral("Ctrl+X"), [this] {
        const bool done = canvas_ && canvas_->cutSelection();
        status(done ? QStringLiteral("已剪切") : QStringLiteral("先在画布上选中一个对象"), 2000);
    });
    add(edit, QStringLiteral("粘贴(&P)"), QStringLiteral("Ctrl+V"), [this] {
        const bool done = canvas_ && canvas_->pasteClipboard();
        status(done ? QStringLiteral("已粘贴（偏移 2 mm）") : QStringLiteral("剪贴板为空"), 2000);
    });
    // 复制到(O) 截图是带子菜单的项（右侧有箭头）。MainForm 有
    // tsmCopyToFllowPages / tsmCopyToOtherPages；子项文案后来在资源里拿到了
    //（res:tsmCopyToOtherPages「其他页(&O)」/ res:tsmCopyToFllowPages「后续页(&F)」，
    // 均可见，2026-12-02 补挂），点击只提示——多页模型未实现。
    QMenu *copyTo = edit->addMenu(QStringLiteral("复制到(&O)"));
    add(copyTo, QStringLiteral("其他页(&O)"), QString(), [this] { copySelectionToOtherPages(); });
    add(copyTo, QStringLiteral("后续页(&F)"), QString(), [this] { copySelectionToFollowPages(); });
    // 截图「删除(D)」右侧没有快捷键。Delete / Backspace 仍由画布 keyPressEvent 处理。
    add(edit, QStringLiteral("删除(&D)"), QString(), [this] {
        const bool done = canvas_ && canvas_->removeSelection();
        status(done ? QStringLiteral("已删除") : QStringLiteral("先在画布上选中一个对象"), 2000);
    });
    // 分隔线为资源实证（toolStripMenuItem8；它和查找之间的收藏/锁定/解锁/属性
    // 都是隐藏项，渲染时这条线紧跟在删除后面）。
    edit->addSeparator();
    // 查找 / 替换：MainForm.tsmFinding_Click / tsmReplace_Click，窗体类型
    // FindingAndReplaceForm。原版窗体内部未取证——对话框按原型最小集实装
    //（查找内容/替换为两个输入框 + 查找下一个/替换/全部替换，非模态），文档已注明。
    add(edit, QStringLiteral("查找(&F)"), QStringLiteral("Ctrl+F"), [this] {
        openFind(false);
    });
    add(edit, QStringLiteral("替换(&R)"), QStringLiteral("Ctrl+H"), [this] {
        openFind(true);
    });
    // 分隔线为资源实证（toolStripSeparator6，替换之后、区域反色之前）。
    edit->addSeparator();
    // 区域反色 = MainForm.tsmReverseColor / PaintDocument.ReverseColor；不是
    // 字效「颜色翻转」（toolStripMenuItemInvertColor）。IL 实证 CommandReverseColor
    // 只遍历 SelectionObjects 逐对象翻转 ReverseColor（71 IL）→ 原型同口径：
    // 无选中只提示；屏显反相方案自定（LabelCanvas::paintItemReversed）。
    add(edit, QStringLiteral("区域反色(&S)"), QString(), [this] {
        const bool done = canvas_ && canvas_->reverseSelection();
        status(done ? QStringLiteral("已对选中对象做区域反色（再执行一次还原）")
                    : QStringLiteral("区域反色：先选中对象（原版仅作用于选中对象）"),
              3000);
    });
    // 锁定/解锁/属性（2026-12-09 实装）。原版对照表：编辑菜单里这三项是
    // 「隐藏(资源)」——原型按「全实装」口径补渲染（原型扩展，文档已注明）。
    // Lock/Unlock = PaintDocument.Lock/Unlock（选中集逐个置 Locked）；
    // 属性 = tsmDrawObjectProperty → ShowDrawObjectProperty 按类型分发。
    edit->addSeparator();
    add(edit, QStringLiteral("锁定(&L)"), QString(), [this] { lockSelectedObjects(); });
    add(edit, QStringLiteral("解锁(&U)"), QString(), [this] { unlockSelectedObjects(); });
    add(edit, QStringLiteral("属性(&P)"), QString(), [this] {
        const int index = canvas_ ? canvas_->selectedText() : -1;
        if (index < 0) {
            status(QStringLiteral("属性：先选中一个对象"), 3000);
            return;
        }
        showObjectProperty(index);
    });

    // 组合 / 取消组合不在原版编辑菜单里（截图到「区域反色」为止）。
    // 功能仍在：Ctrl+G / Ctrl+Shift+G。菜单位置未取证（另有「群组」项，父菜单没展开），
    // 不挪到别的菜单。组 = groupId（§10.47，B5）。
    auto bindKey = [this](const QString &shortcut, auto fn) {
        auto *action = new QAction(this);
        action->setShortcut(QKeySequence(shortcut));
        connect(action, &QAction::triggered, this, fn);
        addAction(action);
    };
    bindKey(QStringLiteral("Ctrl+G"), [this] {
        const bool done = canvas_ && canvas_->groupSelection();
        status(done ? QStringLiteral("已组合（选中其一即选中全组）")
                    : QStringLiteral("先选中至少 2 个对象"), 2000);
    });
    bindKey(QStringLiteral("Ctrl+Shift+G"), [this] {
        const bool done = canvas_ && canvas_->ungroupSelection();
        status(done ? QStringLiteral("已取消组合") : QStringLiteral("选中对象里没有组合"), 2000);
    });

    // 视图菜单（2026-12-02 对齐《菜单对照表.md》视图(&V) 节）：标尺/网格线/窗口
    // 是隐藏项不渲染；缩放子菜单 19 档全接 setZoom（区域充满/标签充满隐藏不渲染）。
    QMenu *view = menuBar()->addMenu(QStringLiteral("视图(&V)"));
    // 工具栏(&P)：原版 ppTsm*_Click 切位 → SetPaintToolbarItemsVisibleBySettings
    // 显隐 PaintToolbarGroup*（8 个 *_Click 各 17 IL + SavePropertyPaletteSettings）。
    // 对照表实证：材料项挂 ppTsmPage_Click（材料 ↔ PpPage 位）。原型把四个位
    // 映射到功能区同名组（材料↔Page/文本↔Text/布局↔Layout/表格↔Table，getter
    // 0x06001456/5a/5e/66）；PropertyPaletteSettings ctor 各 Visible 位默认 1。
    // 显隐状态用 QSettings 持久化（原版是 JSON 属性文件，自定替代，注明）。
    // 剪切框（PpShearBox 位）原型无对应面板——挂提示；填充/颜色两项资源
    // Visible=False 不渲染。自定义原版是弹窗（ppTsmCustom_Click 28 IL：
    // newobj → ShowDialog → UndateCustomeTools），原型挂提示弹窗。
    QMenu *toolbars = view->addMenu(QStringLiteral("工具栏(&P)"));
    const struct {
        const char *text;
        const char *group;
        const char *key;
    } toolbarPanels[] = {
        {"材料(&M)", "材料", "view/toolbar.material"},
        {"文本(&F)", "文本", "view/toolbar.text"},
        {"布局(&L)", "布局", "view/toolbar.layout"},
        {"表格(&T)", "表格", "view/toolbar.table"},
    };
    for (const auto &panel : toolbarPanels) {
        QAction *action = toolbars->addAction(QString::fromUtf8(panel.text));
        action->setCheckable(true);
        action->setChecked(QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
                               .value(QLatin1String(panel.key), true).toBool());
        const QString groupTitle = QString::fromUtf8(panel.group);
        const QString key = QLatin1String(panel.key);
        connect(action, &QAction::toggled, this, [this, groupTitle, key](bool on) {
            QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
                .setValue(key, on);
            if (ribbon_) {
                if (QWidget *group = ribbon_->groupWidget(groupTitle))
                    group->setVisible(on);
            }
        });
    }
    // 剪切框（2026-12-09 实装）：ppTsmShearBox_Click（4 IL）= 翻转
    // PpShearBoxVisible + SetPaintToolbarItemsVisibleBySettings。原型有
    // 「剪切框」工具组了（PaintToolbarGroupShearBox 五工具，2026-12-09），
    // 与材料/文本组同款 QSettings 持久化显隐。
    {
        QAction *shearAction = toolbars->addAction(QStringLiteral("剪切框(&S)"));
        shearAction->setCheckable(true);
        shearAction->setChecked(QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
                                    .value(QStringLiteral("view/toolbar.shearbox"), true).toBool());
        connect(shearAction, &QAction::toggled, this, [this](bool on) {
            QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
                .setValue(QStringLiteral("view/toolbar.shearbox"), on);
            if (ribbon_) {
                if (QWidget *group = ribbon_->groupWidget(QStringLiteral("剪切框")))
                    group->setVisible(on);
            }
        });
    }
    // 自定义（2026-12-09 实装）：ppTsmCustom_Click（4 IL）= 弹
    // frmCustomShortcutBar「自定义工具栏」→ UndateCustomeTools 读
    // CustomToolsBar.json 按机型行重建工具条。原型无 toolStrip 宿主 →
    // 对话框复刻（清单/上移/下移/重置），确定后把选择写进 QSettings 备查
    //（不重建界面，文档注明）。
    QAction *customize = toolbars->addAction(QStringLiteral("自定义"));
    connect(customize, &QAction::triggered, this, [this] {
        // 原版清单样例（安装目录 CustomToolsBar.json 原件）：
        // 「All,选择,文字,线条,矩形,表格,线缆标签,分隔线,剪切,复制,粘贴,…」，
        // 首列 = 机型键（All/LP/LCP/SP/PP/TP/TP3000）。
        const QStringList allItems = {
            QStringLiteral("选择"), QStringLiteral("文字"), QStringLiteral("线条"),
            QStringLiteral("矩形"), QStringLiteral("表格"), QStringLiteral("线缆标签"),
            QStringLiteral("分隔线"), QStringLiteral("剪切"), QStringLiteral("复制"),
            QStringLiteral("粘贴"), QStringLiteral("撤销"), QStringLiteral("重做"),
            QStringLiteral("删除"), QStringLiteral("属性"), QStringLiteral("数据库"),
            QStringLiteral("区域反色"), QStringLiteral("网格线"), QStringLiteral("镜像"),
            QStringLiteral("翻转"), QStringLiteral("本机字效"), QStringLiteral("阵列"),
            QStringLiteral("购买标签")};
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("自定义工具栏"));
        dialog.resize(520, 420);
        auto *col = new QVBoxLayout(&dialog);
        col->addWidget(new QLabel(QStringLiteral("自定义快捷工具栏"), &dialog));
        QListWidget *list = new QListWidget(&dialog);
        list->addItems(allItems);
        // 已选项按 QSettings 记录勾出（原型自定持久化；原版按机型行首列）。
        const QStringList picked = QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
                                       .value(QStringLiteral("view/customTools"))
                                       .toStringList();
        QListWidget *chosen = new QListWidget(&dialog);
        for (const QString &p : picked)
            chosen->addItem(p);
        auto *row = new QHBoxLayout;
        auto *treeCol = new QVBoxLayout;
        treeCol->addWidget(new QLabel(QStringLiteral("全部工具"), &dialog));
        treeCol->addWidget(list);
        auto *btnCol = new QVBoxLayout;
        auto *addBtn = new QPushButton(QStringLiteral("添加(&A) >>"), &dialog);
        auto *delBtn = new QPushButton(QStringLiteral("<< 删除(&D)"), &dialog);
        auto *upBtn = new QPushButton(QStringLiteral("▲"), &dialog);
        auto *downBtn = new QPushButton(QStringLiteral("▼"), &dialog);
        auto *resetBtn = new QPushButton(QStringLiteral("重置(&E)"), &dialog);
        btnCol->addWidget(addBtn);
        btnCol->addWidget(delBtn);
        btnCol->addWidget(upBtn);
        btnCol->addWidget(downBtn);
        btnCol->addWidget(resetBtn);
        btnCol->addStretch(1);
        auto *chosenCol = new QVBoxLayout;
        chosenCol->addWidget(new QLabel(QStringLiteral("已选工具"), &dialog));
        chosenCol->addWidget(chosen);
        row->addLayout(treeCol, 1);
        row->addLayout(btnCol);
        row->addLayout(chosenCol, 1);
        col->addLayout(row, 1);
        connect(addBtn, &QPushButton::clicked, &dialog, [list, chosen] {
            for (QListWidgetItem *it : list->selectedItems()) {
                if (!chosen->findItems(it->text(), Qt::MatchExactly).isEmpty())
                    continue;
                chosen->addItem(it->text());
            }
        });
        connect(delBtn, &QPushButton::clicked, &dialog, [chosen] {
            qDeleteAll(chosen->selectedItems());
        });
        connect(upBtn, &QPushButton::clicked, &dialog, [chosen] {
            const int r = chosen->currentRow();
            if (r > 0) {
                QListWidgetItem *it = chosen->takeItem(r);
                chosen->insertItem(r - 1, it);
                chosen->setCurrentRow(r - 1);
            }
        });
        connect(downBtn, &QPushButton::clicked, &dialog, [chosen] {
            const int r = chosen->currentRow();
            if (r >= 0 && r < chosen->count() - 1) {
                QListWidgetItem *it = chosen->takeItem(r);
                chosen->insertItem(r + 1, it);
                chosen->setCurrentRow(r + 1);
            }
        });
        connect(resetBtn, &QPushButton::clicked, &dialog, [chosen, allItems] {
            chosen->clear();
            // 原版重置 = SaveDefault 回 All 行默认；原型取清单前 12 项示意。
            chosen->addItems(allItems.mid(0, 12));
        });
        auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        bb->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
        bb->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
        col->addWidget(bb);
        connect(bb, &QDialogButtonBox::accepted, &dialog, [this, chosen, &dialog] {
            QStringList out;
            for (int i = 0; i < chosen->count(); ++i)
                out << chosen->item(i)->text();
            QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
                .setValue(QStringLiteral("view/customTools"), out);
            dialog.accept();
            status(QStringLiteral("自定义工具栏已记录（原型不重建命令条，文档注明）"), 4000);
        });
        connect(bb, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        dialog.exec();
    });
    view->addSeparator(); // 资源实证（toolStripMenuItem3）
    // 标签尺寸：tsmShowLabelSize_Click（11 IL）= _commonSettings.set_X(get_X()==0)
    // 纯位翻转，paintDimension 门控。原版默认开（Checked 资源）→ 原型同默认。
    QAction *labelSize = view->addAction(QStringLiteral("标签尺寸(&S)"));
    labelSize->setCheckable(true);
    labelSize->setChecked(QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
                              .value(QStringLiteral("view/labelSize"), true).toBool());
    connect(labelSize, &QAction::toggled, this, [this](bool on) {
        QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
            .setValue(QStringLiteral("view/labelSize"), on);
        if (canvas_)
            canvas_->setShowLabelSize(on);
    });
    // 网格线开关：原版开关是画布工具栏按钮 tsbgridline（仅机型 2 显示，菜单里
    // 没有这一项）——原型自定挂视图菜单（注明）。默认关（PaintDocument ctor
    // 未设 Checked → 原版默认隐藏）。
    QAction *gridAction = view->addAction(QStringLiteral("网格线(&G)"));
    gridAction->setCheckable(true);
    gridAction->setChecked(QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
                               .value(QStringLiteral("view/grid"), false).toBool());
    connect(gridAction, &QAction::toggled, this, [this](bool on) {
        QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
            .setValue(QStringLiteral("view/grid"), on);
        if (canvas_)
            canvas_->setShowGrid(on);
    });
    // 网格线宽度：菜单档 20..100 共 9 项（资源 gridLinesWidth_20..100 实证），
    // 互斥单选（原型自定交互）。gridLinesWidth_20_Click（67 IL）只设宽度 +
    // SetGridLineVisible(tsbgridline.Checked)——不改开关状态，原型同口径。
    QMenu *gridWidth = view->addMenu(QStringLiteral("网格线宽度"));
    auto *widthGroup = new QActionGroup(gridWidth);
    const int savedGridWidth = QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
                                   .value(QStringLiteral("view/gridWidth"), 59).toInt();
    for (int w : {20, 30, 40, 50, 60, 70, 80, 90, 100}) {
        QAction *action = gridWidth->addAction(QString::number(w));
        action->setCheckable(true);
        action->setChecked(w == savedGridWidth);
        widthGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, w] {
            QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
                .setValue(QStringLiteral("view/gridWidth"), w);
            if (canvas_)
                canvas_->setGridLinesWidth(w);
            status(QStringLiteral("网格线宽度 %1（间距 %2 mm）")
                       .arg(w).arg(w / 8.0, 0, 'g', 4), 3000);
        });
    }
    QMenu *scaleMenu = view->addMenu(QStringLiteral("缩放"));
    for (int percent : {500, 400, 300, 200, 175, 150, 100, 90, 80, 75,
                        70, 60, 50, 40, 30, 25, 20, 10, 5}) {
        QAction *action = scaleMenu->addAction(QStringLiteral("%1%").arg(percent));
        connect(action, &QAction::triggered, this, [this, percent] { setZoom(percent); });
    }
    // 管理：原版模板库操作（tsbmanager*_Click）。删除/复制/粘贴为隐藏项不渲染；
    // 两条可见分隔线之间的隐藏项折叠成一条。
    // 管理（2026-12-09 实装五项，tsbmanager*_Click 一行转调的 IL 全部有实稿）：
    // 重命名/添加到收藏夹 = RightSideToolForm.ReName/AddDrawObject2Favorite
    //（收藏 = FavoriteManager JSON 文件族，原型落 ~/.supvan-prototype/favorites/）；
    // 锁定/解锁 = PaintDocument.Lock/Unlock；属性 = ShowDrawObjectProperty。
    // 删除/复制/粘贴是隐藏项不渲染（对照表实证）。
    QMenu *manage = view->addMenu(QStringLiteral("管理"));
    add(manage, QStringLiteral("重命名"), QString(), [this] {
        const int index = canvas_ ? canvas_->selectedText() : -1;
        if (index < 0) {
            status(QStringLiteral("重命名：先选中一个对象"), 3000);
            return;
        }
        // CommonRenameDialog（一行输入框）还原：原版改名 FavoriteVO.DisplayName。
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("重命名"));
        auto *v = new QVBoxLayout(&dialog);
        QLineEdit *edit2 = new QLineEdit(canvas_->texts().at(index).text, &dialog);
        v->addWidget(edit2);
        auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        bb->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
        bb->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
        v->addWidget(bb);
        connect(bb, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(bb, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted || edit2->text().trimmed().isEmpty())
            return;
        CanvasItem item = canvas_->texts().at(index);
        // 对象树显示名 = item.text（收藏显示名对应原版 DrawObject.Title 语义，
        // 原型用 text 承担——Raw 占位对象也一样）。
        item.text = edit2->text().trimmed();
        canvas_->patchItem(index, item);
        status(QStringLiteral("已重命名"), 2500);
    });
    manage->addSeparator();
    add(manage, QStringLiteral("添加到收藏夹(&F)"), QString(), [this] {
        const int index = canvas_ ? canvas_->selectedText() : -1;
        if (index < 0) {
            status(QStringLiteral("添加到收藏夹：先选中一个对象"), 3000);
            return;
        }
        // FavoriteManager.AddDrawObject：对象 JSON + GUID + 类名落 list.json；
        // 重复对象（Json 相同）提示「对象已存在」——原型按 text+kind+box 判重。
        const QVector<CanvasItem> items = canvas_->texts();
        const CanvasItem &item = items.at(index);
        const QString dir = QDir::homePath() + QStringLiteral("/.supvan-prototype/favorites");
        QDir().mkpath(dir);
        const QString listPath = dir + QStringLiteral("/list.json");
        QJsonArray list;
        {
            QFile f(listPath);
            if (f.open(QIODevice::ReadOnly))
                list = QJsonDocument::fromJson(f.readAll()).array();
        }
        QJsonObject entry;
        entry.insert(QStringLiteral("Guid"),
                     QUuid::createUuid().toString(QUuid::WithoutBraces));
        entry.insert(QStringLiteral("DisplayName"), item.text);
        entry.insert(QStringLiteral("ClassName"),
                     item.rawClassName.isEmpty()
                         ? QStringLiteral("Supvan.LibCore.DrawObjects.DrawText")
                         : item.rawClassName);
        QJsonObject obj;
        obj.insert(QStringLiteral("kind"), int(item.kind));
        obj.insert(QStringLiteral("text"), item.text);
        const QString json = QString::fromUtf8(
            QJsonDocument(obj).toJson(QJsonDocument::Compact));
        for (const QJsonValue &v : list) {
            if (v.toObject().value(QStringLiteral("Json")).toString() == json) {
                QMessageBox::information(this, QStringLiteral("信息"),
                                         QStringLiteral("对象已存在，无需重复添加！"));
                return;
            }
        }
        entry.insert(QStringLiteral("Json"), json);
        list.append(entry);
        QFile f(listPath);
        if (f.open(QIODevice::WriteOnly))
            f.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
        status(QStringLiteral("已添加到收藏夹（%1 个）").arg(list.size()), 3000);
    });
    manage->addSeparator();
    add(manage, QStringLiteral("锁定(&L)"), QString(), [this] { lockSelectedObjects(); });
    add(manage, QStringLiteral("解锁(&U)"), QString(), [this] { unlockSelectedObjects(); });
    manage->addSeparator();
    add(manage, QStringLiteral("属性(&P)"), QString(), [this] {
        const int index = canvas_ ? canvas_->selectedText() : -1;
        if (index < 0) {
            status(QStringLiteral("属性：先选中一个对象"), 3000);
            return;
        }
        showObjectProperty(index);
    });
    // 模式：专业为原版默认（Checked=1）；快捷打印/姓名贴是隐藏项不渲染。
    // tsbmodeprofessional_Click（17 IL）：自身 Checked=true、清名称位图位、
    // PaintDocument.set_Model(0)。原型恒为专业模式 → 固定勾选，点击只提示。
    QMenu *mode = view->addMenu(QStringLiteral("模式"));
    QAction *professional = mode->addAction(QStringLiteral("专业"));
    professional->setCheckable(true);
    professional->setChecked(true);
    connect(professional, &QAction::triggered, this, [this, professional] {
        professional->setChecked(true);
        status(QStringLiteral("模式：原型恒为专业模式（原版 set_Model(0)）"), 3000);
    });

    // 插入菜单（2026-12-02 对齐《菜单对照表.md》插入(&I) 节）：原文照抄含助记符；
    // 「对象」（OLE，隐藏）不渲染。曲线按 2026-11-21 拍板不实现，但按 2026-12-01
    // 裁决②改为挂菜单 + 提示（原版有此入口）。
    QMenu *insert = menuBar()->addMenu(QStringLiteral("插入(&I)"));
    add(insert, QStringLiteral("文本(&F)"), QString(), [this] {
        if (!canvas_)
            return;
        canvas_->beginNewTextAtCenter();
        canvas_->setFocus(Qt::OtherFocusReason);
        status(QStringLiteral("已插入文本框，直接输入后回车"), 3000);
    });
    // 排列文本（2026-12-04 实装）：对话框 = 反编译 ArrangeTextForm 那套
    //（6 路径钮 / 文本框默认 ABCD1234 / 开始·结束角度 0..360 仅弧·圆可用 /
    // 显示基准线默认勾选只进预览 / 字形铺满可打印区 = 原版 Bounds 口径）。
    add(insert, QStringLiteral("排列文本(&A)"), QString(), [this] {
        if (!canvas_)
            return;
        ArrangeTextDialog dialog(this);
        if (dialog.exec() != QDialog::Accepted)
            return;
        const QRectF area = canvas_->printableRectMm();
        canvas_->addArrangeText(area, dialog.values());
        syncTextFormatButtons();
        status(QStringLiteral("已插入排列文本：字形沿所选路径铺满可打印区"), 4000);
    });    add(insert, QStringLiteral("条形码(&B)"), QString(), [this] {
        handleRibbonCommand(QStringLiteral("layout.barcode"));
    });
    add(insert, QStringLiteral("装饰框(&R)"), QString(), [this] { insertFrame(); });
    add(insert, QStringLiteral("表格(&T)"), QString(), [this] {
        if (!canvas_)
            return;
        const QRectF area = canvas_->printableRectMm();
        canvas_->addTable(QRectF(area.left() + 2.0, area.top() + 2.0,
                                 qMin(30.0, area.width() - 4.0), qMin(15.0, area.height() - 4.0)),
                          3, 4);
        syncTextFormatButtons();
        status(QStringLiteral("已插入 3×4 表格：双击单元输入文字"), 3000);
    });
    insert->addSeparator(); // 资源实证（toolStripMenuItem4）
    QMenu *lines = insert->addMenu(QStringLiteral("线条"));
    add(lines, QStringLiteral("直线"), QString(), [this] {
        if (!canvas_)
            return;
        canvas_->setTool(LabelCanvas::Tool::Line);
        syncCommandBarTools();
        status(QStringLiteral("直线：在画布上按下拖动来画（Esc 取消）"), 3000);
    });
    tip(lines, QStringLiteral("曲线"), QStringLiteral("曲线：原版有此菜单；2026-11-21 拍板不实现"));
    // 辅助线（tsmInsertGuideLine）：画布运行态定位线，交互见 LabelCanvas::addGuide。
    add(lines, QStringLiteral("辅助线"), QString(), [this] {
        if (!canvas_)
            return;
        canvas_->addGuide();
        status(QStringLiteral("已加辅助线（点击交替加竖/横线；拖动移动，双击删除）"), 4000);
    });
    QMenu *shapes = insert->addMenu(QStringLiteral("形状(&P)"));
    add(shapes, QStringLiteral("矩形"), QString(), [this] {
        if (!canvas_)
            return;
        canvas_->setTool(LabelCanvas::Tool::Rect);
        syncCommandBarTools();
        status(QStringLiteral("矩形：在画布上按下拖动来画（Esc 取消）"), 3000);
    });
    // 形状 5 种（2026-12-04 实装）：菜单 = setTool，画布按下拖画、松手成对象、
    // 用完即回指针。与 REA「按下即建 1×1 拖拽长大」的差异沿用线条/矩形先例
    //（文档已注明）。菜单项顺序照原版资源（圆角矩形/椭圆/三角形/圆形/直角箭头）。
    //（MainWindow::pickShapeTool 是本编译单元里的自由函数：add 是泛型 lambda，
    //  捕获不进另一个 lambda，所以逐项显式写。）
    auto pickShapeTool = [this](const QString &name, LabelCanvas::Tool tool) {
        if (!canvas_)
            return;
        canvas_->setTool(tool);
        syncCommandBarTools();
        status(QStringLiteral("%1：在画布上按下拖动来画（Esc 取消）").arg(name), 3000);
    };
    add(shapes, QStringLiteral("圆角矩形"), QString(),
        [pickShapeTool] { pickShapeTool(QStringLiteral("圆角矩形"), LabelCanvas::Tool::RoundRect); });
    add(shapes, QStringLiteral("椭圆"), QString(),
        [pickShapeTool] { pickShapeTool(QStringLiteral("椭圆"), LabelCanvas::Tool::Ellipse); });
    add(shapes, QStringLiteral("三角形"), QString(),
        [pickShapeTool] { pickShapeTool(QStringLiteral("三角形"), LabelCanvas::Tool::Triangle); });
    add(shapes, QStringLiteral("圆形"), QString(),
        [pickShapeTool] { pickShapeTool(QStringLiteral("圆形"), LabelCanvas::Tool::FillPie); });
    add(shapes, QStringLiteral("直角箭头"), QString(),
        [pickShapeTool] { pickShapeTool(QStringLiteral("直角箭头"), LabelCanvas::Tool::Arrow); });
    QMenu *images = insert->addMenu(QStringLiteral("图片(&I)"));
    // 剪贴图：IL 实证 TsmInsertClipPicture_Click(7IL) = TsmInsertImage_Click(null,null)，
    // 与「来自文件」（导入本机文件）同入口 → 原型同接 importLocalFile()。
    add(images, QStringLiteral("剪贴图(&B)"), QString(), [this] { importLocalFile(); });
    add(images, QStringLiteral("来自文件(&F)"), QString(), [this] {
        handleRibbonCommand(QStringLiteral("layout.image"));
    });
    insert->addSeparator(); // 资源实证（toolStripMenuItem5）
    add(insert, QStringLiteral("电力电信标识(&N)"), QString(), [this] { insertMarkObject(); });
    add(insert, QStringLiteral("符号(&Y)"), QString(), [this] { insertSymbol(false); });
    // 线缆标签（2026-12-06 实装）：对话框 = 反编译 CableForm 那套（类型 4 选 +
    // 计量单位周长/直径 ×÷π 换算 + 布局/样式/分割线/块数 + 预览实时重画）。
    add(insert, QStringLiteral("线缆标签(&N)"), QString(), [this] { insertCableObject(); });
    add(insert, QStringLiteral("日期和时间(&D)"), QString(), [this] { insertDateTimeObject(); });
    add(insert, QStringLiteral("序号(&S)"), QString(), [this] { insertSerialObject(); });

    // 布局菜单（2026-12-02 对齐《菜单对照表.md》布局(&L) 节）：七个子菜单与原版
    // 一致；「横向/纵向分布」原版菜单里没有，挪到「原型扩展」（功能保留）。
    QMenu *layout = menuBar()->addMenu(QStringLiteral("布局(&L)"));
    QMenu *newPage = layout->addMenu(QStringLiteral("新建页(&N)"));
    add(newPage, QStringLiteral("单页(&S)"), QString(), [this] { createNewSubPage(); });
    add(newPage, QStringLiteral("多页(&M)"), QString(), [this] { createNewMultiPage(); });
    QMenu *delPage = layout->addMenu(QStringLiteral("删除页(&D)"));
    add(delPage, QStringLiteral("当前页(&C)"), QString(), [this] { deleteCurrentSubPage(); });
    add(delPage, QStringLiteral("后续页(&A)"), QString(), [this] { deleteAfterSubPages(); });
    // 对齐：原版两组各 6 项——「相对打印区域」贴可打印区、「相对选中对象」相对
    // 选区外框。画布的 alignSelected 按选中数自动切换（单选 = 贴可打印区，
    // 多选 = 相对选区），两组 12 项走同一个入口。
    auto applyAlign = [this](Qt::Alignment where, const QString &name) {
        if (!canvas_ || canvas_->selectionCount() == 0) {
            status(QStringLiteral("先在画布上选中一个对象"), 3000);
            return;
        }
        const bool grouped = canvas_->selectionCount() > 1;
        if (canvas_->alignSelected(where))
            status(grouped ? QStringLiteral("已相对选区%1").arg(name)
                           : QStringLiteral("已%1（贴可打印区）").arg(name), 2000);
    };
    QMenu *align = layout->addMenu(QStringLiteral("对齐(&A)"));
    add(align, QStringLiteral("上对齐(相对打印区域)"), QString(), [applyAlign] {
        applyAlign(Qt::AlignTop, QStringLiteral("上对齐"));
    });
    add(align, QStringLiteral("垂直居中"), QString(), [applyAlign] {
        applyAlign(Qt::AlignVCenter, QStringLiteral("垂直居中"));
    });
    add(align, QStringLiteral("底部对齐"), QString(), [applyAlign] {
        applyAlign(Qt::AlignBottom, QStringLiteral("底部对齐"));
    });
    add(align, QStringLiteral("左对齐"), QString(), [applyAlign] {
        applyAlign(Qt::AlignLeft, QStringLiteral("左对齐"));
    });
    add(align, QStringLiteral("水平居中"), QString(), [applyAlign] {
        applyAlign(Qt::AlignHCenter, QStringLiteral("水平居中"));
    });
    add(align, QStringLiteral("右对齐"), QString(), [applyAlign] {
        applyAlign(Qt::AlignRight, QStringLiteral("右对齐"));
    });
    align->addSeparator(); // 资源实证（toolStripMenuItem13）
    add(align, QStringLiteral("上对齐(相对选中对象)"), QString(), [applyAlign] {
        applyAlign(Qt::AlignTop, QStringLiteral("上对齐"));
    });
    add(align, QStringLiteral("垂直居中"), QString(), [applyAlign] {
        applyAlign(Qt::AlignVCenter, QStringLiteral("垂直居中"));
    });
    add(align, QStringLiteral("底部对齐"), QString(), [applyAlign] {
        applyAlign(Qt::AlignBottom, QStringLiteral("底部对齐"));
    });
    add(align, QStringLiteral("左对齐"), QString(), [applyAlign] {
        applyAlign(Qt::AlignLeft, QStringLiteral("左对齐"));
    });
    add(align, QStringLiteral("水平居中"), QString(), [applyAlign] {
        applyAlign(Qt::AlignHCenter, QStringLiteral("水平居中"));
    });
    add(align, QStringLiteral("右对齐"), QString(), [applyAlign] {
        applyAlign(Qt::AlignRight, QStringLiteral("右对齐"));
    });
    QMenu *order = layout->addMenu(QStringLiteral("顺序(&Z)"));
    add(order, QStringLiteral("置顶(&T)"), QString(), [this] {
        if (canvas_ && canvas_->bringSelectionToFront())
            status(QStringLiteral("已置于顶层"), 2000);
        else
            status(QStringLiteral("先在画布上选中一个对象"), 3000);
    });
    add(order, QStringLiteral("上移一层(&F)"), QString(), [this] {
        if (canvas_ && canvas_->raiseSelectionOneLevel())
            status(QStringLiteral("已上移一层"), 2000);
        else
            status(QStringLiteral("上移一层：先选中对象（已在顶层也移不动）"), 3000);
    });
    add(order, QStringLiteral("置底(&B)"), QString(), [this] {
        if (canvas_ && canvas_->sendSelectionToBack())
            status(QStringLiteral("已置于底层"), 2000);
        else
            status(QStringLiteral("先在画布上选中一个对象"), 3000);
    });
    add(order, QStringLiteral("下移一层(&B)"), QString(), [this] {
        if (canvas_ && canvas_->lowerSelectionOneLevel())
            status(QStringLiteral("已下移一层"), 2000);
        else
            status(QStringLiteral("下移一层：先选中对象（已在底层也移不动）"), 3000);
    });
    QMenu *applyTo = layout->addMenu(QStringLiteral("应用到(&A)"));
    add(applyTo, QStringLiteral("后续页"), QString(), [this] { applyToFollowPages(); });
    add(applyTo, QStringLiteral("其他页"), QString(), [this] { applyToOtherPages(); });
    // 旋转：原版 tsbroate*_Click 的细节未取证，按画布现成的
    // setSelectedRotationDeg / selectedRotationDeg 接线（作用在选中对象上）。
    QMenu *rotation = layout->addMenu(QStringLiteral("旋转"));
    auto rotateTo = [this](int deg, const QString &name) {
        if (!canvas_ || canvas_->selectionCount() == 0) {
            status(QStringLiteral("先在画布上选中一个对象"), 3000);
            return;
        }
        if (canvas_->setSelectedRotationDeg(deg))
            status(QStringLiteral("已%1").arg(name), 2000);
    };
    add(rotation, QStringLiteral("向右旋转90º"), QString(), [this, rotateTo] {
        const int cur = canvas_ ? canvas_->selectedRotationDeg() : 0;
        rotateTo((cur + 90) % 360, QStringLiteral("向右旋转90º"));
    });
    add(rotation, QStringLiteral("向左旋转90º"), QString(), [this, rotateTo] {
        const int cur = canvas_ ? canvas_->selectedRotationDeg() : 0;
        rotateTo((cur + 270) % 360, QStringLiteral("向左旋转90º"));
    });
    add(rotation, QStringLiteral("0º"), QString(), [rotateTo] {
        rotateTo(0, QStringLiteral("旋转 0º"));
    });
    add(rotation, QStringLiteral("90º"), QString(), [rotateTo] {
        rotateTo(90, QStringLiteral("旋转 90º"));
    });
    add(rotation, QStringLiteral("180º"), QString(), [rotateTo] {
        rotateTo(180, QStringLiteral("旋转 180º"));
    });
    add(rotation, QStringLiteral("270º"), QString(), [rotateTo] {
        rotateTo(270, QStringLiteral("旋转 270º"));
    });
    // 群组：与窗口级 Ctrl+G / Ctrl+Shift+G 同一功能（组 = groupId，§10.47）。
    QMenu *group = layout->addMenu(QStringLiteral("群组"));
    add(group, QStringLiteral("群组"), QString(), [this] {
        const bool done = canvas_ && canvas_->groupSelection();
        status(done ? QStringLiteral("已组合（选中其一即选中全组）")
                    : QStringLiteral("先选中至少 2 个对象"), 2000);
    });
    add(group, QStringLiteral("取消群组"), QString(), [this] {
        const bool done = canvas_ && canvas_->ungroupSelection();
        status(done ? QStringLiteral("已取消组合") : QStringLiteral("选中对象里没有组合"), 2000);
    });

    // 表格菜单（2026-12-02 对齐《菜单对照表.md》表格节）：顶级无助记（原版就是
    // 「表格」）；行/列编辑作用于「选中的表格对象」；合并/拆分作用在单元选区上
    //（§10.42：Ctrl+按下拖动 / Shift+点击选单元，交互未取证）。
    // 「边框和底纹」是隐藏项，不渲染。
    QMenu *table = menuBar()->addMenu(QStringLiteral("表格"));
    QMenu *tableInsert = table->addMenu(QStringLiteral("插入"));
    add(tableInsert, QStringLiteral("表格"), QString(), [this] {
        if (!canvas_)
            return;
        const QRectF area = canvas_->printableRectMm();
        canvas_->addTable(QRectF(area.left() + 2.0, area.top() + 2.0,
                                 qMin(30.0, area.width() - 4.0), qMin(15.0, area.height() - 4.0)),
                          3, 4);
        syncTextFormatButtons();
        status(QStringLiteral("已插入 3×4 表格：双击单元输入文字"), 3000);
    });
    add(tableInsert, QStringLiteral("行"), QString(), [this] {
        const bool done = canvas_ && canvas_->tableInsertRow(true);
        status(done ? QStringLiteral("已在表格上方插入一行")
                    : QStringLiteral("先在画布上选中一个表格对象"), 2500);
    });
    add(tableInsert, QStringLiteral("列"), QString(), [this] {
        const bool done = canvas_ && canvas_->tableInsertColumn(true);
        status(done ? QStringLiteral("已在表格左侧插入一列")
                    : QStringLiteral("先在画布上选中一个表格对象"), 2500);
    });
    QMenu *tableDelete = table->addMenu(QStringLiteral("删除"));
    add(tableDelete, QStringLiteral("行"), QString(), [this] {
        const bool done = canvas_ && canvas_->tableDeleteRow();
        status(done ? QStringLiteral("已删除表格最后一行")
                    : QStringLiteral("先在画布上选中一个表格（至少要留一行）"), 2500);
    });
    add(tableDelete, QStringLiteral("列"), QString(), [this] {
        const bool done = canvas_ && canvas_->tableDeleteColumn();
        status(done ? QStringLiteral("已删除表格最后一列")
                    : QStringLiteral("先在画布上选中一个表格（至少要留一列）"), 2500);
    });
    add(tableDelete, QStringLiteral("表格"), QString(), [this] {
        const bool done = canvas_ && canvas_->removeSelection();
        status(done ? QStringLiteral("已删除表格对象")
                    : QStringLiteral("先在画布上选中一个表格对象"), 2500);
    });
    // 行高/列宽：原版有「指定行高（tsbrowSet_Click）」与「最合适」四项；原版
    // 数值输入框未取证——输入控件按原型用 QInputDialog 毫米值（文档已注明）。
    // 目标行/列 = 单元选区覆盖的行/列，无选区 = 整表（画布侧口径）。
    QMenu *rowHeight = table->addMenu(QStringLiteral("行高"));
    add(rowHeight, QStringLiteral("指定行高"), QString(), [this] {
        if (!canvas_) {
            status(QStringLiteral("没有画布"), 3000);
            return;
        }
        bool ok = false;
        const double mm = QInputDialog::getDouble(this, QStringLiteral("指定行高"),
                                                  QStringLiteral("行高 (mm)"), 6.0,
                                                  0.5, 200.0, 1, &ok);
        if (ok && canvas_->tableSetRowHeightMm(mm))
            status(QStringLiteral("已设置行高 %1 mm").arg(mm), 3000);
        else if (ok)
            status(QStringLiteral("先在画布上选中一个表格对象"), 3000);
    });
    add(rowHeight, QStringLiteral("最合适行高"), QString(), [this] {
        if (canvas_ && canvas_->tableAutoFitRowHeights())
            status(QStringLiteral("已按内容调整行高（参考字号 2.0 mm）"), 3000);
        else
            status(QStringLiteral("先在画布上选中一个表格对象"), 3000);
    });
    QMenu *colWidth = table->addMenu(QStringLiteral("列宽"));
    add(colWidth, QStringLiteral("指定列宽"), QString(), [this] {
        if (!canvas_) {
            status(QStringLiteral("没有画布"), 3000);
            return;
        }
        bool ok = false;
        const double mm = QInputDialog::getDouble(this, QStringLiteral("指定列宽"),
                                                  QStringLiteral("列宽 (mm)"), 10.0,
                                                  0.5, 200.0, 1, &ok);
        if (ok && canvas_->tableSetColumnWidthMm(mm))
            status(QStringLiteral("已设置列宽 %1 mm").arg(mm), 3000);
        else if (ok)
            status(QStringLiteral("先在画布上选中一个表格对象"), 3000);
    });
    add(colWidth, QStringLiteral("最合适列宽"), QString(), [this] {
        if (canvas_ && canvas_->tableAutoFitColumnWidths())
            status(QStringLiteral("已按内容调整列宽（参考字号 2.0 mm）"), 3000);
        else
            status(QStringLiteral("先在画布上选中一个表格对象"), 3000);
    });
    add(table, QStringLiteral("合并单元格"), QString(), [this] {
        const bool done = canvas_ && canvas_->tableMergeSelection();
        status(done ? QStringLiteral("已合并所选单元（同选区再点「拆分单元格」还原）")
                    : QStringLiteral("合并：先选中表格，再 Ctrl+按下拖动（或 Shift+点击）选单元"),
              3500);
    });
    add(table, QStringLiteral("拆分单元格"), QString(), [this] {
        const bool done = canvas_ && canvas_->tableSplitSelection();
        status(done ? QStringLiteral("已拆分所选合并区")
                    : QStringLiteral("拆分：先选中表格，再 Ctrl+按下拖动（或 Shift+点击）选单元"),
              3500);
    });
    // 表格属性：IL 实证 tsbpropery_Click（10 IL，判文档非空）→ ShowDrawTableProperty
    //（46 IL：无选中返回；取第一个选中对象，是表格才弹窗——多选时首对象是表格
    // 也会弹）。对话框字段映射见 tablepropertydialog.h；中文标签文案无语料自定。
    add(table, QStringLiteral("表格属性"), QString(), [this] { openTableProperty(); });

    // 帮助菜单（2026-12-02 对齐《菜单对照表.md》帮助(&H) 节）：原文照抄。使用帮助
    // 资源带 F1（13 条快捷键之一）；模板更新/云服务/极简模式是隐藏项不渲染；
    // 豁免打印是隐藏（IL）不渲染。关于(&A) 原文无省略号。
    // 2026-12-03：除「语言」（本工程只有中文，维持占位）外全部实装，实现见
    // openHelp/checkUpdate/firmwareUpgrade/updateLog/networkPort/deviceSettings/
    // lengthCheck/cuttorSet；证据 _help_handlers_il.txt、_help_dlg_il.txt、_netdlg_il.txt。
    QMenu *help = menuBar()->addMenu(QStringLiteral("帮助(&H)"));
    add(help, QStringLiteral("使用帮助(&H)"), QStringLiteral("F1"), [this] { openHelp(); });
    add(help, QStringLiteral("检查更新"), QString(), [this] { checkUpdate(); });
    add(help, QStringLiteral("固件升级"), QString(), [this] { firmwareUpgrade(); });
    add(help, QStringLiteral("关于(&A)"), QString(), [this] { showAbout(); });
    QMenu *langMenu = help->addMenu(QStringLiteral("语言"));
    for (const QString &lang : {QStringLiteral("简体中文"), QStringLiteral("English"),
                                QStringLiteral("한국어"), QStringLiteral("Polish"),
                                QStringLiteral("German"), QStringLiteral("Danish"),
                                QStringLiteral("French"), QStringLiteral("Spanish"),
                                QStringLiteral("Dutch"), QStringLiteral("Portuguese")}) {
        tip(langMenu, lang, QStringLiteral("语言 %1：原版切换界面语言，本工程只有中文").arg(lang));
    }
    add(help, QStringLiteral("段长校准"), QString(), [this] { lengthCheck(); });
    add(help, QStringLiteral("半切深度调整"), QString(), [this] { cuttorSet(); });
    add(help, QStringLiteral("更新日志"), QString(), [this] { updateLog(); });
    add(help, QStringLiteral("网口"), QString(), [this] { networkPort(); });
    add(help, QStringLiteral("打印机设置"), QString(), [this] { deviceSettings(); });

    // ── 原型扩展（自定菜单，2026-12-01 裁决①）：六原版菜单严格对齐资源证据后，
    // 原型自造/自接的入口全部集中到这里，不混进原版菜单。菜单位置与文案均为
    // 本工程自定，无原版对应（继续分析状态.md 已注明）。
    QMenu *proto = menuBar()->addMenu(QStringLiteral("原型扩展"));
    add(proto, QStringLiteral("导出 PDF"), QString(), [this] { exportPdf(); });
    add(proto, QStringLiteral("导出 ZPL / TSPL"), QString(), [this] { exportCommands(); });
    proto->addSeparator();
    add(proto, QStringLiteral("系统打印 (QPrinter)"), QString(), [this] { printSystem(); });
    add(proto, QStringLiteral("网络打印 (TCP 9100)"), QString(), [this] { printNetwork(); });
    add(proto, QStringLiteral("CUPS 原始队列"), QString(), [this] { printCups(); });
    proto->addSeparator();
    // 横向/纵向分布：原版菜单树里没有（只有对齐），功能是本工程实现的，归入原型扩展。
    add(proto, QStringLiteral("横向分布"), QString(), [this] {
        const bool done = canvas_ && canvas_->distributeSelection(true);
        status(done ? QStringLiteral("已横向等距分布")
                    : QStringLiteral("先在画布上选中 3 个以上对象（Ctrl+点加选 / 拖框选）"), 3000);
    });
    add(proto, QStringLiteral("纵向分布"), QString(), [this] {
        const bool done = canvas_ && canvas_->distributeSelection(false);
        status(done ? QStringLiteral("已纵向等距分布")
                    : QStringLiteral("先在画布上选中 3 个以上对象（Ctrl+点加选 / 拖框选）"), 3000);
    });
    proto->addSeparator();
    add(proto, QStringLiteral("缩放到 100%"), QString(), [this] { setZoom(100); });
    add(proto, QStringLiteral("放大"), QString(), [this] { setZoom(canvas_->zoomPercent() + 25); });
    add(proto, QStringLiteral("缩小"), QString(), [this] { setZoom(canvas_->zoomPercent() - 25); });
    proto->addSeparator();
    add(proto, QStringLiteral("对象面板"), QString(), [this] {
        for (QDockWidget *dock : findChildren<QDockWidget *>())
            if (dock->windowTitle() == QStringLiteral("对象"))
                dock->setVisible(!dock->isVisible());
    });
    add(proto, QStringLiteral("页面面板"), QString(), [this] {
        for (QDockWidget *dock : findChildren<QDockWidget *>())
            if (dock->windowTitle() == QStringLiteral("页面"))
                dock->setVisible(!dock->isVisible());
    });
}

void MainWindow::buildRibbon()
{
    auto *bar = new QToolBar(this);
    bar->setObjectName(QStringLiteral("ribbonToolBar"));
    bar->setMovable(false);
    bar->setFloatable(false);
    bar->setContentsMargins(0, 0, 0, 0);
    if (bar->layout())
        bar->layout()->setContentsMargins(0, 0, 0, 0);
    ribbon_ = new Ribbon(bar);
    bar->addWidget(ribbon_);
    connect(ribbon_, &Ribbon::commandTriggered, this, &MainWindow::handleRibbonCommand);

    // 加粗/倾斜/下划线与画布上选中文本框的状态联动。
    for (const char *id : {"text.bold", "text.italic", "text.underline"}) {
        if (QToolButton *b = ribbon_->button(QString::fromLatin1(id)))
            b->setCheckable(true);
    }

    // 字族/字号下拉与上下箭头（B1，§10.43）：原版 PaintToolbarGroupText 里
    // 这三样就是真控件，塞进文本组按钮行、排在加粗/倾斜/下划线前面。
    buildTextFontControls();

    // 字效（§10.45）：「字效」A▾ 钮（2026-11-25 用户截图）挂 8 项菜单。
    buildTextEffectMenu();

    // A7 其余项（§10.46）：上下标/字间距/行间距菜单 + 自动换行开关钮。
    buildTextA7Menus();

    addToolBar(Qt::TopToolBarArea, bar);
}

QString MainWindow::dumpFontMenu(const QString &shotPath)
{
    // B1 改造后「字体/字号」不再是菜单，而是文本组里的两个下拉 + 一对上下
    // 箭头（§10.43）。这里量它们的档位与当前值，并把文本组整体截下来。
    QStringList rows;
    if (fontFamilyCombo_)
        rows << QStringLiteral("字族 %1 项 / 当前 %2")
                    .arg(fontFamilyCombo_->count())
                    .arg(fontFamilyCombo_->currentText().isEmpty()
                             ? QStringLiteral("(默认)")
                             : fontFamilyCombo_->currentText());
    else
        rows << QStringLiteral("字族下拉不存在");
    if (fontSizeCombo_)
        rows << QStringLiteral("字号 %1 档（%2…%3）/ 当前 %4")
                    .arg(kFontSizeCount)
                    .arg(kFontSizeTable[0], 0, 'g', 3)
                    .arg(kFontSizeTable[kFontSizeCount - 1], 0, 'g', 3)
                    .arg(fontSizeCombo_->currentText().isEmpty()
                             ? QStringLiteral("-")
                             : fontSizeCombo_->currentText());
    else
        rows << QStringLiteral("字号下拉不存在");

    QString saved = QStringLiteral("未截图");
    QBoxLayout *textRow = ribbon_ ? ribbon_->groupRow(QStringLiteral("文本")) : nullptr;
    if (!shotPath.isEmpty() && textRow && textRow->parentWidget()) {
        const QPixmap pix = textRow->parentWidget()->grab();
        saved = pix.save(shotPath)
                    ? QStringLiteral("已存 %1（%2x%3 px）").arg(shotPath)
                          .arg(pix.width()).arg(pix.height())
                    : QStringLiteral("截图失败");
    }
    return QStringLiteral("文本组：") + rows.join(QStringLiteral("；")) +
           QStringLiteral(" / ") + saved;
}

void MainWindow::syncCommandBarTools()
{
    if (!canvas_)
        return;
    const LabelCanvas::Tool tool = canvas_->tool();
    if (cbPointer_)
        cbPointer_->setChecked(tool == LabelCanvas::Tool::Select);
    if (cbLine_)
        cbLine_->setChecked(tool == LabelCanvas::Tool::Line);
    if (cbRect_)
        cbRect_->setChecked(tool == LabelCanvas::Tool::Rect);
}

void MainWindow::syncTextFormatButtons()
{
    if (!ribbon_ || !canvas_)
        return;
    ribbon_->setChecked(QStringLiteral("text.bold"), canvas_->selectedBold());
    ribbon_->setChecked(QStringLiteral("text.italic"), canvas_->selectedItalic());
    ribbon_->setChecked(QStringLiteral("text.underline"), canvas_->selectedUnderline());
    // 字效菜单（§10.45）：有选中文本才可用；当前效果打勾。
    if (textEffectMenu_) {
        const int index = canvas_->selectedText();
        const bool hasText = index >= 0 && index < canvas_->texts().size() &&
                             canvas_->texts().at(index).kind == CanvasKind::Text;
        textEffectMenu_->setEnabled(hasText);
        const int effect = canvas_->selectedTextEffect();
        const QList<QAction *> actions = textEffectMenu_->actions();
        for (int i = 0; i < actions.size(); ++i)
            actions.at(i)->setChecked(hasText && i == effect);
    }
    // A7 其余项（§10.46）：上下标/字间距/行间距菜单勾选当前值，自动换行钮
    // 按下态跟着走；没有选中文本时全部禁用/弹起。
    {
        const int index = canvas_->selectedText();
        const bool hasText = index >= 0 && index < canvas_->texts().size() &&
                             canvas_->texts().at(index).kind == CanvasKind::Text;
        const auto syncMenu = [hasText](QMenu *menu, double value) {
            if (!menu)
                return;
            menu->setEnabled(hasText);
            const QList<QAction *> actions = menu->actions();
            for (QAction *action : actions)
                action->setChecked(hasText && qAbs(action->data().toDouble() - value) < 1e-6);
        };
        // 上下标/字间距/行间距菜单：勾选与对象值相等的档位（档位值存 action->data()）。
        if (textScriptMenu_) {
            textScriptMenu_->setEnabled(hasText);
            const int script = canvas_->selectedTextScript();
            const QList<QAction *> actions = textScriptMenu_->actions();
            for (QAction *action : actions)
                action->setChecked(hasText && action->data().toInt() == script);
        }
        syncMenu(textSpacingMenu_, canvas_->selectedLetterSpacingMm());
        syncMenu(textLineSpacingMenu_, canvas_->selectedLineSpacing());
        if (QToolButton *wrap = ribbon_->button(QStringLiteral("text.wrap")))
            wrap->setChecked(hasText && canvas_->selectedWrapText());
    }
    // 字族/字号下拉（B1）：显示值从画布反向换算，快照到就近档位。
    syncFontSizeDisplay();
}

// ---------------------------------------------------------------- B1 文本组字号/字族（§10.43）

// 文本组的字族/字号控件。原版 PaintToolbarGroupText（evidence/
// remaining-types-027.json）：comboBoxFontFamilies（可输入、自动补全，常备
// 宋体/Arial/黑体/楷体/隶书 + 系统已装）、comboBoxFontSize（可输入，KeyDown/
// Leave 都应用）、tsbIncrease/tsbDiscrease（字号列表前后移一档）。本工程原先
// 用「字体按钮挂子菜单」「字号按钮挂 2–12 mm 菜单」顶着，这里按原版换成下拉。
void MainWindow::buildTextFontControls()
{
    QBoxLayout *textRow = ribbon_ ? ribbon_->groupRow(QStringLiteral("文本")) : nullptr;
    if (!textRow)
        return;

    // 字族：QFontComboBox = 系统已装全部；常备五项里装了的挪到最前
    //（原版自动补全表：宋体/Arial/黑体/楷体/隶书——目标机多半没有，装了才列）。
    // 第 0 项固定「(默认字体)」= 空字族栈（Noto Sans CJK SC 打头）。
    fontFamilyCombo_ = new QFontComboBox(this);
    fontFamilyCombo_->setInsertPolicy(QComboBox::NoInsert);
    fontFamilyCombo_->setFixedWidth(150);
    fontFamilyCombo_->setToolTip(QStringLiteral("字体"));
    static const QStringList kFavoriteFamilies = {
        QStringLiteral("宋体"), QStringLiteral("Arial"), QStringLiteral("黑体"),
        QStringLiteral("楷体"), QStringLiteral("隶书"),
    };
    const QStringList installed = QFontDatabase::families();
    for (const QString &favorite : kFavoriteFamilies) {
        const int at = fontFamilyCombo_->findText(favorite);
        if (at > 0) {
            fontFamilyCombo_->removeItem(at);
            fontFamilyCombo_->insertItem(0, favorite);
        }
    }
    fontFamilyCombo_->insertItem(0, QStringLiteral("(默认字体)"));
    fontFamilyCombo_->setEnabled(false);

    // 从列表选中（activated 也含键盘上下选择）；输入 + 回车/失焦走
    // editingFinished——原版 comboBoxFontFamilies 同款（KeyDown/Leave）。
    connect(fontFamilyCombo_, &QComboBox::textActivated, this, [this](const QString &text) {
        applyFontFamily(text == QStringLiteral("(默认字体)") ? QString() : text);
    });
    connect(fontFamilyCombo_->lineEdit(), &QLineEdit::editingFinished, this, [this] {
        const QString text = fontFamilyCombo_->currentText();
        applyFontFamily(text == QStringLiteral("(默认字体)") ? QString() : text);
    });

    // 字号：69 档 mm 表原样进列表；显示去掉尾零（2 →「2」、2.5 →「2.5」）。
    // 可输入：接受「9」「9mm」「9 mm」（原版 TryParseDisplayFontSize 的 2 字符
    // 后缀 + 忽略大小写）。
    fontSizeCombo_ = new QComboBox(this);
    fontSizeCombo_->setEditable(true);
    fontSizeCombo_->setInsertPolicy(QComboBox::NoInsert);
    fontSizeCombo_->setFixedWidth(78);
    fontSizeCombo_->setToolTip(QStringLiteral("字号（mm，可输入）"));
    for (double mm : kFontSizeTable)
        fontSizeCombo_->addItem(QString::number(mm, 'g', 3));
    fontSizeCombo_->setEnabled(false);
    connect(fontSizeCombo_, &QComboBox::textActivated, this, [this](const QString &text) {
        double mm = 0.0;
        if (parseFontSizeText(text, &mm))
            applyFontSizeMm(mm);
    });
    connect(fontSizeCombo_->lineEdit(), &QLineEdit::editingFinished, this, [this] {
        double mm = 0.0;
        if (parseFontSizeText(fontSizeCombo_->currentText(), &mm))
            applyFontSizeMm(mm);
        else if (canvas_ && canvas_->selectedTextFontSizeMm() > 0.0)
            syncFontSizeDisplay(); // 非法输入弹回当前档位
    });

    // 上下箭头：tsbIncrease / tsbDiscrease——在字号列表里前移/后移一档。
    fontIncrease_ = new QToolButton(this);
    fontIncrease_->setAutoRaise(true);
    fontIncrease_->setArrowType(Qt::UpArrow);
    fontIncrease_->setFixedSize(20, 24);
    fontIncrease_->setToolTip(QStringLiteral("增大字号"));
    fontIncrease_->setEnabled(false);
    connect(fontIncrease_, &QToolButton::clicked, this, [this] { stepFontSize(+1); });
    fontDecrease_ = new QToolButton(this);
    fontDecrease_->setAutoRaise(true);
    fontDecrease_->setArrowType(Qt::DownArrow);
    fontDecrease_->setFixedSize(20, 24);
    fontDecrease_->setToolTip(QStringLiteral("缩小字号"));
    fontDecrease_->setEnabled(false);
    connect(fontDecrease_, &QToolButton::clicked, this, [this] { stepFontSize(-1); });

    // 与加粗/倾斜之间隔一条竖线（原版两组控件之间也有分隔）。
    auto *sep = new QFrame(this);
    sep->setFrameShape(QFrame::VLine);
    sep->setFrameShadow(QFrame::Plain);
    sep->setStyleSheet(QStringLiteral("color:#c9ced6;"));

    // 原版顺序：comboBoxFontFamilies、comboBoxFontSize、tsbIncrease、
    // tsbDiscrease 在前，加粗/倾斜/下划线在后——插到按钮行行首。
    textRow->insertWidget(0, fontFamilyCombo_);
    textRow->insertWidget(1, fontSizeCombo_);
    textRow->insertWidget(2, fontIncrease_);
    textRow->insertWidget(3, fontDecrease_);
    textRow->insertWidget(4, sep);

    // 启动（未选文本）时显示「(默认字体)」，与原版空白起点对齐。
    fontFamilyCombo_->setCurrentIndex(0);
}

// 字效（§10.45）：文本组「字效」A▾ 钮挂 8 项菜单。项名 = 原版菜单实证
//（2026-11-25 用户截图 + REA 字符串表 0x701003cc–0x701004a8 逐项对上）；
// 各项预览图标用画布上同一套 drawTextWithEffect 现画，所见即所得。
// 视觉语义按名字合理重构（原版各项长什么样没有截图），文档已注明未取证。
void MainWindow::buildTextEffectMenu()
{
    QToolButton *button = ribbon_ ? ribbon_->button(QStringLiteral("text.effect")) : nullptr;
    if (!button)
        return;
    textEffectMenu_ = new QMenu(this);
    const QFont previewFont(QStringLiteral("Arial"), 13, QFont::Bold);
    for (int effect = 0; effect < textEffectCount(); ++effect) {
        QPixmap icon(32, 24);
        icon.fill(Qt::white);
        {
            QPainter p(&icon);
            p.setRenderHint(QPainter::Antialiasing, true);
            const QStringList lines{QStringLiteral("A")};
            const QVector<QRectF> rects{QRectF(4, 2, 24, 20)};
            drawTextWithEffect(p, previewFont, lines, rects, QRectF(0, 0, 32, 24),
                               effect, 2.5, 1.0);
        }
        QAction *action = textEffectMenu_->addAction(icon, textEffectName(effect));
        action->setCheckable(true);
        connect(action, &QAction::triggered, this, [this, effect] {
            if (!canvas_ || !canvas_->setSelectedTextEffect(effect)) {
                status(QStringLiteral("先在画布上选中一个文本框"), 3000);
                return;
            }
            syncTextFormatButtons();
            status(QStringLiteral("字效：%1").arg(textEffectName(effect)), 3000);
        });
    }
    button->setMenu(textEffectMenu_);
    button->setPopupMode(QToolButton::InstantPopup);
}

// A7 其余项（§10.46）：文本组「上下标」「字间距」「行间距」三个 ▾ 菜单 +
// 「自动换行」checkable 钮。原版 REA 葡语字符串表有对应串（Sobrescrito/
// Subscrito 紧挨字效菜单串、Espaçamento de caracteres 疑似文本属性对话框
// 字段、Quebra automática de linha），但控件布点/预设档位无截图 → 合理重构，
// 文档已注明未取证。上下标 3 项（钮名实证 0x70110b04、上标 0x70111df4/
// 下标 0x70111dfa）；间距预设值自定。
void MainWindow::buildTextA7Menus()
{
    struct MenuSpec { const char *id; QMenu **menu; };
    const QList<QPair<QString, double>> spacingSteps = {
        {QStringLiteral("0"), 0.0}, {QStringLiteral("0.2 mm"), 0.2},
        {QStringLiteral("0.4 mm"), 0.4}, {QStringLiteral("0.8 mm"), 0.8},
        {QStringLiteral("1.6 mm"), 1.6},
    };
    const QList<QPair<QString, double>> lineSteps = {
        {QStringLiteral("1.0"), 1.0}, {QStringLiteral("1.2"), 1.2},
        {QStringLiteral("1.5"), 1.5}, {QStringLiteral("2.0"), 2.0},
    };
    const QList<QPair<QString, int>> scriptSteps = {
        {QStringLiteral("无"), 0}, {QStringLiteral("上标"), 1}, {QStringLiteral("下标"), 2},
    };

    // 上下标：3 项，勾选当前值。
    if (QToolButton *button = ribbon_ ? ribbon_->button(QStringLiteral("text.script")) : nullptr) {
        textScriptMenu_ = new QMenu(this);
        for (const auto &step : scriptSteps) {
            QAction *action = textScriptMenu_->addAction(step.first);
            action->setCheckable(true);
            action->setData(step.second);
            const int script = step.second;
            connect(action, &QAction::triggered, this, [this, script] {
                if (!canvas_ || !canvas_->setSelectedTextScript(script)) {
                    status(QStringLiteral("先在画布上选中一个文本框"), 3000);
                    return;
                }
                syncTextFormatButtons();
                status(script ? QStringLiteral("上下标：%1").arg(script == 1 ? QStringLiteral("上标")
                                                                              : QStringLiteral("下标"))
                              : QStringLiteral("上下标：无"), 3000);
            });
        }
        button->setMenu(textScriptMenu_);
        button->setPopupMode(QToolButton::InstantPopup);
    }

    // 字间距：预设档（mm），点选即用；0 = 无间距。
    if (QToolButton *button = ribbon_ ? ribbon_->button(QStringLiteral("text.spacing")) : nullptr) {
        textSpacingMenu_ = new QMenu(this);
        for (const auto &step : spacingSteps) {
            QAction *action = textSpacingMenu_->addAction(step.first);
            action->setCheckable(true);
            action->setData(step.second);
            const double mm = step.second;
            connect(action, &QAction::triggered, this, [this, mm] {
                if (!canvas_ || !canvas_->setSelectedLetterSpacingMm(mm)) {
                    status(QStringLiteral("先在画布上选中一个文本框"), 3000);
                    return;
                }
                syncTextFormatButtons();
                status(mm > 0.0 ? QStringLiteral("字间距：%1 mm").arg(mm)
                                : QStringLiteral("字间距：无"), 3000);
            });
        }
        button->setMenu(textSpacingMenu_);
        button->setPopupMode(QToolButton::InstantPopup);
    }

    // 行间距：倍率预设档。
    if (QToolButton *button = ribbon_ ? ribbon_->button(QStringLiteral("text.lspacing")) : nullptr) {
        textLineSpacingMenu_ = new QMenu(this);
        for (const auto &step : lineSteps) {
            QAction *action = textLineSpacingMenu_->addAction(step.first);
            action->setCheckable(true);
            action->setData(step.second);
            const double ratio = step.second;
            connect(action, &QAction::triggered, this, [this, ratio] {
                if (!canvas_ || !canvas_->setSelectedLineSpacing(ratio)) {
                    status(QStringLiteral("先在画布上选中一个文本框"), 3000);
                    return;
                }
                syncTextFormatButtons();
                status(QStringLiteral("行间距：%1").arg(ratio), 3000);
            });
        }
        button->setMenu(textLineSpacingMenu_);
        button->setPopupMode(QToolButton::InstantPopup);
    }

    // 自动换行：checkable 钮（默认开，与画布折行口径一致）。
    if (QToolButton *button = ribbon_ ? ribbon_->button(QStringLiteral("text.wrap")) : nullptr) {
        button->setCheckable(true);
        connect(button, &QToolButton::toggled, this, [this](bool on) {
            if (!canvas_ || !canvas_->setSelectedWrapText(on)) {
                if (canvas_ && canvas_->selectedText() < 0)
                    status(QStringLiteral("先在画布上选中一个文本框"), 3000);
                syncTextFormatButtons();
                return;
            }
            syncTextFormatButtons();
            status(on ? QStringLiteral("自动换行：开") : QStringLiteral("自动换行：关（整行缩字装框宽）"),
                   3000);
        });
    }
}

void MainWindow::applyFontFamily(const QString &family)
{
    if (!canvas_ || !canvas_->setSelectedFontFamily(family)) {
        status(QStringLiteral("先在画布上选中一个文本框"), 3000);
        return;
    }
    syncTextFormatButtons();
    status(family.isEmpty() ? QStringLiteral("字体：默认（Noto Sans CJK SC 等）")
                            : QStringLiteral("字体：%1").arg(family),
           3000);
}

void MainWindow::applyFontSizeMm(double mm)
{
    if (!canvas_ || !canvas_->setSelectedTextFontSizeMm(mm)) {
        status(QStringLiteral("先在画布上选中一个文本框"), 3000);
        return;
    }
    syncTextFormatButtons();
    // 框宽不够时画布会等比压字，状态栏报实际打得出的值（同一口径换算回来）。
    const double actual = canvas_->selectedFittedTextFontSizeMm();
    if (qAbs(actual - mm) > 0.055)
        status(QStringLiteral("字号 %1 mm（框宽不够，实际 %2 mm）")
                   .arg(mm, 0, 'g', 3).arg(actual, 0, 'g', 3), 4000);
    else
        status(QStringLiteral("字号 %1 mm").arg(mm, 0, 'g', 3), 3000);
}

void MainWindow::stepFontSize(int delta)
{
    if (!canvas_ || canvas_->selectedTextFontSizeMm() <= 0.0) {
        status(QStringLiteral("先在画布上选中一个文本框"), 3000);
        return;
    }
    const int at = qBound(0, nearestFontSizeIndex(canvas_->selectedTextFontSizeMm()) + delta,
                          kFontSizeCount - 1);
    applyFontSizeMm(kFontSizeTable[at]);
}

void MainWindow::syncFontSizeDisplay()
{
    if (!fontSizeCombo_ || !fontFamilyCombo_ || !canvas_)
        return;
    const int index = canvas_->selectedText();
    const bool hasText = index >= 0 && index < canvas_->texts().size() &&
                         canvas_->texts().at(index).kind == CanvasKind::Text;
    fontSizeCombo_->setEnabled(hasText);
    fontFamilyCombo_->setEnabled(hasText);
    if (fontIncrease_)
        fontIncrease_->setEnabled(hasText);
    if (fontDecrease_)
        fontDecrease_->setEnabled(hasText);
    if (!hasText)
        return;

    // 字号：读数快照到 69 档里最近的一档（原版 SetComboBoxFontSize 的取档
    // 语义 int(v+0.5) 不完整可考，移植按「就近」处理；框内显示与列表同文）。
    const double mm = canvas_->selectedTextFontSizeMm();
    const int at = nearestFontSizeIndex(mm);
    fontSizeCombo_->blockSignals(true);
    fontSizeCombo_->setCurrentIndex(at);
    fontSizeCombo_->setCurrentText(QString::number(kFontSizeTable[at], 'g', 3));
    fontSizeCombo_->blockSignals(false);

    // 字族：空 = 「(默认字体)」；导入 .sef 带回本机没装的族名时，编辑框
    // 仍显示原值（QFontComboBox 不匹配就只改行编辑文本）。
    const QString family = canvas_->selectedFontFamily();
    fontFamilyCombo_->blockSignals(true);
    if (family.isEmpty())
        fontFamilyCombo_->setCurrentIndex(0);
    else
        fontFamilyCombo_->setCurrentText(family);
    fontFamilyCombo_->blockSignals(false);
}

bool MainWindow::parseFontSizeText(QString text, double *mm)
{
    text = text.trimmed();
    if (text.size() > 2 &&
        text.right(2).compare(QStringLiteral("mm"), Qt::CaseInsensitive) == 0)
        text.chop(2);
    text = text.trimmed();
    bool ok = false;
    const double value = text.toDouble(&ok);
    if (!ok || !qIsFinite(value) || value <= 0.0)
        return false;
    *mm = value;
    return true;
}

int MainWindow::nearestFontSizeIndex(double mm)
{
    int best = 0;
    for (int i = 1; i < kFontSizeCount; ++i)
        if (qAbs(kFontSizeTable[i] - mm) < qAbs(kFontSizeTable[best] - mm))
            best = i;
    return best;
}

QWidget *MainWindow::buildCommandBar()
{
    auto *bar = new QFrame(this);
    bar->setObjectName(QStringLiteral("commandBar"));
    bar->setFixedHeight(38);
    // 带选择器：不带选择器的样式表会连**子控件**一起改，而 Qt 的悬浮说明（QTipLabel）
    // 是挂在被悬浮控件上的子窗口——原来就是被这条 `background` 刷成白底无边框无字。
    bar->setStyleSheet(QStringLiteral(
        "QFrame#commandBar { background:#f7f9fb; border-bottom:1px solid #c8cdd3; }"));

    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(8, 2, 8, 2);
    row->setSpacing(2);

    // 与原版一致：这一排是**图标**（线稿），不放汉字；「文本 / 线条 / 矩形 / 镜像」
    // 按原版那样带一个 ▾ 变体菜单（MenuButtonPopup：点图标用默认动作，点箭头开菜单）。
    struct Entry {
        const char *icon;
        const char *tip;
    };
    const QVector<Entry> entries = {
        {"pointer", "指针"},
        {"text", "文本"},
        {"line", "线条"},
        {"square", "矩形"},
        {"table", "表格"},
        {"", ""},
        {"scissors", "剪切"},
        {"copydoc", "复制"},
        {"pastedoc", "粘贴"},
        {"", ""},
        {"layerback", "后移一层"},
        {"layerfront", "前移一层"},
        {"", ""},
        {"undo", "撤销"},
        {"trash", "清除"},
        {"", ""},
        {"textvertical", "文字方向"},
        {"mirrorh", "镜像"},
        {"alignobjects", "对齐"},
        {"mirrorv", "翻转"},
        {"", ""},
        {"pdfdoc", "导出 PDF"},
        {"image", "插入图片"},
    };

    for (const Entry &entry : entries) {
        const QString tip = QString::fromUtf8(entry.tip);
        if (tip.isEmpty() && entry.icon[0] == '\0') {
            auto *line = new QFrame(bar);
            line->setFrameShape(QFrame::VLine);
            line->setFrameShadow(QFrame::Plain);
            line->setStyleSheet(QStringLiteral("color:#c8cdd3;"));
            row->addWidget(line);
            continue;
        }
        auto *button = makeToolButton(bar, QString(), QString::fromUtf8(entry.icon), tip, 28);
        // 工具按钮的按下态：原版是用蓝底方框标出当前工具。
        button->setStyleSheet(QStringLiteral(
            "QToolButton:checked{background:#cce8ff;border:1px solid #7ea7c8;border-radius:2px;}"));
        // 三个工具按钮是「模式」：按下去表示当前在哪个工具上（画布 toolChanged 同步）。
        const bool isTool = tip == QStringLiteral("指针") || tip == QStringLiteral("线条") ||
                            tip == QStringLiteral("矩形");
        if (isTool) {
            button->setCheckable(true);
            if (tip == QStringLiteral("指针"))
                cbPointer_ = button;
            else if (tip == QStringLiteral("线条"))
                cbLine_ = button;
            else
                cbRect_ = button;
        }
        connect(button, &QToolButton::clicked, this, [this, tip, button] {
            const bool hasSelection = canvas_ && canvas_->selectedText() >= 0;
            if (tip == QStringLiteral("指针")) {
                if (canvas_)
                    canvas_->setTool(LabelCanvas::Tool::Select);
                status(QStringLiteral("指针：选择 / 移动 / 拖角改大小"), 2000);
            } else if (tip == QStringLiteral("线条")) {
                if (canvas_)
                    canvas_->setTool(LabelCanvas::Tool::Line);
                status(QStringLiteral("线条：在画布上按下拖动来画（Esc 取消）"), 3000);
            } else if (tip == QStringLiteral("矩形")) {
                if (canvas_)
                    canvas_->setTool(LabelCanvas::Tool::Rect);
                status(QStringLiteral("矩形：在画布上按下拖动来画（Esc 取消）"), 3000);
            } else if (tip == QStringLiteral("文本")) {
                if (!canvas_)
                    return;
                canvas_->setTool(LabelCanvas::Tool::Select);
                canvas_->beginNewTextAtCenter();
                canvas_->setFocus(Qt::OtherFocusReason);
                status(QStringLiteral("已插入文本框，直接输入后回车"), 3000);
            } else if (tip == QStringLiteral("表格")) {
                if (!canvas_)
                    return;
                const QRectF area = canvas_->printableRectMm();
                const double w = qMin(30.0, area.width() - 4.0);
                const double h = qMin(15.0, area.height() - 4.0);
                canvas_->addTable(QRectF(area.left() + 2.0, area.top() + 2.0, w, h), 3, 4);
                status(QStringLiteral("已插入 3×4 表格：双击单元输入文字，表格菜单可增删行列"), 4000);
            } else if (tip == QStringLiteral("剪切") || tip == QStringLiteral("复制") ||
                       tip == QStringLiteral("粘贴") || tip == QStringLiteral("清除")) {
                if (!canvas_)
                    return;
                bool done = false;
                if (tip == QStringLiteral("剪切"))
                    done = canvas_->cutSelection();
                else if (tip == QStringLiteral("复制"))
                    done = canvas_->copySelection();
                else if (tip == QStringLiteral("粘贴"))
                    done = canvas_->pasteClipboard();
                else
                    done = canvas_->removeSelection();
                if (!done)
                    status(QStringLiteral("先在画布上选中一个对象"), 3000);
                else
                    status(QStringLiteral("已%1").arg(tip), 2000);
            } else if (tip == QStringLiteral("后移一层") || tip == QStringLiteral("前移一层")) {
                if (!canvas_)
                    return;
                const bool back = tip == QStringLiteral("后移一层");
                const bool done = back ? canvas_->sendSelectionToBack()
                                       : canvas_->bringSelectionToFront();
                status(done ? QStringLiteral("已%1").arg(back ? QStringLiteral("后移一层")
                                                              : QStringLiteral("前移一层"))
                            : QStringLiteral("先在画布上选中一个对象"),
                       2000);
            } else if (tip == QStringLiteral("撤销")) {
                const bool done = canvas_ && canvas_->undo();
                status(done ? QStringLiteral("已撤销") : QStringLiteral("没有可撤销的操作"), 2000);
            } else if (tip == QStringLiteral("文字方向")) {
                if (!hasSelection) {
                    status(QStringLiteral("先在画布上选中一个对象"), 3000);
                    return;
                }
                const int deg = (canvas_->selectedRotationDeg() + 90) % 360;
                canvas_->setSelectedRotationDeg(deg);
                status(QStringLiteral("文字方向 %1°（绕框中心）").arg(deg), 2000);
            } else if (tip == QStringLiteral("镜像") || tip == QStringLiteral("翻转")) {
                if (!hasSelection) {
                    status(QStringLiteral("先在画布上选中一个对象"), 3000);
                    return;
                }
                // B4 实证（2026-11-23 用户截图）：原版「翻转」直接就是水平镜像，
                // 字形跟着翻（「硕方」成镜面反字）。「镜像」按钮是本工程先做的
                // 同款，两颗按钮行为一致；垂直翻转只留在变体菜单里（未取证项）。
                canvas_->toggleSelectedMirror(true);
                const bool on = canvas_->selectedMirrorH();
                status(QStringLiteral("%1（水平镜像）：%2")
                           .arg(tip, on ? QStringLiteral("开") : QStringLiteral("关")),
                       2500);
            } else if (tip == QStringLiteral("对齐")) {
                if (!canvas_ || canvas_->selectedText() < 0) {
                    status(QStringLiteral("先在画布上选中一个对象"), 3000);
                    return;
                }
                // 六向对齐：和「布局」菜单同一批动作，这里做成贴按钮弹出的菜单。
                QMenu menu(this);
                const QVector<QPair<QString, Qt::Alignment>> aligns = {
                    {QStringLiteral("左对齐"), Qt::AlignLeft},
                    {QStringLiteral("水平居中"), Qt::AlignHCenter},
                    {QStringLiteral("右对齐"), Qt::AlignRight},
                    {QStringLiteral("顶端对齐"), Qt::AlignTop},
                    {QStringLiteral("垂直居中"), Qt::AlignVCenter},
                    {QStringLiteral("底端对齐"), Qt::AlignBottom},
                };
                for (const auto &pair : aligns) {
                    QAction *action = menu.addAction(pair.first);
                    const Qt::Alignment where = pair.second;
                    connect(action, &QAction::triggered, this, [this, where, pair] {
                        if (!canvas_ || canvas_->selectionCount() == 0) {
                            status(QStringLiteral("先在画布上选中一个对象"), 3000);
                            return;
                        }
                        const bool grouped = canvas_->selectionCount() > 1;
                        if (canvas_->alignSelected(where))
                            status(grouped ? QStringLiteral("已相对选区%1").arg(pair.first)
                                           : QStringLiteral("已%1（贴可打印区）").arg(pair.first),
                                   2000);
                    });
                }
                menu.exec(button->mapToGlobal(QPoint(0, button->height())));
            } else if (tip == QStringLiteral("导出 PDF")) {
                exportPdf();
            } else if (tip == QStringLiteral("插入图片")) {
                handleRibbonCommand(QStringLiteral("layout.image"));
            } else {
                status(QStringLiteral("%1：待对象模型实现").arg(tip), 3000);
            }
        });

        // 原版这四个图标带 ▾：点图标走默认动作，点箭头开变体菜单（MenuButtonPopup）。
        if (tip == QStringLiteral("文本")) {
            auto *menu = new QMenu(button);
            auto insertText = [this](int rotation, bool mirrorH, const QString &name) {
                if (!canvas_)
                    return;
                canvas_->beginNewTextAtCenter();
                if (rotation)
                    canvas_->setSelectedRotationDeg(rotation);
                if (mirrorH)
                    canvas_->toggleSelectedMirror(true);
                canvas_->setFocus(Qt::OtherFocusReason);
                status(QStringLiteral("已插入%1文本框，直接输入后回车").arg(name), 3000);
            };
            connect(menu->addAction(QStringLiteral("插入文本")), &QAction::triggered, this,
                    [insertText] { insertText(0, false, QStringLiteral("普通")); });
            // 菜单项名照 REA 字符串表 0x70111dea =「竖排」（A7，§10.46）：
            // 实现是文本对象转 90°，复用文字方向系统（§10.19 占位接真）。
            connect(menu->addAction(QStringLiteral("竖排")), &QAction::triggered, this,
                    [insertText] { insertText(90, false, QStringLiteral("竖排")); });
            connect(menu->addAction(QStringLiteral("插入镜像文本")), &QAction::triggered, this,
                    [insertText] { insertText(0, true, QStringLiteral("镜像")); });
            button->setPopupMode(QToolButton::MenuButtonPopup);
            button->setMenu(menu);
        } else if (tip == QStringLiteral("线条") || tip == QStringLiteral("矩形")) {
            // 线宽：既设「下一条新画的」预设，也立刻改选中的形状。
            auto *menu = new QMenu(button);
            for (double mm : {0.2, 0.3, 0.5, 0.8}) {
                connect(menu->addAction(QStringLiteral("线宽 %1 mm").arg(mm, 0, 'g', 2)),
                        &QAction::triggered, this, [this, mm, tip] {
                            if (!canvas_)
                                return;
                            canvas_->setStrokeMm(mm);
                            status(QStringLiteral("%1线宽 %2 mm").arg(tip).arg(mm, 0, 'g', 2), 2000);
                        });
            }
            if (tip == QStringLiteral("矩形")) {
                // 形状 5 种（原型扩展，2026-12-04）：原版在 PaintDocument 工具条的
                // tsbShape 下拉（ToolStripSplitCheckableButton，各项 = set_ActiveTool），
                // 原型无此工具条，挂命令条「矩形」▾ 菜单；项名照「插入→形状」菜单。
                menu->addSeparator();
                const QVector<QPair<QString, LabelCanvas::Tool>> shapes = {
                    {QStringLiteral("圆角矩形"), LabelCanvas::Tool::RoundRect},
                    {QStringLiteral("椭圆"), LabelCanvas::Tool::Ellipse},
                    {QStringLiteral("三角形"), LabelCanvas::Tool::Triangle},
                    {QStringLiteral("圆形"), LabelCanvas::Tool::FillPie},
                    {QStringLiteral("直角箭头"), LabelCanvas::Tool::Arrow},
                };
                for (const auto &s : shapes) {
                    connect(menu->addAction(s.first), &QAction::triggered, this,
                            [this, s] {
                                if (!canvas_)
                                    return;
                                canvas_->setTool(s.second);
                                syncCommandBarTools();
                                status(QStringLiteral("%1：在画布上按下拖动来画（Esc 取消）")
                                           .arg(s.first), 3000);
                            });
                }
            }
            button->setPopupMode(QToolButton::MenuButtonPopup);
            button->setMenu(menu);
        } else if (tip == QStringLiteral("镜像")) {
            auto *menu = new QMenu(button);
            auto addMirror = [&](const QString &label, int mode) {
                connect(menu->addAction(label), &QAction::triggered, this, [this, label, mode] {
                    if (!canvas_ || canvas_->selectedText() < 0) {
                        status(QStringLiteral("先在画布上选中一个对象"), 3000);
                        return;
                    }
                    if (mode == 2) {
                        if (canvas_->selectedMirrorH())
                            canvas_->toggleSelectedMirror(true);
                        if (canvas_->selectedMirrorV())
                            canvas_->toggleSelectedMirror(false);
                    } else {
                        canvas_->toggleSelectedMirror(mode == 0);
                    }
                    status(QStringLiteral("已%1").arg(label), 2000);
                });
            };
            addMirror(QStringLiteral("水平镜像"), 0);
            // 垂直翻转：原版未见到对应入口（B4 实证只有水平镜像），留作未取证变体。
            addMirror(QStringLiteral("垂直翻转"), 1);
            addMirror(QStringLiteral("取消镜像"), 2);
            button->setPopupMode(QToolButton::MenuButtonPopup);
            button->setMenu(menu);
        }
        row->addWidget(button);
    }
    row->addStretch(1);
    return bar;
}

QWidget *MainWindow::buildObjectPanel()
{
    auto *panel = new QWidget(this);
    panel->setStyleSheet(QStringLiteral("background:#f5f6f8;"));
    auto *grid = new QGridLayout(panel);
    grid->setContentsMargins(4, 6, 4, 6);
    grid->setSpacing(2);

    struct Item {
        const char *id;
        const char *label;
    };
    const QVector<Item> items = {
        {"text", "文本"},
        {"frame", "装饰框"},
        {"barcode", "条码"},
        {"serial", "序号"},
        {"datetime", "日期和时间"},
        {"image", "图像"},
        {"table", "表格"},
        {"mark", "标识"},
        {"symbol", "符号"},
        {"line", "直线"},
        // 「曲线」不做（用户 2026-11-21 拍板）：面板不出现该入口（与二维码同款处理）。
        {"nametag", "姓名贴"},
        {"quicktag", "快捷姓名贴"},
        {"excel", "Excel"},
        {"ai", "AI 识图"},
        {"gs1", "GS1-128"},
    };

    int index = 0;
    for (const Item &item : items) {
        auto *button = new QToolButton(panel);
        button->setText(QString::fromUtf8(item.label));
        button->setIcon(Theme::objectIcon(QString::fromUtf8(item.id), Theme::iconStroke(), 26));
        button->setIconSize(QSize(26, 26));
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        // 目标机是深色系统主题：平台主题给 Fusion 一套「浅字」调色板，这里只定了
        // 浅底没定字色，标签就成了浅底白字（用户 2026-11-17 截图：文字看不见）。
        // 字色显式钉死 + 字号提到 12，对齐原版面板的黑字观感。
        button->setFont(uiFont(12));
        button->setAutoRaise(true);
        button->setFixedSize(78, 58);
        button->setStyleSheet(QStringLiteral(
            "QToolButton { color:#1f2328; border:1px solid transparent; border-radius:2px; }"
            "QToolButton:hover { border-color:#9dc6e0; background:#eaf4fc; }"));
        const QString label = QString::fromUtf8(item.label);
        const QString id = QString::fromLatin1(item.id);
        // 有真实现的直接接上（与功能区/菜单/命令条同一批动作），其余如实说明缺什么。
        connect(button, &QToolButton::clicked, this, [this, id, label] {
            if (!canvas_)
                return;
            if (id == QLatin1String("text")) {
                canvas_->setTool(LabelCanvas::Tool::Select);
                canvas_->beginNewTextAtCenter();
                canvas_->setFocus(Qt::OtherFocusReason);
                status(QStringLiteral("已插入文本框，直接输入后回车"), 3000);
            } else if (id == QLatin1String("barcode")) {
                handleRibbonCommand(QStringLiteral("layout.barcode"));
            } else if (id == QLatin1String("datetime")) {
                handleRibbonCommand(QStringLiteral("layout.datetime"));
            } else if (id == QLatin1String("image")) {
                handleRibbonCommand(QStringLiteral("layout.image"));
            } else if (id == QLatin1String("table")) {
                handleRibbonCommand(QStringLiteral("layout.table"));
            } else if (id == QLatin1String("line")) {
                canvas_->setTool(LabelCanvas::Tool::Line);
                syncCommandBarTools();
                status(QStringLiteral("直线：在画布上按下拖动来画（Esc 取消）"), 3000);
            } else if (id == QLatin1String("frame")) {
                insertFrame();
            } else if (id == QLatin1String("excel")) {
                bindExcelData();
            } else if (id == QLatin1String("symbol")) {
                insertSymbol(false);
            } else if (id == QLatin1String("serial")) {
                insertSerialObject();
            } else if (id == QLatin1String("mark")) {
                insertMarkObject();
            } else {
                status(QStringLiteral("插入「%1」：需要原版的 %1 选择器（未取证）").arg(label), 3000);
            }
        });
        grid->addWidget(button, index / 2, index % 2, Qt::AlignLeft | Qt::AlignTop);
        ++index;
    }
    grid->setRowStretch(grid->rowCount(), 1);
    return panel;
}

QWidget *MainWindow::buildPagePanel()
{
    auto *tabs = new QTabWidget(this);
    tabs->setTabPosition(QTabWidget::West);
    tabs->setDocumentMode(true);
    tabs->setStyleSheet(QStringLiteral(
        "QTabWidget::pane { border:1px solid #c8cdd3; background:#ffffff; }"
        "QTabBar::tab { background:#e8ecf1; padding:12px 3px; border:1px solid #c8cdd3;"
        " min-width:26px; }"
        "QTabBar::tab:selected { background:#ffffff; }"));
    tabs->tabBar()->setFont(uiFont(12));
    tabs->tabBar()->setExpanding(true);
    tabs->addTab(buildPaperTab(), QStringLiteral("纸张"));
    tabs->addTab(buildPreviewTab(), QStringLiteral("预览"));
    tabs->addTab(buildObjectTab(), QStringLiteral("对象"));
    return tabs;
}

QWidget *MainWindow::buildPaperTab()
{
    auto *page = new QWidget(this);
    page->setStyleSheet(QStringLiteral("background:#ffffff;"));
    auto *column = new QVBoxLayout(page);
    column->setContentsMargins(10, 10, 10, 10);
    column->setSpacing(8);

    auto *title = new QLabel(QStringLiteral("介质预设"), page);
    title->setFont(uiFont(12, true));
    column->addWidget(title);

    paperCombo_ = new QComboBox(page);
    paperCombo_->setFont(uiFont(12));
    for (const PaperPreset &preset : presets_)
        paperCombo_->addItem(preset.label());
    column->addWidget(paperCombo_);

    sizeLabel_ = new QLabel(QStringLiteral("—"), page);
    sizeLabel_->setFont(uiFont(12));
    sizeLabel_->setStyleSheet(QStringLiteral("color:#4c535c;"));
    sizeLabel_->setWordWrap(true);
    column->addWidget(sizeLabel_);

    column->addSpacing(6);
    auto *note = new QLabel(QStringLiteral("预设字段来自静态提取的 papers.json，"
                                           "单位与枚举语义未经样例或设备确认。"),
                            page);
    note->setFont(uiFont(11));
    note->setStyleSheet(QStringLiteral("color:#7a818a;"));
    note->setWordWrap(true);
    column->addWidget(note);
    column->addStretch(1);

    connect(paperCombo_, &QComboBox::currentIndexChanged, this, &MainWindow::applyPaperIndex);
    return page;
}

QWidget *MainWindow::buildPreviewTab()
{
    auto *page = new QWidget(this);
    page->setStyleSheet(QStringLiteral("background:#ffffff;"));
    auto *column = new QVBoxLayout(page);
    column->setContentsMargins(8, 8, 8, 8);
    column->setSpacing(6);

    auto *list = new QListWidget(page);
    list->setFont(uiFont(12));
    list->setStyleSheet(QStringLiteral(
        "QListWidget { border:none; }"
        "QListWidget::item { padding:5px; }"
        "QListWidget::item:selected { background:#d7e9f7; color:#12456b; }"));

    auto *row = new QListWidgetItem(QIcon(Theme::renderObjectIcon(QStringLiteral("frame"),
                                                                 Theme::iconStroke(), 40)),
                                    QStringLiteral("1    重复*1"), list);
    row->setData(Qt::UserRole, 1);
    list->setCurrentItem(row);
    column->addWidget(list, 1);

    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(4);
    const QStringList labels = {QStringLiteral("新建"), QStringLiteral("复制"), QStringLiteral("删除")};
    for (const QString &label : labels) {
        auto *button = new QPushButton(label, page);
        button->setFont(uiFont(11));
        button->setFixedHeight(26);
        connect(button, &QPushButton::clicked, this, [this, label] {
            status(QStringLiteral("%1页面：多页模型待实现").arg(label), 3000);
        });
        buttons->addWidget(button);
    }
    column->addLayout(buttons);
    return page;
}

QWidget *MainWindow::buildObjectTab()
{
    auto *page = new QWidget(this);
    page->setStyleSheet(QStringLiteral("background:#ffffff;"));
    auto *column = new QVBoxLayout(page);
    column->setContentsMargins(8, 8, 8, 8);
    column->setSpacing(6);

    objectTree_ = new QTreeWidget(page);
    objectTree_->setHeaderHidden(true);
    objectTree_->setFont(uiFont(12));
    objectTree_->setStyleSheet(QStringLiteral("QTreeWidget { border:none; }"));

    auto *root = new QTreeWidgetItem(objectTree_);
    root->setText(0, QStringLiteral("页面 1"));
    root->setExpanded(true);

    // 树跟着画布走：选中对象时高亮，点树里的条目回到画布选中。
    // （原来是一棵写死的假树：「页面 1 / 文本：双击输入」，跟画布毫无关系。）
    connect(objectTree_, &QTreeWidget::itemClicked, this,
            [this](QTreeWidgetItem *item, int) {
                if (!canvas_ || !item)
                    return;
                const QVariant data = item->data(0, Qt::UserRole);
                if (data.isValid())
                    canvas_->selectItem(data.toInt());
            });
    // §10.41：右键文本/条码条目 → 「数据源…」（原版是属性窗的数据源页，
    // 只给 DrawText/DrawBarCode/DrawRfid；本工程没有 RFID，所以只留两类）。
    objectTree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(objectTree_, &QTreeWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) {
                QTreeWidgetItem *node = objectTree_->itemAt(pos);
                if (!node || !canvas_)
                    return;
                const QVariant data = node->data(0, Qt::UserRole);
                if (!data.isValid())
                    return;
                const int index = data.toInt();
                const QVector<CanvasItem> items = canvas_->texts();
                if (index < 0 || index >= items.size())
                    return;
                const CanvasKind kind = items.at(index).kind;
                if (kind != CanvasKind::Text && kind != CanvasKind::Barcode)
                    return;
                QMenu menu(objectTree_);
                QAction *source = menu.addAction(QStringLiteral("数据源…"));
                if (menu.exec(objectTree_->viewport()->mapToGlobal(pos)) == source)
                    editDataSource(index);
            });
    connect(canvas_, &LabelCanvas::selectionChanged, this, &MainWindow::syncObjectTree);

    column->addWidget(objectTree_, 1);
    return page;
}

// 画布对象 → 「对象」页签的树：一行一个对象，选中项加粗。
void MainWindow::syncObjectTree()
{
    if (!objectTree_ || !canvas_)
        return;
    QTreeWidgetItem *root = objectTree_->topLevelItem(0);
    if (!root)
        return;
    const QSignalBlocker block(objectTree_);
    qDeleteAll(root->takeChildren());
    const QVector<CanvasItem> &items = canvas_->texts();
    for (int i = 0; i < items.size(); ++i) {
        const CanvasItem &item = items.at(i);
        QString label;
        QString iconId;
        switch (item.kind) {
        case CanvasKind::Text:
            label = QStringLiteral("文本：%1").arg(item.text.simplified().left(12));
            iconId = QStringLiteral("text");
            break;
        case CanvasKind::DateTime:
            // B3：显示当前时刻的渲染文本（实时对象每次同步都会跟着变）。
            label = QStringLiteral("日期时间：%1")
                        .arg(LabelCanvas::formatDateTimeText(item, QDateTime::currentDateTime()));
            iconId = QStringLiteral("datetime");
            break;
        case CanvasKind::Barcode:
            label = QStringLiteral("条码：%1").arg(item.text);
            iconId = QStringLiteral("barcode");
            break;
        case CanvasKind::Image:
            label = QStringLiteral("图片：%1×%2 px")
                        .arg(item.image.width()).arg(item.image.height());
            iconId = QStringLiteral("image");
            break;
        case CanvasKind::Line:
            label = QStringLiteral("线条");
            iconId = QStringLiteral("line");
            break;
        case CanvasKind::Rect:
            label = QStringLiteral("矩形");
            iconId = QStringLiteral("square");
            break;
        // 形状 5 种（2026-12-04）：图标复用现成 glyph（square/symbol/pointer，
        // 对象树没有专用形状图标；标签文案 = 原版菜单项名）。
        case CanvasKind::RoundRect:
            label = QStringLiteral("圆角矩形");
            iconId = QStringLiteral("square");
            break;
        case CanvasKind::Ellipse:
            label = QStringLiteral("椭圆");
            iconId = QStringLiteral("symbol");
            break;
        case CanvasKind::FillPie:
            label = QStringLiteral("圆形");
            iconId = QStringLiteral("symbol");
            break;
        case CanvasKind::Triangle:
            label = QStringLiteral("三角形");
            iconId = QStringLiteral("symbol");
            break;
        case CanvasKind::Arrow:
            label = QStringLiteral("直角箭头");
            iconId = QStringLiteral("pointer");
            break;
        case CanvasKind::ArrangeText:
            // 排列文本（2026-12-04）：标签 = 原版菜单名 + 内容。
            label = QStringLiteral("排列文本：%1").arg(item.text.simplified().left(12));
            iconId = QStringLiteral("text");
            break;
        case CanvasKind::Cable: {
            // 线缆标签（2026-12-06）：标签 = 类型名 + 首段文本（原版 Title
            // = 「线缆标签」，DrawCable.Title 反编译原文）。
            static const char *kCableStyleNames[] = { "对折标签", "缠绕标签",
                                                      "面板标签", "端口标签" };
            const int style = qBound(0, item.cable.style, 3);
            label = QStringLiteral("%1：%2")
                        .arg(QString::fromUtf8(kCableStyleNames[style]))
                        .arg((item.cable.style == 0 ? item.cable.textA
                                                    : item.cable.style == 1
                                                          ? QStringLiteral("ABC")
                                                          : QStringLiteral("1"))
                                 .simplified()
                                 .left(12));
            iconId = QStringLiteral("text");
            break;
        }
        case CanvasKind::Table:
            label = QStringLiteral("表格 %1×%2").arg(item.rows).arg(item.cols);
            iconId = QStringLiteral("table");
            break;
        case CanvasKind::Symbol:
            label = QStringLiteral("符号：%1").arg(item.symbol.name.left(12));
            iconId = QStringLiteral("symbol");
            break;
        case CanvasKind::Frame:
            label = QStringLiteral("装饰框：%1").arg(item.frame.name.left(12));
            iconId = QStringLiteral("frame");
            break;
        case CanvasKind::Serial:
            // §10.40：渲染文本与画布同源（SNText），树里显示算出来的内容。
            label = QStringLiteral("序号：%1").arg(
                LabelCanvas::serialNumberText(item, item.snIndex).simplified().left(12));
            iconId = QStringLiteral("symbol");
            break;
        case CanvasKind::Mark:
            // §10.40：标识对象显示符号名（导入的原版 JSON 存的是 Title）。
            label = QStringLiteral("标识：%1").arg(item.markPath.name.left(12));
            iconId = QStringLiteral("symbol");
            break;
        case CanvasKind::Raw:
            // §10.42：三类原版专有对象按 Title 区分（剪切框/电力电信标识/符号）。
            label = QStringLiteral("%1").arg(
                item.text.isEmpty() ? QStringLiteral("符号") : item.text);
            if (item.rawJson.contains(QStringLiteral("CharStr")))
                label += QStringLiteral(":%1").arg(
                    item.rawJson.value(QStringLiteral("CharStr")).toString());
            iconId = QStringLiteral("symbol");
            break;
        }
        auto *node = new QTreeWidgetItem(root);
        if (!item.dataColumn.isEmpty())
            label += QStringLiteral("  ⇐ %1").arg(item.dataColumn);
        // §10.41：变量绑定在树里标注（⇐ 变量 n = ZPL 协议模板 ^FN 引用的名字）。
        if (!item.varElement.isEmpty())
            label += QStringLiteral("  ⇐ 变量 %1").arg(item.varElement);
        node->setText(0, label);
        node->setIcon(0, Theme::objectIcon(iconId, Theme::iconStroke(), 16));
        node->setData(0, Qt::UserRole, i);
        QFont f = node->font(0);
        f.setBold(i == canvas_->selectedText());
        node->setFont(0, f);
        if (i == canvas_->selectedText())
            objectTree_->setCurrentItem(node);
    }
}

void MainWindow::buildStatusBar()
{
    // 截图状态栏高 35 px。
    statusBar()->setFixedHeight(35);
    statusBar()->setSizeGripEnabled(false);

    auto *swatch = new QFrame(this);
    swatch->setFixedSize(12, 12);
    swatch->setStyleSheet(QStringLiteral("background:#ffffff; border:1px solid #8d939a;"));
    statusBar()->addWidget(swatch);

    statusLabel_ = new QLabel(this);
    statusLabel_->setFont(uiFont(11));
    statusBar()->addWidget(statusLabel_, 1);

    auto *zoomTitle = new QLabel(QStringLiteral("缩放"), this);
    zoomTitle->setFont(uiFont(11));
    statusBar()->addPermanentWidget(zoomTitle);

    zoomCombo_ = new QComboBox(this);
    zoomCombo_->setFont(uiFont(11));
    const QStringList zooms = {QStringLiteral("50%"), QStringLiteral("75%"),
                               QStringLiteral("100%"), QStringLiteral("150%"),
                               QStringLiteral("200%"), QStringLiteral("适应窗口")};
    zoomCombo_->addItems(zooms);
    zoomCombo_->setCurrentIndex(2);
    zoomCombo_->setFixedWidth(92);
    // 滑轨/菜单/滚轮会把缩放设到列表外的值（如 130%）：非可编辑下拉的
    // setEditText 无效，只会回退到选中项——「拖滑轨永远显示 100%」的 bug
    // 就是这么来的。设为可编辑：任意值如实回显，用户也能直接敲数字回车缩放。
    zoomCombo_->setEditable(true);
    zoomCombo_->setInsertPolicy(QComboBox::NoInsert); // 临时值别塞进下拉列表
    if (auto *zoomEdit = zoomCombo_->lineEdit()) {
        zoomEdit->setValidator(new QIntValidator(10, 800, zoomEdit)); // 同画布钳制
        // 手输回车/失焦：解析文本 → setZoom；解析不了回显画布当前值。
        connect(zoomEdit, &QLineEdit::editingFinished, this, [this, zoomEdit] {
            QString text = zoomEdit->text().trimmed();
            if (text.endsWith(QLatin1Char('%')))
                text.chop(1);
            bool ok = false;
            const int value = text.toInt(&ok);
            if (ok && value >= 10 && value <= 800)
                setZoom(value);
            else
                setZoom(canvas_ ? canvas_->zoomPercent() : 100);
        });
    }
    statusBar()->addPermanentWidget(zoomCombo_);

    zoomSlider_ = new QSlider(Qt::Horizontal, this);
    zoomSlider_->setRange(25, 400);
    zoomSlider_->setValue(100);
    zoomSlider_->setFixedWidth(130);
    statusBar()->addPermanentWidget(zoomSlider_);

    connect(zoomCombo_, &QComboBox::currentIndexChanged, this, [this](int index) {
        const QString text = zoomCombo_->itemText(index);
        if (text.endsWith(QLatin1Char('%')))
            setZoom(text.left(text.size() - 1).toInt());
        else
            setZoom(100);
    });
    connect(zoomSlider_, &QSlider::valueChanged, this, [this](int value) {
        setZoom(value);
    });
}

void MainWindow::handleRibbonCommand(const QString &id)
{
    if (id == QLatin1String("print.open")) {
        openPrintSettings();
        return;
    }
    if (id == QLatin1String("material.size")) {
        newLabel();
        return;
    }
    if (id == QLatin1String("material.landscape") || id == QLatin1String("material.portrait")) {
        setPaperOrientation(id == QLatin1String("material.landscape"));
        return;
    }

    // 剪切框五工具（2026-12-09，PaintToolbarGroupShearBox 五钮 → ActiveTool 还原）：
    // 按下拖动松手成 DrawShearBox（shearBoxKind 0..4），画完回指针工具。
    if (id == QLatin1String("shear.rect") || id == QLatin1String("shear.roundrect") ||
        id == QLatin1String("shear.ellipse") || id == QLatin1String("shear.triangle") ||
        id == QLatin1String("shear.fillpie")) {
        if (!canvas_)
            return;
        LabelCanvas::Tool tool = LabelCanvas::Tool::ShearRect;
        if (id == QLatin1String("shear.roundrect"))
            tool = LabelCanvas::Tool::ShearRoundRect;
        else if (id == QLatin1String("shear.ellipse"))
            tool = LabelCanvas::Tool::ShearEllipse;
        else if (id == QLatin1String("shear.triangle"))
            tool = LabelCanvas::Tool::ShearTriangle;
        else if (id == QLatin1String("shear.fillpie"))
            tool = LabelCanvas::Tool::ShearFillPie;
        canvas_->setTool(tool);
        status(QStringLiteral("在页面上拖动画剪切框（路径数据未取证，落占位框）"), 3500);
        return;
    }

    // 文本格式：直接作用于画布上选中的文本框。
    if (id == QLatin1String("text.bold") || id == QLatin1String("text.italic") ||
        id == QLatin1String("text.underline")) {
        if (!canvas_ || canvas_->selectedText() < 0) {
            syncTextFormatButtons();
            status(QStringLiteral("先在画布上选中一个文本框"), 3000);
            return;
        }
        if (id == QLatin1String("text.bold"))
            canvas_->setSelectedBold(!canvas_->selectedBold());
        else if (id == QLatin1String("text.italic"))
            canvas_->setSelectedItalic(!canvas_->selectedItalic());
        else
            canvas_->setSelectedUnderline(!canvas_->selectedUnderline());
        syncTextFormatButtons();
        status(QStringLiteral("已更新文本格式"), 2000);
        return;
    }
    // 字号/字族已是文本组里的真控件（B1，§10.43），ribbon 不再有
    // text.font / text.size 按钮，命令到不了这里。字效（§10.45）是
    // InstantPopup 菜单钮，点菜单项直接应用，也不走命令流。

    // 对齐：把选中对象按页面边界贴左/居中/贴右/上下居中。画布是单选，
    // 所以没有「相对选区」的含义；居中按文字墨迹算，字才会真的落在中心。
    if (id == QLatin1String("align.left") || id == QLatin1String("align.center") ||
        id == QLatin1String("align.right") || id == QLatin1String("align.vcenter")) {
        if (!canvas_ || canvas_->selectedText() < 0) {
            status(QStringLiteral("先在画布上选中一个对象"), 3000);
            return;
        }
        const bool grouped = canvas_->selectionCount() > 1;
        if (id == QLatin1String("align.left"))
            canvas_->alignSelected(Qt::AlignLeft);
        else if (id == QLatin1String("align.center"))
            canvas_->alignSelected(Qt::AlignHCenter);
        else if (id == QLatin1String("align.vcenter"))
            canvas_->alignSelected(Qt::AlignVCenter);
        else
            canvas_->alignSelected(Qt::AlignRight);
        status(grouped ? QStringLiteral("已相对选区对齐")
                       : QStringLiteral("已按可打印区对齐（居中按文字墨迹，不是文本框）"),
               2000);
        return;
    }
    // 表格组：插行/插列接到表格对象上；合并/拆分作用在单元选区上（§10.42）。
    if (id == QLatin1String("layout.table")) {
        if (!canvas_)
            return;
        const QRectF area = canvas_->printableRectMm();
        canvas_->addTable(QRectF(area.left() + 2.0, area.top() + 2.0,
                                 qMin(30.0, area.width() - 4.0), qMin(15.0, area.height() - 4.0)),
                          3, 4);
        syncTextFormatButtons();
        status(QStringLiteral("已插入 3×4 表格：双击单元输入文字"), 3000);
        return;
    }
    if (id == QLatin1String("table.row") || id == QLatin1String("table.col")) {
        if (!canvas_)
            return;
        const bool row = id == QLatin1String("table.row");
        const bool done = row ? canvas_->tableInsertRow(true) : canvas_->tableInsertColumn(true);
        status(done ? QStringLiteral("已在表格%s插入一%s")
                          .arg(row ? QStringLiteral("上方") : QStringLiteral("左侧"),
                               row ? QStringLiteral("行") : QStringLiteral("列"))
                    : QStringLiteral("先在画布上选中一个表格对象"),
               2500);
        return;
    }
    // §10.42 合并/拆分单元格（功能区「表格」组的两枚按钮，ribbon.cpp 已有）：
    // 动作落在画布的单元选区上（Ctrl+按下拖动 / Shift+点击，Esc 清除）。
    if (id == QLatin1String("table.merge") || id == QLatin1String("table.split")) {
        if (!canvas_)
            return;
        const bool merge = id == QLatin1String("table.merge");
        const bool done = merge ? canvas_->tableMergeSelection()
                                : canvas_->tableSplitSelection();
        if (done)
            status(merge ? QStringLiteral("已合并所选单元（同选区再点「拆分」还原）")
                         : QStringLiteral("已拆分所选合并区"),
                   2500);
        else
            status(QStringLiteral("先选中表格，再 Ctrl+按下拖动（或 Shift+点击）选单元"), 3500);
        return;
    }

    if (id == QLatin1String("align.flip")) {
        // B4 实证（§10.44）：原版「翻转」= 水平镜像，再按一次取消。垂直翻转
        // 只保留在命令条「镜像」▾ 变体菜单里（未取证项，文档已注明）。
        if (!canvas_ || canvas_->selectedText() < 0) {
            status(QStringLiteral("先在画布上选中一个对象"), 3000);
            return;
        }
        canvas_->toggleSelectedMirror(true);
        status(canvas_->selectedMirrorH() ? QStringLiteral("已翻转（水平镜像）")
                                          : QStringLiteral("已取消翻转"),
               2000);
        return;
    }

    // 插入日期时间（B3）：与「插入」菜单同一条路——弹「日期和时间」对话框。
    if (id == QLatin1String("layout.datetime")) {
        insertDateTimeObject();
        return;
    }

    // 插入条码：按原版「条码」对话框（§10.36 截图）：输入页 = 内容 / 码制列表 /
    // 预览 / 序号。内容为空按原版预览的样例行为不插入（原版点确定会怎样未取证）。
    if (id == QLatin1String("layout.barcode")) {
        if (!canvas_)
            return;
        BarcodeDialog dialog(this);
        if (dialog.exec() != QDialog::Accepted)
            return;
        const int format = dialog.zxingFormat();
        const QString data = dialog.content();
        if (data.isEmpty()) {
            status(QStringLiteral("条码内容为空，未插入"), 4000);
            return;
        }
        QString why;
        if (!barcodeDataValid(data, format, &why)) {
            QMessageBox::warning(this, QStringLiteral("条码"), why);
            return;
        }
        const QString typeName = [&] {
            for (const BarcodeTypeInfo &type : barcodeTypeCatalog()) {
                if (type.zxing == format)
                    return QLatin1String(type.name);
            }
            return QLatin1String("CODE128");
        }();
        // 位置/尺寸/设置页字段都按对话框（§10.37；默认 12.5,12.5,25,13 = 反编译
        // ctor bounds (100,100,200,?)px@8dpi 与截图）。
        BarcodeStyle style;
        style.rotationDeg = dialog.rotationDeg();
        style.pureBarcode = dialog.pureBarcode();
        style.excursionMm = dialog.excursionMm();
        style.align = dialog.align();
        style.charSize = dialog.charSize();
        style.showStartEndChars = dialog.showStartEndChars();
        const QPointF pos = dialog.positionMm();
        const QSizeF size = dialog.sizeMm();
        canvas_->addBarcode(QRectF(pos, size), data, format, style);
        status(QStringLiteral("已插入 %1 条码：%2").arg(typeName, data), 3000);
        return;
    }

    // 插入图片：选文件后按位图比例放进页面。
    if (id == QLatin1String("layout.image")) {
        if (!canvas_)
            return;
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("插入图片"), QString(),
            QStringLiteral("图片 (*.png *.jpg *.jpeg *.bmp);;所有文件 (*)"));
        if (path.isEmpty())
            return;
        QImage image(path);
        if (image.isNull()) {
            QMessageBox::warning(this, QStringLiteral("插入图片"),
                                 QStringLiteral("无法读取：%1").arg(path));
            return;
        }
        canvas_->addImage(QRectF(2.0, 1.5, 16.0, 8.0), image);
        status(QStringLiteral("已插入图片：%1").arg(QFileInfo(path).fileName()), 3000);
        return;
    }

    status(QStringLiteral("命令 %1：待对象模型实现").arg(id), 3000);
}

void MainWindow::applyPaperIndex(int index)
{
    if (index >= 0 && index < presets_.size())
        paperIndex_ = index;
    const PaperPreset &paper = currentPaper();
    pageWidthMm_ = paper.tapeWidthMm;
    pageHeightMm_ = paper.tapeLengthMm;
    if (canvas_) {
        canvas_->setPaper(paper.label(), paper.tapeWidthMm, paper.tapeLengthMm);
        canvas_->setPaperStyle(paperMatColor(paper), !paper.backgroundImg.isEmpty());
        // 介质目录里的普通预设有自己的 backgroundImg，不带旗形折线。
        canvas_->setFoldLine(-1.0);
    }
    if (sizeLabel_) {
        sizeLabel_->setText(QStringLiteral("宽度 %1 mm × 长度 %2 mm\nPaperType %3")
                                .arg(paper.tapeWidthMm, 0, 'g', 5)
                                .arg(paper.tapeLengthMm, 0, 'g', 5)
                                .arg(paper.paperType));
    }
    if (statusLabel_ && !presets_.isEmpty())
        status(QStringLiteral("当前介质：%1").arg(paper.label()), 3000);
    syncOrientationButtons();
}

// 方向两枚按钮的按下态。介质预设里 tapeWidthMm = 头轴（带宽）、tapeLengthMm = 走纸
//（标签长），所以「纵向」= 页宽是带宽，「横向」= 页宽是标签长（50×30 这种带宽大于
// 标签长的介质，纵向页本身就是宽 50×高 30，看起来是宽的——方向只相对纸带走）。
void MainWindow::syncOrientationButtons()
{
    if (!ribbon_)
        return;
    const PaperPreset &media = currentPaper();
    bool portrait = false;
    bool landscape = false;
    if (media.tapeWidthMm > 0.1 && media.tapeLengthMm > 0.1
        && pageWidthMm_ > 0.1 && pageHeightMm_ > 0.1
        && qAbs(media.tapeWidthMm - media.tapeLengthMm) > 0.5) {
        portrait = qAbs(pageWidthMm_ - media.tapeWidthMm) < 0.5
                   && qAbs(pageHeightMm_ - media.tapeLengthMm) < 0.5;
        landscape = qAbs(pageWidthMm_ - media.tapeLengthMm) < 0.5
                    && qAbs(pageHeightMm_ - media.tapeWidthMm) < 0.5;
    }
    ribbon_->setChecked(QStringLiteral("material.portrait"), portrait);
    ribbon_->setChecked(QStringLiteral("material.landscape"), landscape);
}

// 纸张方向切换。原版 IL（evidence/remaining-types-024.json，PaintToolbarGroupPage
// tsbVertical/tsbHorizontal_CheckedChanged 0x06000436/0x06000435）只做：
// 互斥 set_Checked → GeneralShape::set_Orientation → DrawArea::RefreshPageBackground
// → Invalidate，不动对象坐标；尺寸互换发生在 GetPaperWidth/GetPaperHeight
//（Orientation≠0 时宽高互换）。这里直接互换页宽高，再让画布只改尺寸。
void MainWindow::setPaperOrientation(bool landscape)
{
    if (pageWidthMm_ <= 0.1 || pageHeightMm_ <= 0.1) {
        status(QStringLiteral("没有可切换的页面"), 3000);
        return;
    }
    // 当前是哪一态：先按介质推（见 syncOrientationButtons）；目录里没有的页
    //（不浪费版 78×25）退化为「宽>高 = 横」。
    bool isLandscape = pageWidthMm_ > pageHeightMm_ + 0.05;
    const PaperPreset &media = currentPaper();
    if (media.tapeWidthMm > 0.1 && media.tapeLengthMm > 0.1
        && qAbs(media.tapeWidthMm - media.tapeLengthMm) > 0.5) {
        if (qAbs(pageWidthMm_ - media.tapeLengthMm) < 0.5
            && qAbs(pageHeightMm_ - media.tapeWidthMm) < 0.5)
            isLandscape = true;
        else if (qAbs(pageWidthMm_ - media.tapeWidthMm) < 0.5
                 && qAbs(pageHeightMm_ - media.tapeLengthMm) < 0.5)
            isLandscape = false;
    }
    if (isLandscape == landscape) {
        status(landscape ? QStringLiteral("页面已是横向") : QStringLiteral("页面已是纵向"), 2000);
        return;
    }
    std::swap(pageWidthMm_, pageHeightMm_);
    if (canvas_)
        canvas_->setPaperSize(pageWidthMm_, pageHeightMm_);
    syncOrientationButtons();
    status(QStringLiteral("已切换为%1（%2 × %3 mm，对象位置不动）")
               .arg(landscape ? QStringLiteral("横向") : QStringLiteral("纵向"))
               .arg(pageWidthMm_, 0, 'g', 5)
               .arg(pageHeightMm_, 0, 'g', 5),
           3000);
}

void MainWindow::setZoom(int percent)
{
    if (canvas_) {
        canvas_->setZoomPercent(percent);
        percent = canvas_->zoomPercent();
    }
    if (zoomSlider_) {
        zoomSlider_->blockSignals(true);
        zoomSlider_->setValue(percent);
        zoomSlider_->blockSignals(false);
    }
    if (zoomCombo_) {
        // 可编辑下拉：直接改显示文本（setEditText 不触发 currentIndexChanged，
        // blockSignals 只是防御）；列表选中态不再重要，显示值才是真相。
        zoomCombo_->blockSignals(true);
        zoomCombo_->setEditText(QStringLiteral("%1%").arg(percent));
        zoomCombo_->blockSignals(false);
    }
}

// 视图·工具栏面板显隐：启动时按 QSettings 应用一次（菜单项在 buildMenus 里建，
// 那时功能区还没建 → 面板显隐在这里落到 ribbon_）。默认 true（PropertyPalette
// Settings ctor 各 Visible 位默认 1）；剪切框原型无面板不消费，自定义是弹窗。
void MainWindow::applyToolbarPanelSettings()
{
    if (!ribbon_)
        return;
    QSettings settings(QStringLiteral("DNP"), QStringLiteral("supvan"));
    const struct {
        const char *group;
        const char *key;
    } panels[] = {
        {"材料", "view/toolbar.material"},
        {"文本", "view/toolbar.text"},
        {"布局", "view/toolbar.layout"},
        {"表格", "view/toolbar.table"},
        // 剪切框组（2026-12-09，ppTsmShearBox_Click 的 PpShearBoxVisible 同位）。
        {"剪切框", "view/toolbar.shearbox"},
    };
    for (const auto &panel : panels) {
        if (QWidget *group = ribbon_->groupWidget(QString::fromUtf8(panel.group)))
            group->setVisible(settings.value(QLatin1String(panel.key), true).toBool());
    }
}

// 表格属性（tsbpropery_Click → ShowDrawTableProperty，IL 实证）：无选中提示；
// 取第一个选中对象，是表格才弹窗（多选时首对象是表格也会弹——同原版口径）。
void MainWindow::openTableProperty()
{
    if (!canvas_)
        return;
    const QVector<int> selection = canvas_->selectedIndices();
    if (selection.isEmpty()) {
        status(QStringLiteral("表格属性：先选中一个表格"), 3000);
        return;
    }
    const int index = selection.first();
    const QVector<CanvasItem> items = canvas_->texts();
    if (index < 0 || index >= items.size())
        return;
    if (items.at(index).kind != CanvasKind::Table) {
        status(QStringLiteral("表格属性：选中的对象不是表格"), 3000);
        return;
    }
    CanvasItem item = items.at(index);
    TablePropertyDialog dialog(item, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    dialog.applyTo(&item);
    canvas_->patchItem(index, item);
    status(QStringLiteral("已更新表格属性"), 2500);
}

// ── 「设置(&M)...」（tsmPageSettings_Click → PageSettingsForm，2026-12-05）──
// 原版 FormClosed（OK）写回序的原型子集：Orientation ← 方向钮 → 页边距四值 →
// HSpace/VCount/VSpace/HCount → 页长 PageLength（连续纸才可改；T50 系除当前页外
// 全部页一并写——原型口径：页长是「纸」属性，多页共用一份页尺寸）→ IsAutoSize。
// 与原版的差异（状态档已注明）：
//   - 目录里没有的页尺寸不强行套预设：对话框选定预设后按它的宽高重开页面；
//   - 拼接四值只落字段随 .sef ModelJson 往返，画布多联绘制不接；
//   - 「读取(&R)」无设备层恒禁用；RFID 数据下发不接。
void MainWindow::openPageSettings()
{
    // 原版 tsmPageSettings_Click 第一步：无文档早退。
    if (!canvas_)
        return;
    // 当前介质预设（目录里没有的页尺寸 → fallback 副本，对话框按页尺寸推初值）。
    PaperPreset preset = currentPaper();
    preset.tapeWidthMm = pageWidthMm_;
    preset.tapeLengthMm = pageHeightMm_;
    PageSettingsDialog dialog(presets_, preset, pageWidthMm_, pageHeightMm_, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const PaperPreset chosen = dialog.values();
    const int presetIndex = dialog.presetIndex();
    if (presetIndex >= 0 && presetIndex < presets_.size())
        presets_[presetIndex] = chosen; // 写回目录副本（padding/方向/拼接）

    // 页长/自动：连续纸类才可改（对话框里已按名单启停；模切纸页长 = 走纸向
    // 尺寸本身）。写回页尺寸与输出介质（outputPaper 从 currentPaper 派生，
    // 所以 presets_ 写回 + setPaper 重放要一起做，两条路径都拿到同一份数值）。
    const double newLength = dialog.pageLengthMm();

    // 选中了目录里的预设 → 按它的宽高换纸（applyPaperIndex 同款重放，含纸面
    // 样式/状态栏）；再单独把页长与 padding 覆盖值落画布。
    if (presetIndex >= 0 && presetIndex < presets_.size()) {
        paperIndex_ = presetIndex;
        if (paperCombo_) {
            paperCombo_->blockSignals(true);
            paperCombo_->setCurrentIndex(presetIndex);
            paperCombo_->blockSignals(false);
        }
        applyPaperIndex(presetIndex);
        // applyPaperIndex 把页尺寸重置为预设两维；方向钮若选了横向 → 互换。
        if (chosen.orientation == 1) // 反编译 Orientation.Horizontal = 1
            std::swap(pageWidthMm_, pageHeightMm_);
        canvas_->setPaperSize(pageWidthMm_, pageHeightMm_);
    } else {
        // 目录没有的页尺寸：只落 padding/方向，尺寸不动（方向换了就互换）。
        if (chosen.orientation == 1 && currentPaper().orientation != 1)
            std::swap(pageWidthMm_, pageHeightMm_);
        canvas_->setPaperSize(pageWidthMm_, pageHeightMm_);
    }
    canvas_->setPaperPaddingOverride(chosen.padding);

    // 页长：连续纸（对话框 lengthSpin 可用那条路径）才把页高改成新长度。
    if (newLength > 0.1 && paperTypeIsContinuousForSettings(chosen.paperType)) {
        pageHeightMm_ = newLength;
        canvas_->setPaperSize(pageWidthMm_, pageHeightMm_);
    }
    syncOrientationButtons();
    status(QStringLiteral("页面设置已更新（%1 × %2 mm，边距 %3 mm）")
               .arg(pageWidthMm_, 0, 'g', 5)
               .arg(pageHeightMm_, 0, 'g', 5)
               .arg(chosen.padding.top, 0, 'g', 3),
           4000);
}

// 连续纸名单（openPageSettings 用）：与对话框同一份判断的宿主侧复制。
// 原型不引第二个头文件，直接按 PaperType 数值表（反编译 PaperType 枚举）。
bool MainWindow::paperTypeIsContinuousForSettings(int paperType)
{
    switch (paperType) {
    case 0: case 21: case 7: case 6: case 9: case 10: case 11: case 8: case 15:
        return true;
    default:
        return false;
    }
}

QVector<LabelText> MainWindow::canvasTexts() const
{
    if (!canvas_)
        return QVector<LabelText>();
    // §10.40：序号对象按画布当前的行偏移渲染（画布常态 0，Excel 逐行打印/导出
    // 预览期间 = 行号，见 printExcelRows / dumpExcelPrintPreview）。
    return textsFromCanvas(canvas_->texts(), canvas_->serialRowOffset());
}

// 把画布对象拆成导出用的三份：文本 / 条码 / 图片。
// 「导出 PDF」和「Ctrl+P 系统打印」都走这里——字体设置与命令生成放置在同一组毫米盒里。
// 任意一组对象 → 三份（多页导出/逐页打印共用，2026-12-04 从 labelParts 提炼）。
static void labelPartsFromItems(const QVector<CanvasItem> &items, int serialRowOffset,
                                QVector<LabelText> *texts, QVector<LabelText> *barcodes,
                                QVector<PdfImage> *images)
{
    texts->clear();
    barcodes->clear();
    images->clear();
    for (const CanvasItem &item : items) {
        if (item.kind == CanvasKind::Image) {
            PdfImage img;
            img.xMm = item.boxMm.left();
            img.yMm = item.boxMm.top();
            img.widthMm = item.boxMm.width();
            img.heightMm = item.boxMm.height();
            img.image = item.image;
            images->push_back(img);
            continue;
        }
        // §10.40：行偏移随调用方走（Excel 逐行打印时由 printExcelRows 前置）。
        const QVector<LabelText> converted = textsFromCanvas({item}, serialRowOffset);
        if (converted.isEmpty())
            continue;
        if (converted.first().kind == LabelKind::Barcode)
            barcodes->push_back(converted.first());
        else
            texts->push_back(converted.first());
    }
}

void MainWindow::labelParts(QVector<LabelText> *texts, QVector<LabelText> *barcodes,
                            QVector<PdfImage> *images) const
{
    texts->clear();
    barcodes->clear();
    images->clear();
    if (!canvas_)
        return;
    labelPartsFromItems(canvas_->texts(), canvas_->serialRowOffset(), texts, barcodes, images);
}

// PDF 用：文本/条码走 LabelText，图片单独走 PdfImage。
void MainWindow::exportPdf()
{
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出 PDF"),
                                                      QStringLiteral("label.pdf"),
                                                      QStringLiteral("PDF 文件 (*.pdf)"));
    if (path.isEmpty())
        return;
    QString error;
    if (!exportPdfTo(path, &error)) {
        QMessageBox::critical(this, QStringLiteral("导出失败"), error);
        return;
    }
    status(QStringLiteral("已导出：%1").arg(path), 5000);
}

// —— 多页模型实现（2026-12-04）——
// IL 证据（_pagevo_il / _page_il1-4）：
//   PageVO::.ctor 0x060003f9@51：Pages 名 = "布局页" + counter（无空格）。
//   AddNewPageVO 0x060003e6：counter+1 → PageOrderCounter → new PageVO(counter) → Pages.Add。
//   CreateNewSubPage 0x06000129：set_ModifyFlag(1) → AddNewPageVO → AddSubPage →
//     tabSubPages.Focus → set_SelectedTab。
//   DeleteCurrentSubPage：删 VO → DrawArea.SetItems(null) → 删页签 → 删空自动 CreateNewSubPage。
//   DeleteAfterSubPages 0x06000136：删当前页及其之后全部。
// 原型页名口径：初始页「布局页1」，后续页 counter 从 2 递增（与 AddNewPageVO 的 counter+1 一致）。

QString MainWindow::pageName(int index) const
{
    if (index < 0 || index >= pages_.size())
        return QString();
    return pages_.at(index).name;
}

// 新建/换纸 = 新工程：回到单页「布局页1」。
void MainWindow::resetPages()
{
    pages_.clear();
    PageSnapshot first;
    first.name = QStringLiteral("布局页1");
    if (canvas_)
        first.items = canvas_->texts();
    pages_.push_back(first);
    openedPageIndex_ = 0;
    pageOrderCounter_ = 1;
    rebuildPageTabs();
}

void MainWindow::storeCurrentPage()
{
    if (!canvas_ || openedPageIndex_ < 0 || openedPageIndex_ >= pages_.size())
        return;
    pages_[openedPageIndex_].items = canvas_->texts();
}

void MainWindow::rebuildPageTabs()
{
    if (!pageTabBar_)
        return;
    const QSignalBlocker block(pageTabBar_);
    while (pageTabBar_->count() > 0)
        pageTabBar_->removeTab(0);
    for (int i = 0; i < pages_.size(); ++i)
        pageTabBar_->addTab(pages_.at(i).name);
    if (openedPageIndex_ >= 0 && openedPageIndex_ < pages_.size())
        pageTabBar_->setCurrentIndex(openedPageIndex_);
    // 原版无 set_Visible(false)：单页也显示页签条（资源实证）。
    pageTabBar_->setVisible(true);
}

// 切页：存当前页 → 目标页 setItems → 清空撤销/重做（原型单画布口径，文档已注明）。
void MainWindow::switchToPage(int index)
{
    if (!canvas_ || index < 0 || index >= pages_.size() || index == openedPageIndex_)
        return;
    storeCurrentPage();
    openedPageIndex_ = index;
    canvas_->setItems(pages_.at(index).items);
    canvas_->clearHistory();
    syncTextFormatButtons();
    syncCommandBarTools();
    status(QStringLiteral("切换到「%1」（%2/%3）")
               .arg(pages_.at(index).name)
               .arg(index + 1)
               .arg(pages_.size()),
           3000);
}

// 新建页·单页 = CreateNewSubPage：counter+1 → 建 VO（插当前页后）→ 选中；
// 选中与 Focus 在此一并完成（原版 Pages.Count==1 时的补发初始化原型省略）。
void MainWindow::createNewSubPage()
{
    if (!canvas_)
        return;
    storeCurrentPage();
    ++pageOrderCounter_;
    PageSnapshot page;
    page.name = QStringLiteral("布局页%1").arg(pageOrderCounter_);
    const int insertAt = qBound(0, openedPageIndex_ + 1, int(pages_.size()));
    pages_.insert(insertAt, page);
    openedPageIndex_ = insertAt;
    canvas_->setItems(QVector<CanvasItem>());
    canvas_->clearHistory();
    rebuildPageTabs();
    syncTextFormatButtons();
    status(QStringLiteral("已新建「%1」（%2/%3）")
               .arg(page.name)
               .arg(insertAt + 1)
               .arg(pages_.size()),
           3000);
}

// 删除收尾：删空自动新建一页（= DeleteCurrentSubPage 的补页）；选中夹到末尾。
void MainWindow::afterPagesRemoved()
{
    if (!canvas_)
        return;
    if (pages_.isEmpty()) {
        ++pageOrderCounter_;
        PageSnapshot page;
        page.name = QStringLiteral("布局页%1").arg(pageOrderCounter_);
        pages_.push_back(page);
        openedPageIndex_ = 0;
    } else if (openedPageIndex_ >= pages_.size()) {
        openedPageIndex_ = int(pages_.size()) - 1; // 自定口径：夹到末尾页
    }
    canvas_->setItems(pages_.at(openedPageIndex_).items);
    canvas_->clearHistory();
    rebuildPageTabs();
    syncTextFormatButtons();
}

// 新建页·多页：「新建多页」对话框（rea 实测：标题「新建多页」，label「页数：」
// (34,28)，nud (103,24) 90×23 Minimum=1 Value=2，确定 (103,66) 68×24，
// 取消 (183,66)，ClientSize 260×99，FixedDialog + CenterScreen + ShowInTaskbar=false）。
// 确定后循环 N 次单页（= 原版按页数逐个 AddNewPageVO）。
void MainWindow::createNewMultiPage()
{
    if (!canvas_)
        return;
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("新建多页"));
    dialog.setWindowFlags((dialog.windowFlags() | Qt::MSWindowsFixedSizeDialogHint)
                          & ~Qt::WindowContextHelpButtonHint);
    dialog.setModal(true);
    dialog.resize(260, 99);
    auto *label = new QLabel(QStringLiteral("页数："), &dialog);
    label->setGeometry(34, 28, 60, 20);
    auto *spin = new QSpinBox(&dialog);
    spin->setGeometry(103, 24, 90, 23);
    spin->setRange(1, 999);
    spin->setValue(2);
    auto *okButton = new QPushButton(QStringLiteral("确定"), &dialog);
    okButton->setGeometry(103, 66, 68, 24);
    okButton->setDefault(true);
    auto *cancelButton = new QPushButton(QStringLiteral("取消"), &dialog);
    cancelButton->setGeometry(183, 66, 68, 24);
    connect(okButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const int count = qMax(1, spin->value());
    for (int i = 0; i < count; ++i)
        createNewSubPage();
}

// 删除页确认框（原版 Delete*_Click 里的警示框；文案为 rea 实证原文）。
// selfTest 下不弹框直接确认（无头环境没有可点的人）。
bool MainWindow::confirmPageDelete()
{
    if (selfTestMode_)
        return true;
    return QMessageBox::question(this, QStringLiteral("警告"),
                                 QStringLiteral("删除标签页无法恢复，确定要删除吗"),
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No) ==
           QMessageBox::Yes;
}

// 页签右键菜单（pagesMenu）：项名与可见性照 PaintDocument.resources；
// 添加新页 = tsmPagesAdd_Click → CreateNewSubPage；删除两项的确认框与布局菜单共用。
QMenu *MainWindow::buildPagesMenu()
{
    auto *menu = new QMenu(this);
    QAction *addPage = menu->addAction(QStringLiteral("添加新页(&A)"));
    connect(addPage, &QAction::triggered, this, [this] { createNewSubPage(); });
    menu->addSeparator(); // toolStripSeparator6
    QAction *delPage = menu->addAction(QStringLiteral("删除页(&D)"));
    connect(delPage, &QAction::triggered, this, [this] { deleteCurrentSubPage(); });
    QAction *delAfter = menu->addAction(QStringLiteral("删除后续页(&F)"));
    connect(delAfter, &QAction::triggered, this, [this] { deleteAfterSubPages(); });
    // IL 0x0600012c：两项删除都是 Pages.Count > 1 才可用。
    delPage->setEnabled(pages_.size() > 1);
    delAfter->setEnabled(pages_.size() > 1);
    return menu;
}

void MainWindow::showPagesMenu(const QPoint &pos)
{
    if (!pageTabBar_)
        return;
    // IL：右键先 GetTabRect 命中 → set_SelectedIndex（右键点哪页就切到哪页）。
    const int tab = pageTabBar_->tabAt(pos);
    if (tab >= 0 && tab < pages_.size())
        pageTabBar_->setCurrentIndex(tab);
    QMenu *menu = buildPagesMenu();
    // IL：PointToScreen(Location).Offset(0, -pagesMenu.Height) —— 菜单向上弹出。
    const QPoint global = pageTabBar_->mapToGlobal(pos) -
                          QPoint(0, menu->sizeHint().height());
    menu->exec(global);
    delete menu;
}

void MainWindow::deleteCurrentSubPage()
{
    if (!canvas_)
        return;
    if (!confirmPageDelete())
        return;
    pages_.removeAt(openedPageIndex_);
    afterPagesRemoved();
    status(QStringLiteral("已删除当前页，剩 %1 页").arg(pages_.size()), 3000);
}

// 删后续页 = DeleteAfterSubPages（IL 0x06000136）：删当前页及其之后全部。
// 没有「之后没页就不删」的前置——当前是最后一页时也删当前页（删空自动补页），
// 与右键菜单两项删除都只看 Pages.Count>1 的口径一致（IL 0x0600012c）。
void MainWindow::deleteAfterSubPages()
{
    if (!canvas_)
        return;
    if (!confirmPageDelete())
        return;
    const int removed = int(pages_.size()) - openedPageIndex_;
    while (pages_.size() > openedPageIndex_)
        pages_.removeLast();
    afterPagesRemoved();
    status(QStringLiteral("已删除当前页及之后 %1 页，剩 %2 页").arg(removed).arg(pages_.size()), 3000);
}

// 复制到（tsmCopyToOtherPages / tsmCopyToFllowPages，IL 实证）：选区对象原样追加到
// 每张目标页的 Items；其他页 = 除当前页全部、后续页 = index > 当前页；批量多目标、
// 无选页对话框。选区空直接返回。AutoSizeFlag → PageLength 同步原版有、原型未接（注明）。
void MainWindow::copySelectionToPages(bool followOnly)
{
    if (!canvas_)
        return;
    storeCurrentPage();
    const QVector<int> picked = canvas_->selectedIndices();
    if (picked.isEmpty()) {
        status(QStringLiteral("先在画布上选中一个对象"), 3000);
        return;
    }
    QVector<CanvasItem> copied;
    for (int index : picked) {
        if (index >= 0 && index < canvas_->texts().size())
            copied.push_back(canvas_->texts().at(index));
    }
    int targets = 0;
    int objects = 0;
    for (int i = 0; i < pages_.size(); ++i) {
        if (i == openedPageIndex_)
            continue;
        if (followOnly && i < openedPageIndex_)
            continue;
        for (const CanvasItem &item : copied)
            pages_[i].items.push_back(item);
        objects += copied.size();
        ++targets;
    }
    if (targets == 0) {
        status(followOnly ? QStringLiteral("当前页之后没有页")
                          : QStringLiteral("没有其他页"),
               3000);
        return;
    }
    status(QStringLiteral("已复制 %1 个对象到 %2 页（共 %3 个）")
               .arg(copied.size()).arg(targets).arg(objects),
           3000);
}

void MainWindow::copySelectionToOtherPages() { copySelectionToPages(false); }
void MainWindow::copySelectionToFollowPages() { copySelectionToPages(true); }

// 应用到（tsbApplyBack = 后续页 / tsbApplyOther = 其他页，IL 实证）：按索引逐对象配对，
// kind 相同才同步（文本族同步文字，其余同步 boxMm）。当前页空 / 无对象直接返回。
void MainWindow::applyCurrentPageToPages(bool followOnly)
{
    if (!canvas_)
        return;
    storeCurrentPage();
    const QVector<CanvasItem> &source = pages_.at(openedPageIndex_).items;
    if (source.isEmpty()) {
        status(QStringLiteral("当前页没有对象，无法应用"), 3000);
        return;
    }
    int targets = 0;
    int synced = 0;
    for (int i = 0; i < pages_.size(); ++i) {
        if (i == openedPageIndex_)
            continue;
        if (followOnly && i < openedPageIndex_)
            continue;
        ++targets;
        QVector<CanvasItem> &target = pages_[i].items;
        const int count = qMin(source.size(), target.size());
        for (int j = 0; j < count; ++j) {
            if (source.at(j).kind != target.at(j).kind)
                continue;
            const bool textFamily = source.at(j).kind == CanvasKind::Text ||
                                    source.at(j).kind == CanvasKind::DateTime ||
                                    source.at(j).kind == CanvasKind::Serial;
            if (textFamily)
                target[j].text = source.at(j).text;
            else
                target[j].boxMm = source.at(j).boxMm;
            ++synced;
        }
    }
    if (targets == 0) {
        status(followOnly ? QStringLiteral("当前页之后没有页")
                          : QStringLiteral("没有其他页"),
               3000);
        return;
    }
    status(QStringLiteral("已应用到 %1 页（同步 %2 个对象）").arg(targets).arg(synced), 3000);
}

void MainWindow::applyToOtherPages() { applyCurrentPageToPages(false); }
void MainWindow::applyToFollowPages() { applyCurrentPageToPages(true); }

bool MainWindow::exportPdfTo(const QString &path, QString *error, int rotationDeg)
{
    // 多页（2026-12-04）：逐页拆对象 → 多页 PDF（一页一张）。
    // 先把当前画布写回快照，保证导出内容就是用户刚编辑的。
    if (!canvas_)
        return exportPdfFromPaper(outputPaper(), {}, {}, {}, path, error, rotationDeg);
    storeCurrentPage();
    if (pages_.size() <= 1) {
        QVector<LabelText> texts;
        QVector<LabelText> barcodes;
        QVector<PdfImage> images;
        labelParts(&texts, &barcodes, &images);
        return exportPdfFromPaper(outputPaper(), texts, barcodes, images, path, error, rotationDeg);
    }
    QVector<PdfPageContent> pages;
    pages.reserve(pages_.size());
    for (const PageSnapshot &page : pages_) {
        PdfPageContent content;
        labelPartsFromItems(page.items, canvas_->serialRowOffset(),
                            &content.texts, &content.barcodes, &content.images);
        pages.push_back(content);
    }
    return exportPdfPagesFromPaper(outputPaper(), pages, path, error, rotationDeg);
}

void MainWindow::addDemoText(const QString &text)
{
    if (!canvas_)
        return;
    canvas_->addTextCentered(text);
    // 多行取证（--text-demo $'第一行\n第二行'）：按内容收放——框高按行数翻倍、宽度按最宽一行，
    // 与「打字后回车」看到的一样；单行保持原有的 20 mm 取证版面不动。
    if (text.contains(QLatin1Char('\n')))
        canvas_->fitSelectionToText(1);
}

void MainWindow::addDemoEmptyText()
{
    if (canvas_)
        canvas_->beginNewTextAtCenter();
}

void MainWindow::applyDemoFormat(const QString &style)
{
    if (!canvas_)
        return;
    canvas_->setSelectedBold(style.contains(QLatin1Char('b')));
    canvas_->setSelectedItalic(style.contains(QLatin1Char('i')));
    canvas_->setSelectedUnderline(style.contains(QLatin1Char('u')));
    // m = 翻转（水平镜像；B4 实证 = 原版「翻转」语义）。
    if (style.contains(QLatin1Char('m')))
        canvas_->toggleSelectedMirror(true);
    syncTextFormatButtons();
}

// 取证/截图用：给刚插入的文本框套字效（§10.45，--text-effect 数字或项名）。
void MainWindow::applyDemoEffect(int effect)
{
    if (!canvas_)
        return;
    if (!canvas_->setSelectedTextEffect(effect)) {
        status(QStringLiteral("字效 %1 无效或未选中文本框").arg(effect), 4000);
        return;
    }
    syncTextFormatButtons();
    status(QStringLiteral("字效：%1").arg(textEffectName(effect)), 3000);
}

// 取证/截图用（§10.46）：--text-script/--text-spacing/--text-lspacing/--text-wrap
// 逐项套到刚插入的文本框上；某项没传就不动它（调用方按 isSet 逐个调）。
void MainWindow::applyDemoTextScript(int script)
{
    if (!canvas_)
        return;
    if (!canvas_->setSelectedTextScript(script)) {
        status(QStringLiteral("上下标 %1 无效或未选中文本框").arg(script), 4000);
        return;
    }
    syncTextFormatButtons();
    status(script == 1 ? QStringLiteral("上下标：上标")
                       : script == 2 ? QStringLiteral("上下标：下标")
                                     : QStringLiteral("上下标：无"), 3000);
}

void MainWindow::applyDemoLetterSpacing(double mm)
{
    if (!canvas_)
        return;
    if (!canvas_->setSelectedLetterSpacingMm(mm)) {
        status(QStringLiteral("字间距 %1 无效或未选中文本框").arg(mm), 4000);
        return;
    }
    syncTextFormatButtons();
    status(QStringLiteral("字间距：%1 mm").arg(mm), 3000);
}

void MainWindow::applyDemoLineSpacing(double ratio)
{
    if (!canvas_)
        return;
    if (!canvas_->setSelectedLineSpacing(ratio)) {
        status(QStringLiteral("行间距 %1 无效或未选中文本框").arg(ratio), 4000);
        return;
    }
    syncTextFormatButtons();
    status(QStringLiteral("行间距：%1").arg(ratio), 3000);
}

void MainWindow::applyDemoWrapText(bool on)
{
    if (!canvas_)
        return;
    if (!canvas_->setSelectedWrapText(on)) {
        status(QStringLiteral("自动换行设置失败或未选中文本框"), 4000);
        return;
    }
    syncTextFormatButtons();
    status(on ? QStringLiteral("自动换行：开") : QStringLiteral("自动换行：关"), 3000);
}

// C1 真机取证（A7 五项）：50×30 五格测试标——每格一个格式 + 编号 + 说明，
// 配 --print-once 打一张、--print-raster-shot 存送设备的图，纸面与预览逐格对照。
// 版面按 50×30 mm 定死。字号 = 框高 × 0.7 ÷ 行数，所以：
//   行距格的行槽 = 框高 ÷ 行数，第二行落在「框顶 + 槽高 × 倍率」，行距 >1 时
//   会越出框底（画布不裁，blockRect 取框∪行槽）——该格下方要留出越界空间；
//   竖排是整块绕框心转 90°，框宽必须够放下旋转前的整行，否则会被行槽裁掉。
void MainWindow::applyA7PrintTest()
{
    if (!canvas_)
        return;
    canvas_->clearTexts();
    const auto zone = [this](const QString &no, double y) {
        canvas_->addText(QRectF(1.2, y, 3.0, 2.6), no);
    };
    const auto caption = [this](const QString &text, double x, double y, double w) {
        canvas_->addText(QRectF(x, y, w, 2.4), text);
    };

    // 1) 字间距 1.0 mm：同一串字母，字隙应明显拉开（g≈2.5 mm）。
    zone(QStringLiteral("1"), 0.9);
    canvas_->addText(QRectF(5.5, 0.8, 16.0, 3.6), QStringLiteral("ABCD"));
    canvas_->setSelectedLetterSpacingMm(1.0);
    caption(QStringLiteral("字距 1.0mm"), 24.0, 1.0, 24.0);

    // 2) 行间距 1.5：两行，第二行下移到框外（槽高 2.9 × 1.5），格下方留空。
    zone(QStringLiteral("2"), 4.8);
    canvas_->addText(QRectF(5.5, 4.7, 12.0, 5.8), QStringLiteral("上行\n下行"));
    canvas_->setSelectedLineSpacing(1.5);
    caption(QStringLiteral("行距 1.5"), 24.0, 5.0, 24.0);

    // 3) 自动换行开：窄框里长文本折成两行，不缩成一行小字。
    zone(QStringLiteral("3"), 12.4);
    canvas_->addText(QRectF(5.5, 12.3, 11.5, 5.6), QStringLiteral("自动换行测试"));
    canvas_->setSelectedWrapText(true);
    caption(QStringLiteral("折行 开"), 24.0, 13.4, 24.0);

    // 4) 上标 / 下标：字形缩 0.6，上标贴槽顶、下标贴槽底。框高 4.2 让缩完的
    //    字仍有 ~1.8 mm（3.6 框只剩 1.5 mm，纸面难辨）。
    zone(QStringLiteral("4"), 18.4);
    canvas_->addText(QRectF(5.5, 18.2, 9.0, 4.2), QStringLiteral("X2"));
    canvas_->setSelectedTextScript(1);
    canvas_->addText(QRectF(16.0, 18.2, 12.0, 4.2), QStringLiteral("H2O"));
    canvas_->setSelectedTextScript(2);
    caption(QStringLiteral("上标/下标"), 30.0, 18.6, 18.0);

    // 5) 竖排：整块绕框心转 90°，框宽 5.5 够放下「竖排」整行（2 字 ≈ 4.5 mm），
    //    块高即框宽；框放低，块顶（23.15）与第 4 格的字（≤22.4）留出间隔。
    zone(QStringLiteral("5"), 24.6);
    canvas_->addText(QRectF(6.0, 24.3, 5.5, 3.2), QStringLiteral("竖排"));
    canvas_->setSelectedRotationDeg(90);
    caption(QStringLiteral("竖排 90°"), 13.0, 25.2, 30.0);

    canvas_->clearSelection();
    status(QStringLiteral("A7 五项测试标：字距/行距/折行/上下标/竖排"), 0);
}

void MainWindow::addDemoBarcode(const QString &data)
{
    if (canvas_)
        // demo/取证路径显式 16 = CODE128，保持历史证据复现一致（新对象默认值已改 4）。
        canvas_->addBarcode(QRectF(3.0, 11.5, 28.0, 9.0), data, 16);
}

void MainWindow::addDemoImage(const QString &path)
{
    if (!canvas_)
        return;
    QImage image(path);
    if (image.isNull())
        return;
    canvas_->addImage(QRectF(2.0, 1.5, 16.0, 8.0), image);
}

void MainWindow::applyDemoLayout(const QString &imagePath)
{
    if (!canvas_)
        return;
    canvas_->clearTexts();
    // 三个对象按毫米框分开摆放，互不压盖：文本 2–20 mm，图片 24–36 mm，条码下半页。
    canvas_->addText(QRectF(2.0, 1.0, 23.0, 5.0), QStringLiteral("硕方 T51021"));
    QImage image(imagePath);
    if (!image.isNull())
        canvas_->addImage(QRectF(26.5, 1.0, 9.5, 5.0), image);
    canvas_->addBarcode(QRectF(3.0, 11.5, 28.0, 9.0), QStringLiteral("T51021"), 16);
    syncTextFormatButtons();
}

void MainWindow::applyDemoEditOps()
{
    if (!canvas_)
        return;
    canvas_->addText(QRectF(3.0, 3.0, 16.0, 4.0), QStringLiteral("硕方 T51021"));
    canvas_->copySelection();
    canvas_->pasteClipboard();
    canvas_->alignSelected(Qt::AlignRight);
    syncTextFormatButtons();
    status(QStringLiteral("已复制→粘贴（偏移 2 mm）→右对齐；Ctrl+Z 可撤销"), 0);
}

// 符号库按需加载：11 MB JSON，只在第一次用到时读。
const QVector<SymbolPath> &MainWindow::symbolCatalog()
{
    if (!symbolsLoaded_) {
        QString error;
        const QString path = symbolsPath_.isEmpty() ? QStringLiteral("symbols.json") : symbolsPath_;
        symbols_ = loadSymbolCatalog(path, &error);
        symbolsLoaded_ = true;
        if (symbols_.isEmpty())
            status(QStringLiteral("符号库没读到：%1").arg(error), 6000);
    }
    return symbols_;
}

// 标识库（§10.40）：把符号库按 c 字段分成 16 类（TagMarkForm tagMarkTitles 原文
// 顺序），与符号库共用同一份 symbols.json —— 首次用到时算一次并缓存。
const QVector<MarkCategory> &MainWindow::markCatalog()
{
    if (!markCatalogLoaded_) {
        markCatalog_ = loadMarkCatalog(symbolCatalog());
        markCatalogLoaded_ = true;
        int total = 0;
        for (const MarkCategory &cat : markCatalog_)
            total += cat.symbols.size();
        if (total == 0)
            status(QStringLiteral("标识库没读到（symbols.json 里没有标识分类）"), 6000);
    }
    return markCatalog_;
}

// 装饰框库（frames.json，5 种内置样式，很小）：读一次缓存住。
const QVector<FrameMotif> &MainWindow::frameCatalog()
{
    if (!framesLoaded_) {
        QString error;
        const QString path = framesPath_.isEmpty() ? QStringLiteral("frames.json") : framesPath_;
        frames_ = loadFrameCatalog(path, &error);
        framesLoaded_ = true;
        if (frames_.isEmpty())
            status(QStringLiteral("装饰框库没读到：%1").arg(error), 6000);
    }
    return frames_;
}

// 装饰框入口：菜单里选「内置样式」或「用符号做花边…」，选中后铺满可打印区。
// 打开原版 .sef：页尺寸取文件里的（PageWidth 为 0 时用当前介质宽度），对象整份替换。
bool MainWindow::openSefFile(const QString &path, QString *report)
{
    const SefImport imported = importSef(path);
    if (!imported.ok) {
        if (report)
            *report = imported.error;
        return false;
    }
    if (!canvas_) {
        if (report)
            *report = QStringLiteral("没有画布");
        return false;
    }
    const PaperPreset &paper = currentPaper();
    double widthMm = imported.widthMm;
    double heightMm = imported.heightMm;
    // PageLength 只有一个数时它是「标签长」（横放时就是宽）；带宽文件里没写。
    // 02F 光缆标签就是这种：PageWidth=0、PageLength=38、PageModel.Text 空。
    if (widthMm <= 0.1 && heightMm > 0.1) {
        widthMm = heightMm;
        heightMm = 0.0;
    }
    if (widthMm <= 0.1)
        widthMm = qMax(pageWidthMm_, pageHeightMm_) > 0.1 ? qMax(pageWidthMm_, pageHeightMm_)
                                                          : (paper.tapeLengthMm > 0.1 ? paper.tapeLengthMm : 38.0);
    if (heightMm <= 0.1) {
        // 带宽取「当前画布页短的那一边」：用户是在 02F/03F 画布上打开的
        //（不能用 --paper-index 那个介质：模板可能根本不是那个介质）。
        const double canvasShort = qMin(pageWidthMm_, pageHeightMm_);
        heightMm = canvasShort > 0.1 ? canvasShort
                                     : (paper.tapeWidthMm > 0.1 ? paper.tapeWidthMm : 25.0);
    }
    // 画布一律横放：长的一边当宽（02F：38 长 × 25 带宽 → 页 38×25）。
    if (widthMm < heightMm)
        std::swap(widthMm, heightMm);
    pageWidthMm_ = widthMm;
    pageHeightMm_ = heightMm;
    canvas_->setPaper(imported.pageName.isEmpty() ? QStringLiteral("工程") : imported.pageName,
                      widthMm, heightMm);
    canvas_->setPaperStyle(paperMatColor(paper), !paper.backgroundImg.isEmpty());
    canvas_->setFoldLine(-1.0);
    canvas_->setItems(imported.items);
    syncTextFormatButtons();
    // .sef 导入强制横放（宽≥高），方向按钮要跟着亮「横向」。
    syncOrientationButtons();
    // 记下工程路径与根 JSON：保存时整份照抄（§10.35 规则②），Ctrl+S 直接覆盖原文件。
    currentSefPath_ = path;
    sefRootJson_ = imported.root;
    printCancelRequested_ = false;
    pushRecentFile(path);
    if (report) {
        *report = QStringLiteral("页面 %1×%2 mm · 导入 %3 个对象 · DPI %4 px/mm%5")
                      .arg(widthMm, 0, 'g', 5).arg(heightMm, 0, 'g', 5)
                      .arg(imported.imported)
                      .arg(imported.pxPerMm, 0, 'g', 4)
                      .arg(imported.skipped.isEmpty()
                               ? QString()
                               : QStringLiteral(" · 跳过：%1")
                                     .arg(imported.skipped.join(QStringLiteral("、"))));
    }
    return true;
}

// ── 保存 / 另存为（.sef，§10.35）────────────────────────────────────────
// 导入过的工程：整份照抄导入时的根 JSON，只改对象与页字段（保真往返）；
// 本机新建的：按当前页尺寸挑内置骨架（38×25 → Cup cake、50×30 → MP-2）。
// 页尺寸对不上骨架（横竖对调）时不做转置，提示先切纸张方向再存。
void MainWindow::saveLabel()
{
    if (!canvas_) {
        status(QStringLiteral("没有画布"), 3000);
        return;
    }
    QJsonObject root = sefRootJson_;
    if (root.isEmpty()) {
        const SefSkeletonPick pick = pickSefSkeleton(pageWidthMm_, pageHeightMm_);
        if (!pick.ok) {
            QMessageBox::warning(this, QStringLiteral("保存工程"), pick.error);
            return;
        }
        // 不写回 sefRootJson_：页尺寸以后变了，下次按新尺寸重新挑。
        root = pick.root;
    }
    if (currentSefPath_.isEmpty()) {
        saveLabelAs();
        return;
    }
    const SefSaveResult saved =
        saveSef(currentSefPath_, root, canvas_->texts(), pageWidthMm_, pageHeightMm_);
    if (!saved.ok) {
        status(QStringLiteral("保存失败"), 8000);
        QMessageBox::critical(this, QStringLiteral("保存工程"), saved.error);
        return;
    }
    pushRecentFile(currentSefPath_);
    QString note = QStringLiteral("已保存 %1 · %2 个对象")
                       .arg(QFileInfo(currentSefPath_).fileName())
                       .arg(canvas_->texts().size());
    if (!saved.warnings.isEmpty())
        note += QStringLiteral(" · 跳过：%1").arg(saved.warnings.join(QStringLiteral("、")));
    status(note, 8000);
}

void MainWindow::saveLabelAs()
{
    if (!canvas_) {
        status(QStringLiteral("没有画布"), 3000);
        return;
    }
    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("保存工程"), currentSefPath_,
        QStringLiteral("硕方工程 (*.sef);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".sef"), Qt::CaseInsensitive))
        path += QStringLiteral(".sef");
    currentSefPath_ = path;
    saveLabel();
}

// 对象面板「Excel」：读一张表 → 选列 → 把选中对象绑上去（同时显示第 1 行的值）。
void MainWindow::bindExcelData()
{
    if (!canvas_) {
        status(QStringLiteral("没有画布"), 3000);
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入 Excel 数据"), QString(),
        QStringLiteral("表格 (*.xlsx *.csv *.txt);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    const ExcelTable table = readExcelTable(path);
    if (!table.ok) {
        QMessageBox::warning(this, QStringLiteral("Excel 数据绑定"), table.error);
        return;
    }
    // 记下来：稍后「打印设置 → Excel打印范围」就按这份表逐行打。
    setExcelTable(table, path);
    const int index = canvas_->selectedText();
    ExcelBindDialog dialog(table, index >= 0 ? canvas_->itemDataColumn(index) : QString(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (dialog.autoAssign()) {
        const QStringList firstRow = table.rows.isEmpty() ? QStringList() : table.rows.first();
        const int bound = canvas_->autoBindExcelColumns(table.headers, firstRow);
        syncTextFormatButtons();
        QString note = QStringLiteral("按上下位置自动绑了 %1 个对象（%2 行数据），当前显示第 1 行")
                           .arg(bound)
                           .arg(table.rows.size());
        if (bound < table.headers.size())
            note += QStringLiteral("；表里有 %1 列，画布上只有 %2 个对象，多出的列没地方放")
                        .arg(table.headers.size())
                        .arg(bound);
        status(note, 7000);
        return;
    }
    if (index < 0) {
        QMessageBox::information(this, QStringLiteral("Excel 数据绑定"),
                                 QStringLiteral("先在画布上选中一个对象；或者勾选「按画布对象从上到下"
                                                "自动分配」，让整张表一次铺到整页。"));
        return;
    }
    const int column = dialog.selectedColumnIndex();
    const QString header = dialog.selectedColumn();
    QString value;
    if (column >= 0 && !table.rows.isEmpty() && column < table.rows.first().size())
        value = table.rows.first().at(column);
    if (!canvas_->bindItemToColumn(index, header, QString(), value))
        return;
    syncTextFormatButtons();
    status(QStringLiteral("已绑定到「%1」列（%2 行数据），当前显示第 1 行：%3")
               .arg(header)
               .arg(table.rows.size())
               .arg(value.isEmpty() ? QStringLiteral("（空）") : value),
           5000);
}

bool MainWindow::bindCanvasItem(int index, const QString &column, const QString &value)
{
    if (!canvas_)
        return false;
    return canvas_->bindItemToColumn(index, column, QString(), value);
}

int MainWindow::autoBindExcel(const ExcelTable &table, int rowIndex)
{
    if (!canvas_)
        return 0;
    setExcelTable(table);
    const QStringList row = (rowIndex >= 0 && rowIndex < table.rows.size()) ? table.rows.at(rowIndex)
                                                                           : QStringList();
    const int bound = canvas_->autoBindExcelColumns(table.headers, row);
    syncTextFormatButtons();
    return bound;
}

int MainWindow::applyExcelRow(const ExcelTable &table, int rowIndex)
{
    if (!canvas_ || rowIndex < 0 || rowIndex >= table.rows.size())
        return 0;
    setExcelTable(table);
    const int filled = canvas_->applyExcelRow(table.headers, table.rows.at(rowIndex));
    syncTextFormatButtons();
    return filled;
}

void MainWindow::setExcelTable(const ExcelTable &table, const QString &path)
{
    if (!table.ok) {
        excelTable_ = ExcelTable();
        excelPath_.clear();
        return;
    }
    excelTable_ = table;
    if (!path.isEmpty())
        excelPath_ = path;
}

void MainWindow::insertFrame()
{
    if (!canvas_)
        return;
    const QVector<FrameMotif> &catalog = frameCatalog();
    QMenu menu(this);
    menu.addAction(QStringLiteral("装饰框（原版内置样式）"))->setEnabled(false);
    QVector<QAction *> builtinActions;
    for (int i = 0; i < catalog.size(); ++i)
        builtinActions.push_back(menu.addAction(QStringLiteral("样式 %1（%2）").arg(i + 1).arg(catalog.at(i).name)));
    menu.addSeparator();
    QAction *symbolAction = menu.addAction(QStringLiteral("用符号做花边…"));

    QAction *chosen = menu.exec(QCursor::pos());
    if (!chosen)
        return;
    FrameMotif motif;
    if (chosen == symbolAction) {
        const QVector<SymbolPath> &symbols = symbolCatalog();
        if (symbols.isEmpty())
            return;
        SymbolDialog dialog(symbols, this, false);
        if (dialog.exec() != QDialog::Accepted)
            return;
        const int index = dialog.selectedIndex();
        if (index < 0 || index >= symbols.size())
            return;
        motif = symbolFrameMotif(symbols.at(index));
    } else {
        const int index = builtinActions.indexOf(chosen);
        if (index < 0 || index >= catalog.size())
            return;
        motif = catalog.at(index);
    }
    canvas_->addFrame(canvas_->printableRectMm(), motif);
    syncTextFormatButtons();
    status(QStringLiteral("已插入装饰框：%1（沿标签四边铺满）").arg(motif.name), 3000);
}

// B3 日期时间对象：弹「日期和时间」对话框（用户 2026-11-19 截图）。
// editIndex >= 0 = 双击编辑既有对象（带出原值）；-1 = 插入菜单 / ribbon 新建，
// 默认框 40×5 mm 居中可打印区（放得下「yyyy年MM月dd日 HH:mm:ss」的窄版）。
// 确定后建/改对象；取消不动。实时对象画布上每秒重绘、文本右端带时钟角标。
void MainWindow::insertDateTimeObject(int editIndex)
{
    if (!canvas_)
        return;
    DateTimeValue initial;
    const QVector<CanvasItem> items = canvas_->texts();
    const bool editing = editIndex >= 0 && editIndex < items.size() &&
                         items.at(editIndex).kind == CanvasKind::DateTime;
    if (editing) {
        const CanvasItem &item = items.at(editIndex);
        initial.live = item.dateTimeLive;
        initial.dateFormat = item.dateFormat;
        initial.timeFormat = item.timeFormat;
        initial.date = item.fixedDate;
        initial.time = item.fixedTime;
        initial.offsetMinutes = item.offsetMinutes;
    } else {
        // 新建默认「实时时间」勾上、格式 yyyy年MM月dd日 + HH:mm:ss，固定值填当下。
        initial.date = QDate::currentDate();
        initial.time = QTime::currentTime();
    }
    DateTimeDialog dialog(initial, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (editing) {
        canvas_->updateDateTime(editIndex, dialog.values());
        status(QStringLiteral("已更新日期时间（双击可再编辑）"), 3000);
    } else {
        const QRectF area = canvas_->printableRectMm();
        const double w = qMin(40.0, area.width() - 2.0);
        const double h = qMin(5.0, area.height());
        canvas_->addDateTime(QRectF(area.left() + (area.width() - w) / 2.0,
                                    area.top() + (area.height() - h) / 2.0, w, h),
                             dialog.values());
        status(QStringLiteral("已插入日期时间：双击文本框可再编辑"), 3000);
    }
    syncTextFormatButtons();
}

// 排列文本（2026-12-04）：双击编辑 = 弹对话框带出当前参数，确定后重排字形。
// 原版双击无编辑（ArrangeTextForm 只在插入菜单进），原型扩展口径（文档已注明）。
void MainWindow::editArrangeTextObject(int editIndex)
{
    if (!canvas_)
        return;
    const QVector<CanvasItem> items = canvas_->texts();
    if (editIndex < 0 || editIndex >= items.size() ||
        items.at(editIndex).kind != CanvasKind::ArrangeText)
        return;
    const CanvasItem &item = items.at(editIndex);
    ArrangeTextDialog dialog(this);
    dialog.setValues(item.arrange);
    if (dialog.exec() != QDialog::Accepted)
        return;
    canvas_->updateArrangeText(editIndex, dialog.values());
    syncTextFormatButtons();
    status(QStringLiteral("已重排排列文本"), 3000);
}

// 无头直插（自检用）：默认参数铺满可打印区，不经对话框。
void MainWindow::insertArrangeTextDirect()
{
    if (!canvas_)
        return;
    const QRectF area = canvas_->printableRectMm();
    canvas_->addArrangeText(area, ArrangeTextValue{});
    syncTextFormatButtons();
}

// ── 线缆标签（2026-12-06，反编译 CableForm + DrawCable* 四类）──────────────
// 插入 = 原版 Done() 的 New 分支：BuildDrawCable → ReBuildBounds → BuildCableLayouts
// → AddNewObject。原型默认框 = 可打印区里横贯一条（高 = 框高 12mm，对折默认），
// 双击编辑 = 原版 Edit 分支（InitViewByDrawObject 带出参数 → ReplaceDrawObject）。
void MainWindow::insertCableObject(int editIndex)
{
    if (!canvas_)
        return;
    const QVector<CanvasItem> items = canvas_->texts();
    const bool editing = editIndex >= 0 && editIndex < items.size() &&
                         items.at(editIndex).kind == CanvasKind::Cable;
    CableDialog dialog(this);
    if (editing)
        dialog.setValues(items.at(editIndex).cable);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const CableValue value = dialog.values();
    if (editing) {
        canvas_->updateCable(editIndex, value);
        status(QStringLiteral("已重排线缆标签"), 3000);
    } else {
        const QRectF area = canvas_->printableRectMm();
        // 缠绕/面板/端口 = 宽长条横贯；对折 = 居中方块（原版 ReBuildBounds 按
        // CableLength 重算宽，原型按类型给默认框，文档已注明）。
        const double h = qMin(12.0, area.height());
        const double w = value.style == 0 ? qMin(30.0, area.width())
                                          : qMin(50.0, area.width());
        canvas_->addCable(QRectF(area.left() + (area.width() - w) / 2.0,
                                 area.top() + (area.height() - h) / 2.0, w, h),
                          value);
        status(QStringLiteral("已插入线缆标签：双击可再编辑"), 3000);
    }
    syncTextFormatButtons();
}

void MainWindow::insertSymbol(bool framesOnly)
{
    if (!canvas_)
        return;
    const QVector<SymbolPath> &catalog = symbolCatalog();
    if (catalog.isEmpty())
        return;
    SymbolDialog dialog(catalog, this, framesOnly);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const int index = dialog.selectedIndex();
    if (index < 0 || index >= catalog.size())
        return;
    // 普通符号：放进页面中央，边长取可打印区短边的 45%，再按符号比例收一下。
    const QRectF area = canvas_->printableRectMm();
    const double side = qMin(area.width(), area.height()) * 0.45;
    const QRectF box(area.center().x() - side / 2.0, area.center().y() - side / 2.0, side, side);
    canvas_->addSymbol(box, catalog.at(index));
    syncTextFormatButtons();
    status(QStringLiteral("已插入%1：%2 / %3")
               .arg(framesOnly ? QStringLiteral("装饰框") : QStringLiteral("符号"),
                    catalog.at(index).category, catalog.at(index).name),
           3000);
}

// §10.40 序号对象。新建：直接建默认对象不弹窗（= 原版 CreateNewSerialNumber——
// IL 实证它只 new DrawSerialNumber 默认 .ctor、按页面区算框、加进对象集合并选中，
// 没有任何 SN* 赋值，初值 = .ctor 默认 = SerialValue{}；Start/End 的原版默认是
// 混淆串不可读 → 本工程 "0"/"999"）。默认框 24×5 mm 居中可打印区：原版框从页面
// 区缩放而来（Inflate 类调用，成员名未解析），尺寸是原型自定。
// 编辑：双击带索引进来，弹「序号」对话框带出原值（= InitViewByDrawObject），
// 校验/规范化在对话框确定链里（= FormClosing），确定后 updateSerial 写回。
void MainWindow::insertSerialObject(int editIndex)
{
    if (!canvas_)
        return;
    const QVector<CanvasItem> items = canvas_->texts();
    const bool editing = editIndex >= 0 && editIndex < items.size() &&
                         items.at(editIndex).kind == CanvasKind::Serial;
    if (!editing) {
        const QRectF area = canvas_->printableRectMm();
        const double w = qMin(24.0, area.width() - 2.0);
        const double h = qMin(5.0, area.height());
        canvas_->addSerial(QRectF(area.left() + (area.width() - w) / 2.0,
                                  area.top() + (area.height() - h) / 2.0, w, h),
                           SerialValue{});
        status(QStringLiteral("已插入序号：双击可设置起止/前后缀"), 3000);
        syncTextFormatButtons();
        return;
    }
    const CanvasItem &item = items.at(editIndex);
    SerialValue initial;
    initial.style = item.snStyle;
    initial.interval = item.snInterval;
    initial.index = item.snIndex;
    initial.prefix = item.snPrefix;
    initial.suffix = item.snSuffix;
    initial.start = item.snStart;
    initial.end = item.snEnd;
    initial.values = item.snValues;
    SerialDialog dialog(initial, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    canvas_->updateSerial(editIndex, dialog.values());
    status(QStringLiteral("已更新序号（双击可再编辑）"), 3000);
    syncTextFormatButtons();
}

// §10.40 标识对象（原版 TagMarkForm）：「插入(&I)」每点一次落一个对象、对话框
// 不关（原版 btnInsert_Click → InsertObject 后窗体仍在），「完成」才关。
// 落点照原版 IdentInsert：首个放可打印区左上，后续接现有标识对象的并集右缘
//（不超页宽）、Y=0；尺寸 = 路径原大 × scale，scale 夹 [0.1, 1]，可用高 =
// 可打印区高 − 4 px（原版 8 px/mm 像素空间，4 px = 0.5 mm）。不做可打印区夹取
//（addMark 不 clamp，与原版一致）。
void MainWindow::insertMarkObject()
{
    if (!canvas_)
        return;
    const QVector<MarkCategory> &catalog = markCatalog();
    MarkDialog dialog(catalog, this);
    connect(&dialog, &MarkDialog::insertRequested, this,
            [this](const SymbolPath &symbol, bool hollow) {
        if (!symbol.isValid())
            return;
        const QRectF bounds = symbol.bounds();
        const QRectF area = canvas_->printableRectMm();
        // 原版公式在 8 px/mm 的像素空间里算（可用高 px − 4），先得 scale 再折回 mm。
        constexpr double kPxPerMm = 8.0;
        const double scale = qMax(0.1, qMin(1.0, (area.height() * kPxPerMm - 4.0) /
                                                 qMax(bounds.height(), 1e-9)));
        bool hasMark = false;
        QRectF unionRect;
        for (const CanvasItem &item : canvas_->texts()) {
            if (item.kind != CanvasKind::Mark)
                continue;
            unionRect = hasMark ? unionRect.united(item.boxMm) : item.boxMm;
            hasMark = true;
        }
        const double w = bounds.width() * scale / kPxPerMm;
        const double h = bounds.height() * scale / kPxPerMm;
        const double x = hasMark ? qMin(unionRect.right(), pageWidthMm_) : area.left();
        const double y = hasMark ? 0.0 : area.top();
        canvas_->addMark(QRectF(x, y, w, h), symbol, hollow);
        syncTextFormatButtons();
        status(QStringLiteral("已插入标识：%1（对话框未关，可继续插入）").arg(symbol.name), 3000);
    });
    dialog.exec();
}

// §10.41 共享变量：对象树右键「数据源…」弹「数据源」对话框（= 原版属性窗
// tpDataSource 页）。确定后按 SaveDrawObjectProperty 的语义写回：变量档
// VarElement='1'..'9'、常量档清空；IsSharedVariable/SharedVariableType 照
// 控件现状（updateSharedVariable → 保存时无条件写回 JSON）。
void MainWindow::editDataSource(int index)
{
    if (!canvas_)
        return;
    const QVector<CanvasItem> items = canvas_->texts();
    if (index < 0 || index >= items.size())
        return;
    const CanvasItem &item = items.at(index);
    if (item.kind != CanvasKind::Text && item.kind != CanvasKind::Barcode)
        return;
    DataSourceValues initial;
    initial.isVariable = !item.varElement.isEmpty();
    initial.varElement = item.varElement;
    initial.isSharedVariable = item.isSharedVariable;
    initial.sharedVariableType = item.sharedVariableType;
    DataSourceDialog dialog(initial, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const DataSourceValues values = dialog.values();
    canvas_->updateSharedVariable(index, values.varElement, values.isSharedVariable,
                                  values.sharedVariableType);
    status(values.varElement.isEmpty()
               ? QStringLiteral("数据源：常量")
               : QStringLiteral("数据源：变量 %1（ZPL 协议模板 ^FN 引用）")
                     .arg(values.varElement),
           3000);
}

QString MainWindow::dumpSymbolShot(const QString &spec, const QString &shotPath)
{
    const QStringList parts = spec.split(QLatin1Char('|'));
    if (parts.size() != 2)
        return QStringLiteral("--symbol-shot 需要「分类|名称」");
    const QVector<SymbolPath> &catalog = symbolCatalog();
    for (const SymbolPath &symbol : catalog) {
        if (symbol.category != parts.at(0) || symbol.name != parts.at(1))
            continue;
        QImage image(256, 256, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        drawSymbol(painter, symbol, QRectF(4, 4, 248, 248), Qt::black);
        painter.end();
        if (!shotPath.isEmpty() && !image.save(shotPath, "PNG"))
            return QStringLiteral("写入失败 %1").arg(shotPath);
        return QStringLiteral("已存 %1（%2，%3 个点，fill=%4）")
            .arg(shotPath, symbol.name)
            .arg(symbol.points.size())
            .arg(symbol.winding ? QStringLiteral("Winding") : QStringLiteral("Alternate"));
    }
    return QStringLiteral("符号库里没有 %1").arg(spec);
}

QString MainWindow::dumpSymbolDialogShot(const QString &shotPath)
{
    const QVector<SymbolPath> &catalog = symbolCatalog();
    if (catalog.isEmpty())
        return QStringLiteral("符号库为空");
    SymbolDialog dialog(catalog, this, false);
    dialog.setModal(false);
    dialog.show();
    QApplication::processEvents();
    QApplication::processEvents();
    QString saved = QStringLiteral("未截图");
    if (!shotPath.isEmpty()) {
        const QPixmap pix = dialog.grab();
        saved = pix.save(shotPath)
                    ? QStringLiteral("已存 %1（%2x%3 px）").arg(shotPath).arg(pix.width()).arg(pix.height())
                    : QStringLiteral("写入失败 %1").arg(shotPath);
    }
    dialog.close();
    return saved;
}

QString MainWindow::dumpBarcodeDialogShot(const QString &shotPath)
{
    BarcodeDialog dialog(this);
    // 取证用：SUPVAN_BARCODE_SHOT_FORMAT=128 让截图直接落在 EAN-13（不传 = CODE39）。
    const QByteArray shotFormat = qgetenv("SUPVAN_BARCODE_SHOT_FORMAT");
    if (!shotFormat.isEmpty())
        dialog.setZxingFormat(shotFormat.toInt());
    dialog.setModal(false);
    dialog.show();
    QApplication::processEvents();
    QApplication::processEvents();
    QString saved = QStringLiteral("未截图");
    if (!shotPath.isEmpty()) {
        const QPixmap pix = dialog.grab();
        saved = pix.save(shotPath)
                    ? QStringLiteral("已存 %1（%2x%3 px）").arg(shotPath).arg(pix.width()).arg(pix.height())
                    : QStringLiteral("写入失败 %1").arg(shotPath);
        // 设置页签也截一张：<基名>-settings.<后缀>（§10.37 对表）。
        const QFileInfo info(shotPath);
        const QString settingsPath = info.dir().filePath(
            info.completeBaseName() + QStringLiteral("-settings.") + info.suffix());
        dialog.setCurrentTab(1);
        QApplication::processEvents();
        QApplication::processEvents();
        const QPixmap settingsPix = dialog.grab();
        saved += settingsPix.save(settingsPath)
                     ? QStringLiteral("；设置页 %1（%2x%3 px）")
                           .arg(settingsPath)
                           .arg(settingsPix.width())
                           .arg(settingsPix.height())
                     : QStringLiteral("；设置页写入失败 %1").arg(settingsPath);
    }
    dialog.close();
    return saved;
}

// 取证：建一个 3×4 表格并选中，打开「表格属性」对话框截图（与 TableForm 对表；
// 原型对话框字段/文案口径见 tablepropertydialog.h）。
QString MainWindow::dumpTablePropertyShot(const QString &shotPath)
{
    if (!canvas_)
        return QStringLiteral("无画布");
    // 探针固定用一张大纸（默认小纸会把 60×30 的表夹到可打印区内，截图数值难看）。
    canvas_->setPaper(QStringLiteral("Dump78x50"), 78.0, 50.0);
    canvas_->addTable(QRectF(10, 10, 60, 30), 3, 4);
    const int index = canvas_->selectedText();
    const QVector<CanvasItem> items = canvas_->texts();
    if (index < 0 || index >= items.size() || items.at(index).kind != CanvasKind::Table)
        return QStringLiteral("建表后没有选中表格");
    TablePropertyDialog dialog(items.at(index), this);
    dialog.setModal(false);
    dialog.show();
    QApplication::processEvents();
    QApplication::processEvents();
    QString saved = QStringLiteral("未截图");
    if (!shotPath.isEmpty()) {
        const QPixmap pix = dialog.grab();
        saved = pix.save(shotPath)
                    ? QStringLiteral("已存 %1（%2x%3 px）")
                          .arg(shotPath).arg(pix.width()).arg(pix.height())
                    : QStringLiteral("写入失败 %1").arg(shotPath);
    }
    dialog.close();
    return saved;
}

QString MainWindow::dumpDateTimeDialogShot(const QString &shotPath)
{
    DateTimeDialog dialog(DateTimeValue(), this);
    dialog.setModal(false);
    dialog.show();
    QApplication::processEvents();
    QApplication::processEvents();
    QString saved = QStringLiteral("未截图");
    if (!shotPath.isEmpty()) {
        const QPixmap pix = dialog.grab();
        saved = pix.save(shotPath)
                    ? QStringLiteral("已存 %1（%2x%3 px）").arg(shotPath).arg(pix.width()).arg(pix.height())
                    : QStringLiteral("写入失败 %1").arg(shotPath);
    }
    dialog.close();
    return saved;
}

// 取证：打开「序号」对话框并截图（§10.40，与原版截图对表；默认值 = SerialValue{}，
// 即 DrawSerialNumber .ctor 默认）。
QString MainWindow::dumpSerialDialogShot(const QString &shotPath)
{
    SerialDialog dialog(SerialValue(), this);
    dialog.setModal(false);
    dialog.show();
    QApplication::processEvents();
    QApplication::processEvents();
    QString saved = QStringLiteral("未截图");
    if (!shotPath.isEmpty()) {
        const QPixmap pix = dialog.grab();
        saved = pix.save(shotPath)
                    ? QStringLiteral("已存 %1（%2x%3 px）").arg(shotPath).arg(pix.width()).arg(pix.height())
                    : QStringLiteral("写入失败 %1").arg(shotPath);
    }
    dialog.close();
    return saved;
}

// §10.41：打开「数据源」对话框并截图（默认常量档；变量档另存 -variable 便于对表）。
QString MainWindow::dumpDataSourceDialogShot(const QString &shotPath)
{
    QString saved = dumpDataSourceDialogShotWith(DataSourceValues(), shotPath);
    DataSourceValues variable;
    variable.isVariable = true;
    variable.varElement = QStringLiteral("1");
    saved += dumpDataSourceDialogShotWith(
        variable, QFileInfo(shotPath).dir().filePath(
                      QFileInfo(shotPath).completeBaseName() +
                      QStringLiteral("-variable.") + QFileInfo(shotPath).suffix()));
    return saved;
}

QString MainWindow::dumpDataSourceDialogShotWith(const DataSourceValues &initial,
                                                 const QString &shotPath)
{
    DataSourceDialog dialog(initial, this);
    dialog.setModal(false);
    dialog.show();
    QApplication::processEvents();
    QApplication::processEvents();
    QString saved = QStringLiteral("未截图");
    if (!shotPath.isEmpty()) {
        const QPixmap pix = dialog.grab();
        saved = pix.save(shotPath)
                    ? QStringLiteral("已存 %1（%2x%3 px）").arg(shotPath).arg(pix.width()).arg(pix.height())
                    : QStringLiteral("写入失败 %1").arg(shotPath);
    }
    dialog.close();
    return saved;
}

// 取证：打开「标识」对话框并截图（§10.40）。标识库与符号库同源（symbols.json），
// 分类全空时报错不截图。
QString MainWindow::dumpMarkDialogShot(const QString &shotPath)
{
    const QVector<MarkCategory> &catalog = markCatalog();
    int total = 0;
    for (const MarkCategory &cat : catalog)
        total += cat.symbols.size();
    if (total == 0)
        return QStringLiteral("标识库为空（symbols.json 没读到或没有标识分类）");
    MarkDialog dialog(catalog, this);
    dialog.setModal(false);
    dialog.show();
    QApplication::processEvents();
    QApplication::processEvents();
    QString saved = QStringLiteral("未截图");
    if (!shotPath.isEmpty()) {
        const QPixmap pix = dialog.grab();
        saved = pix.save(shotPath)
                    ? QStringLiteral("已存 %1（%2x%3 px）").arg(shotPath).arg(pix.width()).arg(pix.height())
                    : QStringLiteral("写入失败 %1").arg(shotPath);
    }
    dialog.close();
    return saved;
}

void MainWindow::applyShapeDemo()
{
    if (!canvas_)
        return;
    canvas_->clearTexts();
    // 50×30 页上的取证版面：文本 / 矩形 / 斜线 / 3×2 表格（带单元文字）/ 转 90° 文本 / 镜像文本。
    canvas_->addText(QRectF(2.0, 1.0, 14.0, 5.0), QStringLiteral("硕方 T51021"));
    canvas_->addRect(QRectF(18.0, 1.0, 12.0, 6.0));
    canvas_->addLine(QRectF(2.0, 8.0, 28.0, 4.0), false);
    canvas_->addTable(QRectF(2.0, 14.0, 28.0, 12.0), 3, 2);
    canvas_->setTableCellText(3, 0, 0, QStringLiteral("品名"));
    canvas_->setTableCellText(3, 0, 1, QStringLiteral("硕方"));
    canvas_->setTableCellText(3, 1, 0, QStringLiteral("型号"));
    canvas_->setTableCellText(3, 1, 1, QStringLiteral("T51021"));
    canvas_->addText(QRectF(32.0, 14.0, 6.0, 12.0), QStringLiteral("竖排"));
    canvas_->setSelectedRotationDeg(90);
    canvas_->addText(QRectF(41.0, 14.0, 7.0, 5.0), QStringLiteral("镜像"));
    canvas_->toggleSelectedMirror(true);
    syncTextFormatButtons();
    status(QStringLiteral("取证版面：文本/矩形/斜线/表格/转90°/镜像"), 0);
}

// 取证用（2026-12-04，`--shapes-demo`）：页上并排摆形状 5 种（画布 / PDF /
// 直出光栅共用一套 REA 公式）。
void MainWindow::applyShapesDemo()
{
    if (!canvas_)
        return;
    canvas_->clearTexts();
    // 布局按 38×25 页收：两行——圆角矩形/椭圆/三角形/圆形，第二行直角箭头。
    canvas_->addRoundRect(QRectF(2.0, 3.0, 7.0, 6.0));
    canvas_->addEllipse(QRectF(11.0, 3.0, 8.0, 6.0));
    canvas_->addTriangle(QRectF(21.0, 3.0, 6.0, 6.0));
    canvas_->addFillPie(QRectF(29.0, 3.0, 6.0, 6.0));
    canvas_->addArrow(QRectF(2.0, 13.0, 18.0, 6.0));
    syncTextFormatButtons();
    status(QStringLiteral("取证版面：圆角矩形/椭圆/三角形/圆形/直角箭头"), 0);
}

void MainWindow::applySymbolDemo()
{
    if (!canvas_)
        return;
    const QVector<SymbolPath> &catalog = symbolCatalog();
    if (catalog.isEmpty())
        return;
    canvas_->clearTexts();
    // 四个分类各取一个：交通标志 / 动物 / 公共信息 / 边框。
    const QVector<QPair<QString, QString>> wanted = {
        {QStringLiteral("道路交通标志"), QStringLiteral("T形交叉路口标志1")},
        {QStringLiteral("动物"), QStringLiteral("01")},
        {QStringLiteral("公共信息标志用图形符号"), QStringLiteral("停车场")},
        {QStringLiteral("边框"), QStringLiteral("01")},
    };
    double x = 2.0;
    int placed = 0;
    for (const auto &pair : wanted) {
        for (const SymbolPath &symbol : catalog) {
            if (symbol.category != pair.first || symbol.name != pair.second)
                continue;
            canvas_->addSymbol(QRectF(x, 3.0, 11.0, 11.0), symbol);
            x += 12.0;
            ++placed;
            break;
        }
    }
    syncTextFormatButtons();
    status(QStringLiteral("符号取证版面：%1 个符号（交通标志/动物/公共信息/边框）").arg(placed), 0);
}

void MainWindow::applyFrameDemo(const QString &spec)
{
    if (!canvas_)
        return;
    // 三种用法：空 = 第 1 套内置样式；"builtin:N" = 第 N+1 套；"分类|名称" = 用那个符号当花边。
    FrameMotif motif;
    if (spec.isEmpty() || spec.startsWith(QLatin1String("builtin:"))) {
        const int index = spec.isEmpty() ? 0 : spec.mid(8).toInt();
        const QVector<FrameMotif> &catalog = frameCatalog();
        if (index < 0 || index >= catalog.size())
            return;
        motif = catalog.at(index);
    } else {
        const QVector<SymbolPath> &catalog = symbolCatalog();
        const QStringList parts = spec.split(QLatin1Char('|'));
        if (parts.size() != 2)
            return;
        for (const SymbolPath &symbol : catalog) {
            if (symbol.category == parts.at(0) && symbol.name == parts.at(1)) {
                motif = symbolFrameMotif(symbol);
                break;
            }
        }
    }
    if (!motif.isValid())
        return;
    canvas_->clearTexts();
    canvas_->addFrame(canvas_->printableRectMm(), motif);
    syncTextFormatButtons();
    status(QStringLiteral("装饰框取证：%1").arg(motif.name), 0);
}

void MainWindow::applyDemoAlign(const QString &align)
{
    if (!canvas_)
        return;
    Qt::Alignment a = Qt::AlignLeft;
    if (align == QLatin1String("center"))
        a = Qt::AlignHCenter;
    else if (align == QLatin1String("right"))
        a = Qt::AlignRight;
    else if (align == QLatin1String("top"))
        a = Qt::AlignTop;
    else if (align == QLatin1String("bottom"))
        a = Qt::AlignBottom;
    else if (align == QLatin1String("vcenter"))
        a = Qt::AlignVCenter;
    if (!canvas_->alignSelected(a)) {
        status(QStringLiteral("先在画布上选中一个对象"), 3000);
        return;
    }
    syncTextFormatButtons();
    canvas_->update();
}

const PaperPreset &MainWindow::currentPaper() const
{
    if (presets_.isEmpty())
        return fallback_;
    if (paperIndex_ < 0 || paperIndex_ >= presets_.size())
        return presets_.first();
    return presets_.at(paperIndex_);
}

// 输出（PDF / 系统打印 / ZPL / TSPL）一律按画布页尺寸来。
// 之前这里是 currentPaper()：打开「不浪费版 78×25」时 papers.json 里没有同尺寸预设，
// paperIndex_ 仍停在上一个耗材上，于是 PDF 出成 40 mm 宽、78 mm 宽的对象被裁掉。
// 走纸轴是不是画布页的「宽」。
//
// 介质预设里 tapeWidthMm = 头轴（带宽）、tapeLengthMm = 走纸（标签长）：
//   50×30 白标（index 941）：带宽 50、标签长 30 → 页 50×30，走纸 = 页高，
//       光栅本来就是「宽 = 头轴、高 = 走纸」，直接送（这条真机已验证）。
//   T51021 / 02F（index 479）：带宽 25、标签长 38 → 页 38×25，走纸 = 页宽，
//       光栅得转 90° 才是「宽 = 头轴、高 = 走纸」——用户 2026-11-16 实测这块耗材
//       「走纸的轴向是 38mm 这个边」。
// 画布页一律是「长边当宽」的横放页（.sef 导入也是这么摆的），所以判断就是
// 「页宽 == 标签长 && 页高 == 带宽 && 带宽 < 标签长」。
bool MainWindow::feedAlongPageWidth() const
{
    const PaperPreset &media = currentPaper();
    if (media.tapeWidthMm <= 0.1 || media.tapeLengthMm <= 0.1)
        return false;
    if (pageWidthMm_ <= 0.1 || pageHeightMm_ <= 0.1)
        return false;
    return qAbs(pageWidthMm_ - media.tapeLengthMm) < 0.5
           && qAbs(pageHeightMm_ - media.tapeWidthMm) < 0.5
           && media.tapeWidthMm < media.tapeLengthMm;
}

PaperPreset MainWindow::outputPaper() const
{
    PaperPreset paper = currentPaper();
    if (pageWidthMm_ > 0.1 && pageHeightMm_ > 0.1) {
        paper.tapeWidthMm = pageWidthMm_;
        paper.tapeLengthMm = pageHeightMm_;
    }
    return paper;
}

void MainWindow::newLabel()
{
    NewLabelDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    openWithPaper(dialog.selectedSizeText(), dialog.selectedWidthMm(), dialog.selectedHeightMm(),
                  dialog.selectedPaperColor(), dialog.selectedRounded(),
                  dialog.selectedFoldAtMm(), dialog.selectedCornerRadiusMm(),
                  dialog.selectedDrawBorder(), dialog.selectedOutlineBodyMm());
    status(QStringLiteral("已新建 %1 · 打印机 %2")
               .arg(dialog.selectedSizeText())
               .arg(dialog.selectedPrinter()),
           5000);
}

void MainWindow::exportCommands()
{
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出打印命令"),
                                                      QStringLiteral("label.zpl"),
                                                      QStringLiteral("ZPL (*.zpl);;TSPL (*.tspl)"));
    if (path.isEmpty())
        return;
    QString error;
    const QString summary = exportCommandsTo(path, &error);
    if (!error.isEmpty()) {
        QMessageBox::critical(this, QStringLiteral("导出失败"), error);
        return;
    }
    status(summary, 5000);
}

QString MainWindow::exportCommandsTo(const QString &path, QString *error)
{
    // 命令流按画布页输出。真机是 25 mm 宽磁带，整页还要转 90°——这一步没做，
    // 因为 ZPL 的 ^FWR/^A0R 与 TSPL 的 rotation 参数都要真机确认方向后才能定，
    // 详见 docs「命令流与真机方向」。
    // A3 份数：与打印设置对话框同一份 printSettings_.copies。
    seedPrintSettings();
    const bool zpl = path.endsWith(QLatin1String(".tspl"), Qt::CaseInsensitive) == false;
    const QString content = zpl ? buildZpl(outputPaper(), canvasTexts(), 203, printSettings_.copies)
                                : buildTspl(outputPaper(), canvasTexts(), 203,
                                            printSettings_.copies);
    QString written;
    if (!writeTextFile(path, content, &written)) {
        if (error)
            *error = written;
        return QString();
    }
    return QStringLiteral("已导出：%1（%2 字节，份数 %3）")
        .arg(path)
        .arg(content.size())
        .arg(printSettings_.copies);
}

void MainWindow::seedPrintSettings()
{
    if (printSettingsReady_)
        return;
    const PaperPreset &paper = currentPaper();
    // 耗材 paperType → 原版纸张类型下拉：
    //   0 连续 / 1 间隙 / 12 黑标 / 13,14 黑标卡纸·卡贴
    switch (paper.paperType) {
    case 0: printSettings_.paper = PrintPaperKind::Continuous; break;
    case 12: printSettings_.paper = PrintPaperKind::BlackMark; break;
    case 13:
    case 14: printSettings_.paper = PrintPaperKind::BlackCardSticker; break;
    default: printSettings_.paper = PrintPaperKind::Gap; break;
    }
    if (printSettings_.paper == PrintPaperKind::Continuous) {
        printSettings_.gap = 0;
    } else if (paper.hasDieCutGap) {
        printSettings_.gap = qBound(0, int(qRound(paper.dieCutGap)), 8);
    } else {
        printSettings_.gap = 3;
    }
    printSettingsReady_ = true;
}

void MainWindow::openPrintSettings()
{
    seedPrintSettings();

    PrintSettingsDialog dialog(printSettings_, this,
                               excelTable_.ok ? excelTable_.rows.size() : -1);
    if (dialog.exec() != QDialog::Accepted)
        return;
    printSettings_ = dialog.settings();

    const QString kind = printSettings_.paper == PrintPaperKind::Continuous
                             ? QStringLiteral("连续")
                         : printSettings_.paper == PrintPaperKind::BlackMark
                             ? QStringLiteral("黑标")
                         : printSettings_.paper == PrintPaperKind::BlackCardSticker
                             ? QStringLiteral("黑标卡纸/卡贴")
                             : QStringLiteral("间隙");
    const QString gapName = printSettings_.paper == PrintPaperKind::BlackMark
                                ? QStringLiteral("黑标高度")
                                : QStringLiteral("间隙");

    QString error;
    if (printSettings_.excelRange) {
        if (!excelTable_.ok) {
            QMessageBox::warning(
                this, QStringLiteral("Excel打印范围"),
                QStringLiteral("还没导入 Excel 表。\n"
                               "先在「对象」面板点「Excel」选一张表，把对象绑到列上；"
                               "取消勾选「Excel打印范围」则只打印当前这一张。"));
            return;
        }
        // 连续打印前把「要出多少张」说清楚：一次误点就是几十张标签。
        QVector<int> rows;
        QString rangeError;
        if (!parseExcelPrintRange(printSettings_.excelRangeText, excelTable_.rows.size(), &rows,
                                  &rangeError)) {
            QMessageBox::warning(this, QStringLiteral("Excel打印范围"),
                                 QStringLiteral("「%1」不可用：%2\n（表里共 %3 行数据）")
                                     .arg(printSettings_.excelRangeText, rangeError)
                                     .arg(excelTable_.rows.size()));
            return;
        }
        if (rows.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("Excel打印范围"),
                                 QStringLiteral("表里没有数据行，没有可打的。"));
            return;
        }
        int total = 0;
        for (int row : rows)
            total += printSettings_.excelCopies
                         ? excelRowCopies(excelTable_, row, printSettings_.copies)
                         : printSettings_.copies;
        if (QMessageBox::question(
                this, QStringLiteral("Excel 连续打印"),
                QStringLiteral("按 Excel 逐行打印 %1 行（表第 %2 行开始），共 %3 张。\n\n继续吗？")
                    .arg(rows.size())
                    .arg(rows.isEmpty() ? 0 : rows.first() + 1)
                    .arg(total),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            != QMessageBox::Yes) {
            return;
        }
        if (!printExcelRows(printSettings_, &error)) {
            // 用户点了「取消」：标签都按请求停了，这不是故障，别弹错误框。
            if (printCancelRequested_) {
                status(QStringLiteral("Excel 连续打印已取消"), 8000);
            } else {
                status(QStringLiteral("Excel 连续打印中断"), 10000);
                QMessageBox::critical(this, QStringLiteral("Excel 连续打印中断"), error);
            }
            return;
        }
        status(QStringLiteral("已按 Excel 逐行打印 %1 行，共 %2 张 · %3 %4 mm · 浓度 %5")
                   .arg(rows.size())
                   .arg(total)
                   .arg(kind, gapName)
                   .arg(printSettings_.gap)
                   .arg(printSettings_.density),
               10000);
        return;
    }

    if (!printToDevice(printSettings_, &error)) {
        // 单张路径没有取消入口；这个分支只是防止取消位残留时误报故障。
        if (printCancelRequested_) {
            status(QStringLiteral("打印已取消"), 8000);
        } else {
            status(QStringLiteral("打印失败"), 8000);
            QMessageBox::critical(this, QStringLiteral("打印失败"), error);
        }
        return;
    }
    status(QStringLiteral("已打印 %1 份 · %2 · %3 %4 mm · 浓度 %5 · 水平 %6 / 垂直 %7 mm")
               .arg(printSettings_.copies)
               .arg(kind, gapName)
               .arg(printSettings_.gap)
               .arg(printSettings_.density)
               .arg(printSettings_.hOffsetMm, 0, 'g', 3)
               .arg(printSettings_.vOffsetMm, 0, 'g', 3),
           8000);
}

QString MainWindow::dumpPrintSettings(const QString &shotPath)
{
    seedPrintSettings();
    PrintSettingsDialog dialog(printSettings_, this);
    dialog.setModal(false);
    dialog.show();
    QApplication::processEvents();
    QApplication::processEvents();

    QString saved = QStringLiteral("未截图");
    if (!shotPath.isEmpty()) {
        const QPixmap pix = dialog.grab();
        saved = pix.save(shotPath)
                    ? QStringLiteral("已存 %1（%2x%3 px）").arg(shotPath).arg(pix.width()).arg(pix.height())
                    : QStringLiteral("写入失败 %1").arg(shotPath);
    }
    dialog.close();
    return saved;
}

namespace {

// 「打印设置 → 确定」的 HID 直出链路：画布光栅成 8 px/mm 的 PNG，再交给
// supvan-hid（Go USB 打印助手）发协议块。转置、384 点头轴压缩、
// 0.8 mm 走纸补偿、结束判定都在 supvan-hid 里，GUI 只负责把画布画成它认识的图。
QString supvanHidPath()
{
    for (const char *name : {"SUPVAN_HID", "SUPVAN_T50PNG"}) {
        const QString fromEnv = qEnvironmentVariable(name);
        if (!fromEnv.isEmpty() && QFileInfo(fromEnv).isExecutable())
            return fromEnv;
    }
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + QStringLiteral("/supvan-hid"),
        appDir + QStringLiteral("/../supvan-hid/supvan-hid"),
        appDir + QStringLiteral("/../../supvan-hid/supvan-hid"),
        QStringLiteral("/usr/libexec/supvan/supvan-hid"),
        QStringLiteral("/usr/local/lib/supvan/supvan-hid"),
        // 旧名仅用于兼容旧发行包或旧脚本；新路径优先。
        appDir + QStringLiteral("/t50png/t50png"),
        appDir + QStringLiteral("/../t50png/t50png"),
        appDir + QStringLiteral("/../../t50png/t50png"),
        QStringLiteral("/usr/local/lib/supvan/t50png"),
    };
    for (const QString &candidate : candidates) {
        const QFileInfo info(candidate);
        if (info.isFile() && info.isExecutable())
            return info.absoluteFilePath();
    }
    return QString();
}

// 普通模式：128 硬二值。打印机只有 1 bpp，光栅必须在送设备前定死黑白，
// 否则 supvan-hid 里再做一次阈值，抗锯齿灰边会变成断笔。
QImage binarizeGray(const QImage &gray)
{
    return gray.convertToFormat(QImage::Format_Mono, Qt::ThresholdDither)
        .convertToFormat(QImage::Format_RGB32);
}

// 灰度模式：原版 PrintSettingsVO.GrayscaleMode 只对彩图生效——
// GrayImage → 对比度 1.0629921 → Sharpen（短边 < 640 px）→ dither。
// 这里省掉锐化（画布文字已经是矢量），保留对比度和 Floyd–Steinberg 抖动。
QImage ditherGray(const QImage &gray)
{
    const int w = gray.width();
    const int h = gray.height();
    if (w <= 0 || h <= 0)
        return gray;
    constexpr double kContrast = 1.0629921;
    QVector<double> values(w * h);
    for (int y = 0; y < h; ++y) {
        const uchar *line = gray.constScanLine(y);
        for (int x = 0; x < w; ++x)
            values[y * w + x] = qBound(0.0, (line[x] - 128.0) * kContrast + 128.0, 255.0);
    }
    QImage out(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const double old = values[y * w + x];
            const bool black = old < 128.0;
            line[x] = black ? qRgb(0, 0, 0) : qRgb(255, 255, 255);
            const double error = old - (black ? 0.0 : 255.0);
            const auto spread = [&](int nx, int ny, double factor) {
                if (nx >= 0 && nx < w && ny >= 0 && ny < h)
                    values[ny * w + nx] += error * factor;
            };
            spread(x + 1, y, 7.0 / 16.0);
            spread(x - 1, y + 1, 3.0 / 16.0);
            spread(x, y + 1, 5.0 / 16.0);
            spread(x + 1, y + 1, 1.0 / 16.0);
        }
    }
    return out;
}

// 画布 → 8 px/mm 单色光栅。偏移、灰度、翻转都在这一步定死；
// 打印与 `--print-raster-shot` 取证共用，保证看到的图就是送设备的图。
// feedAlongPageWidth：走纸轴是画布页的「宽」时要把光栅转 90°（supvan-hid 认的是
// 「宽 = 头轴、高 = 走纸」，见 MainWindow::feedAlongPageWidth 的注释）。
QImage buildPrintRaster(const PaperPreset &paper, const QVector<LabelText> &texts,
                        const QVector<LabelText> &barcodes, const QVector<PdfImage> &images,
                        const PrintSettings &settings, bool feedAlongPageWidth = false)
{
    if (paper.tapeWidthMm <= 0.1 || paper.tapeLengthMm <= 0.1)
        return QImage();
    // 8 px/mm = 原版画布与 cal11 校准图的口径。先按 4 倍画再平滑缩回来：
    // 小字号在 1 bpp 上靠超采样保住笔画，直接低分辨率二值会把字打豁。
    constexpr int kPxPerMm = 8;
    constexpr int kSupersample = 4;
    const int outW = qMax(1, qRound(paper.tapeWidthMm * kPxPerMm));
    const int outH = qMax(1, qRound(paper.tapeLengthMm * kPxPerMm));

    QImage big(outW * kSupersample, outH * kSupersample, QImage::Format_RGB32);
    big.fill(Qt::white);
    {
        QPainter painter(&big);
        // 水平/垂直偏移就是整幅内容在纸上的平移（mm，右/下为正）。
        painter.translate(settings.hOffsetMm * kPxPerMm * kSupersample,
                          settings.vOffsetMm * kPxPerMm * kSupersample);
        paintLabelToPage(painter, paper, texts, barcodes, images, kPxPerMm * kSupersample);
    }
    QImage raster = big.scaled(outW, outH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                        .convertToFormat(QImage::Format_Grayscale8);
    raster = settings.grayscale ? ditherGray(raster) : binarizeGray(raster);

    // 打印设置里的「翻转」是内容级的：0 无 / 1 水平 / 2 垂直 / 3 水平垂直。
    if (settings.flip >= 1 && settings.flip <= 3) {
        // QImage::flipped 从 Qt 6.9 才提供；Qt 6.4（Debian/Ubuntu）使用等价的镜像变换。
        const bool horizontal = settings.flip & 1;
        const bool vertical = settings.flip & 2;
        raster = raster.mirrored(horizontal, vertical);
    }
    // 走纸轴是页宽时转 90°：supvan-hid 认的是「宽 = 头轴、高 = 走纸」。
    // 50×30 白标（页 50×30、带宽 50）不转 —— 那条路真机已验证；转的是 T51021/02F 那种
    // （页 38×25、带宽 25、标签长 38，走纸沿 38mm 那条边）。
    // 90° 是最近邻，不会引入插值误差（QImage::transformed 默认 FastTransformation）。
    if (feedAlongPageWidth)
        raster = raster.transformed(QTransform().rotate(90));
    return raster;
}

QString processTail(const QByteArray &raw)
{
    const QString text = QString::fromUtf8(raw).trimmed();
    return text.size() > 800 ? text.right(800) : text;
}

} // namespace

int MainWindow::effectiveRehomeMode() const
{
    if (rehomeMode_ >= 0)
        return rehomeMode_;
    // 自动：带尾巴的耗材（T51021 那种 38mm 标签 + 40mm 尾巴）只在整批第一张复位，
    // 免得每张都去尾巴那段找间隙把设备惹报警；其余耗材维持一直以来的「每张都复位」。
    const PaperPreset &media = currentPaper();
    return media.tapeTailLength > 0.1 ? 1 : 0;
}

// GetSPMaterialTypeCode（Supvan.UsbDev.frmLibUsbPrintCrt，token 0x060002b5）的映射：
// 0(连续)→1、1(间隙)→2、5(卡纸/卡贴)→3、其它→1。
int MainWindow::materialCodeForPaperType(int paperType)
{
    if (paperType == 1)
        return 2;
    if (paperType == 5)
        return 3;
    return 1;
}

bool MainWindow::printRaster(const QImage &raster, const PrintSettings &settings, int copies,
                             const QString &what, bool rehome, QString *error)
{
    const auto fail = [error](const QString &text) {
        if (error) *error = text;
        return false;
    };

    const QString tool = supvanHidPath();
    if (tool.isEmpty()) {
        return fail(QStringLiteral("找不到 USB 打印助手 supvan-hid。\n"
                                   "请完整安装 supvan-client，或用环境变量 SUPVAN_HID 指定路径。"));
    }
    if (raster.isNull())
        return fail(QStringLiteral("光栅生成失败"));

    QTemporaryDir dir(QDir::tempPath() + QStringLiteral("/supvan-print-XXXXXX"));
    if (!dir.isValid())
        return fail(QStringLiteral("无法创建临时目录：%1").arg(dir.errorString()));
    const QString pngPath = dir.filePath(QStringLiteral("label.png"));
    if (!raster.save(pngPath, "PNG"))
        return fail(QStringLiteral("光栅写入失败：%1").arg(pngPath));

    // 姿态与轴向沿用 cal11 的定案：走纸 = 页高（50×30 的 30 mm 那条先出），
    // 头轴 = 页宽，超过 384 点由 supvan-hid 压进来。
    QStringList args;
    args << QStringLiteral("--png") << pngPath
         << QStringLiteral("--feed") << QStringLiteral("y")
         << QStringLiteral("--head-dots") << QStringLiteral("384")
         << QStringLiteral("--rotate") << QStringLiteral("180")
         << QStringLiteral("--flip") << QStringLiteral("y")
         << QStringLiteral("--zero-margin")
         << QStringLiteral("--deepness") << QString::number(qBound(1, settings.density, 8))
         << QStringLiteral("--wait") << QStringLiteral("time");
    // 耗材类型声明（原版 DoPrint 在 START_PRINT 之前必发 SET_MAT(26)）：
    // 不发这条，设备不知道换了纸，间隙/尾巴它只能按上一次的来。
    if (setMatCode_ != 0) {
        const int code = setMatCode_ > 0 ? setMatCode_
                                        : materialCodeForPaperType(currentPaper().paperType);
        args << QStringLiteral("--set-mat") << QString::number(code);
    }
    // 耗材复位（MAT_RST：退回 + 找间隙）不是每次都做：带尾巴的耗材只在整批第一张做
    // （见 effectiveRehomeMode 的注释）。supvan-hid 侧默认 --rehome=true。
    // 同一份数里第 2 份起也不再复位 —— 设备自己会把纸送到下一张（原版 T50Pro 那条路
    // 根本没有复位命令，靠的就是这个）。
    QStringList argsRepeat = args;
    argsRepeat << QStringLiteral("--rehome=false");
    if (!rehome)
        args = argsRepeat;

    const int total = qBound(1, copies, 9999);
    for (int copy = 1; copy <= total; ++copy) {
        // 「取消」= 打完正在出纸的这张后停：循环开头检查，不打断 supvan-hid 正在打的。
        if (printCancelRequested_)
            return fail(QStringLiteral("已取消"));
        if (total > 1)
            status(what.isEmpty() ? QStringLiteral("正在打印第 %1/%2 份…").arg(copy).arg(total)
                                  : QStringLiteral("%1 · 第 %2/%3 份…").arg(what).arg(copy).arg(total),
                   0);
        else
            status(what.isEmpty() ? QStringLiteral("正在打印…") : what, 0);
        QApplication::processEvents();

        QProcess process;
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(tool, copy == 1 ? args : argsRepeat);
        if (!process.waitForStarted(10000)) {
            return fail(QStringLiteral("无法启动 supvan-hid：%1\n%2")
                            .arg(process.errorString(), tool));
        }
        // 走纸 30 mm / 60 mm/s 只要几百毫秒，supvan-hid 的 --wait time 还要多等 2 s；
        // 120 s 足够覆盖重试和 USB 忙，真卡死就杀掉，别把界面永远挂住。
        if (!process.waitForFinished(120000)) {
            process.kill();
            process.waitForFinished(2000);
            return fail(QStringLiteral("打印超时（120 s）：%1").arg(tool));
        }
        if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
            const QString out = processTail(process.readAll());
            return fail(out.isEmpty()
                            ? QStringLiteral("supvan-hid 退出码 %1").arg(process.exitCode())
                            : QStringLiteral("supvan-hid 失败（退出码 %1）：\n%2")
                                  .arg(process.exitCode())
                                  .arg(out));
        }
        if (total > 1)
            QThread::msleep(150);
    }
    return true;
}

bool MainWindow::printToDevice(const PrintSettings &settings, QString *error)
{
    const auto fail = [error](const QString &text) {
        if (error) *error = text;
        return false;
    };

    // 单张打印没有进度对话框，也就没有取消入口；清一下上一次连打留下的取消位。
    printCancelRequested_ = false;

    const PaperPreset paper = outputPaper();
    if (paper.tapeWidthMm <= 0.1 || paper.tapeLengthMm <= 0.1)
        return fail(QStringLiteral("页面尺寸无效：%1×%2 mm")
                        .arg(paper.tapeWidthMm, 0, 'g', 4)
                        .arg(paper.tapeLengthMm, 0, 'g', 4));

    // 多页（2026-12-04）：逐页光栅、按页顺序打印（自定口径，文档已注明）。
    // 复位策略：第一张按 printToDevice 原口径（effectiveRehomeMode），后续页只在
    // 「每张都复位」(=0) 时复位，与 Excel 连打同一套判断。
    storeCurrentPage();
    const int pageTotal = qMax(1, pages_.size());
    const int rehome = effectiveRehomeMode();
    for (int i = 0; i < pageTotal; ++i) {
        const QVector<CanvasItem> &pageItems =
            pages_.size() > i ? pages_.at(i).items : canvas_->texts();
        QVector<LabelText> texts;
        QVector<LabelText> barcodes;
        QVector<PdfImage> images;
        labelPartsFromItems(pageItems, canvas_->serialRowOffset(), &texts, &barcodes, &images);

        const QImage raster =
            buildPrintRaster(paper, texts, barcodes, images, settings, feedAlongPageWidth());
        if (raster.isNull())
            return fail(QStringLiteral("光栅生成失败：%1×%2 mm%3")
                            .arg(paper.tapeWidthMm, 0, 'g', 4)
                            .arg(paper.tapeLengthMm, 0, 'g', 4)
                            .arg(pageTotal > 1 ? QStringLiteral("（第 %1/%2 页）").arg(i + 1).arg(pageTotal)
                                               : QString()));

        const bool doRehome = (i == 0) ? (rehome != 2) : (rehome == 0);
        const QString what = pageTotal > 1
                                 ? QStringLiteral("第 %1/%2 页「%3」")
                                       .arg(i + 1).arg(pageTotal).arg(pages_.at(i).name)
                                 : QString();
        if (!printRaster(raster, settings, settings.copies, what, doRehome, error))
            return false;
        if (printCancelRequested_)
            break;
    }
    return true;
}

// Excel 逐行连续打印：范围里的每一行 → 填回画布 → 重新光栅 → 送出。
// 一行失败就停在该行并把行号说出来（已经打出去的标签用户自己看得见），
// 不静默跳过——连续打印最怕「少了一张但没人发现」。
bool MainWindow::printExcelRows(const PrintSettings &settings, QString *error)
{
    const auto fail = [error](const QString &text) {
        if (error) *error = text;
        return false;
    };

    if (!excelTable_.ok)
        return fail(QStringLiteral("还没导入 Excel 数据。\n"
                                   "先在「对象」面板点「Excel」选一张表并把对象绑到列上，"
                                   "再回到这里勾「Excel打印范围」。"));
    if (!canvas_)
        return fail(QStringLiteral("没有画布"));

    QVector<int> rows;
    QString rangeError;
    if (!parseExcelPrintRange(settings.excelRangeText, excelTable_.rows.size(), &rows, &rangeError))
        return fail(QStringLiteral("Excel打印范围「%1」：%2")
                        .arg(settings.excelRangeText, rangeError));
    if (rows.isEmpty())
        return fail(QStringLiteral("Excel 表里没有数据行，没有可打的。"));

    // 没有绑定就等于每行都打同一张：与其打一叠一样的标签，不如直接说清楚。
    int bound = 0;
    const QVector<CanvasItem> items = canvas_->texts();
    for (int i = 0; i < items.size(); ++i) {
        if (!canvas_->itemDataColumn(i).isEmpty())
            ++bound;
    }
    if (bound == 0)
        return fail(QStringLiteral("画布上还没有对象绑到 Excel 列。\n"
                                   "先导入表格并绑定（或勾「按画布对象从上到下自动分配」）。"));

    const PaperPreset paper = outputPaper();
    if (paper.tapeWidthMm <= 0.1 || paper.tapeLengthMm <= 0.1)
        return fail(QStringLiteral("页面尺寸无效：%1×%2 mm")
                        .arg(paper.tapeWidthMm, 0, 'g', 4)
                        .arg(paper.tapeLengthMm, 0, 'g', 4));

    // 清掉上一次连打留下的取消位（printRaster 是两条打印路径共用的）。
    printCancelRequested_ = false;

    // 进度对话框只在 GUI 打印时出现（CLI --print-excel 没有 MainWindow 界面）。
    // 模态 + setValue 自带 processEvents，「取消」一点就置位，循环里打完
    // 当前标签后停（printRaster 每份开头也会查这个位）。
    QProgressDialog progressDialog;
    QProgressDialog *progress = nullptr;
    if (isVisible()) {
        progressDialog.setParent(this);
        progressDialog.setWindowModality(Qt::WindowModal);
        progressDialog.setWindowTitle(QStringLiteral("Excel 连续打印"));
        progressDialog.setRange(0, rows.size());
        progressDialog.setMinimumDuration(0);
        progressDialog.setLabelText(QStringLiteral("准备打印…"));
        progressDialog.setCancelButtonText(QStringLiteral("取消"));
        connect(&progressDialog, &QProgressDialog::canceled, this, [this] {
            printCancelRequested_ = true;
            status(QStringLiteral("收到取消请求：打完当前标签后停"), 5000);
        });
        progress = &progressDialog;
    }

    // §10.40：序号对象第 n 行显示 SNText(SNIndex + n)（原版 labelSNIndex 递增那套）。
    // 行偏移前置到画布上，guard 保证任何出口（取消/失败/正常结束）都复位 0。
    struct SerialRowOffsetGuard {
        LabelCanvas *canvas;
        explicit SerialRowOffsetGuard(LabelCanvas *c) : canvas(c) {}
        ~SerialRowOffsetGuard() { if (canvas) canvas->setSerialRowOffset(0); }
    } serialOffsetGuard{canvas_};

    for (int n = 0; n < rows.size(); ++n) {
        if (printCancelRequested_)
            return fail(QStringLiteral("已取消"));
        const int rowIndex = rows.at(n);
        const QStringList &row = excelTable_.rows.at(rowIndex);
        const int filled = canvas_->applyExcelRow(excelTable_.headers, row);
        syncTextFormatButtons();
        if (filled == 0)
            return fail(QStringLiteral("Excel 第 %1 行没有可填的对象，已停在 %2/%3。")
                            .arg(rowIndex + 1)
                            .arg(n + 1)
                            .arg(rows.size()));
        canvas_->setSerialRowOffset(n);

        QVector<LabelText> texts;
        QVector<LabelText> barcodes;
        QVector<PdfImage> images;
        labelParts(&texts, &barcodes, &images);
        const QImage raster =
            buildPrintRaster(paper, texts, barcodes, images, settings, feedAlongPageWidth());
        if (raster.isNull())
            return fail(QStringLiteral("Excel 第 %1 行光栅生成失败。").arg(rowIndex + 1));

        const int copies = settings.excelCopies
                               ? excelRowCopies(excelTable_, rowIndex, settings.copies)
                               : settings.copies;
        const QString what = QStringLiteral("Excel 第 %1/%2 行（表第 %3 行）× %4 份")
                                 .arg(n + 1)
                                 .arg(rows.size())
                                 .arg(rowIndex + 1)
                                 .arg(copies);
        if (progress) {
            progress->setLabelText(what);
            progress->setValue(n);   // 自动 processEvents：取消点击在这里进来
            if (progress->wasCanceled())
                printCancelRequested_ = true;
        }
        // 复位策略：0 = 每张都复位（旧行为，50×30 验证过）；1 = 只在整批第一张复位；
        // 2 = 从不复位。自动档按介质有没有尾巴选（见 effectiveRehomeMode）。
        const int mode = effectiveRehomeMode();
        const bool rehome = mode == 2 ? false
                            : mode == 1 ? (n == 0)
                                        : true;
        QString reason;
        if (!printRaster(raster, settings, copies, what, rehome, &reason)) {
            return fail(QStringLiteral("%1 打印失败，已停在这一行：\n%2")
                            .arg(what, reason));
        }
        // 让画布把刚打过的这一行画出来，用户盯着屏幕就知道打到哪儿了。
        QApplication::processEvents();
    }
    // 最后一行打完才点的取消：标签都出去了，但按用户意图报「已取消」。
    if (printCancelRequested_)
        return fail(QStringLiteral("已取消"));
    return true;
}

// CLI 用：当前画布打一张（单张，走「打印设置 → 确定」同一条链路）。
bool MainWindow::printOnce(QString *error)
{
    if (!printSettingsReady_)
        seedPrintSettings();
    return printToDevice(printSettings_, error);
}

void MainWindow::setPrintCopies(int copies)
{
    // 不碰 printSettingsReady_：seedPrintSettings() 不会重置份数，先后顺序无所谓。
    printSettings_.copies = qBound(1, copies, 9999);
}

// CLI 用：按范围真的逐行送打印机（走「打印设置 → 确定」同一条链路，不含确认框）。
bool MainWindow::printExcelRange(const QString &range, int copies, QString *error)
{
    if (!printSettingsReady_)
        seedPrintSettings();
    printSettings_.excelRange = true;
    printSettings_.excelRangeText = range;
    // copies > 0：固定每行几份；copies < 0：按表里的「份数」列（等于勾上
    // 「打印份数按照Excel设置的份数」）；0 = 用当前对话框里的份数。
    if (copies > 0)
        printSettings_.copies = copies;
    else if (copies < 0)
        printSettings_.excelCopies = true;
    return printExcelRows(printSettings_, error);
}

// 取证：逐行生成「打印设置 → 确定」真正会送出的 8 px/mm 光栅，外加一个多页 PDF。
QString MainWindow::dumpExcelPrintPreview(const QString &range, const QString &outDir)
{
    if (!excelTable_.ok)
        return QStringLiteral("没有导入 Excel 表");
    if (!canvas_)
        return QStringLiteral("没有画布");

    QVector<int> rows;
    QString rangeError;
    if (!parseExcelPrintRange(range, excelTable_.rows.size(), &rows, &rangeError))
        return QStringLiteral("范围「%1」无效：%2").arg(range, rangeError);

    QDir dir(outDir.isEmpty() ? QStringLiteral("artifacts") : outDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral(".")))
        return QStringLiteral("建不了目录 %1").arg(dir.absolutePath());

    PrintSettings settings = printSettings_;
    if (!printSettingsReady_) {
        seedPrintSettings();
        settings = printSettings_;
    }
    const PaperPreset paper = outputPaper();
    QVector<PdfPageContent> pages;
    QStringList zplBlocks;
    QStringList tsplBlocks;
    QStringList lines;
    // §10.40：与 printExcelRows 同款行偏移（第 n 行 = SNText(SNIndex + n)），guard
    // 保证中途失败也复位 0。
    struct SerialRowOffsetGuard {
        LabelCanvas *canvas;
        explicit SerialRowOffsetGuard(LabelCanvas *c) : canvas(c) {}
        ~SerialRowOffsetGuard() { if (canvas) canvas->setSerialRowOffset(0); }
    } serialOffsetGuard{canvas_};
    for (int n = 0; n < rows.size(); ++n) {
        const int rowIndex = rows.at(n);
        const int filled = canvas_->applyExcelRow(excelTable_.headers, excelTable_.rows.at(rowIndex));
        if (filled == 0)
            return QStringLiteral("第 %1 行没有可填对象（前 %2 行已生成）")
                .arg(rowIndex + 1)
                .arg(n);
        canvas_->setSerialRowOffset(n);

        QVector<LabelText> texts;
        QVector<LabelText> barcodes;
        QVector<PdfImage> images;
        labelParts(&texts, &barcodes, &images);
        const QImage raster =
            buildPrintRaster(paper, texts, barcodes, images, settings, feedAlongPageWidth());
        if (raster.isNull())
            return QStringLiteral("第 %1 行光栅生成失败").arg(rowIndex + 1);

        qint64 black = 0;
        for (int y = 0; y < raster.height(); ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(raster.constScanLine(y));
            for (int x = 0; x < raster.width(); ++x) {
                if (qGray(line[x]) < 128)
                    ++black;
            }
        }
        const double ink = 100.0 * double(black) / (double(raster.width()) * raster.height());
        const QString file = dir.filePath(QStringLiteral("excel-print-row%1.png")
                                              .arg(rowIndex + 1, 2, 10, QLatin1Char('0')));
        const bool saved = raster.save(file, "PNG");
        lines << QStringLiteral("第 %1 行 → %2（%3×%4 px，墨点 %5% %6）")
                     .arg(rowIndex + 1)
                     .arg(file)
                     .arg(raster.width())
                     .arg(raster.height())
                     .arg(ink, 0, 'f', 2)
                     .arg(saved ? QString() : QStringLiteral("写入失败"));

        PdfPageContent page;
        page.texts = texts;
        page.barcodes = barcodes;
        page.images = images;
        pages.push_back(page);
        // ZPL/TSPL：一条标签一个完整块，直接接起来就是连续打印流（A3 份数同打印设置）。
        seedPrintSettings();
        zplBlocks << buildZpl(paper, texts + barcodes, 203, printSettings_.copies);
        tsplBlocks << buildTspl(paper, texts + barcodes, 203, printSettings_.copies);
    }

    // 多页 PDF：页尺寸与画布同向（02F = 38×25 mm），一页一行。
    const QString pdf = dir.filePath(QStringLiteral("excel-print-pages.pdf"));
    QString pdfError;
    if (exportPdfPagesFromPaper(paper, pages, pdf, &pdfError)) {
        lines << QStringLiteral("多页 PDF → %1（%2 页，%3×%4 mm）")
                     .arg(pdf)
                     .arg(pages.size())
                     .arg(paper.tapeWidthMm, 0, 'g', 4)
                     .arg(paper.tapeLengthMm, 0, 'g', 4);
    } else {
        lines << QStringLiteral("多页 PDF 失败：%1").arg(pdfError);
    }

    // 连续打印命令流：ZPL/TSPL 各一行一块，拼成一个文件（一张一行，不合并）。
    const QString zplPath = dir.filePath(QStringLiteral("excel-print-pages.zpl"));
    QFile zplFile(zplPath);
    if (zplFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        zplFile.write(zplBlocks.join(QString()).toUtf8());
        zplFile.close();
        lines << QStringLiteral("ZPL → %1（%2 张）").arg(zplPath).arg(zplBlocks.size());
    }
    const QString tsplPath = dir.filePath(QStringLiteral("excel-print-pages.tspl"));
    QFile tsplFile(tsplPath);
    if (tsplFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        tsplFile.write(tsplBlocks.join(QString()).toUtf8());
        tsplFile.close();
        lines << QStringLiteral("TSPL → %1（%2 张）").arg(tsplPath).arg(tsplBlocks.size());
    }
    return lines.join(QLatin1Char('\n'));
}

QString MainWindow::dumpPrintRaster(const QString &shotPath)
{
    seedPrintSettings();
    const PaperPreset paper = outputPaper();
    QVector<LabelText> texts;
    QVector<LabelText> barcodes;
    QVector<PdfImage> images;
    labelParts(&texts, &barcodes, &images);
    const QImage raster = buildPrintRaster(paper, texts, barcodes, images, printSettings_,
                                          feedAlongPageWidth());
    if (raster.isNull())
        return QStringLiteral("光栅生成失败：页面 %1×%2 mm")
            .arg(paper.tapeWidthMm, 0, 'g', 4)
            .arg(paper.tapeLengthMm, 0, 'g', 4);

    qint64 black = 0;
    for (int y = 0; y < raster.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(raster.constScanLine(y));
        for (int x = 0; x < raster.width(); ++x)
            if (qGray(line[x]) < 128)
                ++black;
    }
    const double inkPercent = 100.0 * double(black) / (double(raster.width()) * raster.height());

    QString saved = QStringLiteral("未保存");
    if (!shotPath.isEmpty()) {
        saved = raster.save(shotPath, "PNG")
                    ? QStringLiteral("已存 %1").arg(shotPath)
                    : QStringLiteral("写入失败 %1").arg(shotPath);
    }
    return QStringLiteral("%1（%2×%3 px，%4 px/mm，墨点 %5%）")
        .arg(saved)
        .arg(raster.width())
        .arg(raster.height())
        .arg(raster.width() / qMax(0.1, paper.tapeWidthMm), 0, 'g', 3)
        .arg(inkPercent, 0, 'f', 2);
}

QString MainWindow::dumpCanvasShot(const QString &shotPath, bool cleanSelection)
{
    if (!canvas_)
        return QStringLiteral("没有画布");
    // 取证时把选中框去掉：选框/手柄会盖到文字上，像素比对会被它污染。
    if (cleanSelection) {
        canvas_->clearSelection();
        QCoreApplication::processEvents();
    }
    const QPixmap pix = canvas_->grab();
    if (shotPath.isEmpty())
        return QStringLiteral("画布 %1×%2 px（未保存）").arg(pix.width()).arg(pix.height());
    if (!pix.save(shotPath, "PNG"))
        return QStringLiteral("写入失败 %1").arg(shotPath);
    return QStringLiteral("已存 %1（%2×%3 px，页面左上角在 (32,30)）")
        .arg(shotPath)
        .arg(pix.width())
        .arg(pix.height());
}

QString MainWindow::dumpWindowShot(const QString &shotPath)
{
    // 无头截图拿不到窗口管理器的「最大化」，先按目标机的 1920×1080 铺开再抓。
    setGeometry(0, 0, 1920, 1080);
    for (int i = 0; i < 6; ++i) {
        QCoreApplication::processEvents();
        QThread::msleep(40);
    }
    const QPixmap pix = grab();
    if (shotPath.isEmpty())
        return QStringLiteral("窗口 %1×%2 px（未保存）").arg(pix.width()).arg(pix.height());
    if (!pix.save(shotPath, "PNG"))
        return QStringLiteral("写入失败 %1").arg(shotPath);
    return QStringLiteral("已存 %1（%2×%3 px）").arg(shotPath).arg(pix.width()).arg(pix.height());
}

QString MainWindow::dumpExcelDialogShot(const QString &xlsxPath, const QString &shotPath)
{
    const ExcelTable table = readExcelTable(xlsxPath);
    if (!table.ok)
        return table.error;
    ExcelBindDialog dialog(table, QString(), this);
    dialog.show();
    QCoreApplication::processEvents();
    const QPixmap pix = dialog.grab();
    if (shotPath.isEmpty())
        return QStringLiteral("对话框 %1×%2 px（未保存）").arg(pix.width()).arg(pix.height());
    if (!pix.save(shotPath, "PNG"))
        return QStringLiteral("写入失败 %1").arg(shotPath);
    return QStringLiteral("已存 %1（%2×%3 px）").arg(shotPath).arg(pix.width()).arg(pix.height());
}

QString MainWindow::dumpCommandBarShot(const QString &shotPath)
{
    auto *bar = findChild<QFrame *>(QStringLiteral("commandBar"));
    if (!bar)
        return QStringLiteral("找不到命令条");
    const QPixmap pix = bar->grab();
    if (shotPath.isEmpty())
        return QStringLiteral("命令条 %1×%2 px（未保存）").arg(pix.width()).arg(pix.height());
    if (!pix.save(shotPath, "PNG"))
        return QStringLiteral("写入失败 %1").arg(shotPath);
    return QStringLiteral("已存 %1（%2×%3 px）").arg(shotPath).arg(pix.width()).arg(pix.height());
}

QString MainWindow::dumpUiMetrics()
{
    auto *bar = findChild<QFrame *>(QStringLiteral("commandBar"));
    if (!bar)
        return QStringLiteral("找不到命令条");
    QStringList rows;
    const QList<QToolButton *> buttons =
        bar->findChildren<QToolButton *>(QString(), Qt::FindDirectChildrenOnly);
    for (QToolButton *button : buttons) {
        const QImage img = button->icon().pixmap(22, 22).toImage();
        int ink = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                if (qAlpha(img.pixel(x, y)) > 40)
                    ++ink;
        rows << QStringLiteral("%1[icon=%2 ink=%3 text=%4 menu=%5]")
                    .arg(button->toolTip())
                    .arg(button->icon().isNull() ? QStringLiteral("n") : QStringLiteral("y"))
                    .arg(ink)
                    .arg(button->text().isEmpty() ? QStringLiteral("-") : button->text())
                    .arg(button->menu() ? QStringLiteral("y") : QStringLiteral("-"));
    }
    const int buttonCount = rows.size();
    // 「对象」页签的树：和画布是不是一份（选中的那条前面带 *）。
    if (objectTree_ && objectTree_->topLevelItemCount() > 0) {
        QTreeWidgetItem *root = objectTree_->topLevelItem(0);
        QStringList nodes;
        for (int j = 0; j < root->childCount(); ++j) {
            QTreeWidgetItem *child = root->child(j);
            nodes << QStringLiteral("%1%2")
                         .arg(child->font(0).bold() ? QStringLiteral("*") : QString(),
                              child->text(0));
        }
        rows << QStringLiteral("对象树[%1]: %2").arg(nodes.size()).arg(nodes.join(QStringLiteral(", ")));
    }
    return QStringLiteral("命令条 %1 个按钮：%2").arg(buttonCount).arg(rows.join(QStringLiteral(" ")));
}

// ── 导入TXT 的字节解码（原型自定口径）────────────────────────────────────
// BOM 优先（UTF-16 自动识别并吃掉、UTF-8 剥掉）；否则按 UTF-8 严格解码，
// 有错退 GB18030（原版 Windows 简中上读 ANSI 文本即 GB 家族；Qt6
// QStringConverter，按名字找 GB18030 需要带 ICU 的 Qt）。
QString decodeTextBytes(const QByteArray &bytes)
{
    if (bytes.isEmpty())
        return QString();
    QByteArray body = bytes;
    if (body.startsWith("\xFF\xFE") || body.startsWith("\xFE\xFF")) {
        QStringDecoder utf16(QStringDecoder::Utf16);
        return utf16.decode(body);
    }
    if (body.startsWith("\xEF\xBB\xBF"))
        body = body.mid(3);
    QStringDecoder utf8(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    const QString text = utf8.decode(body);
    if (!utf8.hasError())
        return text;
    QStringDecoder gb("GB18030", QStringConverter::Flag::Stateless);
    return gb.decode(body);
}

void MainWindow::printSystem()
{
    // 纸张先按画布页给出；最终以打印对话框里选定的页面为准。
    const PaperPreset paper = outputPaper();
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageSize(QPageSize(QSizeF(paper.tapeWidthMm, paper.tapeLengthMm),
                                  QPageSize::Millimeter, QString(), QPageSize::ExactMatch));
    printer.setFullPage(true);
    QPrintDialog dialog(&printer, this);
    dialog.setWindowTitle(QStringLiteral("打印标签"));
    if (dialog.exec() != QDialog::Accepted)
        return;
    paintLabelToPrinter(printer);
}

// 打印/预览共用绘制体（原 printSystem 的绘制段拆出，纸张旋转与绘制口径不变）。
void MainWindow::paintLabelToPrinter(QPrinter &printer)
{
    const PaperPreset paper = outputPaper();
    QPainter painter;
    if (!painter.begin(&printer)) {
        QMessageBox::critical(this, QStringLiteral("打印失败"), QStringLiteral("无法开始绘制"));
        return;
    }
    QVector<LabelText> texts;
    QVector<LabelText> barcodes;
    QVector<PdfImage> images;
    labelParts(&texts, &barcodes, &images);

    // 25 mm 宽的标签机只接受竖页（25×38 / 25×78），画布是横向的，
    // 于是整页转 90° 再画；页面本身已经由驱动按标签纸定好了。
    const QSizeF chosen = printer.pageLayout().pageSize().size(QPageSize::Millimeter);
    const bool devicePortrait = chosen.height() > chosen.width() + 0.5;
    const bool labelLandscape = paper.tapeWidthMm > paper.tapeLengthMm + 0.5;
    const int rotation = (devicePortrait && labelLandscape) ? kLabelPrintRotationDeg : 0;

    // 和导出 PDF 用同一套绘制：毫米坐标 × 打印机真实分辨率，不套页边距。
    // 原先这里是另一段「只画一行标题」的代码，画布上的对象一个都没进纸。
    const double dpi = qMax(72, printer.resolution());
    paintLabelToPageRotated(painter, paper, texts, barcodes, images, dpi / 25.4, rotation);
    painter.end();
    status(QStringLiteral("已绘制打印页（%1 dpi，%2×%3 mm 页%4，%5 个文本 / %6 个条码 / %7 张图片）")
               .arg(dpi)
               .arg(chosen.width(), 0, 'g', 4)
               .arg(chosen.height(), 0, 'g', 4)
               .arg(rotation ? QStringLiteral("，转 %1°").arg(rotation) : QString())
               .arg(texts.size()).arg(barcodes.size()).arg(images.size()),
           5000);
}

// 打印预览（A 组）：菜单文案原版原文；Qt 侧用 QPrintPreviewDialog 接打印
// 同一套绘制体，预览即所得。原版是 WPF 预览窗体，外观不照搬（原型自定挂接）。
void MainWindow::printPreview()
{
    const PaperPreset paper = outputPaper();
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageSize(QPageSize(QSizeF(paper.tapeWidthMm, paper.tapeLengthMm),
                                  QPageSize::Millimeter, QString(), QPageSize::ExactMatch));
    printer.setFullPage(true);
    QPrintPreviewDialog preview(&printer, this);
    preview.setWindowTitle(QStringLiteral("打印预览"));
    connect(&preview, &QPrintPreviewDialog::paintRequested, this,
            [this](QPrinter *p) { paintLabelToPrinter(*p); });
    preview.exec();
}

// ── 导入三项（菜单「文件→导入」，文案为原版原文；行为是原型自定挂接）──────

// 导入本机文件：原型口径 = 与功能区「图片·来自文件」同一个入口（图片类型；
// Word/PDF 等其它类型不在原型范围，见菜单状态提示）。
void MainWindow::importLocalFile()
{
    handleRibbonCommand(QStringLiteral("layout.image"));
}

// ── 导入 Word / 导入 PDF（2026-12-09，原版 ImportWord_Click / ImportPDF_Click
// 的同构还原）──────────────────────────────────────────────────────────────
// 原版两入口同构：OpenFileDialog（多选）→ 按页渲染成位图（Word = Aspose.Words
// 200 DPI PNG；PDF = Aspose.Pdf JpegDevice）→ 逐张 CreateNewSubPage → 每页一个
// DrawImage（缩放到可打印区）→ SelectTabPage(0) 回第一页。原型产物同构
//（每页一张整版图、逐页建子页插图、完成后回第一页），渲染源不同（importdoc.h
// 已注明）：PDF = Qt6::Pdf（未链接时状态栏提示）；Word = .docx 内容导入
//（文本段落+内嵌图片按页重排，不是原版的版面渲染；.doc 不支持）。
// 落图口径：对象框 = 可打印区全域（原版 DrawImage.Bounds = PaperAvailableBounds，
// il=744 set_Bounds），等比图贴进框内居中（原型 addImage 走图片既有链路）。
void MainWindow::importWordFile()
{
    if (!canvas_) {
        status(QStringLiteral("没有画布"), 3000);
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入Word"), QString(),
        QStringLiteral("Word 文档 (*.docx);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    const double pxPerMm = 8.0; // 画布同款 8 px/mm，出图分辨率与自检口径一致
    const int wpx = qMax(64, qRound((pageWidthMm_ - 2.0) * pxPerMm));
    const int hpx = qMax(64, qRound((pageHeightMm_ - 2.0) * pxPerMm));
    const ImportResult result = importDocxToImages(path, wpx, hpx);
    if (!result.ok) {
        QMessageBox::warning(this, QStringLiteral("导入Word"), result.error);
        return;
    }
    storeCurrentPage();
    const QRectF box(1.0, 1.0, qMax(4.0, pageWidthMm_ - 2.0),
                     qMax(4.0, pageHeightMm_ - 2.0));
    for (int i = 0; i < result.pages.size(); ++i) {
        if (i > 0) {
            createNewSubPage();
        } else {
            // 第一页：直接落到当前画布。
            canvas_->addImage(box, result.pages.at(i).image);
        }
        if (i > 0)
            canvas_->addImage(box, result.pages.at(i).image);
    }
    if (result.pages.size() > 1)
        switchToPage(0); // 原版 il=954 SelectTabPage(0) 回第一页
    status(QStringLiteral("已导入 Word：%1（%2 页内容）")
               .arg(QFileInfo(path).fileName()).arg(result.pages.size()), 4000);
}

void MainWindow::importPdfFile()
{
#ifdef SUPVAN_HAVE_QTPDF
    if (!canvas_) {
        status(QStringLiteral("没有画布"), 3000);
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入PDF"), QString(),
        QStringLiteral("PDF 文档 (*.pdf);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    const ImportResult result = importPdfToImages(path, 200.0);
    if (!result.ok) {
        QMessageBox::warning(this, QStringLiteral("导入PDF"), result.error);
        return;
    }
    storeCurrentPage();
    const QRectF box(1.0, 1.0, qMax(4.0, pageWidthMm_ - 2.0),
                     qMax(4.0, pageHeightMm_ - 2.0));
    for (int i = 0; i < result.pages.size(); ++i) {
        if (i > 0)
            createNewSubPage();
        canvas_->addImage(box, result.pages.at(i).image);
    }
    if (result.pages.size() > 1)
        switchToPage(0);
    status(QStringLiteral("已导入 PDF：%1（%2 页）")
               .arg(QFileInfo(path).fileName()).arg(result.pages.size()), 4000);
#else
    status(QStringLiteral("导入PDF：本构建未链接 QtPdf，无法导入"), 5000);
#endif
}

// ── 存储模板到打印机（2026-12-09，frmPrintProtocolTemplateSetting 还原）──
void MainWindow::storeTemplateToPrinter()
{
    TemplateStorageDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    // menuItemPrintProtocol_Click：读五属性写 PrintConfig（TemplateName/Speed/
    // Copy/Density/Offset×DPI/FlipType=rotate?3:0/StorageLocation/Language）
    // 后走 PrintDriver_ZPL 下发。设备协议无真机 → 只报告参数（未验证挂账）。
    status(QStringLiteral("模板存储：%1 → %2（%3），下发动作未经真机验证")
               .arg(dialog.templateName(),
                    dialog.storageLocation(),
                    dialog.language()), 6000);
}

// ── 编辑脚本（2026-12-09，frmPrintScriptSetting 还原）──────────────────
void MainWindow::editPrintScript()
{
    ScriptsDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    status(QStringLiteral("脚本已生成：%1.py/.zpl（协议字节流占位，未验证）")
               .arg(dialog.templateName()), 6000);
}

// ── 多色打印（2026-12-09，tsmPrintChromatic_Click + frmOEMPrintCrt 还原）──
void MainWindow::printChromatic()
{
    if (!canvas_) {
        status(QStringLiteral("没有画布"), 3000);
        return;
    }
    // 分色统计：按原版 Color2Enum/Distinct 口径对画布对象的真实颜色去重。
    // 原型的颜色只有 Raw 对象的 A/B 与区域反色（单色机模型），其余对象黑——
    // 统计结果会如实反映这一点。
    QStringList colors;
    const auto addColor = [&colors](const QColor &c) {
        const QString name = c.name(QColor::HexRgb);
        if (!colors.contains(name))
            colors << name;
    };
    for (const CanvasItem &item : canvas_->texts()) {
        if (item.kind == CanvasKind::Raw) {
            if (item.markPath.isValid())
                addColor(item.markColorA);
            if (item.markPathB.isValid())
                addColor(item.markColorB);
        }
    }
    ChromaticPrintDialog dialog(colors,
                                QStringLiteral("%1×%2 mm").arg(pageWidthMm_).arg(pageHeightMm_),
                                this);
    dialog.exec();
}

// ── 锁定/解锁（2026-12-09，PaintDocument.Lock/Unlock 还原）──────────────
void MainWindow::lockSelectedObjects()
{
    const bool done = canvas_ && canvas_->lockSelection();
    status(done ? QStringLiteral("已锁定选中对象（锁定 = 不可拖动/缩放/删除）")
                : QStringLiteral("锁定：先选中对象（原版仅作用于选中对象）"), 3000);
}

void MainWindow::unlockSelectedObjects()
{
    const bool done = canvas_ && canvas_->unlockSelection();
    status(done ? QStringLiteral("已解锁选中对象")
                : QStringLiteral("解锁：先选中对象（原版仅作用于选中对象）"), 3000);
}

// ── 「属性」（2026-12-09，ShowDrawObjectProperty 按类型分发还原）────────
// 反编译分支表（_paintdocument.cs）：DrawText→TextForm、DrawPathText→
// PathTextForm、DrawBarCode→GS1CodeForm/BarCodeFormEx、DrawCable→CableForm、
// DrawDecorativeFrame/DrawTagMark/DrawPowerIdentification→RectangleForm、
// DrawDatetime→DateTimeForm、DrawSerialNumber→SerialNumberForm、DrawTable→
// TableForm、DrawOleObject→OleObjectDialog、DrawRfid→RfidForm、DrawImage→
// ImageForm、DrawArrangeText→ArrangeTextForm、DrawTerminalStrip→
// TerminalStripForm。原型按 kind 映射到各自的专属对话框（复用双击编辑）。
void MainWindow::showObjectProperty(int index)
{
    if (!canvas_)
        return;
    const QVector<CanvasItem> items = canvas_->texts();
    if (index < 0 || index >= items.size())
        return;
    const CanvasItem &item = items.at(index);
    switch (item.kind) {
    case CanvasKind::Text:
        // 原版 TextForm：文本内容/字体对话框。原型的文本属性 = 内联编辑 +
        // 数据源（共享变量），走数据源对话框（ShowDrawObjectProperty 对
        // DrawText 也带数据源页，§10.41）。
        editDataSource(index);
        break;
    case CanvasKind::Barcode: {
        // BarCodeFormEx 复刻：条码对话框预填当前对象（内容/码制/设置页字段），
        // 确定后 patchItem 写回（原版 PathTextForm/CableForm 的 Clone→写回语义）。
        BarcodeDialog dialog(this);
        dialog.setContent(item.text);
        dialog.setZxingFormat(item.barcodeFormat);
        dialog.setRotationDeg(item.rotationDeg);
        dialog.setPureBarcode(item.barcodePureBarcode);
        dialog.setExcursionMm(item.barcodeExcursionMm);
        dialog.setAlign(item.barcodeAlign);
        dialog.setCharSize(item.barcodeCharSize);
        dialog.setShowStartEndChars(item.barcodeShowStartEndChars);
        dialog.setPositionMm(item.boxMm.topLeft());
        dialog.setSizeMm(item.boxMm.size());
        if (dialog.exec() != QDialog::Accepted)
            return;
        CanvasItem next = item;
        next.text = dialog.content();
        next.barcodeFormat = dialog.zxingFormat();
        next.rotationDeg = dialog.rotationDeg();
        next.barcodePureBarcode = dialog.pureBarcode();
        next.barcodeExcursionMm = dialog.excursionMm();
        next.barcodeAlign = dialog.align();
        next.barcodeCharSize = dialog.charSize();
        next.barcodeShowStartEndChars = dialog.showStartEndChars();
        next.boxMm = QRectF(dialog.positionMm(), dialog.sizeMm());
        canvas_->patchItem(index, next);
        status(QStringLiteral("已更新条码属性"), 2500);
        break;
    }
    case CanvasKind::Table:
        openTableProperty();
        break;
    case CanvasKind::DateTime:
        insertDateTimeObject(index);
        break;
    case CanvasKind::Serial:
        insertSerialObject(index);
        break;
    case CanvasKind::ArrangeText:
        editArrangeTextObject(index);
        break;
    case CanvasKind::Cable:
        insertCableObject(index);
        break;
    case CanvasKind::Mark:
        // 原版 DrawTagMark → RectangleForm（形状属性），原型标识无对话框 →
        // 状态栏注明（分支表原文如此）。
        status(QStringLiteral("标识对象：原版属性走 RectangleForm，原型未建"), 4000);
        break;
    case CanvasKind::Image:
        // 原版 ImageForm：图片框/比例。原型图片属性 = 重选图片文件。
        importLocalFile();
        break;
    case CanvasKind::Raw:
        status(item.shearBoxKind >= 0
                   ? QStringLiteral("剪切框：路径数据未取证，无可编辑属性")
                   : QStringLiteral("原版专有对象：rawJson 保真显示，无属性窗"),
               4000);
        break;
    default:
        status(QStringLiteral("该对象类型没有属性窗（原版分支表无此项）"), 3500);
        break;
    }
}

// 导入TXT：整份文件成一个文本对象，放可打印区左上（inset 1 mm）、横向拉满，
// 再按内容收框高。解码口径见 decodeTextBytes。
void MainWindow::importTxtFile()
{
    if (!canvas_) {
        status(QStringLiteral("没有画布"), 3000);
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入TXT"), QString(),
        QStringLiteral("文本文件 (*.txt);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, QStringLiteral("导入TXT"),
                             QStringLiteral("无法读取：%1").arg(path));
        return;
    }
    const QString text = decodeTextBytes(file.readAll());
    if (text.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入TXT"),
                             QStringLiteral("文件是空的：%1").arg(path));
        return;
    }
    const double w = qMax(4.0, pageWidthMm_ - 2.0);
    canvas_->addText(QRectF(1.0, 1.0, w, 5.0), text);
    canvas_->fitSelectionToText();
    status(QStringLiteral("已导入 TXT：%1（%2 字符）")
               .arg(QFileInfo(path).fileName()).arg(text.size()), 4000);
}

// 导入Excel：一份表 → 一个表格对象（首行 = 表头）。读法与「Excel 数据绑定」
// 同一套（readExcelTable：.xlsx/.xls/.csv/.txt）。addTable 一次 pushUndo、
// setTableCellText 不进栈 → 整次导入一个撤销。超过 10000 格拒导（防大表卡画布）。
void MainWindow::importExcelFile()
{
    if (!canvas_) {
        status(QStringLiteral("没有画布"), 3000);
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入Excel"), QString(),
        QStringLiteral("表格 (*.xlsx *.xls *.csv *.txt);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    const ExcelTable table = readExcelTable(path);
    if (!table.ok) {
        QMessageBox::warning(this, QStringLiteral("导入Excel"), table.error);
        return;
    }
    if (table.headers.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入Excel"),
                             QStringLiteral("表里没有表头行：%1").arg(path));
        return;
    }
    const int rows = table.rows.size() + 1;
    const int cols = table.headers.size();
    if (rows * cols > 10000) {
        QMessageBox::warning(this, QStringLiteral("导入Excel"),
                             QStringLiteral("%1×%2 = %3 格，超过 10000 格上限")
                                 .arg(rows).arg(cols).arg(rows * cols));
        return;
    }
    // 表建在可打印区左上：格宽 12 mm、行高 6 mm 起步，超出页面按页夹住
    //（addTable 里还会 clampToPrintable 再夹一次）。
    const double w = qMin(pageWidthMm_ - 2.0, qMax(12.0, cols * 12.0));
    const double h = qMin(pageHeightMm_ - 2.0, rows * 6.0);
    canvas_->addTable(QRectF(1.0, 1.0, w, h), rows, cols);
    const int index = canvas_->selectedText();
    for (int c = 0; c < cols; ++c)
        canvas_->setTableCellText(index, 0, c, table.headers.at(c));
    for (int r = 0; r < table.rows.size(); ++r) {
        const QStringList &row = table.rows.at(r);
        for (int c = 0; c < cols && c < row.size(); ++c)
            canvas_->setTableCellText(index, r + 1, c, row.at(c));
    }
    status(QStringLiteral("已导入 Excel：%1（%2%3 列，%4 行数据）")
               .arg(QFileInfo(path).fileName())
               .arg(table.sheetName.isEmpty()
                        ? QString()
                        : QStringLiteral("工作表 %1，").arg(table.sheetName))
               .arg(cols)
               .arg(table.rows.size()), 5000);
}

// ── 查找/替换（A 组）：原版窗体 FindingAndReplaceForm 内部未取证——对话框按
// 原型最小集实装（非模态：查找内容/替换为 + 查找下一个/替换/全部替换）。
// 游标 findCursor_ = 「上一命中之后」（findFrom 含 from 本身，存时把 pos 推过
// 词尾，再按不重复报同一处）；找不到回起点（不自动绕圈）；替换目标 = 当前
// 高亮那一处（从「游标 − 词长」原位重找，词/文本变过就顺延下一处，不盲改）；
// 替换后自动前进高亮下一处；全部替换一次撤销。

void MainWindow::openFind(bool withReplace)
{
    if (!canvas_) {
        status(QStringLiteral("没有画布"), 3000);
        return;
    }
    if (!findDialog_) {
        findDialog_ = new QDialog(this);
        findDialog_->setWindowTitle(QStringLiteral("查找和替换"));
        auto *grid = new QGridLayout(findDialog_);
        grid->addWidget(new QLabel(QStringLiteral("查找内容:"), findDialog_), 0, 0);
        findEdit_ = new QLineEdit(findDialog_);
        grid->addWidget(findEdit_, 0, 1, 1, 3);
        auto *replaceLabel = new QLabel(QStringLiteral("替换为:"), findDialog_);
        replaceLabel->setObjectName(QStringLiteral("replaceLabel"));
        grid->addWidget(replaceLabel, 1, 0);
        replaceEdit_ = new QLineEdit(findDialog_);
        grid->addWidget(replaceEdit_, 1, 1, 1, 3);
        auto *buttons = new QHBoxLayout();
        auto *findButton = new QPushButton(QStringLiteral("查找下一个"), findDialog_);
        auto *replaceButton = new QPushButton(QStringLiteral("替换"), findDialog_);
        auto *replaceAllButton = new QPushButton(QStringLiteral("全部替换"), findDialog_);
        auto *closeButton = new QPushButton(QStringLiteral("关闭"), findDialog_);
        buttons->addWidget(findButton);
        buttons->addWidget(replaceButton);
        buttons->addWidget(replaceAllButton);
        buttons->addWidget(closeButton);
        grid->addLayout(buttons, 2, 0, 1, 4);
        // 改了查找词：游标回起点。
        connect(findEdit_, &QLineEdit::textChanged, this,
                [this] { findCursor_ = LabelCanvas::FindHit{}; });
        connect(findEdit_, &QLineEdit::returnPressed, this, [this] { findNext(); });
        connect(replaceEdit_, &QLineEdit::returnPressed, this, [this] { replaceOne(); });
        connect(findButton, &QPushButton::clicked, this, [this] { findNext(); });
        connect(replaceButton, &QPushButton::clicked, this, [this] { replaceOne(); });
        connect(replaceAllButton, &QPushButton::clicked, this, [this] { replaceAll(); });
        connect(closeButton, &QPushButton::clicked, findDialog_, &QDialog::close);
    }
    if (QLabel *replaceLabel = findDialog_->findChild<QLabel *>(QStringLiteral("replaceLabel")))
        replaceLabel->setVisible(withReplace);
    if (replaceEdit_)
        replaceEdit_->setVisible(withReplace);
    findDialog_->setWindowTitle(withReplace ? QStringLiteral("查找和替换")
                                            : QStringLiteral("查找"));
    findDialog_->show();
    findDialog_->raise();
    findDialog_->activateWindow();
    findEdit_->setFocus();
    findEdit_->selectAll();
}

void MainWindow::findNext()
{
    if (!canvas_ || !findEdit_)
        return;
    const QString needle = findEdit_->text();
    if (needle.isEmpty()) {
        status(QStringLiteral("先输入查找内容"), 3000);
        return;
    }
    LabelCanvas::FindHit hit;
    if (canvas_->findFrom(needle, findCursor_, &hit)) {
        findCursor_ = hit;
        findCursor_.pos += needle.size(); // 游标推到命中之后：再按不重复报这一处
        if (hit.row < 0)
            canvas_->selectItem(hit.index);
        else
            canvas_->setCellSelection(hit.index, QRect(hit.col, hit.row, 1, 1));
        status(QStringLiteral("已找到（对象 %1）").arg(hit.index + 1), 3000);
        return;
    }
    findCursor_ = LabelCanvas::FindHit{};
    status(QStringLiteral("找不到「%1」（游标已回起点）").arg(needle), 4000);
}

void MainWindow::replaceOne()
{
    if (!canvas_ || !findEdit_ || !replaceEdit_)
        return;
    const QString needle = findEdit_->text();
    if (needle.isEmpty()) {
        status(QStringLiteral("先输入查找内容"), 3000);
        return;
    }
    // 替换目标 = 当前高亮那一处：游标是「上一命中之后」，从「游标 − 词长」
    // 原位重找（词/文本变过就顺延到下一处，绝不盲改游标处的字）；游标空 =
    // 从文档起点找第一处。
    LabelCanvas::FindHit from = findCursor_;
    if (from.index >= 0)
        from.pos = qMax(0, from.pos - int(needle.size()));
    LabelCanvas::FindHit hit;
    if (!canvas_->findFrom(needle, from, &hit)
        || !canvas_->replaceHit(hit, needle, replaceEdit_->text())) {
        findCursor_ = LabelCanvas::FindHit{};
        status(QStringLiteral("找不到「%1」").arg(needle), 3000);
        return;
    }
    findCursor_ = hit;
    // 游标推到替换之后（换进去的字里再含查找词也不原地循环），再前进高亮下一处。
    findCursor_.pos += qMax(1, replaceEdit_->text().size());
    status(QStringLiteral("已替换 1 处"), 3000);
    findNext();
}

void MainWindow::replaceAll()
{
    if (!canvas_ || !findEdit_ || !replaceEdit_)
        return;
    const int count = canvas_->replaceAllText(findEdit_->text(), replaceEdit_->text());
    findCursor_ = LabelCanvas::FindHit{};
    if (count == 0)
        status(QStringLiteral("找不到「%1」").arg(findEdit_->text()), 3000);
    else
        status(QStringLiteral("已替换 %1 处（一次撤销）").arg(count), 4000);
}

// ── 最近的文件（A 组）：QSettings("DNP","supvan") 持久化，
// 最多 8 条、新的在最前、去重；打开/另存为成功时记录，点缺文件提示并移除。

QStringList MainWindow::recentFiles() const
{
    return QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
        .value(QStringLiteral("recentFiles")).toStringList();
}

void MainWindow::pushRecentFile(const QString &path)
{
    if (path.isEmpty())
        return;
    QSettings settings(QStringLiteral("DNP"), QStringLiteral("supvan"));
    QStringList list = settings.value(QStringLiteral("recentFiles")).toStringList();
    list.removeAll(path);
    list.prepend(path);
    while (list.size() > 8)
        list.removeLast();
    settings.setValue(QStringLiteral("recentFiles"), list);
    if (recentMenu_)
        rebuildRecentMenu();
}

void MainWindow::rebuildRecentMenu()
{
    if (!recentMenu_)
        return;
    recentMenu_->clear();
    const QStringList list = recentFiles();
    if (list.isEmpty()) {
        QAction *empty = recentMenu_->addAction(QStringLiteral("（空）"));
        empty->setEnabled(false);
        return;
    }
    for (const QString &path : list) {
        QAction *action = recentMenu_->addAction(QFileInfo(path).fileName());
        action->setStatusTip(path);
        const QString target = path;
        connect(action, &QAction::triggered, this, [this, target] {
            if (!QFileInfo::exists(target)) {
                QMessageBox::warning(this, QStringLiteral("最近的文件"),
                                     QStringLiteral("文件不存在，已从列表移除：%1").arg(target));
                QSettings settings(QStringLiteral("DNP"),
                                   QStringLiteral("supvan"));
                QStringList list2 = settings.value(QStringLiteral("recentFiles")).toStringList();
                list2.removeAll(target);
                settings.setValue(QStringLiteral("recentFiles"), list2);
                rebuildRecentMenu();
                return;
            }
            QString report;
            if (!openSefFile(target, &report)) {
                QMessageBox::warning(this, QStringLiteral("最近的文件"), report);
                return;
            }
            status(QStringLiteral("已打开 %1：%2").arg(QFileInfo(target).fileName(), report), 8000);
        });
    }
}

void MainWindow::printNetwork()
{
    bool ok = false;
    const QString target = QInputDialog::getText(this, QStringLiteral("网络打印"),
                                                 QStringLiteral("打印机地址 (host:port)"),
                                                 QLineEdit::Normal,
                                                 QStringLiteral("printer.local:9100"), &ok);
    if (!ok || target.isEmpty())
        return;
    const QStringList parts = target.split(QLatin1Char(':'));
    const quint16 port = parts.size() > 1 ? static_cast<quint16>(parts.at(1).toUShort()) : 9100;
    QString error;
    seedPrintSettings();
    if (!printRawTcp(parts.first(), port,
                     buildZpl(outputPaper(), canvasTexts(), 203, printSettings_.copies).toUtf8(),
                     &error)) {
        QMessageBox::critical(this, QStringLiteral("网络打印失败"), error);
        return;
    }
    status(QStringLiteral("已发送 ZPL 到 %1").arg(target), 5000);
}

void MainWindow::printCups()
{
    bool ok = false;
    const QString queue = QInputDialog::getText(this, QStringLiteral("CUPS 打印"),
                                                QStringLiteral("队列名"), QLineEdit::Normal,
                                                QStringLiteral("label"), &ok);
    if (!ok || queue.isEmpty())
        return;
    QString error;
    seedPrintSettings();
    if (!printRawCups(queue,
                      buildTspl(outputPaper(), canvasTexts(), 203, printSettings_.copies).toUtf8(),
                      &error)) {
        QMessageBox::critical(this, QStringLiteral("CUPS 打印失败"), error);
        return;
    }
    status(QStringLiteral("已提交到队列 %1").arg(queue), 5000);
}

void MainWindow::showAbout()
{
    QMessageBox::information(
        this, QStringLiteral("关于"),
        QStringLiteral("硕方标签编辑软件 · Linux 原生移植（界面骨架）\n\n"
                       "界面按用户提供的原版截图还原；配色取自截图像素取样，"
                       "不代表读取到原程序主题定义。\n"
                       "项目格式、条码参数与设备协议仍待样例或真机验证。"));
}

// ── 帮助菜单族（2026-12-03 实装）。原版 handler 见 _help_handlers_il.txt；对话框见
// _help_dlg_il.txt（CuttorSet/CuttorSet2/LengthCheck）与 _netdlg_il.txt
// （frmNetWorkPrintDialog）。原版文案一律 MultiLanguage::GetContorlText 包裹，IL 字符串
// 即中文原文。原型无 UsbDev 设备层：原版「无设备不动作/警告」分支在原型即常态路径，
// 涉及真机命令的路径（FirmwareUpdate、SetTP2000Cutor）一律「未验证」，取舍见
// 继续分析状态.md 2026-12-03 小节。

// 原型自定联网探测（原版 MainForm.IsInternetAvailable 方法体未取证）：发一次 GET，
// 收到 HTTP 应答（含 4xx/5xx）即视为联网；超时/DNS 失败视为离线。
bool MainWindow::syncReachable(const QString &url, int timeoutMs)
{
    QNetworkAccessManager nam;
    QNetworkRequest request{QUrl(url)};   // 花括号：避免最令人头疼的解析
    request.setTransferTimeout(timeoutMs);
    QNetworkReply *reply = nam.get(request);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(timeoutMs + 1000, &loop, &QEventLoop::quit);
    loop.exec();
    const bool online = reply->isFinished() && reply->error() == QNetworkReply::NoError;
    reply->abort();
    reply->deleteLater();
    return online;
}

// 使用帮助（ToolStripMenuItemHelp_Click）：联网且 PackageName==SupvanEditor → 在线帮助；
// 否则取 <exe目录>\help\index.html；文件不存在 → MessageBox「无法打开帮助文件！指定的
// 文件不存在！」（标题「提示」，无图标）。原型 PackageName 恒 SupvanEditor。
void MainWindow::openHelp()
{
    const QUrl online(QStringLiteral(
        "https://api.supvan.com:8788/upload/Resource/Helps/pc/help/index.html"));
    if (syncReachable(QStringLiteral("https://api.supvan.com:8788/"), 3000)) {
        QDesktopServices::openUrl(online);
        return;
    }
    const QString helpFile = QCoreApplication::applicationDirPath()
                             + QStringLiteral("/help/index.html");
    if (!QFileInfo::exists(helpFile)) {
        QMessageBox box(QMessageBox::NoIcon, QStringLiteral("提示"),
                        QStringLiteral("无法打开帮助文件！指定的文件不存在！"),
                        QMessageBox::Ok, this);
        box.exec();
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(helpFile));
}

// 检查更新（menuItemUpdateSoft_Click）：联网 → GET
//   http://api.supvan.com:8888/api/upload/GetPCVersion?nameSpace=<PackageName>&versionNo=<版本>
// 解析 Result 信封：Result==null 或 ResultCode!=0 → 「版本检测时出现错误」；
// ResultCode==0 → 取 ResultValue.PCVersionNo 与本地版本做字符串比较（原版
// String.Compare(remote, local) > 0）——较大 → OKCancel+Question「检测到新版本是否
// 需要更新？」→ 确定 → Process.Start 下载页（SupvanEditor 走兜底分支
// supvaneditor.html）；否则 → Information「当前已是最新版本」。标题一律「版本检测」。
// 网络失败/JSON 解析失败 → 「版本检测时出现错误」。
void MainWindow::checkUpdate()
{
    const QString localVer = QStringLiteral("0.2"); // 原型版本（CMakeLists project VERSION）
    QNetworkAccessManager nam;
    QNetworkRequest request(QUrl(QStringLiteral(
        "http://api.supvan.com:8888/api/upload/GetPCVersion?nameSpace=SupvanEditor&versionNo=")
                                    + localVer));
    request.setTransferTimeout(8000);
    QNetworkReply *reply = nam.get(request);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(9000, &loop, &QEventLoop::quit);
    loop.exec();
    const bool httpOk = reply->isFinished() && reply->error() == QNetworkReply::NoError;
    const QByteArray body = httpOk ? reply->readAll() : QByteArray();
    reply->abort();
    reply->deleteLater();

    bool newVersion = false;
    if (!body.isEmpty()) {
        QJsonParseError parseError{};
        const QJsonDocument doc = QJsonDocument::fromJson(body, &parseError);
        if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
            const QJsonObject root = doc.object();
            const int resultCode = root.value(QStringLiteral("ResultCode")).toInt(-1);
            const QString remoteVer = root.value(QStringLiteral("ResultValue"))
                                          .toObject()
                                          .value(QStringLiteral("PCVersionNo"))
                                          .toString();
            if (resultCode == 0 && !remoteVer.isEmpty()) {
                if (remoteVer > localVer) {          // 原版字符串比较
                    newVersion = true;
                } else {
                    QMessageBox::information(this, QStringLiteral("版本检测"),
                                             QStringLiteral("当前已是最新版本"));
                    return;
                }
            }
        }
    }
    if (!newVersion) {
        QMessageBox::information(this, QStringLiteral("版本检测"),
                                 QStringLiteral("版本检测时出现错误"));
        return;
    }
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, QStringLiteral("版本检测"), QStringLiteral("检测到新版本是否需要更新？"),
        QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Ok);
    if (answer == QMessageBox::Ok)
        QDesktopServices::openUrl(QUrl(QStringLiteral(
            "http://api.supvan.com:8888/upload/Resource/supvaneditor.html")));
}

// 固件升级（toolStripFirmware_Click，三路）：① HidUsbCtrlFunc.IsEnabled 且
// DevicePaths.Contains(DevPath) → 线程 lambda b__229_0（IsFirmwareUpdate=1 +
// frmLibUsbPrintCrt(DevPath).FirmwareUpdate(ref msg)）；② OEM 同理（b__229_1）；
// ③ DevPath 空取 ShareMemery.NetWorkIP，IsNetPort 且 _currentPrinter==20||24 →
// 网络固件线程（b__229_2）；全不满足 → 静默返回（_fw_lambdas_il.txt）。
// 原型无 UsbDev/OEM 设备层、无 _currentPrinter → 恒走「全不满足」；原版此处静默，
// 原型自定给一条提示（否则像菜单失灵，文案为原型自造）。FirmwareUpdate 命令路径
// 未验证。
void MainWindow::firmwareUpgrade()
{
    QMessageBox box(QMessageBox::NoIcon, QString(),
                    QStringLiteral("固件升级需要连接打印机（USB 或网络），原型未实装设备层。"),
                    QMessageBox::Ok, this);
    box.exec();
}

// 更新日志（toolStripMenuItemUploadLog_Click）：联网且 PackageName==SupvanEditor →
// Process.Start 飞书更新日志；否则无任何动作。原型恒 SupvanEditor。
void MainWindow::updateLog()
{
    if (syncReachable(QStringLiteral("https://re5jrsrwg8.feishu.cn/"), 3000))
        QDesktopServices::openUrl(QUrl(QStringLiteral(
            "https://re5jrsrwg8.feishu.cn/docx/FLrYdUKEZoHkgsx2GUAcJbKMnid")));
}

// 网口（tsmIPPrint_Click + frmNetWorkPrintDialog，_netdlg_il.txt）：窗体无标题
// （InitializeComponent 未设 Text）；lblNewWorkIP「请输入IP和端口：」、灰字 label1
// 「示例:printer.local:9100」、btnConnect「设置」；.ctor 预填 ShareMemery.NetWorkIP。
// setAppSettingValue：IsNetPort 校验，无效 → MessageBox「输入的IP地址无效请从新输入」
// 并清空；有效 → 写配置 NetWorkIP + ShareMemery.NetWorkIP，DialogResult=OK 关窗；
// KeyUp Enter(13) 与点「设置」等价。IsNetPort 方法体未取证——原型按「IPv4:端口」
// 形式校验（示例格式，原型自定）。持久化写 QSettings（原版写 App.config）。
// 原版 OK 后在非 OEM 时 DevPath=NetWorkIP；原型无设备层，仅保存。宽高原型自定。
void MainWindow::networkPort()
{
    QDialog dlg(this);
    dlg.setFixedWidth(300);
    auto *layout = new QVBoxLayout(&dlg);
    auto *lbl = new QLabel(QStringLiteral("请输入IP和端口："), &dlg);
    auto *edit = new QLineEdit(&dlg);
    edit->setText(QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
                      .value(QStringLiteral("NetWorkIP")).toString());
    auto *hint = new QLabel(QStringLiteral("示例:printer.local:9100"), &dlg);
    hint->setStyleSheet(QStringLiteral("color: gray;"));
    auto *btn = new QPushButton(QStringLiteral("设置"), &dlg);
    layout->addWidget(lbl);
    layout->addWidget(edit);
    layout->addWidget(hint);
    layout->addWidget(btn, 0, Qt::AlignRight);

    auto apply = [&dlg, edit]() {
        const QString text = edit->text().trimmed();
        const QString host = text.section(QLatin1Char(':'), 0, -2);
        const QString portText = text.section(QLatin1Char(':'), -1);
        bool portOk = false;
        const int port = portText.toInt(&portOk);
        QHostAddress addr;
        const bool hostOk = addr.setAddress(host);
        if (!hostOk || !portOk || port <= 0 || port > 65535) {
            QMessageBox box(QMessageBox::NoIcon, QString(),
                            QStringLiteral("输入的IP地址无效请从新输入"), QMessageBox::Ok,
                            &dlg);
            box.exec();
            edit->clear();               // 原版行为
            return;
        }
        QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
            .setValue(QStringLiteral("NetWorkIP"), text);
        dlg.accept();
    };
    connect(btn, &QPushButton::clicked, &dlg, apply);
    connect(edit, &QLineEdit::returnPressed, &dlg, apply);  // 原版 KeyUp Enter
    dlg.exec();
    if (dlg.result() == QDialog::Accepted) {
        const QString saved = QSettings(QStringLiteral("DNP"),
                                        QStringLiteral("supvan"))
                                  .value(QStringLiteral("NetWorkIP")).toString();
        status(QStringLiteral("网口地址已保存：%1").arg(saved), 4000);  // 原型自定反馈
    }
}

// 打印机设置（menuItemDeviceSet_Click）：!IsUsbPort(DevPath) → MessageBox「请检查设备
// 电源是否打开、USB连线是否正确连接！」；IsKP(DevPath) → frmKPDeviceSet(DevPath).Show()
// （非模态）；IsLCP → frmLCPDeviceSet(DevPath).Show()；IsBPSupvan → Process.Start
// "http://printer.local:8080/home.html"；都不是 → 静默。frmKPDeviceSet/frmLCPDeviceSet
// 在 smoke-usbdev*.json 三包中 0 方法体（内部无取证）。原型无 USB 设备层（DevPath
// 概念不存在）→ 恒等价「!IsUsbPort」警告分支；KP/LCP/BPSupvan 三分支不可达，仅在
// 此记录原版行为，不实装假 UI。
void MainWindow::deviceSettings()
{
    QMessageBox box(QMessageBox::NoIcon, QString(),
                    QStringLiteral("请检查设备电源是否打开、USB连线是否正确连接！"),
                    QMessageBox::Ok, this);
    box.exec();
}

// 段长校准（menuItemLengthCheck_Click → LengthCheck 0x0600165f，_help_dlg_il.txt）：
// 标题「段长校准」，原版客户区 363x160。「设置长度：」nudLength（1 位小数，范围
// [10,2200]，初始 68）+「mm」；「测量长度：」nudRealLength（同范围，Load 时置为与
// 设定同值）+「mm」；「当前DPI值：」lblDPI；说明 label「说明：仅适用于打印机为TP
// 线号机，打印材料为标记条的情况。」；btnOK「确定」=DialogResult.OK、btnCancel
// 「取消」。原版窗体另有 label7("1")、lblExcelCopy（仅 AccessibleName「如Excel有
// 设置打印份数默认按照Excel的」，无文本）两个残留控件，未复刻。CreateDIY_Load：
// ConfigDPI=App.config「DefaultDPI」解析（失败保持 11.606）；lblDPI=dpi；两输入框
// ValueChanged → CalDpI。CalDpI：dpi = ConfigDPI×1000×(设定÷测量)÷1000，lblDPI 实时
// 刷新。FormClosing(DialogResult==OK)：dpi 超出 [11,12.8] → 重置回 11.606；写
// 「DefaultDPI」。原型写 QSettings（原版写 App.config）；原型 ZPL 生成仍固定 203dpi
// ——原版 11.606 dots/mm≈300dpi 线号机口径，与原型 203dpi 不可直接换算，未接入。
// 对话框尺寸原型自定（Qt 默认字体更大，照抄 363×160 会挤压）。
void MainWindow::lengthCheck()
{
    float configDpi = 11.606f;
    float dpi = configDpi;

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("段长校准"));
    dlg.setFixedSize(400, 220);
    auto *grid = new QGridLayout(&dlg);
    grid->setContentsMargins(12, 8, 12, 10);
    grid->setHorizontalSpacing(6);
    auto *note = new QLabel(
        QStringLiteral("说明：仅适用于打印机为TP线号机，打印材料为标记条的情况。"), &dlg);
    grid->addWidget(note, 0, 0, 1, 3);
    auto *lblSet = new QLabel(QStringLiteral("设置长度："), &dlg);
    auto *nudSet = new QDoubleSpinBox(&dlg);
    nudSet->setDecimals(1);                 // 原版 DecimalPlaces=1
    nudSet->setRange(10.0, 2200.0);         // 原版 Min/Max
    nudSet->setValue(68.0);                 // 原版初始值
    auto *mmSet = new QLabel(QStringLiteral("mm"), &dlg);
    grid->addWidget(lblSet, 1, 0);
    grid->addWidget(nudSet, 1, 1);
    grid->addWidget(mmSet, 1, 2);
    auto *lblMea = new QLabel(QStringLiteral("测量长度："), &dlg);
    auto *nudMea = new QDoubleSpinBox(&dlg);
    nudMea->setDecimals(1);
    nudMea->setRange(10.0, 2200.0);
    auto *mmMea = new QLabel(QStringLiteral("mm"), &dlg);
    grid->addWidget(lblMea, 2, 0);
    grid->addWidget(nudMea, 2, 1);
    grid->addWidget(mmMea, 2, 2);
    auto *lblDpi = new QLabel(QStringLiteral("当前DPI值："), &dlg);
    auto *lblDpiVal = new QLabel(&dlg);
    grid->addWidget(lblDpi, 3, 0);
    grid->addWidget(lblDpiVal, 3, 1, 1, 2);
    auto *btnOk = new QPushButton(QStringLiteral("确定"), &dlg);
    auto *btnCancel = new QPushButton(QStringLiteral("取消"), &dlg);
    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    btnRow->addWidget(btnOk);
    btnRow->addWidget(btnCancel);
    grid->addLayout(btnRow, 4, 0, 1, 3);

    // CreateDIY_Load：测量长度初始=设定长度；QSettings「DefaultDPI」→ ConfigDPI/dpi
    nudMea->setValue(nudSet->value());
    {
        const QString saved = QSettings(QStringLiteral("DNP"),
                                        QStringLiteral("supvan"))
                                  .value(QStringLiteral("DefaultDPI")).toString();
        bool ok = false;
        const float parsed = saved.toFloat(&ok);
        if (ok) {
            configDpi = parsed;
            dpi = parsed;
        }
    }
    lblDpiVal->setText(QString::number(dpi));

    auto calDpi = [&]() {                   // 原版 CalDpI
        const float setLen = static_cast<float>(nudSet->value());
        const float realLen = static_cast<float>(nudMea->value());
        if (realLen == 0.0f)
            return;                        // 原版 Min=10 不会为 0，防御性
        dpi = configDpi * 1000.0f * (setLen / realLen) / 1000.0f;  // 原版浮点顺序
        lblDpiVal->setText(QString::number(dpi));
    };
    connect(nudSet, &QDoubleSpinBox::valueChanged, &dlg, calDpi);
    connect(nudMea, &QDoubleSpinBox::valueChanged, &dlg, calDpi);
    connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(btnOk, &QPushButton::clicked, &dlg, [&dlg, &dpi]() {
        // 原版 FormClosing(DialogResult==OK)：dpi 超出 [11,12.8] → 重置回默认 11.606
        if (dpi < 11.0f || dpi > 12.8f)
            dpi = 11.606f;
        QSettings(QStringLiteral("DNP"), QStringLiteral("supvan"))
            .setValue(QStringLiteral("DefaultDPI"), QString::number(dpi));
        dlg.accept();
    });
    dlg.exec();
}

// 半切深度调整（menuItemCuttorSet_Click）：CuttorSet2(0x0600161a) ShowDialog==OK(1) →
// CuttorSet(0x06001620) ShowDialog（_help_dlg_il.txt）。窗一 CuttorSet2：标题
// 「半切深度调整」，224x160 无边框居中；lbltitle「是否要调整半切深度？」（宋体12
// 粗体）；lbltip 红字「注意：在半切不断时，才需要调整。」；btnOK「确定」=
// DialogResult.OK（其 Click 为空方法）、btnCancel「取消」。窗二 CuttorSet：标题
// 「半切深度调整」，280x238 无边框；lbltitle「半切深度调整提示」；三步说明
// （「1.将底纸放置在待切位置！」「2.具体操作请点击」+红字链接「查看教程」+「！」、
// 「3.完成调刀后，开启电源，取出底纸，重新测试」+「调刀效果！」）；btnOK「确定」；
// picClose 右上角关闭。linklbl_Click → Process.Start
// https://www.supvan.com/productsdetail/56（英文版 /en/productsdetail/76）。
// btnOK_Click：UsbCtrlFunc.IsEnabled 且 DevicePaths.Contains(DevPath) →
// frmPrintCrt.SetTP2000Cutor(DevPath, ref msg)（调刀命令，未验证），msg 非空 →
// MessageBox(msg) 否则关窗；OEM 分支同理（frmOEMPrintCrt）；无设备 → 无动作。
// 原型无设备层 → 窗二「确定」恒无动作（原版无设备时同样无动作），关闭走右上
// ×（原版 picClose）。尺寸原型自定（原版 224x160 / 280x238，Qt 字体下第三步文案
// 会截断，适当加宽）。
void MainWindow::cuttorSet()
{
    // 窗一：CuttorSet2
    {
        QDialog dlg(this);
        dlg.setWindowTitle(QStringLiteral("半切深度调整"));
        dlg.setFixedSize(240, 160);
        dlg.setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);   // 原版无边框
        auto *layout = new QVBoxLayout(&dlg);
        layout->setContentsMargins(16, 20, 16, 14);
        auto *title = new QLabel(QStringLiteral("是否要调整半切深度？"), &dlg);
        QFont titleFont = title->font();
        titleFont.setPointSize(12);
        titleFont.setBold(true);
        title->setFont(titleFont);
        title->setAlignment(Qt::AlignHCenter);
        auto *tipLabel = new QLabel(QStringLiteral("注意：在半切不断时，才需要调整。"), &dlg);
        tipLabel->setStyleSheet(QStringLiteral("color: red;"));
        auto *btnRow = new QHBoxLayout();
        auto *btnOk = new QPushButton(QStringLiteral("确定"), &dlg);
        auto *btnCancel = new QPushButton(QStringLiteral("取消"), &dlg);
        btnRow->addStretch();
        btnRow->addWidget(btnOk);
        btnRow->addWidget(btnCancel);
        layout->addWidget(title);
        layout->addWidget(tipLabel);
        layout->addStretch();
        layout->addLayout(btnRow);
        connect(btnOk, &QPushButton::clicked, &dlg, &QDialog::accept);
        connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);
        if (dlg.exec() != QDialog::Accepted)
            return;
    }

    // 窗二：CuttorSet
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("半切深度调整"));
    dlg.setFixedSize(320, 238);
    dlg.setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    auto *root = new QVBoxLayout(&dlg);
    root->setContentsMargins(12, 6, 12, 10);
    auto *topRow = new QHBoxLayout();
    auto *title = new QLabel(QStringLiteral("半切深度调整提示"), &dlg);
    QFont titleFont = title->font();
    titleFont.setPointSize(12);
    titleFont.setBold(true);
    title->setFont(titleFont);
    auto *closeBtn = new QPushButton(QStringLiteral("×"), &dlg);   // 原版 picClose
    closeBtn->setFlat(true);
    closeBtn->setFixedSize(20, 20);
    topRow->addWidget(title);
    topRow->addStretch();
    topRow->addWidget(closeBtn, 0, Qt::AlignTop);
    root->addLayout(topRow);
    root->addWidget(new QLabel(QStringLiteral("1.将底纸放置在待切位置！"), &dlg));
    auto *step2Row = new QWidget(&dlg);
    auto *step2Lay = new QHBoxLayout(step2Row);
    step2Lay->setContentsMargins(0, 0, 0, 0);
    step2Lay->setSpacing(0);
    step2Lay->addWidget(new QLabel(QStringLiteral("2.具体操作请点击"), step2Row));
    auto *link = new QLabel(QStringLiteral(
        "<a style=\"color:red;\" href=\"https://www.supvan.com/productsdetail/56\">查看教程</a>"),
        step2Row);
    link->setTextFormat(Qt::RichText);
    link->setOpenExternalLinks(true);
    step2Lay->addWidget(link);
    step2Lay->addWidget(new QLabel(QStringLiteral("！"), step2Row));
    step2Lay->addStretch();
    root->addWidget(step2Row);
    auto *step3Row = new QWidget(&dlg);
    auto *step3Lay = new QHBoxLayout(step3Row);
    step3Lay->setContentsMargins(0, 0, 0, 0);
    step3Lay->setSpacing(0);
    step3Lay->addWidget(new QLabel(
        QStringLiteral("3.完成调刀后，开启电源，取出底纸，重新测试"), step3Row));
    step3Lay->addWidget(new QLabel(QStringLiteral("调刀效果！"), step3Row));
    step3Lay->addStretch();
    root->addWidget(step3Row);
    root->addStretch();
    auto *btnOk = new QPushButton(QStringLiteral("确定"), &dlg);
    root->addWidget(btnOk, 0, Qt::AlignHCenter);
    // 原版 btnOK_Click：无设备 → 无动作（原型无设备层，恒如此；调刀命令未验证）。
    // 关闭走右上 ×（原版 picClose）。
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    dlg.exec();
}

void MainWindow::status(const QString &text, int timeoutMs)
{
    if (statusLabel_)
        statusLabel_->setText(text);
    if (timeoutMs > 0)
        statusBar()->showMessage(text, timeoutMs);
}
