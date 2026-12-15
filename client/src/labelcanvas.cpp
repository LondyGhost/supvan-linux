#include "barcode.h"
#include "labelcanvas.h"

#include "commandlang.h"
#include "seffile.h"
#include "texteffects.h"
#include "theme.h"

#include <QFile>
#include <QFont>
#include <QFontMetricsF>
#include <QFrame>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLineF>
#include <QMap>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QStringList>
#include <QTextBoundaryFinder>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>
#include <QTransform>
#include <QUuid>
#include <QVarLengthArray>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <climits>

namespace {

// 标尺厚度：与用户截图（1920×1040）实测一致。
// 竖向标尺含右侧 1 px 分隔线共 32 px，横向标尺含底部 1 px 分隔线共 30 px，
// 页面左上角因此正好落在画布内容原点 (32, 30)。
constexpr int kRulerV = 32;
constexpr int kRulerH = 30;

// 100% 缩放 = 8 px/mm：截图里 50 mm × 30 mm 页面是 400 × 240 px。
constexpr double kPxPerMm = 8.0;

// 页面圆角半径：同一张 50×30 截图里黄色纸面四角内收 11 px（1.375 mm）。
// 原版由每种耗材的 backgroundImg 位图决定外形，这里按该截图取值近似。
constexpr double kCornerRadiusMm = 11.0 / kPxPerMm;

// 标尺刻度长度（px），自截图像素量得：1 mm 短刻度 7、5 mm 中刻度 14、10 mm 长刻度 29。
constexpr int kTickMinor = 7;
constexpr int kTickMid = 14;
constexpr int kTickMajor = 29;

constexpr int kBorderGray = 0x68;
constexpr int kRulerTextPixelSize = 11;

// 02F/03F 旗形标签页面的折线：用户画布截图（100% = 8 px/mm）实测
// 1 px 纯黑虚线、横贯整页宽，27.5 px 实 / 6 px 空（周期 33.5 px，
// 即 3.4375 mm / 0.75 mm），折线中心正好在页面竖直中线（25 mm 页 → 12.5 mm）。
constexpr double kFoldDashPx = 27.5;
constexpr double kFoldGapPx = 6.0;
// 截图里第一段划从页面左边内缩 3.5 px 处起笔；Qt 的 dashOffset 实际落点比
// 计算值晚约 1.5 px（实测），这里按 2.0 px 反推，使首段划与截图对齐。
constexpr double kFoldPhasePx = 2.0;

// 文本对象：字号高度 = 文本框高度 × 0.7（用户要求「字体随文本框大小改变」）。
// 默认新建的文本框 20 × 4.5 mm，100% 下字高 25 px，与原版截图里
// 「双击输入后」的字高（约 24 px）一致。
constexpr double kTextHeightRatio = 0.7;
constexpr double kNewBoxWidthMm = 20.0;
constexpr double kNewBoxHeightMm = 4.5;
// 回车提交后文本框按内容收紧时留的边：宽 = 文字自然宽度 + 2 × 该值。
// 原版的文本框是跟着字长的（用户 2026-11-05 截图：一个「我」就一格宽）。
constexpr double kTextFitPadMm = 0.25;
constexpr int kHandleSize = 7;

// 默认字体栈（中文优先，最后落到 DejaVu Sans 兜住拉丁字母）。
// family 非空时把它排在最前面：选中的字族缺字时仍能回落到这里，不会出豆腐块。
QStringList defaultFamilies(const QString &family = QString())
{
    QStringList families;
    if (!family.isEmpty())
        families << family;
    families << QStringLiteral("Noto Sans CJK SC")
             << QStringLiteral("Source Han Sans SC")
             << QStringLiteral("WenQuanYi Zen Hei")
             << QStringLiteral("Microsoft YaHei")
             << QStringLiteral("DejaVu Sans");
    return families;
}

QFont uiFont(int pixelSize, bool bold = false, bool italic = false, bool underline = false,
             const QString &family = QString(), double letterSpacingPx = 0.0)
{
    QFont f;
    f.setFamilies(defaultFamilies(family));
    f.setPixelSize(pixelSize);
    f.setBold(bold);
    f.setItalic(italic);
    f.setUnderline(underline);
    // 字间距（§10.46）：绝对间距（px）。调用方按自己的像素尺换算好（画布
    // scale()、200px 参考尺、PDF pxPerMm），0 = 不设，保持旧输出逐字节一致。
    if (letterSpacingPx != 0.0)
        f.setLetterSpacing(QFont::AbsoluteSpacing, letterSpacingPx);
    return f;
}

// A2 折行：把一行按字宽 maxPx 折成多行。优先词边界（QTextBoundaryFinder::Word，
// 中英文都适用），一个词都放不下时退化成按字符折。贪心：每行装到放不下为止。
QStringList wrapSingleLine(const QString &line, const QFontMetricsF &fm, double maxPx)
{
    if (line.isEmpty() || maxPx <= 0.0 || fm.horizontalAdvance(line) <= maxPx)
        return QStringList{line};
    const int n = line.size();
    QVarLengthArray<bool, 256> boundary(n + 1);
    {
        QTextBoundaryFinder bf(QTextBoundaryFinder::Word, line);
        for (int i = 0; i <= n; ++i) {
            bf.setPosition(i);
            boundary[i] = bf.isAtBoundary();
        }
    }
    QStringList out;
    int start = 0;
    while (start < n) {
        if (fm.horizontalAdvance(line.mid(start)) <= maxPx) {
            out << line.mid(start);
            break;
        }
        // 二分找 [start, fit) 里最大放得下的前缀。
        int lo = start + 1, hi = n;
        while (lo < hi) {
            const int mid = (lo + hi + 1) / 2;
            if (fm.horizontalAdvance(line.mid(start, mid - start)) <= maxPx)
                lo = mid;
            else
                hi = mid - 1;
        }
        int end = lo;
        if (end <= start)
            end = start + 1; // 至少推进一个字符，保证收敛
        // end 之前最近的词边界（不含 start，至少留一个字符）。
        for (int pos = end; pos > start + 1; --pos) {
            if (boundary[pos]) {
                end = pos;
                break;
            }
        }
        out << line.mid(start, end - start);
        start = end;
    }
    return out;
}

// B3 实时时间角标（用户 2026-11-19 截图：文本右端一个蓝色小方块，里面白色时钟）。
// 原版图标位图未取证，按截图样式自绘近似；跟随对象的旋转/镜像变换一起画。
void paintClockBadge(QPainter &p, const QRectF &lineRect, double advancePx)
{
    constexpr double kBadge = 13.0;
    const double x = qMin(lineRect.left() + advancePx + 2.0, lineRect.right() - kBadge);
    const double y = lineRect.top() + (lineRect.height() - kBadge) / 2.0;
    const QRectF badge(x, y, kBadge, kBadge);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x2b, 0x6d, 0xe8));
    p.drawRoundedRect(badge, 2.0, 2.0);
    const QPointF c = badge.center();
    p.setPen(QPen(Qt::white, 1.2));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(c, kBadge * 0.32, kBadge * 0.32);
    p.drawLine(c, c + QPointF(0.0, -kBadge * 0.20));
    p.drawLine(c, c + QPointF(kBadge * 0.16, kBadge * 0.08));
}

// ---------------------------------------------------------------- §10.40 序号

// 原版 #US 0x18d（IL 802 实证，UTF-16LE 逐字节复核）：get_SNText 里结果串
// Length==1 时末尾追加的白条补偿提示行（邻串 0x1c6「白条补偿参数」/0x1452
// 「白条宽度(mm):」/0x17dc「白条补偿」证明是原版白条补偿特性文案）。
// 上一会话「末尾补一个空格」是误判，已按 IL 修正。
const char kSerialWhiteBarHint[] = "\n数据仅供参数，若仍有白条需手动调节参数";

// 原版 ParseOctValue（IL 35B）：IsNullOrWhiteSpace → 0；Trim；Convert.ToInt32(s,8)。
// 原版非法串会抛异常（容错行为未取证，IntParse 0x060002aa 不在任何 bundle，不再
// 追），这里失败返回 0。
int parseSerialInt(const QString &s, int base)
{
    const QString t = s.trimmed();
    if (t.isEmpty())
        return 0;
    bool ok = false;
    const int v = t.toInt(&ok, base);
    return ok ? v : 0;
}

// 十进制（样式 1/2/5/10/11 的 Start/End）。
double parseSerialDec(const QString &s)
{
    bool ok = false;
    const double v = s.trimmed().toDouble(&ok);
    return ok ? v : 0.0;
}

// 字符样式（3/4）：按首字符码点算（(char)(parse(Start) + i * Interval)）。
int parseSerialChar(const QString &s)
{
    return s.isEmpty() ? 0 : int(s.at(0).unicode());
}

// 原版 ParseHexValue（IL 63B）：IsNullOrWhiteSpace → 0；Trim；StartsWith(两字符
// 前缀) → Substring(2) → ToInt32(s,16)。前缀两个字符在反编译里是乱码，按定案
// 取 0x/0X。
int parseSerialHex(const QString &s)
{
    QString t = s.trimmed();
    if (t.size() >= 2 && t.at(0) == QLatin1Char('0')
            && (t.at(1) == QLatin1Char('x') || t.at(1) == QLatin1Char('X')))
        t = t.mid(2);
    return parseSerialInt(t, 16);
}

// 原版 GetSafeStep：abs(step) ≤ 0 → 1（只有 step == 0 时替换）。
double serialSafeStep(double interval)
{
    return qFabs(interval) <= 0.0 ? 1.0 : interval;
}

} // namespace

LabelCanvas::LabelCanvas(QWidget *parent) : QWidget(parent)
{
    setAutoFillBackground(false);
    setMinimumSize(360, 260);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    // B3 实时钟：1 Hz。tickClock 里惰性判断——没有「实时时间」的日期时间对象
    // 就不重绘，空转成本只是一次线性扫描。
    clockTimer_ = new QTimer(this);
    connect(clockTimer_, &QTimer::timeout, this, &LabelCanvas::tickClock);
    clockTimer_->start(1000);
}

void LabelCanvas::tickClock()
{
    for (const CanvasItem &item : items_) {
        if (item.kind == CanvasKind::DateTime && item.dateTimeLive) {
            update();
            return;
        }
    }
}

void LabelCanvas::setPaper(const QString &name, double widthMm, double heightMm)
{
    paperName_ = name;
    widthMm_ = widthMm > 0.1 ? widthMm : 40.0;
    heightMm_ = heightMm > 0.1 ? heightMm : 40.0;
    // 换介质就是新标签：旧文本对象不再成立，外形也回到默认矩形。
    outline_ = PaperOutline::Plain;
    commitEdit();
    items_.clear();
    setSelection(QVector<int>(), -1);
}

void LabelCanvas::setPaperSize(double widthMm, double heightMm)
{
    widthMm_ = widthMm > 0.1 ? widthMm : 40.0;
    heightMm_ = heightMm > 0.1 ? heightMm : 40.0;
    // 正在编辑的文本框先落账，其余一切（对象、页名、纸面样式、轮廓）保持原样。
    commitEdit();
    update();
}

void LabelCanvas::setPaperStyle(const QColor &color, bool hasBackgroundImage)
{
    paperColor_ = color.isValid() ? color : QColor(255, 255, 255);
    paperHasImage_ = hasBackgroundImage;
    // 回到「按背景图自动取外形」的默认分支。
    cornerRadiusMm_ = -1.0;
    drawBorder_ = !hasBackgroundImage;
    outline_ = PaperOutline::Plain;
    update();
}

void LabelCanvas::setPaperShape(const QColor &color, double cornerRadiusMm, bool drawBorder)
{
    paperColor_ = color.isValid() ? color : QColor(255, 255, 255);
    paperHasImage_ = cornerRadiusMm > 0.0;
    cornerRadiusMm_ = qMax(0.0, cornerRadiusMm);
    drawBorder_ = drawBorder;
    outline_ = PaperOutline::Plain;
    update();
}

void LabelCanvas::setFoldLine(double atMm)
{
    foldAtMm_ = atMm;
    update();
}

// 页边距覆盖值（「设置」对话框写回，2026-12-05）：可打印区按它四边内缩。
void LabelCanvas::setPaperPaddingOverride(const PaperPadding &padding)
{
    paddingOverride_ = padding;
    update();
}

void LabelCanvas::setPaperOutline(PaperOutline outline, double bodyMm, double notchMm,
                                  double bandMm)
{
    outline_ = outline;
    outlineBodyMm_ = bodyMm;
    outlineNotchMm_ = notchMm;
    outlineBandMm_ = bandMm;
    update();
}

void LabelCanvas::setZoomPercent(int percent)
{
    zoom_ = qBound(10, percent, 800);
    // 缩放会改对象的像素框：编辑中的输入框跟着挪，否则字留在旧框里错位。
    if (editor_ && editing_ >= 0)
        editor_->setGeometry(itemRectPx(editing_).toRect());
    update();
}

void LabelCanvas::setPlaceholderText(const QString &text)
{
    placeholder_ = text;
    update();
}

QSize LabelCanvas::sizeHint() const
{
    return QSize(1364, 788);
}

double LabelCanvas::scale() const
{
    // 原版 100% 是固定 8 px/mm，页面不随窗口缩放、也不居中。
    return kPxPerMm * zoom_ / 100.0;
}

QRectF LabelCanvas::pageRect() const
{
    return QRectF(kRulerV, kRulerH, widthMm_ * scale(), heightMm_ * scale());
}

void LabelCanvas::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const QRectF page = pageRect();
    const double s = scale();

    p.fillRect(rect(), Theme::canvasBackdrop());

    // 标尺底：截图为白底，右/下边缘 1 px #686868 分隔线。
    const QColor borderColor(kBorderGray, kBorderGray, kBorderGray);
    p.fillRect(QRectF(0, 0, width(), kRulerH), Qt::white);
    p.fillRect(QRectF(0, 0, kRulerV, height()), Qt::white);
    p.fillRect(QRectF(kRulerV - 1, 0, 1, height()), borderColor);
    p.fillRect(QRectF(0, kRulerH - 1, width(), 1), borderColor);

    paintRulers(p, page, s);
    paintPage(p, page);
    if (showGrid_)
        paintGrid(p, page); // 网格画在纸面之上、对象之下（原版在纸底层）
    for (int i = 0; i < items_.size(); ++i) {
        if (items_.at(i).reverseColor)
            paintItemReversed(p, i);
        else
            paintTextItem(p, i);
    }
    paintGuides(p, page); // 定位辅助线画在对象层之上（拖动对位时要一直看得见）
    if (showSelection_)
        paintPrintableFrame(p, page);
    // 拖画线条/矩形时的虚线预览（还没成对象）。
    if (drawingShape_) {
        const QRectF r(page.left() + qMin(drawFromMm_.x(), drawToMm_.x()) * s,
                       page.top() + qMin(drawFromMm_.y(), drawToMm_.y()) * s,
                       qAbs(drawToMm_.x() - drawFromMm_.x()) * s,
                       qAbs(drawToMm_.y() - drawFromMm_.y()) * s);
        QPen dash(QColor(0x1a, 0x7c, 0xc6), 1.0, Qt::CustomDashLine);
        dash.setDashPattern({3.0, 2.0});
        p.setPen(dash);
        p.setBrush(Qt::NoBrush);
        if (tool_ == Tool::Line) {
            const bool anti = (drawToMm_.x() - drawFromMm_.x()) * (drawToMm_.y() - drawFromMm_.y()) < 0;
            p.drawLine(anti ? QPointF(r.left(), r.bottom()) : r.topLeft(),
                       anti ? QPointF(r.right(), r.top()) : r.bottomRight());
        } else {
            p.drawRect(r);
        }
    }
    // 多选时给整组一个外框（原版选一片也是这样）。
    if (selectionCount() > 1) {
        const QRectF box = selectionBoxMm();
        const QRectF px(page.left() + box.left() * s, page.top() + box.top() * s,
                        box.width() * s, box.height() * s);
        QPen pen(QColor(0x1a, 0x7c, 0xc6), 1.0, Qt::DashLine);
        p.save();
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRect(px.adjusted(-2, -2, 2, 2));
        p.restore();
    }
    // 橡皮筋框选：蓝色虚线框。
    if (bandSelecting_) {
        const QRectF band = QRectF(bandFromPx_, bandToPx_).normalized();
        QPen pen(QColor(0x1a, 0x7c, 0xc6), 1.0, Qt::DashLine);
        p.save();
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(pen);
        p.setBrush(QColor(0x1a, 0x7c, 0xc6, 30));
        p.drawRect(band);
        p.restore();
    }
    // §10.42 表格单元选区：蓝色半透明罩（合并/拆分的操作对象）。
    if (cellSelTable_ >= 0 && !cellSelection_.isNull()) {
        p.save();
        p.setRenderHint(QPainter::Antialiasing, false);
        for (int i = 0; i < items_.size(); ++i)
            paintCellSelection(p, i);
        p.restore();
    }
    paintCenterGuides(p, page);
    if (showLabelSize_) // 视图·标签尺寸（tsmShowLabelSize 位翻转门控）
        paintDimension(p, page, s);
}

// ---------------------------------------------------------------- 文本对象

int LabelCanvas::lineCount(const QString &text)
{
    int lines = 1;
    for (const QChar &ch : text) {
        if (ch == QLatin1Char('\n'))
            ++lines;
    }
    return lines;
}

double LabelCanvas::textHeightMmFor(const QRectF &boxMm, const QString &text)
{
    return boxMm.height() * kTextHeightRatio / lineCount(text);
}

QRectF LabelCanvas::itemRectPx(int index) const
{
    if (index < 0 || index >= items_.size())
        return QRectF();
    const QRectF page = pageRect();
    const double s = scale();
    const QRectF b = items_.at(index).boxMm;
    return QRectF(page.left() + b.left() * s, page.top() + b.top() * s,
                  b.width() * s, b.height() * s);
}

// 文本框里的实际单行字高（mm）：A2 折行优先——折成 C 行时字高 = 框高×0.7÷C，
// 该字高下重折行数 ≤ C 即装得下，取最小的可行 C（字高最大、行行不打架）。
// 框内装得下时与旧「缩字」口径完全一致（nominal）；画布绘制与 PDF/ZPL/TSPL 导出
// 都走这一个式子，折法在 displayLinesFor。
// §10.46：letterSpacingMm = 字间距（量宽字体按 200px 参考尺换算：px = mm×refPx÷h，
// 同一字号下间距与字宽同比缩放）；wrap = false 关折行——只按显式 '\n'，
// 字高 = min(标称, 框宽 ÷ 最宽行比例)，整行缩字装进框宽（= 旧「缩字」口径）。
double LabelCanvas::fittedTextHeightMm(const QRectF &boxMm, const QString &text,
                                       bool bold, bool italic, bool underline,
                                       const QString &family, double letterSpacingMm,
                                       bool wrap)
{
    const double nominal = textHeightMmFor(boxMm, text);
    if (text.isEmpty() || boxMm.width() <= 0.0 || nominal <= 0.0)
        return nominal;
    const QStringList explicitLines = text.split(QLatin1Char('\n'));
    // 用 200 px 参考字号量宽（字宽与字号近似成正比，按比例换算掉小字号的取整误差）。
    const int refPx = 200;
    if (!wrap) {
        // 折行关：整行缩字装框宽。渲染的字间距是绝对 px（mm × 像素尺，与字号
        // 无关），所以「含间距的自然宽 ≤ 框宽」对字高是一次式，逐行闭式解：
        //   h × Σglyph_ref + (n−1) × mm × refPx ≤ boxW × refPx
        // 各显式行解出上界取最小；间距吃满框宽时按字高下限出（允许溢出）。
        const QFontMetricsF fmBase(uiFont(refPx, bold, italic, underline, family));
        double h = nominal;
        for (const QString &line : explicitLines) {
            const double glyphPx = fmBase.horizontalAdvance(line);
            if (glyphPx <= 0.0)
                continue; // 空行/零宽行不约束字高
            const double budgetMm = boxMm.width()
                                    - qMax(0, line.size() - 1) * letterSpacingMm;
            h = qMin(h, qMax(0.3, budgetMm * refPx / glyphPx));
        }
        return qMax(0.3, h);
    }
    const QFont base = uiFont(refPx, bold, italic, underline, family);
    const double fontBudget = boxMm.height() * kTextHeightRatio;
    // A2 折行优先：折成 C 行时字高 = fontBudget ÷ C，该字高下重折行数 ≤ C 即装得下；
    // 取最小的可行 C——字高最大、且「字高 ≤ 槽高 × 0.7」恒成立。折行数是阶梯函数，
    // 临界点会来回振荡（折 2/3 行跳），逐 C 一次检查到位、不迭代，天然无振荡。
    const int maxLines = qMax(explicitLines.size(), int(fontBudget / 0.3) + 1);
    for (int c = explicitLines.size(); c <= maxLines; ++c) {
        const double h = fontBudget / c;
        // 字间距用同一把参考尺换算（px = mm × refPx ÷ h），随 C 重建度量。
        QFont f = base;
        if (letterSpacingMm != 0.0)
            f.setLetterSpacing(QFont::AbsoluteSpacing, letterSpacingMm * refPx / h);
        const QFontMetricsF fm(f);
        const double maxPx = boxMm.width() * refPx / h;
        int count = 0;
        for (const QString &line : explicitLines)
            count += wrapSingleLine(line, fm, maxPx).size();
        if (count <= c)
            return h; // c = explicitLines.size() 且不折行时就是标称值（旧「缩字」口径）
    }
    return qMax(0.3, nominal); // 兜底：极端长文本按字高下限出（允许溢出框）
}

// A2 折行后的显示行：与 fittedTextHeightMm 同一个字高、同一把尺（200 px 参考量宽）。
// 空文本返回空列表；显式空行保留（占一行槽位，不落墨）。
// §10.46：wrap = false 时不再折，只保留显式行（超宽靠 fitted 缩字装下）。
QStringList LabelCanvas::displayLinesFor(const QRectF &boxMm, const QString &text,
                                         bool bold, bool italic, bool underline,
                                         const QString &family, double letterSpacingMm,
                                         bool wrap)
{
    QStringList out;
    if (text.isEmpty() || boxMm.width() <= 0.0)
        return out;
    const double h = fittedTextHeightMm(boxMm, text, bold, italic, underline, family,
                                        letterSpacingMm, wrap);
    if (h <= 0.0)
        return out;
    const int refPx = 200;
    const QFontMetricsF fm(uiFont(refPx, bold, italic, underline, family,
                                  letterSpacingMm * refPx / h));
    const double maxPx = boxMm.width() * refPx / h;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        if (wrap)
            out << wrapSingleLine(line, fm, maxPx);
        else
            out << line;
    }
    return out;
}

// 条码的人眼可读行：画布与 PDF/ZPL/TSPL 导出共用这一套毫米换算，
// 打印出来的字符行高度、留白与画布上看到的一致。
double LabelCanvas::barcodeHrtHeightMm(double boxHeightMm)
{
    return qMax(0.6, qMax(1.0, boxHeightMm) * 0.18);
}

double LabelCanvas::barcodeBarHeightMm(double boxHeightMm)
{
    return qMax(0.0, boxHeightMm - barcodeHrtHeightMm(boxHeightMm) - 2.0 / kPxPerMm);
}

double LabelCanvas::barcodeHrtOffsetXMm(const QString &text, double boxHeightMm, double boxWidthMm)
{
    const double hrtMm = barcodeHrtHeightMm(boxHeightMm);
    const int px = qMax(6, qRound(hrtMm * kPxPerMm * 0.8));
    QFont f = uiFont(px);
    f.setFamily(QStringLiteral("DejaVu Sans Mono"));
    const QFontMetricsF fm(f);
    return qMax(0.0, boxWidthMm - fm.horizontalAdvance(text) / kPxPerMm) / 2.0;
}

// 原版 DrawBarCode 渲染公式（§10.37 反编译 DrawBarCode.cs:1071-1117）：
// 字基准 num4 = DefaultFontSize(12，96dpi 像素) × CharSize；框高 > num4 且非
// PureBarcode 时画人识读行，条高扣 (num4 + Excursion)，否则条占满框、无字符行。
// 12px96 = 12×25.4/96 = 3.175 mm；Excursion 在原版是 96dpi 像素，这里统一 mm。
double LabelCanvas::barcodeHrtHeightMmEx(double boxHeightMm, double charSize,
                                         double excursionMm, bool pureBarcode)
{
    if (pureBarcode)
        return 0.0;
    const double baseMm = 3.175 * qMax(0.1, charSize);
    if (boxHeightMm <= baseMm)
        return 0.0;
    return baseMm + qMax(0.0, excursionMm);
}

double LabelCanvas::barcodeBarHeightMmEx(double boxHeightMm, double charSize,
                                         double excursionMm, bool pureBarcode)
{
    return qMax(0.0, boxHeightMm - barcodeHrtHeightMmEx(boxHeightMm, charSize,
                                                        excursionMm, pureBarcode));
}

QFont LabelCanvas::fontForItem(int index) const
{
    const CanvasItem &item = items_.at(index);
    // A2:字高统一走 fittedTextHeightMm（折行收敛后的每行字高），画布上不再有
    // 第二套「超宽缩字」口径。日期时间对象按当前时刻的文本算，序号对象按
    // SNText 算（画布恒显示 SNIndex，不含打印行偏移），都与绘制一致。
    const QString text = item.kind == CanvasKind::DateTime
                             ? currentDateTimeText(index)
                         : item.kind == CanvasKind::Serial
                             ? serialNumberText(item, item.snIndex)
                             : item.text;
    const double hMm = fittedTextHeightMm(item.boxMm, text, item.bold, item.italic,
                                          item.underline, item.family,
                                          item.letterSpacingMm, item.wrapText);
    const int px = qMax(6, qRound(hMm * scale()));
    // 字间距（§10.46）：像素间距 = mm × scale()，与字号同一把屏幕尺。
    return uiFont(px, item.bold, item.italic, item.underline, item.family,
                  item.letterSpacingMm * scale());
}

// 文本的「墨迹」矩形：真正落墨的字形包围盒，而不是可拖拽的文本框。
// 原版对齐/吸附是让整段文字落在中心（用户 2026-11-05 原版截图），
// 框比字宽时按框居中会把字留在左边，所以统一按它算。
QRectF LabelCanvas::itemInkRectMm(int index) const
{
    if (index < 0 || index >= items_.size())
        return QRectF();
    const CanvasItem &item = items_.at(index);
    if (item.kind != CanvasKind::Text && item.kind != CanvasKind::DateTime
            && item.kind != CanvasKind::Serial)
        return item.boxMm;
    const QString text = item.kind == CanvasKind::DateTime
                             ? currentDateTimeText(index)
                         : item.kind == CanvasKind::Serial
                             ? serialNumberText(item, item.snIndex)
                             : item.text;
    if (text.isEmpty())
        return item.boxMm;

    // 字高与 paintTextItem 同源：fittedTextHeightMm（A2 折行收敛后的每行字高），
    // 每行占一个「框高 ÷ 显示行数」的槽，行在槽里左对齐、垂直居中。
    // §10.46：折行关/字间距/行间距跟着对象字段走（行 y 乘 lineSpacing，
    // 与 paintTextItem 同式；字间距量宽字体带上；上下标墨迹缩 0.6）。
    const double heightMm = fittedTextHeightMm(item.boxMm, text, item.bold,
                                               item.italic, item.underline, item.family,
                                               item.letterSpacingMm, item.wrapText);
    const int px = qMax(1, qRound(heightMm * kPxPerMm));
    const QFontMetricsF fm(uiFont(px, item.bold, item.italic, item.underline, item.family,
                                  item.letterSpacingMm * kPxPerMm));
    const QStringList lines = displayLinesFor(item.boxMm, text, item.bold,
                                              item.italic, item.underline, item.family,
                                              item.letterSpacingMm, item.wrapText);
    const double slotMm = item.boxMm.height() / lines.size();
    // 上下标（§10.46）：字形缩 0.6；行盒压到 0.6 槽高，上标贴槽顶、下标贴槽底
    //（行盒在缩过的槽里居中，与 paintTextItem 的缩槽 AlignVCenter 同式）。
    const double glyphScale = item.textScript != 0 ? 0.6 : 1.0;
    const double glyphHMm = fm.height() / kPxPerMm * glyphScale;
    QRectF ink;
    for (int i = 0; i < lines.size(); ++i) {
        if (lines.at(i).isEmpty())
            continue;
        const QRectF br = fm.boundingRect(lines.at(i));
        // 行间距（§10.46）：行槽 y 乘 lineSpacing（与 paintTextItem 同式）。
        const double slotY = i * slotMm * item.lineSpacing;
        double slotTop = item.boxMm.top() + slotY;
        double slotH = slotMm;
        if (item.textScript == 1)
            slotH = slotMm * 0.6;
        else if (item.textScript == 2)
            slotTop += slotMm * 0.4, slotH = slotMm * 0.6;
        // AlignLeft|AlignVCenter：行盒在槽里居中，基线再加 ascent。
        const double baselineY = slotTop + (slotH - glyphHMm) / 2.0
                                 + fm.ascent() * glyphScale / kPxPerMm;
        const double lineAdvPx = fm.horizontalAdvance(lines.at(i));
        // 墨迹宽取「字形包围盒」与「步进宽 − 一次间距」的较大者：Qt 的
        // AbsoluteSpacing 可能带尾间距，减掉一次；单字符/无间距时就是字形宽。
        const double inkPx = qMax(br.width(), lineAdvPx - item.letterSpacingMm * kPxPerMm);
        const QRectF lineInk(item.boxMm.left() + br.left() * glyphScale / kPxPerMm,
                             baselineY + br.top() * glyphScale / kPxPerMm,
                             inkPx * glyphScale / kPxPerMm,
                             br.height() * glyphScale / kPxPerMm);
        ink = ink.isNull() ? lineInk : ink.united(lineInk);
    }
    if (ink.isNull())
        return item.boxMm;
    // 字比框宽时 fontForItem 会缩字、drawText 还会裁到框内，墨迹不越过框。
    const QRectF clipped = ink.intersected(item.boxMm);
    QRectF result = clipped.isEmpty() ? item.boxMm : clipped;
    // 文字方向 / 镜像 / 翻转：墨迹也要跟着转，居中与红线才对得上。
    if (item.rotationDeg || item.mirrorH || item.mirrorV) {
        QTransform t;
        t.translate(item.boxMm.center().x(), item.boxMm.center().y());
        if (item.rotationDeg)
            t.rotate(item.rotationDeg);
        t.scale(item.mirrorH ? -1.0 : 1.0, item.mirrorV ? -1.0 : 1.0);
        t.translate(-item.boxMm.center().x(), -item.boxMm.center().y());
        result = t.mapRect(result);
    }
    return result;
}

// 文本框按内容收紧：宽度 = 最宽一行 + 两侧留白。
// previousLineCount >= 0 且与现在行数不同时（打字时 Alt+Enter 增删行），先按行数把框高
// 等比放大/缩小——框高 = 行数 × 每行槽高，这样每行字号在增删行时保持不变。
// 不做「按墨迹收框高」是有意的：字高 = 框高 × 0.7 ÷ 行数，收了框高字就更小（死循环）。
void LabelCanvas::fitTextWidth(int index, int previousLineCount)
{
    if (index < 0 || index >= items_.size())
        return;
    CanvasItem &item = items_[index];
    if (item.kind != CanvasKind::Text || item.text.trimmed().isEmpty())
        return;
    const int lines = lineCount(item.text);
    if (previousLineCount > 0 && previousLineCount != lines) {
        QRectF box = item.boxMm;
        box.setHeight(box.height() * lines / double(previousLineCount));
        item.boxMm = clampToPrintable(box);
    }
    const double nominalMm = textHeightMmFor(item.boxMm, item.text);
    if (nominalMm <= 0.0)
        return;
    // 与 fittedTextHeightMm 同一把尺：大参考字号量宽度，再按字高比例换算到毫米。
    const int refPx = 200;
    const QFontMetricsF fm(uiFont(refPx, item.bold, item.italic, item.underline, item.family));
    double advanceMm = 0.0;
    for (const QString &line : item.text.split(QLatin1Char('\n')))
        advanceMm = qMax(advanceMm, fm.horizontalAdvance(line) * nominalMm / refPx);
    if (advanceMm <= 0.0)
        return;
    const double target = qMax(1.0, advanceMm + 2.0 * kTextFitPadMm);
    if (qAbs(item.boxMm.width() - target) < 0.02)
        return;
    QRectF box = item.boxMm;
    box.setWidth(target);
    // 收紧后仍夹进可打印区：贴右边时左移整框，字号不变。
    item.boxMm = clampToPrintable(box);
}

bool LabelCanvas::fitSelectionToText(int previousLineCount)
{
    if (selected_ < 0 || selected_ >= items_.size())
        return false;
    const CanvasItem &item = items_.at(selected_);
    if (item.kind != CanvasKind::Text || item.text.trimmed().isEmpty())
        return false;
    fitTextWidth(selected_, previousLineCount);
    if (editor_ && editing_ == selected_)
        editor_->setGeometry(itemRectPx(selected_).toRect());
    emit selectionChanged();
    update();
    return true;
}

QRectF LabelCanvas::handleRect(int index, int corner) const
{
    const QRectF r = itemRectPx(index);
    const double h = kHandleSize / 2.0;
    QPointF c;
    switch (corner) {
    case 0: c = r.topLeft(); break;
    case 1: c = r.topRight(); break;
    case 2: c = r.bottomRight(); break;
    default: c = r.bottomLeft(); break;
    }
    return QRectF(c.x() - h, c.y() - h, kHandleSize, kHandleSize);
}

void LabelCanvas::paintTextItem(QPainter &p, int index)
{
    const QRectF r = itemRectPx(index);
    if (r.isEmpty())
        return;
    const CanvasItem &item = items_.at(index);

    // 文字方向 / 镜像 / 翻转：绕框中心变换。线条、表格不参与（它们是几何形状）。
    const auto applyTransform = [&](QPainter &painter) {
        if (!item.rotationDeg && !item.mirrorH && !item.mirrorV)
            return;
        painter.translate(r.center());
        if (item.rotationDeg)
            painter.rotate(item.rotationDeg);
        painter.scale(item.mirrorH ? -1.0 : 1.0, item.mirrorV ? -1.0 : 1.0);
        painter.translate(-r.center());
    };

    if (item.kind == CanvasKind::Barcode) {
        p.save();
        applyTransform(p);
        paintBarcode(p, index, r);
        p.restore();
    } else if (item.kind == CanvasKind::Image) {
        p.save();
        applyTransform(p);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(r, item.image);
        p.restore();
    } else if (item.kind == CanvasKind::Line) {
        paintLine(p, index, r);
    } else if (item.kind == CanvasKind::Rect) {
        paintRectShape(p, index, r);
    } else if (item.kind == CanvasKind::RoundRect) {
        paintRoundRectShape(p, index, r);
    } else if (item.kind == CanvasKind::Ellipse) {
        paintEllipseShape(p, index, r);
    } else if (item.kind == CanvasKind::FillPie) {
        paintFillPieShape(p, index, r);
    } else if (item.kind == CanvasKind::Triangle) {
        paintTriangleShape(p, index, r);
} else if (item.kind == CanvasKind::Arrow) {
        paintArrowShape(p, index, r);
    } else if (item.kind == CanvasKind::ArrangeText) {
        paintArrangeText(p, index, r);
    } else if (item.kind == CanvasKind::Cable) {
        paintCable(p, index, r);
    } else if (item.kind == CanvasKind::Table) {
        paintTable(p, index, r);
    } else if (item.kind == CanvasKind::Symbol) {
        paintSymbolItem(p, index, r);
    } else if (item.kind == CanvasKind::Frame) {
        paintFrameItem(p, index, r);
    } else if (item.kind == CanvasKind::Mark) {
        // §10.40 标识对象：实心（原版 FillMode==0 → FillPath 黑）或空心描边。
        paintMarkItem(p, index, r);
    } else if (item.kind == CanvasKind::Raw) {
        // §10.42 三类原版专有对象（剪切框/电力电信标识/字符符号）。
        paintRawItem(p, index, r);
    } else if (item.kind == CanvasKind::Serial && index != editing_) {
        // §10.40 序号对象：渲染文本 = SNText(SNIndex + 行偏移)。画布恒显示
        // SNIndex（偏移 0）；Excel 逐行打印/导出预览前置行号、后复位。照日期
        // 时间那一套折行/槽高排，没有角标（原版无角标）。
        const QString text = serialNumberText(item, item.snIndex + serialRowOffset_);
        const QStringList lines = displayLinesFor(item.boxMm, text, item.bold,
                                                  item.italic, item.underline, item.family);
        const double slotPx = r.height() / qMax(1, lines.size());
        p.save();
        applyTransform(p);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::black);
        p.setFont(fontForItem(index));
        for (int i = 0; i < lines.size(); ++i) {
            if (lines.at(i).isEmpty())
                continue;
            const QRectF lineRect(r.left(), r.top() + i * slotPx, r.width(), slotPx);
            p.setClipRect(lineRect);
            p.drawText(lineRect, Qt::AlignLeft | Qt::AlignVCenter, lines.at(i));
        }
        p.restore();
    } else if (item.kind == CanvasKind::DateTime && index != editing_) {
        // B3 日期时间对象：按当前时刻渲染成文本，与文本对象同一套折行/槽高；
        // 文本右端再画一个「实时时钟」角标（原版样式未取证，按截图自绘近似）。
        const QString text = currentDateTimeText(index);
        const QStringList lines = displayLinesFor(item.boxMm, text, item.bold,
                                                  item.italic, item.underline, item.family);
        const double slotPx = r.height() / qMax(1, lines.size());
        p.save();
        applyTransform(p);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::black);
        p.setFont(fontForItem(index));
        for (int i = 0; i < lines.size(); ++i) {
            if (lines.at(i).isEmpty())
                continue;
            const QRectF lineRect(r.left(), r.top() + i * slotPx, r.width(), slotPx);
            p.setClipRect(lineRect);
            p.drawText(lineRect, Qt::AlignLeft | Qt::AlignVCenter, lines.at(i));
            if (i == 0 && item.dateTimeLive) {
                const QFontMetricsF fm(p.fontMetrics());
                paintClockBadge(p, lineRect, fm.horizontalAdvance(lines.at(i)));
            }
        }
        p.restore();
    } else if (index != editing_) {
        // 逐行画：每行占一个「框高 ÷ 行数」的槽，行内左对齐、垂直居中。
        // A2:行数 = 折行后的显示行数（超宽先折行），不是只有显式 '\n' 那几行。
        // PDF / ZPL / TSPL 按同一个槽高排（LabelText::lineHeightMm）。
        // 字效（§10.45）：普通文本这一支才带效果，序号/日期时间/条码不套。
        // §10.46：折行关/字间距随对象字段进 displayLinesFor；行间距把行槽
        // y 乘 lineSpacing（字号不变）；上下标是渲染级变换（字缩 0.6、
        // 上标贴槽顶/下标贴槽底，槽位与度量不变）。
        const QStringList lines = displayLinesFor(item.boxMm, item.text, item.bold,
                                                  item.italic, item.underline, item.family,
                                                  item.letterSpacingMm, item.wrapText);
        const double slotPx = r.height() / qMax(1, lines.size());
        QVector<QRectF> lineRects;
        lineRects.reserve(lines.size());
        for (int i = 0; i < lines.size(); ++i)
            lineRects << QRectF(r.left(), r.top() + i * slotPx * item.lineSpacing,
                                r.width(), slotPx);
        QFont font = fontForItem(index);
        // 整块外接框：行间距 > 1 时行会落到框外，取「框 ∪ 全部行槽」当块界，
        // 免得行被框底裁掉；行间距 = 1 时与 r 完全一致，旧输出不变。
        QRectF blockRect = r;
        for (const QRectF &rect : lineRects)
            blockRect = blockRect.united(rect);
        if (item.textScript != 0) {
            // 上下标：字形缩 0.6；行槽压到 0.6 倍高，上标贴原槽顶、下标贴原槽底。
            QFont small = font;
            small.setPixelSize(qMax(4, qRound(font.pixelSize() * 0.6)));
            font = small;
            QVector<QRectF> scriptRects;
            scriptRects.reserve(lineRects.size());
            for (const QRectF &rect : lineRects) {
                const double h = rect.height() * 0.6;
                scriptRects << QRectF(rect.left(),
                                      item.textScript == 1 ? rect.top()
                                                           : rect.bottom() - h,
                                      rect.width(), h);
            }
            lineRects = scriptRects;
        }
        p.save();
        applyTransform(p);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setFont(font);
        // 影子偏移随槽高走（约 15%，至少 1 px）；描边 1 px。
        const double shadowPx = qMax(1.0, slotPx * 0.15);
        drawTextWithEffect(p, font, lines, lineRects, blockRect, item.textEffect,
                           shadowPx, 1.0);
        p.restore();
    }

    if (inSelection(index) || index == selected_) {
        // 选中态：与页面选中框同一套灰虚线；四角方柄只在单选时给（多选时给整组外框）。
        QPen dash(QColor(0x81, 0x81, 0x81), 1.0, Qt::CustomDashLine);
        dash.setDashPattern({3.0, 2.0});
        p.save();
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(dash);
        p.setBrush(Qt::NoBrush);
        p.drawRect(r.adjusted(0.5, 0.5, -0.5, -0.5));
        if (selectionCount() <= 1) {
            p.setPen(QPen(QColor(0x81, 0x81, 0x81), 1.0));
            p.setBrush(Qt::white);
            for (int c = 0; c < 4; ++c)
                p.drawRect(handleRect(index, c).adjusted(0.5, 0.5, -0.5, -0.5));
        }
        p.restore();
    }
}

void LabelCanvas::paintBarcode(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);

    bool ok = false;
    // 按码制取模块串（§10.36/§10.50）：九种一维码都出墨；2D 不出墨
    //（数据超范围/位数不对时 barcodeModules 也返回空，等价于不出墨）。
    const QString modules = barcodeModules(item.text, item.barcodeFormat, &ok);
    if (!ok || modules.isEmpty())
        return;

    // 原版公式（§10.37 反编译）：条高与人识读行高按「设置」页字段算；
    // PureBarcode 或框高 ≤ 字基准高时不出字符行（条占满框）。
    const double hrtMm = barcodeHrtHeightMmEx(item.boxMm.height(), item.barcodeCharSize,
                                              item.barcodeExcursionMm,
                                              item.barcodePureBarcode);
    const double barH = (item.boxMm.height() - hrtMm) * scale();
    if (barH < 2.0 || r.width() <= 3.0)
        return;

    const double mw = r.width() / modules.size();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::black);
    for (int i = 0; i < modules.size(); ++i) {
        if (modules.at(i) != QLatin1Char('1'))
            continue;
        const double x0 = std::floor(r.left() + i * mw);
        const double x1 = std::floor(r.left() + (i + 1) * mw) + 1.0;
        p.drawRect(QRectF(x0, r.top(), x1 - x0, barH));
    }

    if (hrtMm <= 0.0) {
        p.restore();
        return;
    }

    // 人识读行文本（cs:1089-1093）：显示起始/终止字符仅对 CODE39 包 *。
    QString text = item.text;
    if (item.barcodeShowStartEndChars && item.barcodeFormat == 4 && !text.isEmpty())
        text = QStringLiteral("*") + text + QStringLiteral("*");
    if (text.isEmpty()) {
        p.restore();
        return;
    }

    // 字号（cs:1099）：Font("Arial", num4*0.8pt)，num4 = 12px96×CharSize
    // → em 高 mm = 9.6pt×CharSize×25.4/72 ≈ 3.387×CharSize。
    const double emPx = 3.387 * qMax(0.1, item.barcodeCharSize) * scale();
    // 字符顶部（cs:1103）：y = 框底 − 1.1×num4，字符始终贴框底。
    const double num4Px = 3.175 * qMax(0.1, item.barcodeCharSize) * scale();
    const double textTop = r.bottom() - 1.1 * num4Px;

    p.setRenderHint(QPainter::TextAntialiasing, true);
    QFont f = uiFont(qMax(6, qRound(emPx)));
    f.setFamily(QStringLiteral("DejaVu Sans Mono"));
    p.setFont(f);
    p.setPen(Qt::black);
    if (item.barcodeAlign > 2) {
        // 分散（cs:1104-1111）：逐字符均分框宽，每槽居中。
        const double slot = r.width() / text.size();
        for (int i = 0; i < text.size(); ++i)
            p.drawText(QRectF(r.left() + slot * i, textTop, slot, emPx * 1.2),
                       Qt::AlignHCenter | Qt::AlignTop, text.at(i));
    } else {
        static const Qt::Alignment kAlign[3] = {
            Qt::AlignLeft, Qt::AlignHCenter, Qt::AlignRight
        };
        p.drawText(QRectF(r.left(), textTop, r.width(), emPx * 1.2),
                   kAlign[qBound(0, item.barcodeAlign, 2)] | Qt::AlignTop, text);
    }
    p.restore();
}

// 线条：从框的一条对角线到另一条（antiDiagonal 决定哪条），线宽 strokeMm。
void LabelCanvas::paintLine(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    const double w = qMax(1.0, item.strokeMm * scale());
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(Qt::black, w, Qt::SolidLine, Qt::FlatCap));
    if (item.antiDiagonal)
        p.drawLine(QPointF(r.left(), r.bottom()), QPointF(r.right(), r.top()));
    else
        p.drawLine(r.topLeft(), r.bottomRight());
    p.restore();
}

// 矩形（原版「矩形/装饰框」）：空心边框，线宽 strokeMm。
void LabelCanvas::paintRectShape(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    const double w = qMax(1.0, item.strokeMm * scale());
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(Qt::black, w));
    p.setBrush(Qt::NoBrush);
    p.drawRect(r.adjusted(w / 2.0, w / 2.0, -w / 2.0, -w / 2.0));
    p.restore();
}

// —— 形状 5 种（2026-12-04，原版「插入→形状」菜单）——
// 几何全部按 REA 实证公式（pw = 笔宽 px；下同）。原型单色无填充：FillPie 的
// 填充路径（FillShape 只填充不描边，白底上视觉无效）与各形状的实心分支都不
// 做，只描轮廓，文档已注明。

// 圆角矩形圆角半径：原版 DrawRoundRectangle.Radius 属性默认 10（px@8dpi）
// = 1.25 mm（REA 实证）。原型对象模型没有半径字段，按默认值画。
static constexpr double kRoundRectRadiusMm = 1.25;

// 圆角矩形（原版 DrawRoundRectangle）：全框不内缩（笔居中），半径约束
// r = min(Radius, (W−pw)/2, (H−pw)/2)，r > 0 才圆角、否则退化普通矩形
//（Qt drawRoundedRect 同语义）。
void LabelCanvas::paintRoundRectShape(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    const double w = qMax(1.0, item.strokeMm * scale());
    const double rad = qBound(0.0, kRoundRectRadiusMm * scale(),
                              qMin((r.width() - w) / 2.0, (r.height() - w) / 2.0));
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(Qt::black, w));
    p.setBrush(Qt::NoBrush);
    if (rad > 0.0)
        p.drawRoundedRect(r, rad, rad);
    else
        p.drawRect(r);
    p.restore();
}

// 椭圆（原版 DrawEllipse）：轮廓内缩 pw/2（REA 实证 AddEllipse 前内缩）。
void LabelCanvas::paintEllipseShape(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    const double w = qMax(1.0, item.strokeMm * scale());
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(Qt::black, w));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(r.adjusted(w / 2.0, w / 2.0, -w / 2.0, -w / 2.0));
    p.restore();
}

// 圆形（原版 DrawFillPie）：REA 实证填充路径 = min(W,H) 正方形左上锚定的
// FillPie(0,360)（整圆）；BuildGraphicPath = 内缩 pw/2 AddEllipse（180° hack
// 不做）。原型按内缩 pw/2 椭圆只描轮廓——与椭圆视觉相同，kind/类名不同。
void LabelCanvas::paintFillPieShape(QPainter &p, int index, const QRectF &r)
{
    paintEllipseShape(p, index, r);
}

// 三角形（原版 DrawTriangle）：REA 实证 3 点闭合路径，内缩 max(0, pw/2)：
// (X+W/2,T) (X,B) (X+W,B)，顶点朝上。
void LabelCanvas::paintTriangleShape(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    const double w = qMax(1.0, item.strokeMm * scale());
    const double inset = qMax(0.0, w / 2.0);
    const QRectF g = r.adjusted(inset, inset, -inset, -inset);
    QPolygonF tri;
    tri << QPointF(g.left() + g.width() / 2.0, g.top())
        << QPointF(g.left(), g.bottom())
        << QPointF(g.right(), g.bottom());
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(Qt::black, w, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(tri);
    p.restore();
}

// 直角箭头（原版 DrawArrow）：REA 实证 0° 分支 7 点开口折线，内缩
// max(1, pw/2)：(L,cy−H/6)(L+W/2,cy−H/6)(L+W/2,T)(R,cy)(L+W/2,B)
// (L+W/2,cy+H/6)(L,cy+H/6)。90/180/270 分支不做（原版按对象旋转角出不同
// 折线；原型 rotationDeg 转渲染，90° 档可补位），文档已注明。
void LabelCanvas::paintArrowShape(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    const double w = qMax(1.0, item.strokeMm * scale());
    const double inset = qMax(1.0, w / 2.0);
    const QRectF g = r.adjusted(inset, inset, -inset, -inset);
    const double cy = g.center().y();
    const double sixth = g.height() / 6.0;
    QPolygonF arrow;
    arrow << QPointF(g.left(), cy - sixth)
          << QPointF(g.left() + g.width() / 2.0, cy - sixth)
          << QPointF(g.left() + g.width() / 2.0, g.top())
          << QPointF(g.right(), cy)
          << QPointF(g.left() + g.width() / 2.0, g.bottom())
          << QPointF(g.left() + g.width() / 2.0, cy + sixth)
          << QPointF(g.left(), cy + sixth);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(Qt::black, w, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPolyline(arrow);
    p.restore();
}

// §10.42 Raw 对象：A/B 双路径按「路径∪bbox → boxMm」独立轴拉伸（原版就是
// 拉伸非等比：同一路径数据在 11019-1-1 / bp-03-3 里被不同 bounds 拉出不同
// 形状）；先画 B（填充 colorB，Transparent→NoBrush）后画 A（描边 colorA、
// 宽 strokeMm×scale）——ColorB 恒黑、A 可能红，A 在下会被盖（67 个双路径
// 样本论证）。两路径全空（DrawSymbol：字形在 Kata Symbol.ttf，不随安装包
// 分发）→ 虚线占位框 + Title + CharStr（从 rawJson 取）。
void LabelCanvas::paintRawItem(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    p.save();
    if (!item.markPath.isValid() && !item.markPathB.isValid()) {
        // 占位框（DrawSymbol / 本机新建剪切框）：虚线框 + 两行标注（未取证样式，自绘近似）。
        // 剪切框（shearBoxKind >= 0，2026-12-09）：路径数据未取证，按新建时的
        // 形状描虚线轮廓（矩形/圆角/椭圆/三角/圆），标注「剪切框」——与 DrawSymbol
        // 的占位口径一致：形状示意 + 文本说明，路径不手造。
        p.setRenderHint(QPainter::Antialiasing, true);
        QPen pen(Qt::gray, 1.0, Qt::DashLine);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        const QRectF g = r.adjusted(1, 1, -1, -1);
        if (item.shearBoxKind == 0) {
            p.drawRect(g);
        } else if (item.shearBoxKind == 1) {
            p.drawRoundedRect(g, 6.0, 6.0);
        } else if (item.shearBoxKind == 2 || item.shearBoxKind == 4) {
            p.drawEllipse(g);
        } else if (item.shearBoxKind == 3) {
            QPolygonF tri;
            tri << QPointF(g.left() + g.width() / 2.0, g.top())
                << QPointF(g.left(), g.bottom())
                << QPointF(g.right(), g.bottom());
            p.drawPolygon(tri);
        } else {
            p.drawRect(g);
        }
        p.setPen(Qt::black);
        QFont f = uiFont(qMax(6, qRound(10.0 * scale())));
        p.setFont(f);
        const QString title = item.shearBoxKind >= 0
                                  ? QStringLiteral("剪切框")
                                  : (item.text.isEmpty() ? QStringLiteral("符号") : item.text);
        QString charStr;
        if (!item.rawJson.isEmpty())
            charStr = item.rawJson.value(QStringLiteral("CharStr")).toString();
        p.drawText(r.adjusted(3, 2, -3, -2), Qt::AlignHCenter | Qt::AlignVCenter,
                   charStr.isEmpty() ? title
                                     : QStringLiteral("%1\n[%2]").arg(title, charStr));
        p.restore();
        return;
    }
    // A/B 联合 bbox（11019-T-8 反例：B 可以大于 A，必须 ∪ 才不裁）。
    QRectF bounds = item.markPath.isValid() ? item.markPath.bounds() : QRectF();
    if (item.markPathB.isValid())
        bounds = bounds.isNull() ? item.markPathB.bounds() : bounds.united(item.markPathB.bounds());
    if (bounds.isNull() || bounds.width() <= 0.0 || bounds.height() <= 0.0 || r.isEmpty()) {
        p.restore();
        return;
    }
    // 独立轴拉伸映射：x' = r.left + (x - bounds.left) × r.w/bounds.w，y 同理。
    const auto mapX = [&](double x) {
        return r.left() + (x - bounds.left()) * r.width() / bounds.width();
    };
    const auto mapY = [&](double y) {
        return r.top() + (y - bounds.top()) * r.height() / bounds.height();
    };
    const auto stretched = [&](const SymbolPath &path) {
        QPainterPath out;
        const QVector<QPointF> &pts = path.points;
        const QVector<int> &types = path.types;
        int i = 0;
        while (i < pts.size()) {
            const int type = types.at(i) & 0x07;
            const QPointF pt(mapX(pts.at(i).x()), mapY(pts.at(i).y()));
            if (type == 0) {
                out.moveTo(pt);
            } else if (type == 3 && i + 2 < pts.size()) {
                const QPointF c1(mapX(pts.at(i + 1).x()), mapY(pts.at(i + 1).y()));
                const QPointF c2(mapX(pts.at(i + 2).x()), mapY(pts.at(i + 2).y()));
                const QPointF end(mapX(pts.at(i + 3).x()), mapY(pts.at(i + 3).y()));
                out.cubicTo(c1, c2, end);
                i += 3;
            } else {
                out.lineTo(pt);
            }
            ++i;
        }
        return out;
    };
    p.setRenderHint(QPainter::Antialiasing, true);
    if (item.markPathB.isValid()) {
        p.setPen(Qt::NoPen);
        p.setBrush(item.markColorB.isValid() ? QBrush(item.markColorB) : Qt::NoBrush);
        p.drawPath(stretched(item.markPathB));
    }
    if (item.markPath.isValid()) {
        QPen pen(item.markColorA.isValid() ? item.markColorA : QColor(Qt::black),
                 qMax(1.0, (item.strokeMm > 0.0 ? item.strokeMm : 0.3) * scale()));
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(stretched(item.markPath));
    }
    p.restore();
}

// 行/列分数归一：插删行列、编辑行高列宽后把分数和拉回 1（空 = 均分不动）。
static void tableNormalizeFracs(QVector<double> &fracs)
{
    double sum = 0.0;
    for (double f : fracs)
        sum += f;
    if (fracs.isEmpty() || sum <= 0.0) {
        fracs.clear();
        return;
    }
    for (double &f : fracs)
        f /= sum;
}

// 表格：外框 + 行列线（逐行/逐列边界；分数空 = 均分）+ 单元文本。
// §10.42 合并区：区内部线段跳过（竖线 c∈(c0,c0+nc) 且该列区间行上有区跨、
// 横线同理）；锚格文本画在区矩形（字体按区盒算 = fontForTableCellBox），
// 覆盖格的残文不画（原版口径：区文本住锚格）。
void LabelCanvas::paintTable(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    const int rows = qMax(1, item.rows);
    const int cols = qMax(1, item.cols);
    const double w = qMax(1.0, item.strokeMm * scale());
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(Qt::black, w, Qt::PenStyle(qBound(0, item.lineStyle, 5))));
    p.setBrush(Qt::NoBrush);
    p.drawRect(r.adjusted(w / 2.0, w / 2.0, -w / 2.0, -w / 2.0));
    // 逐行/逐列边界（px = mm × scale 平移进 r）。
    const QVector<double> xs = tableAxisBoundsMm(item.colFracs, cols, r.left(), r.width());
    const QVector<double> ys = tableAxisBoundsMm(item.rowFracs, rows, r.top(), r.height());
    for (int c = 1; c < cols; ++c) {
        const double x = xs.at(c);
        // 竖线在行 row 上的段是否被合并区跨过：存在区 c0 < c < c0+nc 且
        // r0 ≤ row < r0+nr → 跳过该整列（区都是整行跨，段被跨即整条被跨）。
        bool skipped = false;
        for (const CanvasItem::TableMerge &merge : item.merges) {
            const QRect &span = merge.span;
            if (c > span.x() && c < span.x() + span.width()) {
                skipped = true;
                break;
            }
        }
        if (skipped)
            continue;
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
    }
    for (int row = 1; row < rows; ++row) {
        const double y = ys.at(row);
        bool skipped = false;
        for (const CanvasItem::TableMerge &merge : item.merges) {
            const QRect &span = merge.span;
            if (row > span.y() && row < span.y() + span.height()) {
                skipped = true;
                break;
            }
        }
        if (skipped)
            continue;
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
    }
    // 锚格集合：锚格文本提升到区矩形画；覆盖格文本不画（残文留在模型里）。
    QVector<QPoint> anchors;
    QVector<QPoint> covered;
    for (const CanvasItem::TableMerge &merge : item.merges) {
        anchors.append(merge.span.topLeft());
        for (int row = merge.span.top(); row < merge.span.top() + merge.span.height(); ++row)
            for (int c = merge.span.left(); c < merge.span.left() + merge.span.width(); ++c)
                if (!(row == merge.span.top() && c == merge.span.left()))
                    covered.append(QPoint(c, row));
    }
    p.setPen(Qt::black);
    for (int row = 0; row < rows; ++row) {
        for (int c = 0; c < cols; ++c) {
            if (index == editing_ && row == editingRow_ && c == editingCol_)
                continue; // 正在编辑的单元由编辑框显示
            const QString text = item.cellText(row, c);
            if (text.isEmpty())
                continue;
            const bool isAnchor = std::any_of(anchors.cbegin(), anchors.cend(),
                                              [&](const QPoint &a) {
                                                  return a.x() == c && a.y() == row;
                                              });
            const bool isCovered = std::any_of(covered.cbegin(), covered.cend(),
                                               [&](const QPoint &a) {
                                                   return a.x() == c && a.y() == row;
                                               });
            if (isCovered)
                continue; // 残文不画
            QRectF cell(xs.at(c), ys.at(row), xs.at(c + 1) - xs.at(c),
                        ys.at(row + 1) - ys.at(row));
            if (isAnchor) {
                // 锚格：找到所在区，文本贴区矩形（px = mm×scale 平移进 r）、
                // 字体按区盒毫米高算（fontForTableCellBox 吃毫米盒）。
                for (const CanvasItem::TableMerge &merge : item.merges) {
                    if (merge.span.topLeft() == QPoint(c, row)) {
                        const QRectF regionMm = tableRegionRectMm(index, merge.span);
                        const double sx = scale();
                        cell = QRectF(r.left() + (regionMm.left() - item.boxMm.left()) * sx,
                                      r.top() + (regionMm.top() - item.boxMm.top()) * sx,
                                      regionMm.width() * sx, regionMm.height() * sx);
                        p.setFont(fontForTableCellBox(index, regionMm, text));
                        break;
                    }
                }
                if (cell.height() > 0.0 && cell.width() > 0.0) {
                    p.drawText(cell.adjusted(2, 0, -2, 0), Qt::AlignLeft | Qt::AlignVCenter, text);
                    continue;
                }
                p.setFont(fontForTableCell(index, row, c));
            } else {
                p.setFont(fontForTableCell(index, row, c));
            }
            p.drawText(cell.adjusted(2, 0, -2, 0), Qt::AlignLeft | Qt::AlignVCenter, text);
        }
    }
    p.restore();
}

// 符号：等比缩放到对象的毫米框里、居中，实心黑（与原版符号一致）。
void LabelCanvas::paintSymbolItem(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    p.save();
    drawSymbol(p, item.symbol, r, QColor(0, 0, 0));
    p.restore();
}

// 装饰框：沿框的四边铺花边（单元 1 单位 ≈ 1 mm，和画布 1:1 时 unitPx = scale()）。
void LabelCanvas::paintFrameItem(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    p.save();
    drawFrame(p, item.frame, r, scale(), QColor(0, 0, 0));
    p.restore();
}

// §10.40 标识对象：实心（原版 FillMode==0 → FillPath 实心黑，与符号对象同一套
// drawSymbol）或空心描边（原版 FillMode≠0 → Path 描边；原版笔宽未取证，用本
// 工程线条默认 0.3mm）。
void LabelCanvas::paintMarkItem(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    p.save();
    if (item.markHollow) {
        // 与 drawSymbol 完全同一套几何（等比缩放、在框里居中），只是描边不填充。
        const QRectF bounds = item.markPath.bounds();
        if (bounds.width() > 0.0 && bounds.height() > 0.0 && !r.isEmpty()) {
            const double k = qMin(r.width() / bounds.width(), r.height() / bounds.height());
            const double w = bounds.width() * k;
            const double h = bounds.height() * k;
            p.translate(r.center().x() - w / 2.0 - bounds.left() * k,
                        r.center().y() - h / 2.0 - bounds.top() * k);
            p.scale(k, k);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(QPen(QColor(0, 0, 0),
                          (item.strokeMm > 0.0 ? item.strokeMm : 0.3) * scale()));
            p.setBrush(Qt::NoBrush);
            p.drawPath(symbolPath(item.markPath));
        }
    } else {
        drawSymbol(p, item.markPath, r, QColor(0, 0, 0));
    }
    p.restore();
}

QRectF LabelCanvas::tableCellRectMm(int index, int row, int col) const
{
    if (index < 0 || index >= items_.size())
        return QRectF();
    const CanvasItem &item = items_.at(index);
    const int rows = qMax(1, item.rows);
    const int cols = qMax(1, item.cols);
    if (row < 0 || row >= rows || col < 0 || col >= cols)
        return QRectF();
    // 逐行/逐列行高列宽：分数空 = 均分，否则按累计边界切（与 .sef 保存/导入、
    // PDF、ZPL/TSPL 同一套 tableAxisBoundsMm）。
    const QVector<double> xs = tableAxisBoundsMm(item.colFracs, cols,
                                                 item.boxMm.left(), item.boxMm.width());
    const QVector<double> ys = tableAxisBoundsMm(item.rowFracs, rows,
                                                 item.boxMm.top(), item.boxMm.height());
    return QRectF(xs.at(col), ys.at(row),
                  xs.at(col + 1) - xs.at(col), ys.at(row + 1) - ys.at(row));
}

QFont LabelCanvas::fontForTableCell(int index, int row, int col) const
{
    const CanvasItem &item = items_.at(index);
    const QRectF cell = tableCellRectMm(index, row, col);
    int px = qMax(6, qRound(cell.height() * 0.5 * scale()));
    const QString text = item.cellText(row, col);
    if (!text.isEmpty() && cell.width() > 0.0) {
        QFont f = uiFont(px);
        const QFontMetricsF fm(f);
        const double tw = fm.horizontalAdvance(text);
        const double avail = cell.width() * scale() - 4.0;
        if (tw > avail && avail > 1.0)
            px = qMax(6, int(px * avail / tw));
    }
    return uiFont(px);
}

// §10.42 合并区几何（毫米坐标，页面系）。区矩形 = 锚格左上到末格右下
//（逐行/逐列边界累计，均分时退化为 跨 × 均分行高列宽）。
QRectF LabelCanvas::tableRegionRectMm(int index, const QRect &span) const
{
    if (index < 0 || index >= items_.size() || span.width() <= 0 || span.height() <= 0)
        return QRectF();
    const CanvasItem &item = items_.at(index);
    const int rows = qMax(1, item.rows);
    const int cols = qMax(1, item.cols);
    const int c0 = qBound(0, span.x(), cols - 1);
    const int c1 = qBound(0, span.x() + span.width(), cols);
    const int r0 = qBound(0, span.y(), rows - 1);
    const int r1 = qBound(0, span.y() + span.height(), rows);
    const QVector<double> xs = tableAxisBoundsMm(item.colFracs, cols,
                                                 item.boxMm.left(), item.boxMm.width());
    const QVector<double> ys = tableAxisBoundsMm(item.rowFracs, rows,
                                                 item.boxMm.top(), item.boxMm.height());
    return QRectF(xs.at(c0), ys.at(r0),
                  xs.at(c1) - xs.at(c0), ys.at(r1) - ys.at(r0));
}

int LabelCanvas::tableRegionAt(int index, const QPointF &mm) const
{
    if (index < 0 || index >= items_.size() || items_.at(index).kind != CanvasKind::Table)
        return -1;
    const QVector<CanvasItem::TableMerge> &merges = items_.at(index).merges;
    for (int i = 0; i < merges.size(); ++i) {
        if (merges.at(i).span.contains(qRound(mm.x()), qRound(mm.y())))
            return i;
    }
    return -1;
}

void LabelCanvas::tableAnchorCellAt(int index, const QPointF &mm, int *row, int *col) const
{
    if (row)
        *row = -1;
    if (col)
        *col = -1;
    if (index < 0 || index >= items_.size() || items_.at(index).kind != CanvasKind::Table)
        return;
    const CanvasItem &item = items_.at(index);
    const int rows = qMax(1, item.rows);
    const int cols = qMax(1, item.cols);
    // 逐行/逐列边界里线性找行/列（均分时与老公式一致）。
    const QVector<double> xs = tableAxisBoundsMm(item.colFracs, cols,
                                                 item.boxMm.left(), item.boxMm.width());
    const QVector<double> ys = tableAxisBoundsMm(item.rowFracs, rows,
                                                 item.boxMm.top(), item.boxMm.height());
    int r = -1;
    int c = -1;
    for (int i = 0; i < rows; ++i) {
        if (mm.y() >= ys.at(i) && mm.y() < ys.at(i + 1)) {
            r = i;
            break;
        }
    }
    for (int i = 0; i < cols; ++i) {
        if (mm.x() >= xs.at(i) && mm.x() < xs.at(i + 1)) {
            c = i;
            break;
        }
    }
    if (r < 0 || r >= item.rows || c < 0 || c >= item.cols)
        return;
    // 落在合并区里 → 映射到锚格（编辑框贴区矩形）。
    for (const CanvasItem::TableMerge &merge : item.merges) {
        if (merge.span.contains(c, r)) {
            *row = merge.span.y();
            *col = merge.span.x();
            return;
        }
    }
    *row = r;
    *col = c;
}

// 合并区字体：字高 = 区高 × 0.5，超宽按比例缩（与 fontForTableCell 同式）。
QFont LabelCanvas::fontForTableCellBox(int index, const QRectF &boxMm, const QString &text) const
{
    Q_UNUSED(index);
    int px = qMax(6, qRound(boxMm.height() * 0.5 * scale()));
    if (!text.isEmpty() && boxMm.width() > 0.0) {
        QFont f = uiFont(px);
        const QFontMetricsF fm(f);
        const double tw = fm.horizontalAdvance(text);
        const double avail = boxMm.width() * scale() - 4.0;
        if (tw > avail && avail > 1.0)
            px = qMax(6, int(px * avail / tw));
    }
    return uiFont(px);
}

// §10.42 单元选区高亮：选区格的并集矩形，蓝色细框 + 半透明罩。
// （交互未取证——原版是「先选格再点合并」的对话框流程，这里按多选同款配色自绘。）
void LabelCanvas::paintCellSelection(QPainter &p, int index)
{
    if (index != cellSelTable_ || cellSelection_.isNull())
        return;
    const CanvasItem &item = items_.at(index);
    if (item.kind != CanvasKind::Table)
        return;
    const QRectF r = itemRectPx(index);
    const int rows = qMax(1, item.rows);
    const int cols = qMax(1, item.cols);
    const int c0 = qBound(0, qMin(cellSelection_.left(), cellSelection_.right()), cols - 1);
    const int c1 = qBound(0, qMax(cellSelection_.left(), cellSelection_.right()), cols - 1);
    const int r0 = qBound(0, qMin(cellSelection_.top(), cellSelection_.bottom()), rows - 1);
    const int r1 = qBound(0, qMax(cellSelection_.top(), cellSelection_.bottom()), rows - 1);
    // 逐行/逐列边界（px）。
    const QVector<double> xs = tableAxisBoundsMm(item.colFracs, cols, r.left(), r.width());
    const QVector<double> ys = tableAxisBoundsMm(item.rowFracs, rows, r.top(), r.height());
    const QRectF sel(xs.at(c0), ys.at(r0), xs.at(c1 + 1) - xs.at(c0), ys.at(r1 + 1) - ys.at(r0));
    QPen pen(QColor(0x1a, 0x7c, 0xc6), 1.0, Qt::DashLine);
    p.setPen(pen);
    p.setBrush(QColor(0x1a, 0x7c, 0xc6, 30));
    p.drawRect(sel);
}

bool LabelCanvas::tableCellSelection(int index) const
{
    return index == cellSelTable_ && !cellSelection_.isNull();
}

int LabelCanvas::itemAt(const QPointF &pos) const
{
    for (int i = items_.size() - 1; i >= 0; --i) {
        const CanvasItem &item = items_.at(i);
        if (item.kind == CanvasKind::Line) {
            // 线条按「点到线段距离」命中，细线也好点中。
            const QRectF r = itemRectPx(i);
            const QPointF a = item.antiDiagonal ? QPointF(r.left(), r.bottom()) : r.topLeft();
            const QPointF b = item.antiDiagonal ? QPointF(r.right(), r.top()) : r.bottomRight();
            const QPointF ab = b - a;
            const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
            double t = 0.0;
            if (len2 > 0.0)
                t = qBound(0.0, ((pos.x() - a.x()) * ab.x() + (pos.y() - a.y()) * ab.y()) / len2, 1.0);
            const QPointF proj(a.x() + t * ab.x(), a.y() + t * ab.y());
            if (QLineF(pos, proj).length() <= qMax(4.0, item.strokeMm * scale() + 3.0))
                return i;
            continue;
        }
        if (itemRectPx(i).contains(pos))
            return i;
    }
    return -1;
}

int LabelCanvas::cornerAt(const QPointF &pos) const
{
    if (selected_ < 0)
        return -1;
    for (int c = 0; c < 4; ++c)
        if (handleRect(selected_, c).adjusted(-2, -2, 2, 2).contains(pos))
            return c;
    return -1;
}

void LabelCanvas::addText(const QRectF &boxMm, const QString &text)
{
    commitEdit();
    pushUndo();
    items_.append(CanvasItem{boxMm, text});
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

void LabelCanvas::addBarcode(const QRectF &boxMm, const QString &data, int barcodeFormat,
                             const BarcodeStyle &style)
{
    commitEdit();
    CanvasItem item;
    item.boxMm = boxMm;
    item.text = data;
    item.kind = CanvasKind::Barcode;
    item.barcodeFormat = barcodeFormat;
    // 「设置」页字段（§10.37）。
    item.rotationDeg = style.rotationDeg;
    item.barcodePureBarcode = style.pureBarcode;
    item.barcodeExcursionMm = style.excursionMm;
    item.barcodeAlign = style.align;
    item.barcodeCharSize = style.charSize;
    item.barcodeShowStartEndChars = style.showStartEndChars;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

void LabelCanvas::addImage(const QRectF &boxMm, const QImage &image)
{
    if (image.isNull())
        return;
    commitEdit();
    CanvasItem item;
    QRectF box = boxMm;
    // 保持位图宽高比：按框宽缩放，高度由图片比例决定。
    const double aspect = double(image.height()) / qMax(1, image.width());
    const QRectF area = printableRectMm();
    box.setWidth(qMin(box.width(), area.width()));
    box.setHeight(qMin(area.height(), box.width() * aspect));
    item.boxMm = clampToPrintable(box);
    item.kind = CanvasKind::Image;
    item.image = image;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

// ---------------------------------------------------------- 线条 / 矩形 / 表格

// ------------------------------------------------------------------ 选择集
// 单选是「一个主选」，多选是「主选 + 附加」：selected_ 依旧表示主选，
// selection_ 是完整集合。单对象的操作（字号/字体/表格增删行列…）读 selected_，
// 整组操作（拖动、对齐、分布、删除、剪贴板、层序）读 selection_。

void LabelCanvas::setSelection(const QVector<int> &indices, int primary)
{
    QVector<int> next;
    for (int i : indices) {
        if (i >= 0 && i < items_.size() && !next.contains(i))
            next.push_back(i);
    }
    // 组合（§10.47）：groupId ≠ 0 的对象属于同一组，选中其一即选中全组。
    // 点击/框选/Ctrl 加选/selectItem 全部经此入口，组自动作为整体参与
    // 移动/缩放/对齐/删除/复制（多选机制零改动）。
    for (int qi = 0; qi < next.size(); ++qi) {
        const int gid = items_.at(next.at(qi)).groupId;
        if (gid == 0)
            continue;
        for (int j = 0; j < items_.size(); ++j)
            if (items_.at(j).groupId == gid && !next.contains(j))
                next.push_back(j);
    }
    std::sort(next.begin(), next.end());
    selection_ = next;
    selected_ = next.isEmpty() ? -1
                              : (primary >= 0 && next.contains(primary) ? primary : next.last());
    // 正在编辑的对象掉出选择集就收掉编辑框。
    if (editing_ >= 0 && !next.contains(editing_))
        commitEdit();
    emit selectionChanged();
    update();
}

void LabelCanvas::toggleInSelection(int index)
{
    QVector<int> next = selection_;
    if (next.contains(index)) {
        next.removeAll(index);
        setSelection(next, next.isEmpty() ? -1 : (index == selected_ ? next.last() : selected_));
    } else {
        next.push_back(index);
        setSelection(next, index);
    }
}

void LabelCanvas::selectAll()
{
    QVector<int> all;
    for (int i = 0; i < items_.size(); ++i)
        all.push_back(i);
    setSelection(all, all.isEmpty() ? -1 : all.first());
}

void LabelCanvas::clearSelection()
{
    if (selection_.isEmpty() && selected_ < 0)
        return;
    commitEdit();
    setSelection(QVector<int>(), -1);
}

void LabelCanvas::pruneSelection()
{
    QVector<int> next;
    for (int i : selection_) {
        if (i < items_.size())
            next.push_back(i);
    }
    bool primaryStillThere = next.contains(selected_);
    selection_ = next;
    if (!primaryStillThere)
        selected_ = next.isEmpty() ? -1 : next.last();
    if (editing_ >= items_.size())
        editing_ = -1;
}

QVector<int> LabelCanvas::activeSelection() const
{
    if (!selection_.isEmpty())
        return selection_;
    if (selected_ >= 0 && selected_ < items_.size())
        return QVector<int>{selected_};
    return QVector<int>();
}

QRectF LabelCanvas::selectionBoxMm() const
{
    QRectF box;
    for (int i : selection_) {
        if (i < 0 || i >= items_.size())
            continue;
        box = box.isNull() ? items_.at(i).boxMm : box.united(items_.at(i).boxMm);
    }
    return box;
}

// 分布：把首尾之外的对象按「相邻外框间距相等」排开。首尾对象不动。
bool LabelCanvas::groupSelection()
{
    const QVector<int> indices = activeSelection();
    if (indices.size() < 2)
        return false;
    commitEdit();
    pushUndo();
    // 组号取现有最大值 +1：不重用旧号，取消组合后再次组合也不会和
    // 历史组（或导入的 DrawGroup 子项）意外合并。
    int nextId = 0;
    for (const CanvasItem &item : items_)
        nextId = qMax(nextId, item.groupId);
    ++nextId;
    for (int i : indices)
        items_[i].groupId = nextId;
    setSelection(indices, selected_);
    return true;
}

bool LabelCanvas::ungroupSelection()
{
    const QVector<int> indices = activeSelection();
    bool any = false;
    for (int i : indices)
        if (items_.at(i).groupId != 0)
            any = true;
    if (!any)
        return false;
    commitEdit();
    pushUndo();
    for (int i : indices)
        items_[i].groupId = 0;
    setSelection(indices, selected_);
    return true;
}

bool LabelCanvas::distributeSelection(bool horizontal)
{
    if (selection_.size() < 3)
        return false;
    QVector<int> sorted = selection_;
    std::sort(sorted.begin(), sorted.end(), [this, horizontal](int a, int b) {
        const QRectF ra = items_.at(a).boxMm;
        const QRectF rb = items_.at(b).boxMm;
        return (horizontal ? ra.center().x() : ra.center().y())
             < (horizontal ? rb.center().x() : rb.center().y());
    });
    pushUndo();
    const QRectF first = items_.at(sorted.first()).boxMm;
    const QRectF last = items_.at(sorted.last()).boxMm;
    if (horizontal) {
        const double span = last.right() - first.left();
        double used = 0.0;
        for (int i : sorted)
            used += items_.at(i).boxMm.width();
        const double gap = (span - used) / (sorted.size() - 1);
        double x = first.left();
        for (int k = 0; k < sorted.size(); ++k) {
            const int i = sorted.at(k);
            QRectF box = items_.at(i).boxMm;
            if (k > 0 && k < sorted.size() - 1) {
                box.moveLeft(x);
                items_[i].boxMm = box;
            }
            x = box.right() + gap;
        }
    } else {
        const double span = last.bottom() - first.top();
        double used = 0.0;
        for (int i : sorted)
            used += items_.at(i).boxMm.height();
        const double gap = (span - used) / (sorted.size() - 1);
        double y = first.top();
        for (int k = 0; k < sorted.size(); ++k) {
            const int i = sorted.at(k);
            QRectF box = items_.at(i).boxMm;
            if (k > 0 && k < sorted.size() - 1) {
                box.moveTop(y);
                items_[i].boxMm = box;
            }
            y = box.bottom() + gap;
        }
    }
    emit selectionChanged();
    update();
    return true;
}

void LabelCanvas::selectItem(int index)
{
    if (index < -1 || index >= items_.size())
        return;
    if (selected_ == index && selection_.size() == 1)
        return;
    commitEdit();
    setSelection(index >= 0 ? QVector<int>{index} : QVector<int>(), index);
}

void LabelCanvas::setStrokeMm(double mm)
{
    strokePresetMm_ = qMax(0.1, mm);
    if (selected_ >= 0 && selected_ < items_.size()) {
        const CanvasKind kind = items_.at(selected_).kind;
        if (kind == CanvasKind::Line || kind == CanvasKind::Rect ||
            kind == CanvasKind::RoundRect || kind == CanvasKind::Ellipse ||
            kind == CanvasKind::FillPie || kind == CanvasKind::Triangle ||
            kind == CanvasKind::Arrow || kind == CanvasKind::Table) {
            pushUndo();
            items_[selected_].strokeMm = strokePresetMm_;
        }
    }
    update();
}

void LabelCanvas::addLine(const QRectF &boxMm, bool antiDiagonal)
{
    commitEdit();
    CanvasItem item;
    item.strokeMm = strokePresetMm_;
    QRectF box = boxMm.normalized();
    // 水平/垂直的线框会退化成 0 高/宽：留 0.3 mm 的厚度，选中框和拖角才有落脚点。
    if (box.width() < 0.3)
        box.setWidth(0.3);
    if (box.height() < 0.3)
        box.setHeight(0.3);
    item.boxMm = clampToPrintable(box);
    item.kind = CanvasKind::Line;
    item.antiDiagonal = antiDiagonal;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

void LabelCanvas::addRect(const QRectF &boxMm, bool filled)
{
    Q_UNUSED(filled);
    commitEdit();
    CanvasItem item;
    item.strokeMm = strokePresetMm_;
    item.boxMm = clampToPrintable(boxMm.normalized());
    item.kind = CanvasKind::Rect;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

// 形状 5 种：与 addRect 同一套落框（可打印区夹取 + 预设线宽 + 入撤销栈 +
// 选中），几何差异只在 paint 函数（REA 公式见各 paint 注释）。
void LabelCanvas::addRoundRect(const QRectF &boxMm)
{
    commitEdit();
    CanvasItem item;
    item.strokeMm = strokePresetMm_;
    item.boxMm = clampToPrintable(boxMm.normalized());
    item.kind = CanvasKind::RoundRect;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

void LabelCanvas::addEllipse(const QRectF &boxMm)
{
    commitEdit();
    CanvasItem item;
    item.strokeMm = strokePresetMm_;
    item.boxMm = clampToPrintable(boxMm.normalized());
    item.kind = CanvasKind::Ellipse;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

void LabelCanvas::addFillPie(const QRectF &boxMm)
{
    commitEdit();
    CanvasItem item;
    item.strokeMm = strokePresetMm_;
    item.boxMm = clampToPrintable(boxMm.normalized());
    item.kind = CanvasKind::FillPie;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

void LabelCanvas::addTriangle(const QRectF &boxMm)
{
    commitEdit();
    CanvasItem item;
    item.strokeMm = strokePresetMm_;
    item.boxMm = clampToPrintable(boxMm.normalized());
    item.kind = CanvasKind::Triangle;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

void LabelCanvas::addArrow(const QRectF &boxMm)
{
    commitEdit();
    CanvasItem item;
    item.strokeMm = strokePresetMm_;
    item.boxMm = clampToPrintable(boxMm.normalized());
    item.kind = CanvasKind::Arrow;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

// ---------- 剪切框（2026-12-09，反编译 PaintToolbarGroupShearBox）--------

// 剪切框对象（原版 DrawShearBox）：五个工具钮按下拖动松手成对象，shearBoxKind
// 记形状（0 矩形/1 圆角矩形/2 椭圆/3 三角/4 圆形 = 原版五钮顺序）。原版的
// DrawShearBox 是「路径对象」（GraphicsPath 序列化进 PathData），原型拿不到
// 手画的路径数据 → 本机新建 = 虚线占位框 + shearBoxKind（同 DrawSymbol 占位
// 口径），rawJson 空 → .sef 保存警告跳过（文档已注明）。锁定/属性/管理语义与
// 其它对象一致（DrawArea 对 DrawShearBox 无特殊分支）。
void LabelCanvas::addShearBox(const QRectF &boxMm, int shearBoxKind)
{
    commitEdit();
    CanvasItem item;
    item.boxMm = clampToPrintable(boxMm.normalized());
    item.kind = CanvasKind::Raw;           // DrawShearBox 落 §10.42 的 Raw 桶
    item.shearBoxKind = qBound(-1, shearBoxKind, 4);
    item.rawClassName = QStringLiteral("Supvan.LibCore.DrawObjects.DrawShearBox");
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

// ---------- 排列文本（2026-12-04，反编译 DrawArrangeText / ArrangeTextForm）----

// 排列文本字体：原型无字体栈（单色无填充口径），用平台 CJK 栈近似原版宋体。
static const char *kArrangeFontFamily = "Noto Sans CJK SC";

// 原版 GetPathData：路径 1..6 在 350×350 里的定义点（px）。弧/圆逐度采样
//（AddCurve），其余 AddLines / AddCurve——Qt 侧直线直接摆点、曲线用
// QPainterPath cubicTo 拟合（GDI+ Cardinal 0.5 张力 ≈ Catmull-Rom）。
static QVector<QPointF> arrangePathPoints(int pathStyle, int startDeg, int endDeg)
{
    QVector<QPointF> pts;
    if (pathStyle == 1) {
        pts << QPointF(50, 300) << QPointF(300, 50);
    } else if (pathStyle == 2 || pathStyle == 3) {
        pts << QPointF(25, 25) << QPointF(125, 200)
            << QPointF(200, 50) << QPointF(300, 200);
    } else if (pathStyle == 4) {
        pts << QPointF(50, 50) << QPointF(300, 50) << QPointF(300, 300)
            << QPointF(50, 300) << QPointF(50, 50);
    } else if (pathStyle == 5) {
        for (int a = startDeg; a < endDeg; ++a) {
            const qreal rad = qDegreesToRadians(a);
            pts << QPointF(175 - 150 * std::cos(rad), 250 - 150 * std::sin(rad));
        }
    } else if (pathStyle == 6) {
        for (int a = startDeg; a < endDeg; ++a) {
            const qreal rad = qDegreesToRadians(a);
            pts << QPointF(175 - 150 * std::cos(rad), 175 - 150 * std::sin(rad));
        }
    }
    return pts;
}

// 原版 GetLinePoints：整数 Bresenham（step=1 → 每步一点）。Qt 侧直接按浮点
// 直线采样等距点（步长 1 px，端点整数化与原版同口径）。
static QVector<QPointF> arrangeLinePoints(const QPointF &p1, const QPointF &p2)
{
    QVector<QPointF> pts;
    const QPointF a(qRound(p1.x()), qRound(p1.y()));
    const QPointF b(qRound(p2.x()), qRound(p2.y()));
    const QPointF d = b - a;
    const int steps = qMax(1, qRound(std::hypot(d.x(), d.y())));
    for (int i = 0; i <= steps; ++i)
        pts << a + d * (i / double(steps));
    return pts;
}

// 预览用基准线点列 = 原版 _pathData 定义点（GetPathData 的直接输出）。
QVector<QPointF> LabelCanvas::arrangePreviewPath(const ArrangeTextValue &value)
{
    if (value.pathStyle != 5 && value.pathStyle != 6)
        return arrangePathPoints(value.pathStyle, 0, 0);
    return arrangePathPoints(value.pathStyle, value.startDeg, value.endDeg);
}

// 原版 GetAngle：按两点方向角（asin，X 递减时减 180°）。步长为 0 时返回 0。
static double arrangeCharAngle(const QPointF &pt1, const QPointF &pt2)
{
    const double len = std::hypot(pt2.x() - pt1.x(), pt2.y() - pt1.y());
    if (len == 0.0)
        return 0.0;
    if (pt1.x() > pt2.x())
        return qRadiansToDegrees(std::asin((pt1.y() - pt2.y()) / len)) - 180.0;
    return qRadiansToDegrees(std::asin((pt2.y() - pt1.y()) / len));
}

SymbolPath LabelCanvas::arrangeTextGlyphs(const ArrangeTextValue &value,
                                          const QRectF &boxMm)
{
    SymbolPath glyph;
    const QString text = value.text;
    if (text.isEmpty() || boxMm.width() <= 0 || boxMm.height() <= 0)
        return glyph;

    // ---- 原版 GetPathData + DrawTextOnPath Flatten 段：摊成逐 px 采样点列 ----
    QVector<QPointF> path;
    if (value.pathStyle == 5 || value.pathStyle == 6) {
        // 弧/圆不走 Flatten（逐度点直接摆字）；DrawText 用点列本身。
        path = arrangePathPoints(value.pathStyle, value.startDeg, value.endDeg);
        path = arrangePathPoints(value.pathStyle, value.startDeg, value.endDeg);
    } else {
        // 直线/折线/曲线/矩形：GDI+ Flatten(1px) → 每段 Bresenham 采样。
        const QVector<QPointF> def = arrangePathPoints(value.pathStyle, 0, 0);
        QPainterPath curve;
        if (value.pathStyle == 3) {
            // 原版 AddCurve（Cardinal）：四点用 Catmull-Rom 近似（视觉核对过）。
            curve.moveTo(def.at(0));
            for (int i = 0; i + 1 < def.size(); ++i) {
                const QPointF p0 = def.at(qMax(0, i - 1));
                const QPointF p1 = def.at(i);
                const QPointF p2 = def.at(i + 1);
                const QPointF p3 = def.at(qMin(def.size() - 1, i + 2));
                const QPointF c1 = p1 + (p2 - p0) / 6.0;
                const QPointF c2 = p2 - (p3 - p1) / 6.0;
                curve.cubicTo(c1, c2, p2);
            }
        } else {
            curve.moveTo(def.at(0));
            for (int i = 1; i < def.size(); ++i)
                curve.lineTo(def.at(i));
        }
        // GDI+ Flatten(1px) ≈ Qt toSubpathPolygons（多段线也能出，面积 0 的
        // 直线段不会被 toFillPolygons 丢掉）；每段再按原版 GetLinePoints 的
        // 1px 步长摊点。
        const QList<QPolygonF> polys = curve.toSubpathPolygons(QTransform());
        for (const QPolygonF &poly : polys) {
            for (int i = 0; i + 1 < poly.size(); ++i) {
                const QVector<QPointF> seg = arrangeLinePoints(poly.at(i), poly.at(i + 1));
                if (path.isEmpty())
                    path += seg;
                else
                    path += seg.mid(1);
            }
        }
    }
    if (path.size() < 2)
        return glyph;

    // ---- 原版 DrawText：步长 = max(1, 点数/字数)，首点前移居中，逐字旋转 ----
    const int maxPoints = path.size() - 1;
    int step = qMax(1, maxPoints / text.size());
    int val = 0;
    if (const int used = step * text.size(); used < maxPoints)
        val = (maxPoints - used) / 2;
    val = qBound(0, val, maxPoints - 1);

    QFont font(uiFont(qRound(16.0), false, false, false,
                      QString::fromLatin1(kArrangeFontFamily)));
    font.setPixelSize(step); // 原版 DrawRotatedText：font.Size = 步长（px）
    QFontMetricsF fm(font);

    QPainterPath unionPath;
    unionPath.setFillRule(Qt::WindingFill); // 原版 FillMode.Winding
    QPointF prev = path.at(val);
    int cur = val;
    for (int i = 0; i < text.size(); ++i) {
        const int next = cur + step;
        if (next > maxPoints || next >= path.size())
            break;
        cur = next;
        const QPointF anchor = path.at(qBound(0, cur - step / 2, path.size() - 1));
        double angle;
        if (i == text.size() - 1) {
            const int a = qMax(0, cur - step / 2 - 1);
            const int b = qMin(maxPoints, cur - step / 2 + 1);
            const QPointF pa = path.at(qBound(0, a, path.size() - 1));
            const QPointF pb = path.at(qBound(0, b, path.size() - 1));
            angle = arrangeCharAngle(pa, pb);
        } else {
            angle = arrangeCharAngle(prev, path.at(cur));
        }
        // 原版 AddString 后 RotateAt(angle, 锚点)：Qt 侧 QTransform 等价。
        const QString ch = text.mid(i, 1);
        const qreal w = fm.horizontalAdvance(ch);
        QPainterPath charPath;
        charPath.addText(QPointF(-w / 2.0, 0.0), font, ch); // Alignment=Center
        charPath = QTransform::fromTranslate(anchor.x(), anchor.y())
                       .rotate(angle) // 绕锚点转（锚点即原点，与 RotateAt 同序）
                       .map(charPath);
        unionPath.addPath(charPath);
        prev = path.at(cur);
    }
    if (unionPath.isEmpty())
        return glyph;

    // ---- 原版 Zoom：字形并集 bounds → boxMm（原版 Bounds = 可打印区全域）----
    const QRectF src = unionPath.boundingRect();
    if (src.width() <= 0 || src.height() <= 0)
        return glyph;
    QTransform zoom;
    zoom.translate(boxMm.left() * 8.0, boxMm.top() * 8.0);
    zoom.scale(boxMm.width() * 8.0 / src.width(),
               boxMm.height() * 8.0 / src.height());
    zoom.translate(-src.left(), -src.top());
    const QPainterPath mapped = unionPath * zoom;

    // QPainterPath → SymbolPath（GDI+ 口径：0 起点/1 直线，贝塞尔成组 3,3,3）。
    for (int i = 0; i < mapped.elementCount(); ++i) {
        const QPainterPath::Element &e = mapped.elementAt(i);
        glyph.points << QPointF(e.x, e.y);
        glyph.types << (e.type == QPainterPath::MoveToElement ? 0 : 1);
    }
    glyph.winding = true;
    return glyph;
}

// 插入排列文本：字形轮廓落对象（原版坐标 = mm×8 的 px 空间，画布/PDF 共用）。
// strokeMm 给默认 0.3（对象线宽，描边字形用）；文本存 item.text。
void LabelCanvas::addArrangeText(const QRectF &boxMm, const ArrangeTextValue &value)
{
    commitEdit();
    SymbolPath glyph = arrangeTextGlyphs(value, boxMm);
    CanvasItem item;
    item.strokeMm = 0.3;
    item.boxMm = clampToPrintable(boxMm.normalized());
    item.kind = CanvasKind::ArrangeText;
    item.text = value.text;
    item.arrange = value;
    item.arrange.showBaseline = false; // 原版 FormClosing：ShowPath = false
    item.arrangeGlyph = glyph;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

// ── 线缆标签（2026-12-06，反编译 DrawCable* 四类 + CableForm）──────────────

void LabelCanvas::addCable(const QRectF &boxMm, const CableValue &value)
{
    commitEdit();
    CanvasItem item;
    item.strokeMm = 0.3;
    item.kind = CanvasKind::Cable;
    item.boxMm = clampToPrintable(boxMm.normalized());
    item.text = value.style == 0 ? value.textA : value.style == 1
                                                ? QStringLiteral("ABC")
                                                : QStringLiteral("1");
    item.cable = value;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

bool LabelCanvas::updateCable(int index, const CableValue &value)
{
    if (index < 0 || index >= items_.size() || items_.at(index).kind != CanvasKind::Cable)
        return false;
    commitEdit();
    pushUndo();
    CanvasItem &item = items_[index];
    item.cable = value;
    item.text = value.style == 0 ? value.textA : value.style == 1
                                                ? QStringLiteral("ABC")
                                                : QStringLiteral("1");
    update();
    emit selectionChanged();
    return true;
}

// 格几何 = 反编译 BuildCableLayouts 公式的毫米版（原版 px@8dpi ÷ 8 = mm）：
//   对折 Folded：电缆圆轴宽 = 直径?size : size×π（px→mm），左右两格均分余宽、
//     轴夹在中间；AAAA/AABB 横排（0°），AAAAV/AABBV 竖排（A 格 270°、B 格 90°）；
//     AABB 时 B 格文本 = textB，AAAA 时 B 格 = textA 且只读跟 A 联动。
//   缠绕 Wrap：块宽 = 字高（MeasureTextHeight 原版是 GDI 量高 +2px，原型用
//     框高×0.7 同一套文本字高比）；格数 = 框宽÷块宽，SytleFull=false 再减半；
//     RepeatText=false 退化成单格铺满。全部块 270° 竖排（InitDrawTexts 实证）。
//   面板/端口 FacePlate/Panel：块宽 = 框宽÷blockCount（BuildCableLayouts 不用
//     BlockWidth——那只在 ReBuildBounds 时算总宽用），块间分割线按 SplitStyle；
//     端口 Panel 默认竖排+划线（.ctor），方向钮仍可改。
LabelCanvas::CableLayoutGeom LabelCanvas::cableLayoutGeom(const CableValue &value,
                                                          const QRectF &boxMm)
{
    CableLayoutGeom geom;
    const QRectF b = boxMm.normalized();
    if (b.width() <= 0.1 || b.height() <= 0.1)
        return geom;
    const double axisMm = value.unit == 0 ? value.cableSizeMm * M_PI : value.cableSizeMm;
    if (value.style == 0) { // Folded 对折
        const double axis = qBound(0.0, axisMm, b.width());
        const double side = (b.width() - axis) / 2.0;
        const bool vertical = value.layout == 1 || value.layout == 3; // AAAAV/AABBV
        const bool ab = value.layout == 2 || value.layout == 3;       // AABB/AABBV
        CableCell a;
        a.boxMm = QRectF(b.left(), b.top(), side, b.height());
        a.text = value.textA;
        a.rotationDeg = vertical ? 270 : 0;
        geom.cells.append(a);
        CableCell c;
        c.boxMm = QRectF(b.left() + side + axis, b.top(), side, b.height());
        c.text = ab ? value.textB : value.textA;
        c.rotationDeg = vertical ? 90 : 0;
        geom.cells.append(c);
        // 轴：DrawAssistLines —— None 时只有 LightGray 点划中缝线；其余画轴
        // 两侧边线（Dash）+ 中缝（DashDot 黑）。
        if (value.splitStyle == 0) {
            geom.axisMidlineOnly = true;
            geom.axisMidFrom = QPointF(b.left() + side + axis / 2.0, b.top());
            geom.axisMidTo = QPointF(b.left() + side + axis / 2.0, b.bottom());
        } else {
            geom.axisLines.append({ QPointF(b.left() + side, b.top()),
                                    QPointF(b.left() + side, b.bottom()), 0 });
            geom.axisLines.append({ QPointF(b.left() + side + axis, b.top()),
                                    QPointF(b.left() + side + axis, b.bottom()), 0 });
            geom.axisMidFrom = QPointF(b.left() + side + axis / 2.0, b.top());
            geom.axisMidTo = QPointF(b.left() + side + axis / 2.0, b.bottom());
        }
        return geom;
    }
    if (value.style == 1) { // Wrap 缠绕
        // 块宽（原版 MeasureTextHeight = GDI 字高 + 2px@8dpi；原型按文本字高比
        // 0.7 × 框高 + 0.25mm 近似，同 kTextHeightRatio 一族口径，文档已注明）。
        double blockMm = b.height() * 0.7 + 0.25;
        int count = 1;
        if (value.repeatText) {
            count = int(b.width() / blockMm);
            if (count < 1)
                count = 1;
            if (!value.styleFull)
                count /= 2; // 样式二：块数减半（BuildCableLayouts num2 /= 2）
            // 原版把余宽摊进块宽（num += num3 / num2）。
            if (count > 0)
                blockMm += (b.width() - blockMm * count) / count;
        } else {
            blockMm = b.width(); // 单格铺满
            count = 1;
        }
        for (int i = 0; i < count; ++i) {
            CableCell c;
            c.boxMm = QRectF(b.left() + i * blockMm, b.top(), blockMm, b.height());
            c.text = i == 0 ? QStringLiteral("ABC") : QStringLiteral("ABC");
            c.rotationDeg = 270; // InitDrawTexts：DrawText.RotationAngle = Angle_270
            geom.cells.append(c);
        }
        return geom;
    }
    // FacePlate 面板 / Panel 端口：块宽 = 框宽 ÷ 块数（BlockWidth 只进 ReBuildBounds）。
    const int n = qMax(1, value.blockCount);
    const double blockMm = b.width() / n;
    for (int i = 0; i < n; ++i) {
        CableCell c;
        c.boxMm = QRectF(b.left() + i * blockMm, b.top(), blockMm, b.height());
        c.text = QString::number(i + 1); // InitDrawTexts 未重载 → 原版 InitText((i+1))
        c.rotationDeg = value.orientation == 1 ? 270 : 0;
        geom.cells.append(c);
    }
    for (int i = 0; i < n - 1; ++i) {
        const double x = b.left() + (i + 1) * blockMm;
        geom.splitLines.append({ QPointF(x, b.top()), QPointF(x, b.bottom()),
                                 value.splitStyle });
    }
    return geom;
}

// 排列文本画布渲染：SymbolPath（mm×8 坐标）→ 画布 px（÷8 × scale），描边。
// 原版 Draw 是 Fill+Draw 同色（黑），原型单色描边口径一致。
void LabelCanvas::paintArrangeText(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    const SymbolPath &glyph = item.arrangeGlyph;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(Qt::black, qMax(1.0, item.strokeMm * scale())));
    p.setBrush(Qt::NoBrush);
    if (!glyph.isValid()) {
        // 字形没落上（空文本/构造失败）：虚线占位框 + 文本（原型自定口径）。
        QPen pen(Qt::gray, 1.0, Qt::DashLine);
        p.setPen(pen);
        p.drawRect(r.adjusted(1, 1, -1, -1));
        p.setPen(Qt::black);
        p.setFont(uiFont(qMax(6, qRound(10.0 * scale()))));
        p.drawText(r.adjusted(3, 2, -3, -2), Qt::AlignHCenter | Qt::AlignVCenter,
                   item.text.isEmpty() ? QStringLiteral("排列文本") : item.text);
        p.restore();
        return;
    }
    QTransform t;
    t.scale(scale() / 8.0, scale() / 8.0);
    p.drawPath(symbolPath(glyph) * t);
    p.restore();
}

// 线缆标签画布渲染（2026-12-06）：格几何 = cableLayoutGeom（BuildCableLayouts
// 毫米版），格内文本居中、FitBounds（原版 CreateChildDrawText 的 FitBounds=
// FitFontSize=true → 字高吃满格），旋转按格；分割线/轴按 DrawAssistLines。
void LabelCanvas::paintCable(QPainter &p, int index, const QRectF &r)
{
    const CanvasItem &item = items_.at(index);
    const CableLayoutGeom geom = cableLayoutGeom(item.cable, item.boxMm);
    const double pageLeft = pageRect().left();
    const double pageTop = pageRect().top();
    const double stroke = qMax(1.0, item.strokeMm * scale());
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    // 格文本：字高吃满格（FitBounds/FitFontSize），取「格高/格宽较小者 × 0.7」
    //（竖排块是宽吃字高），居中。原版单色黑。
    for (const CableCell &cell : geom.cells) {
        const QRectF cellPx(pageLeft + cell.boxMm.left() * scale(),
                            pageTop + cell.boxMm.top() * scale(),
                            cell.boxMm.width() * scale(),
                            cell.boxMm.height() * scale());
        p.save();
        if (cell.rotationDeg) {
            p.translate(cellPx.center());
            p.rotate(cell.rotationDeg);
            p.translate(-cellPx.center());
        }
        p.setPen(Qt::black);
        const int px = qMax(6, qRound(qMin(cellPx.width(), cellPx.height()) * 0.7));
        p.setFont(uiFont(px, true)); // 原版 MeasureTextHeight 用 FontStyle.Bold
        p.drawText(cellPx, Qt::AlignHCenter | Qt::AlignVCenter, cell.text);
        p.restore();
    }
    // 面板/端口块间分割线（Dot=点线、Dash=划线、Solid=实线、None=不画）。
    if (!geom.splitLines.isEmpty()) {
        for (const CableLayoutGeom::LineSeg &seg : geom.splitLines) {
            Qt::PenStyle style = Qt::DotLine;
            if (seg.splitStyle == 2)
                style = Qt::DashLine; // Dash（原版 DashPattern 10,5 近似）
            else if (seg.splitStyle == 3)
                style = Qt::SolidLine;
            QPen pen(Qt::black, qMax(1.0, 0.3 * scale()), style);
            p.setPen(pen);
            p.drawLine(QPointF(pageLeft + seg.from.x() * scale(),
                               pageTop + seg.from.y() * scale()),
                       QPointF(pageLeft + seg.to.x() * scale(),
                               pageTop + seg.to.y() * scale()));
        }
    }
    // 对折电缆轴。
    if (item.cable.style == 0) {
        if (geom.axisMidlineOnly) {
            // SplitStyle.None：LightGray 点划中缝线（原版 DrawAssistLines None 分支）。
            QPen pen(Qt::lightGray, 1.0, Qt::DashDotLine);
            p.setPen(pen);
            p.drawLine(QPointF(pageLeft + geom.axisMidFrom.x() * scale(),
                               pageTop + geom.axisMidFrom.y() * scale()),
                       QPointF(pageLeft + geom.axisMidTo.x() * scale(),
                               pageTop + geom.axisMidTo.y() * scale()));
        } else {
            for (const CableLayoutGeom::LineSeg &seg : geom.axisLines) {
                QPen pen(Qt::lightGray, 1.0, Qt::DashLine);
                p.setPen(pen);
                p.drawLine(QPointF(pageLeft + seg.from.x() * scale(),
                                   pageTop + seg.from.y() * scale()),
                           QPointF(pageLeft + seg.to.x() * scale(),
                                   pageTop + seg.to.y() * scale()));
            }
            QPen pen(Qt::black, qMax(1.0, 0.3 * scale()), Qt::DashDotLine);
            p.setPen(pen);
            p.drawLine(QPointF(pageLeft + geom.axisMidFrom.x() * scale(),
                               pageTop + geom.axisMidFrom.y() * scale()),
                       QPointF(pageLeft + geom.axisMidTo.x() * scale(),
                               pageTop + geom.axisMidTo.y() * scale()));
        }
    }
    p.restore();
}

void LabelCanvas::addSymbol(const QRectF &boxMm, const SymbolPath &symbol, bool keepAspect)
{
    if (!symbol.isValid())
        return;
    commitEdit();
    CanvasItem item;
    item.kind = CanvasKind::Symbol;
    item.symbol = symbol;
    // 按符号自己的宽高比把框收一下：放进去就是等比、不拉伸。
    // 装饰框（keepAspect=false）不缩：原版就是把它拉满标签四周当花边。
    const QRectF bounds = symbol.bounds();
    QRectF box = boxMm.normalized();
    if (keepAspect && bounds.width() > 0.0 && bounds.height() > 0.0) {
        const double aspect = bounds.height() / bounds.width();
        if (box.height() > box.width() * aspect)
            box.setHeight(box.width() * aspect);
        else
            box.setWidth(box.height() / aspect);
    }
    item.boxMm = clampToPrintable(box);
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

bool LabelCanvas::bindItemToColumn(int index, const QString &column, const QString &columnName,
                                   const QString &value)
{
    if (index < 0 || index >= items_.size())
        return false;
    commitEdit();
    pushUndo();
    items_[index].dataColumn = column;
    items_[index].dataColumnName = columnName;
    if (!value.isEmpty())
        items_[index].text = value;
    emit selectionChanged();
    update();
    return true;
}

bool LabelCanvas::updateSharedVariable(int index, const QString &varElement,
                                       bool isSharedVariable, int sharedVariableType)
{
    if (index < 0 || index >= items_.size())
        return false;
    commitEdit();
    pushUndo();
    items_[index].varElement = varElement;
    items_[index].isSharedVariable = isSharedVariable;
    items_[index].sharedVariableType = sharedVariableType;
    emit selectionChanged();
    update();
    return true;
}

int LabelCanvas::applyExcelRow(const QStringList &headers, const QStringList &row)
{
    int filled = 0;
    for (CanvasItem &item : items_) {
        if (item.dataColumn.isEmpty())
            continue;
        const int column = headers.indexOf(item.dataColumn);
        if (column < 0 || column >= row.size())
            continue;
        item.text = row.at(column);
        ++filled;
    }
    if (filled > 0) {
        emit selectionChanged();
        update();
    }
    return filled;
}

int LabelCanvas::autoBindExcelColumns(const QStringList &headers, const QStringList &row)
{
    if (items_.isEmpty() || headers.isEmpty())
        return 0;
    commitEdit();
    pushUndo();
    QVector<int> order;
    order.reserve(items_.size());
    for (int i = 0; i < items_.size(); ++i) {
        // 只有「能装文字」的对象参与自动分配：文本与条码。
        // 否则外层矩形/装饰框/图片会先吃掉一列（实测：50×30 样例里那个外框
        // 顶边在最上面，把「设备名」这列抢走，画布上第一格显示成了 IP）。
        if (items_.at(i).kind != CanvasKind::Text && items_.at(i).kind != CanvasKind::Barcode)
            continue;
        order.push_back(i);
    }
    if (order.isEmpty())
        return 0;
    std::stable_sort(order.begin(), order.end(), [this](int a, int b) {
        const QRectF &ra = items_.at(a).boxMm;
        const QRectF &rb = items_.at(b).boxMm;
        // 顶边差不到半毫米算同一行，再按左边排（02F 上下两格的 y 差 10 mm，一定分得开）。
        if (qAbs(ra.top() - rb.top()) > 0.5)
            return ra.top() < rb.top();
        return ra.left() < rb.left();
    });
    int bound = 0;
    for (int slot = 0; slot < order.size() && slot < headers.size(); ++slot) {
        const int index = order.at(slot);
        items_[index].dataColumn = headers.at(slot);
        if (!row.isEmpty() && slot < row.size())
            items_[index].text = row.at(slot);
        ++bound;
    }
    emit selectionChanged();
    update();
    return bound;
}

QString LabelCanvas::itemDataColumn(int index) const
{
    if (index < 0 || index >= items_.size())
        return QString();
    return items_.at(index).dataColumn;
}

void LabelCanvas::setItems(const QVector<CanvasItem> &items)
{
    commitEdit();
    pushUndo();
    items_ = items;
    // 辅助线是运行态，跟着旧文档走：整份导入时清掉。
    guides_.clear();
    guideDragIndex_ = -1;
    selected_ = items_.isEmpty() ? -1 : 0;
    selection_ = items_.isEmpty() ? QVector<int>() : QVector<int>{0};
    emit selectionChanged();
    update();
}

// 属性写回：替换单个对象，选择集与辅助线不动（表格属性对话框 OK 后走这里）。
void LabelCanvas::patchItem(int index, const CanvasItem &item)
{
    if (index < 0 || index >= items_.size())
        return;
    commitEdit();
    pushUndo();
    items_[index] = item;
    update();
}

// 区域反色（CommandReverseColor，71 IL）：遍历选中对象逐个翻转 ReverseColor，
// 入撤销栈后重绘。原版无选中也会 AddCommandToHistory（空命令）——原型无选中
// 直接返回 false 由调用方提示（自定，注明）。
bool LabelCanvas::reverseSelection()
{
    const QVector<int> indices = activeSelection();
    if (indices.isEmpty())
        return false;
    commitEdit();
    pushUndo();
    for (int i : indices)
        items_[i].reverseColor = !items_.at(i).reverseColor;
    update();
    return true;
}

void LabelCanvas::addFrame(const QRectF &boxMm, const FrameMotif &motif)
{
    if (!motif.isValid())
        return;
    commitEdit();
    CanvasItem item;
    item.kind = CanvasKind::Frame;
    item.frame = motif;
    item.boxMm = clampToPrintable(boxMm.normalized());
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

void LabelCanvas::addTable(const QRectF &boxMm, int rows, int cols)
{
    commitEdit();
    CanvasItem item;
    item.strokeMm = strokePresetMm_;
    item.boxMm = clampToPrintable(boxMm.normalized());
    item.kind = CanvasKind::Table;
    item.rows = qMax(1, rows);
    item.cols = qMax(1, cols);
    item.cells = QVector<QString>(item.rows * item.cols);
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
}

// ---------------------------------------------------------------- B3 日期时间

int LabelCanvas::addDateTime(const QRectF &boxMm, const DateTimeValue &value)
{
    commitEdit();
    CanvasItem item;
    item.kind = CanvasKind::DateTime;
    item.boxMm = clampToPrintable(boxMm.normalized());
    item.dateTimeLive = value.live;
    item.dateFormat = value.dateFormat.isEmpty()
                          ? QStringLiteral("yyyy年MM月dd日") : value.dateFormat;
    item.timeFormat = value.timeFormat.isEmpty()
                          ? QStringLiteral("HH:mm:ss") : value.timeFormat;
    item.fixedDate = value.date;
    item.fixedTime = value.time;
    item.offsetMinutes = value.offsetMinutes;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
    update();
    return last;
}

bool LabelCanvas::updateDateTime(int index, const DateTimeValue &value)
{
    if (index < 0 || index >= items_.size() || items_.at(index).kind != CanvasKind::DateTime)
        return false;
    commitEdit();
    pushUndo();
    CanvasItem &item = items_[index];
    item.dateTimeLive = value.live;
    item.dateFormat = value.dateFormat.isEmpty()
                          ? QStringLiteral("yyyy年MM月dd日") : value.dateFormat;
    item.timeFormat = value.timeFormat.isEmpty()
                          ? QStringLiteral("HH:mm:ss") : value.timeFormat;
    item.fixedDate = value.date;
    item.fixedTime = value.time;
    item.offsetMinutes = value.offsetMinutes;
    update();
    return true;
}

// 渲染文本：基准时刻（live = at；非 live = 对象里的固定日期/时间，缺哪半边就用 at
// 补哪半边——对话框里日期/时间各自独立设置）+ 时间偏移，再按格式串输出。
QString LabelCanvas::formatDateTimeText(const CanvasItem &item, const QDateTime &at)
{
    if (item.kind != CanvasKind::DateTime)
        return item.text;
    QDateTime base = at;
    if (!item.dateTimeLive) {
        const QDate d = item.fixedDate.isValid() ? item.fixedDate : at.date();
        const QTime t = item.fixedTime.isValid() ? item.fixedTime : at.time();
        base = QDateTime(d, t);
    }
    base = base.addSecs(qint64(item.offsetMinutes) * 60);
    return base.toString(item.dateFormat + QLatin1Char(' ') + item.timeFormat);
}

QString LabelCanvas::currentDateTimeText(int index) const
{
    if (index < 0 || index >= items_.size())
        return QString();
    return formatDateTimeText(items_.at(index), QDateTime::currentDateTime());
}

// ---------------------------------------------------------------- §10.40 序号/标识

// 序号对象：插入直接建对象不弹窗（= 原版对象面板「序号」→ CreateNewSerialNumber）。
// 框由主窗口按可打印区 Inflate(-2mm) 再 Inflate(-1,-1) 算好传入；字段默认值
// 见 SerialValue（.ctor 实证 style=1、interval=1、index=0）。
int LabelCanvas::addSerial(const QRectF &boxMm, const SerialValue &value)
{
    commitEdit();
    CanvasItem item;
    item.kind = CanvasKind::Serial;
    item.boxMm = clampToPrintable(boxMm.normalized());
    item.snStyle = value.style;
    item.snInterval = value.interval;
    item.snIndex = value.index;
    item.snPrefix = value.prefix;
    item.snSuffix = value.suffix;
    item.snStart = value.start;
    item.snEnd = value.end;
    item.snValues = value.values;
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
    update();
    return last;
}

// 排列文本写回（双击重排，原型扩展口径）：按当前 box 与新参数重算字形。
bool LabelCanvas::updateArrangeText(int index, const ArrangeTextValue &value)
{
    if (index < 0 || index >= items_.size() || items_.at(index).kind != CanvasKind::ArrangeText)
        return false;
    commitEdit();
    pushUndo();
    CanvasItem &item = items_[index];
    item.arrange = value;
    item.text = value.text;
    item.arrange.showBaseline = false; // 原版 FormClosing：ShowPath = false
    item.arrangeGlyph = arrangeTextGlyphs(value, item.boxMm);
    update();
    return true;
}

// 序号写回（= 原版 SerialDialog FormClosing 全字段写回；start/end 的按样式
// 规范化在对话框「确定」时做完，这里照单全收）。
bool LabelCanvas::updateSerial(int index, const SerialValue &value)
{
    if (index < 0 || index >= items_.size() || items_.at(index).kind != CanvasKind::Serial)
        return false;
    commitEdit();
    pushUndo();
    CanvasItem &item = items_[index];
    item.snStyle = value.style;
    item.snInterval = value.interval;
    item.snIndex = value.index;
    item.snPrefix = value.prefix;
    item.snSuffix = value.suffix;
    item.snStart = value.start;
    item.snEnd = value.end;
    item.snValues = value.values;
    update();
    return true;
}

// 标识对象：原版 InsertObject 不做可打印区夹取（首个放可打印区左上、后续接
// 右缘，位置由主窗口算好传入），这里只落框入栈。
int LabelCanvas::addMark(const QRectF &boxMm, const SymbolPath &path, bool hollow)
{
    if (!path.isValid())
        return -1;
    commitEdit();
    CanvasItem item;
    item.kind = CanvasKind::Mark;
    item.markPath = path;
    item.markHollow = hollow;
    item.boxMm = boxMm.normalized();
    pushUndo();
    items_.append(item);
    const int last = int(items_.size()) - 1;
    setSelection(QVector<int>{last}, last);
    update();
    return last;
}

// 序号计数（照反编译 get_SNCount，§10.40）：
//   style 0 → Values.Count（空 → 落空 → 1）；
//   1/2/5/10/11 → 十进制、3/4 → 字符码点、6/8 → 八进制、7/9 → 十六进制，
//   均为 |parse(End) - parse(Start)| / GetSafeStep(Interval) + 1（整除）；
//   其余样式 → 1。
int LabelCanvas::serialNumberCount(const SerialValue &v)
{
    if (v.style == 0)
        return v.values.isEmpty() ? 1 : v.values.size();
    const double step = serialSafeStep(v.interval);
    switch (v.style) {
    case 1: case 2: case 5: case 10: case 11: {
        const double diff = qFabs(parseSerialDec(v.end) - parseSerialDec(v.start));
        return int(diff / step) + 1;
    }
    case 3: case 4: {
        const double diff = qFabs(double(parseSerialChar(v.end) - parseSerialChar(v.start)));
        return int(diff / step) + 1;
    }
    case 6: case 8: {
        const double diff = qFabs(double(parseSerialInt(v.end, 8) - parseSerialInt(v.start, 8)));
        return int(diff / step) + 1;
    }
    case 7: case 9: {
        const double diff = qFabs(double(parseSerialHex(v.end) - parseSerialHex(v.start)));
        return int(diff / step) + 1;
    }
    default:
        return 1;
    }
}

int LabelCanvas::serialNumberCount(const CanvasItem &item)
{
    SerialValue v;
    v.style = item.snStyle;
    v.interval = item.snInterval;
    v.start = item.snStart;
    v.end = item.snEnd;
    v.values = item.snValues;
    return serialNumberCount(v);
}

// 序号渲染文本（照反编译 get_SNText，§10.40）：
//   SNIndex 先夹进 [0, count-1]；
//   style 0 命中 Values[i] 时原样返回（不拼前后缀、不追加提示行，原版 IL 113
//   br 819）；Values 空 / 越界才落到 StartValue 走拼接；
//   值计算用原始 Interval（i * Interval，不是 GetSafeStep）；
//   1/10 → 十进制 ToString（style 1 内部三分支内容相同，混淆残留）；2 → "000"
//   补足 3 位、5 → "00" 补足 2 位、11 → "0000" 补足 4 位（IL 166/327/438 实证）；
//   3/4 → (char)(parse(Start) + i*Interval)；
//   6 → 八进制补足 3 位；8 → 八进制补足 2 位；7 → '0X' + 大写十六进制 2 位；
//   9 → 大写十六进制 2 位。
//   结果 = Prefix + 值 + Suffix；Length==1（UTF-16 单元，与 C# string.Length 同
//   口径）时末尾追加白条补偿提示行（#US 0x18d，IL 802 实证）。
QString LabelCanvas::serialNumberText(const SerialValue &v, int index)
{
    const int count = serialNumberCount(v);
    const int i = qBound(0, index, count - 1);
    QString value;
    if (v.style == 0 && i < v.values.size())
        return v.values.at(i); // 命中 Values：原样返回
    switch (v.style) {
    case 2: case 5: case 1: case 10: case 11: {
        value = QString::number(parseSerialDec(v.start) + i * v.interval);
        // 补零格式串照 IL 原文：2 → ToString("000")（IL 166）、5 → "00"（IL 327）、
        // 11 → "0000"（IL 438）；1/10 → 纯 ToString。
        if (v.style == 2)
            value = value.rightJustified(3, QLatin1Char('0'));
        else if (v.style == 5)
            value = value.rightJustified(2, QLatin1Char('0'));
        else if (v.style == 11)
            value = value.rightJustified(4, QLatin1Char('0'));
        break;
    }
    case 3: case 4: {
        value = QString(QChar(ushort(parseSerialChar(v.start) + i * v.interval)));
        break;
    }
    case 6: case 8: {
        const int x = int(parseSerialInt(v.start, 8) + i * v.interval);
        value = QString::number(x, 8).rightJustified(v.style == 6 ? 3 : 2, QLatin1Char('0'));
        break;
    }
    case 7: case 9: {
        const int x = int(parseSerialHex(v.start) + i * v.interval);
        const QString hex = QString::number(quint32(x), 16).toUpper()
                                .rightJustified(2, QLatin1Char('0'));
        value = v.style == 7 ? QStringLiteral("0X") + hex : hex;
        break;
    }
    default:
        value = v.start; // 未知样式与 style 0 落空（Values 空 / 越界）都走 StartValue
        break;
    }
    QString full = v.prefix + value + v.suffix;
    if (full.size() == 1)
        full += QString::fromUtf8(kSerialWhiteBarHint);
    return full;
}

QString LabelCanvas::serialNumberText(const CanvasItem &item, int index)
{
    SerialValue v;
    v.style = item.snStyle;
    v.interval = item.snInterval;
    v.prefix = item.snPrefix;
    v.suffix = item.snSuffix;
    v.start = item.snStart;
    v.end = item.snEnd;
    v.values = item.snValues;
    return serialNumberText(v, index);
}

QString LabelCanvas::tableCellText(int itemIndex, int row, int col) const
{
    if (itemIndex < 0 || itemIndex >= items_.size())
        return QString();
    const CanvasItem &item = items_.at(itemIndex);
    if (item.kind != CanvasKind::Table)
        return QString();
    return item.cellText(row, col);
}

bool LabelCanvas::setTableCellText(int itemIndex, int row, int col, const QString &text)
{
    if (itemIndex < 0 || itemIndex >= items_.size())
        return false;
    CanvasItem &item = items_[itemIndex];
    if (item.kind != CanvasKind::Table)
        return false;
    const int i = row * item.cols + col;
    if (row < 0 || row >= item.rows || col < 0 || col >= item.cols || i < 0 || i >= item.cells.size())
        return false;
    item.cells[i] = text;
    update();
    return true;
}

// 表格行/列编辑：作用于选中的表格对象。均分行高/列宽，所以插删只改 rows/cols 与单元数组。
bool LabelCanvas::tableInsertRow(bool above)
{
    if (selected_ < 0 || selected_ >= items_.size() || items_.at(selected_).kind != CanvasKind::Table)
        return false;
    const int at = above ? 0 : items_.at(selected_).rows;
    const int cols = items_.at(selected_).cols;
    QVector<QString> cells = items_.at(selected_).cells;
    cells.insert(at * cols, cols, QString());
    pushUndo();
    items_[selected_].cells = cells;
    ++items_[selected_].rows;
    // 逐行分数：新行取邻行（顶部 → 原首行、底部 → 原末行）的分数，再归一。
    if (!items_[selected_].rowFracs.isEmpty()) {
        QVector<double> fr = items_[selected_].rowFracs;
        fr.insert(qBound(0, at, fr.size()),
                  fr.value(at == 0 ? 0 : fr.size() - 1));
        items_[selected_].rowFracs = fr;
        tableNormalizeFracs(items_[selected_].rowFracs);
    }
    // §10.42 merges 修正（原型简化：只在边缘插入行）：顶部插入 → 全区下移
    // 一行；底部插入不触及已有区。
    if (at == 0) {
        for (CanvasItem::TableMerge &merge : items_[selected_].merges)
            merge.span.translate(0, 1);
    }
    emit selectionChanged();
    update();
    return true;
}

bool LabelCanvas::tableInsertColumn(bool left)
{
    if (selected_ < 0 || selected_ >= items_.size() || items_.at(selected_).kind != CanvasKind::Table)
        return false;
    const int rows = items_.at(selected_).rows;
    const int cols = items_.at(selected_).cols;
    const int at = left ? 0 : cols;
    const CanvasItem &before = items_.at(selected_);
    QVector<QString> cells;
    cells.reserve(rows * (cols + 1));
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            if (c == at)
                cells.push_back(QString());
            cells.push_back(before.cellText(r, c));
        }
        if (at >= cols)
            cells.push_back(QString());
    }
    pushUndo();
    items_[selected_].cells = cells;
    ++items_[selected_].cols;
    // 逐列分数：新列取邻列（左侧 → 原首列、右侧 → 原末列）的分数，再归一。
    if (!items_[selected_].colFracs.isEmpty()) {
        QVector<double> fr = items_[selected_].colFracs;
        fr.insert(qBound(0, at, fr.size()),
                  fr.value(at == 0 ? 0 : fr.size() - 1));
        items_[selected_].colFracs = fr;
        tableNormalizeFracs(items_[selected_].colFracs);
    }
    // §10.42 merges 修正（同上：只在边缘插列）：左侧插入 → 全区右移一列。
    if (at == 0) {
        for (CanvasItem::TableMerge &merge : items_[selected_].merges)
            merge.span.translate(1, 0);
    }
    emit selectionChanged();
    update();
    return true;
}

bool LabelCanvas::tableDeleteRow()
{
    if (selected_ < 0 || selected_ >= items_.size() || items_.at(selected_).kind != CanvasKind::Table)
        return false;
    CanvasItem &item = items_[selected_];
    if (item.rows <= 1)
        return false;
    const int keep = item.rows - 1;
    QVector<QString> cells;
    cells.reserve(keep * item.cols);
    for (int r = 0; r < keep; ++r)
        for (int c = 0; c < item.cols; ++c)
            cells.push_back(item.cellText(r, c));
    pushUndo();
    items_[selected_].cells = cells;
    items_[selected_].rows = keep;
    // 逐行分数：删掉末行项再归一。
    if (!items_[selected_].rowFracs.isEmpty()) {
        items_[selected_].rowFracs.removeLast();
        tableNormalizeFracs(items_[selected_].rowFracs);
    }
    // §10.42 merges 修正（原型简化：只删末行）：区跨到末行 → 行跨收缩一格、
    // 区整个掉出去 → 移除。锚格被删（区只剩末行）也按移除处理（残文随之丢，
    // 撤销可回）。
    {
        QVector<CanvasItem::TableMerge> kept;
        for (CanvasItem::TableMerge merge : items_[selected_].merges) {
            if (merge.span.bottom() < keep)
                kept.push_back(merge);
            else if (merge.span.top() < keep - 1) {
                merge.span.setBottom(keep - 1);
                if (merge.span.height() >= 1)
                    kept.push_back(merge);
            }
        }
        items_[selected_].merges = kept;
    }
    emit selectionChanged();
    update();
    return true;
}

bool LabelCanvas::tableDeleteColumn()
{
    if (selected_ < 0 || selected_ >= items_.size() || items_.at(selected_).kind != CanvasKind::Table)
        return false;
    CanvasItem &item = items_[selected_];
    if (item.cols <= 1)
        return false;
    const int keep = item.cols - 1;
    QVector<QString> cells;
    cells.reserve(item.rows * keep);
    for (int r = 0; r < item.rows; ++r)
        for (int c = 0; c < keep; ++c)
            cells.push_back(item.cellText(r, c));
    pushUndo();
    items_[selected_].cells = cells;
    items_[selected_].cols = keep;
    // 逐列分数：删掉末列项再归一。
    if (!items_[selected_].colFracs.isEmpty()) {
        items_[selected_].colFracs.removeLast();
        tableNormalizeFracs(items_[selected_].colFracs);
    }
    // §10.42 merges 修正（同上：只删末列）。
    {
        QVector<CanvasItem::TableMerge> kept;
        for (CanvasItem::TableMerge merge : items_[selected_].merges) {
            if (merge.span.right() < keep)
                kept.push_back(merge);
            else if (merge.span.left() < keep - 1) {
                merge.span.setRight(keep - 1);
                if (merge.span.width() >= 1)
                    kept.push_back(merge);
            }
        }
        items_[selected_].merges = kept;
    }
    emit selectionChanged();
    update();
    return true;
}

// ------------------------------------------------- 逐行/逐列行高列宽（自定口径）
// 原版没有对应菜单（.sef 只存绝对几何，不存分数）；菜单「表格」组四项按原型
// 口径实装：目标行/列 = 单元选区覆盖的行/列（cellSelTable_ 必须是选中表格），
// 无单元选区 → 整表。指定 = 其余行/列保毫米值不变、盒高（宽）= 各行（列）
// 毫米值之和（盒往下方/右方长，左上角不动）；一次 pushUndo，撤销随快照回。

bool LabelCanvas::tableSetRowHeightMm(double mm)
{
    if (selected_ < 0 || selected_ >= items_.size()
        || items_.at(selected_).kind != CanvasKind::Table)
        return false;
    if (!(mm > 0.2) || mm > 200.0)
        return false;
    CanvasItem &item = items_[selected_];
    const int rows = qMax(1, item.rows);
    const bool haveSel = cellSelTable_ == selected_ && !cellSelection_.isNull();
    const int r0 = haveSel ? qBound(0, qMin(cellSelection_.top(), cellSelection_.bottom()), rows - 1) : 0;
    const int r1 = haveSel ? qBound(0, qMax(cellSelection_.top(), cellSelection_.bottom()), rows - 1) : rows - 1;
    pushUndo();
    QVector<double> heights(rows);
    for (int r = 0; r < rows; ++r) {
        const double f = item.rowFracs.isEmpty()
                             ? 1.0 / rows : item.rowFracs.value(r, 1.0 / rows);
        heights[r] = item.boxMm.height() * f;
    }
    for (int r = r0; r <= r1; ++r)
        heights[r] = mm;
    double total = 0.0;
    for (double h : heights)
        total += h;
    // 写回必须经 items_[selected_]：pushUndo 之后旧 item 引用还指着与撤销
    // 快照共享的缓冲，直接经引用写会把快照一起改掉（Qt COW 分离陷阱）。
    items_[selected_].boxMm.setHeight(total);
    items_[selected_].rowFracs.resize(rows);
    for (int r = 0; r < rows; ++r)
        items_[selected_].rowFracs[r] = heights.at(r) / total;
    tableNormalizeFracs(items_[selected_].rowFracs);
    update();
    return true;
}

bool LabelCanvas::tableSetColumnWidthMm(double mm)
{
    if (selected_ < 0 || selected_ >= items_.size()
        || items_.at(selected_).kind != CanvasKind::Table)
        return false;
    if (!(mm > 0.2) || mm > 200.0)
        return false;
    CanvasItem &item = items_[selected_];
    const int cols = qMax(1, item.cols);
    const bool haveSel = cellSelTable_ == selected_ && !cellSelection_.isNull();
    const int c0 = haveSel ? qBound(0, qMin(cellSelection_.left(), cellSelection_.right()), cols - 1) : 0;
    const int c1 = haveSel ? qBound(0, qMax(cellSelection_.left(), cellSelection_.right()), cols - 1) : cols - 1;
    pushUndo();
    QVector<double> widths(cols);
    for (int c = 0; c < cols; ++c) {
        const double f = item.colFracs.isEmpty()
                             ? 1.0 / cols : item.colFracs.value(c, 1.0 / cols);
        widths[c] = item.boxMm.width() * f;
    }
    for (int c = c0; c <= c1; ++c)
        widths[c] = mm;
    double total = 0.0;
    for (double w : widths)
        total += w;
    // 写回经 items_[selected_]：分离撤销快照（COW，同 tableSetRowHeightMm）。
    items_[selected_].boxMm.setWidth(total);
    items_[selected_].colFracs.resize(cols);
    for (int c = 0; c < cols; ++c)
        items_[selected_].colFracs[c] = widths.at(c) / total;
    tableNormalizeFracs(items_[selected_].colFracs);
    update();
    return true;
}

// 最合适行高（自定口径，公式带文档）：参考字号 2.0 mm——与单元当前字高无关
//（单元字高 = 行高 × 0.5，按它算会自己追自己解不出来）。每行估折行数 =
// ⌈文本宽(参考字号) ÷ (可用宽 − 0.8 mm)⌉（覆盖格残文不计、锚格按合并区宽），
// 行高 = max(现行高, 行数 × 2.0 × 1.45 + 1.0 mm 上下留白)，下限 2.0 × 1.6 mm。
bool LabelCanvas::tableAutoFitRowHeights()
{
    if (selected_ < 0 || selected_ >= items_.size()
        || items_.at(selected_).kind != CanvasKind::Table)
        return false;
    CanvasItem &item = items_[selected_];
    const int rows = qMax(1, item.rows);
    constexpr double kRefMm = 2.0;
    QFont f = uiFont(qMax(6, qRound(kRefMm * scale())));
    const QFontMetricsF fm(f);
    const double pxPerMm = qMax(1.0, scale());
    QVector<double> heights(rows);
    for (int r = 0; r < rows; ++r) {
        const double fr = item.rowFracs.isEmpty()
                              ? 1.0 / rows : item.rowFracs.value(r, 1.0 / rows);
        heights[r] = qMax(kRefMm * 1.6, item.boxMm.height() * fr);
    }
    for (int r = 0; r < rows; ++r) {
        int lines = 1;
        for (int c = 0; c < item.cols; ++c) {
            // 区内格：锚格按区宽、覆盖格残文不计（残文不画）。
            QRect span;
            bool isAnchor = false;
            bool covered = false;
            for (const CanvasItem::TableMerge &m : item.merges) {
                if (m.span.contains(c, r)) {
                    span = m.span;
                    isAnchor = (m.span.topLeft() == QPoint(c, r));
                    covered = !isAnchor;
                    break;
                }
            }
            if (covered)
                continue;
            const QString text = item.cellText(r, c);
            if (text.isEmpty())
                continue;
            double availMm;
            if (isAnchor)
                availMm = tableRegionRectMm(selected_, span).width();
            else
                availMm = tableCellRectMm(selected_, r, c).width();
            const double twMm = fm.horizontalAdvance(text) / pxPerMm;
            const int need = qMax(1, int(std::ceil(twMm / qMax(0.1, availMm - 0.8))));
            lines = qMax(lines, need);
        }
        heights[r] = qMax(heights.at(r), lines * kRefMm * 1.45 + 1.0);
    }
    // 目标行（无选区 = 整表）之外的行保当前毫米高。
    const bool haveSel = cellSelTable_ == selected_ && !cellSelection_.isNull();
    const int r0 = haveSel ? qBound(0, qMin(cellSelection_.top(), cellSelection_.bottom()), rows - 1) : 0;
    const int r1 = haveSel ? qBound(0, qMax(cellSelection_.top(), cellSelection_.bottom()), rows - 1) : rows - 1;
    QVector<double> applied(rows);
    for (int r = 0; r < rows; ++r) {
        const double cur = item.rowFracs.isEmpty()
                               ? item.boxMm.height() / rows
                               : item.boxMm.height() * item.rowFracs.value(r, 1.0 / rows);
        applied[r] = (r >= r0 && r <= r1) ? heights.at(r) : cur;
    }
    double total = 0.0;
    for (double h : applied)
        total += h;
    pushUndo();
    // 写回经 items_[selected_]：分离撤销快照（COW，同 tableSetRowHeightMm）。
    items_[selected_].boxMm.setHeight(total);
    items_[selected_].rowFracs.resize(rows);
    for (int r = 0; r < rows; ++r)
        items_[selected_].rowFracs[r] = applied.at(r) / total;
    tableNormalizeFracs(items_[selected_].rowFracs);
    update();
    return true;
}

// 最合适列宽（自定口径，同参考字号 2.0 mm）：每列宽 = max(现列宽,
// ⌈文本宽⌉ + 1.6 mm 两侧留白)，下限 4 mm；合并锚格文本要求「区内各列宽之和」
// 够放，不够把差额加到区内最后一列。盒宽 = 各列之和。
bool LabelCanvas::tableAutoFitColumnWidths()
{
    if (selected_ < 0 || selected_ >= items_.size()
        || items_.at(selected_).kind != CanvasKind::Table)
        return false;
    CanvasItem &item = items_[selected_];
    const int rows = qMax(1, item.rows);
    const int cols = qMax(1, item.cols);
    constexpr double kRefMm = 2.0;
    QFont f = uiFont(qMax(6, qRound(kRefMm * scale())));
    const QFontMetricsF fm(f);
    const double pxPerMm = qMax(1.0, scale());
    QVector<double> widths(cols);
    for (int c = 0; c < cols; ++c) {
        const double fr = item.colFracs.isEmpty()
                              ? 1.0 / cols : item.colFracs.value(c, 1.0 / cols);
        widths[c] = qMax(4.0, item.boxMm.width() * fr);
    }
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            QRect span;
            bool isAnchor = false;
            bool covered = false;
            for (const CanvasItem::TableMerge &m : item.merges) {
                if (m.span.contains(c, r)) {
                    span = m.span;
                    isAnchor = (m.span.topLeft() == QPoint(c, r));
                    covered = !isAnchor;
                    break;
                }
            }
            if (covered)
                continue;
            const QString text = item.cellText(r, c);
            if (text.isEmpty())
                continue;
            const double twMm = fm.horizontalAdvance(text) / pxPerMm + 1.6;
            if (isAnchor)
                continue; // 锚格宽度需求最后按「区总宽」补
            widths[c] = qMax(widths.at(c), twMm);
        }
    }
    for (const CanvasItem::TableMerge &m : item.merges) {
        const QString text = item.cellText(m.span.y(), m.span.x());
        if (text.isEmpty())
            continue;
        const double need = fm.horizontalAdvance(text) / pxPerMm + 1.6;
        double have = 0.0;
        for (int c = m.span.x(); c < m.span.x() + m.span.width() && c < cols; ++c)
            have += widths.at(c);
        if (have < need && m.span.width() > 0) {
            const int last = qMin(cols - 1, m.span.x() + m.span.width() - 1);
            widths[last] += need - have;
        }
    }
    // 目标列（无选区 = 整表）之外的列保当前毫米宽。
    const bool haveSel = cellSelTable_ == selected_ && !cellSelection_.isNull();
    const int c0 = haveSel ? qBound(0, qMin(cellSelection_.left(), cellSelection_.right()), cols - 1) : 0;
    const int c1 = haveSel ? qBound(0, qMax(cellSelection_.left(), cellSelection_.right()), cols - 1) : cols - 1;
    QVector<double> applied(cols);
    for (int c = 0; c < cols; ++c) {
        const double cur = item.colFracs.isEmpty()
                               ? item.boxMm.width() / cols
                               : item.boxMm.width() * item.colFracs.value(c, 1.0 / cols);
        applied[c] = (c >= c0 && c <= c1) ? widths.at(c) : cur;
    }
    double total = 0.0;
    for (double w : applied)
        total += w;
    pushUndo();
    // 写回经 items_[selected_]：分离撤销快照（COW，同 tableSetRowHeightMm）。
    items_[selected_].boxMm.setWidth(total);
    items_[selected_].colFracs.resize(cols);
    for (int c = 0; c < cols; ++c)
        items_[selected_].colFracs[c] = applied.at(c) / total;
    tableNormalizeFracs(items_[selected_].colFracs);
    update();
    return true;
}

// ---------------------------------------------------------------- 查找/替换
// 原型自定口径（原版查找/替换对话框无截图证据）：文本对象按对象、表格按单元
//（行优先）扫，大小写不敏感子串匹配；只搜 Text 对象与表格单元——序号/日期
// 时间等渲染文本是算出来的，不参与查找。命中定位 = 文本对象选中该对象、
// 表格单元设为该格的单元选区（paintCellSelection 高亮）。

bool LabelCanvas::findFrom(const QString &needle, const FindHit &from, FindHit *hit) const
{
    if (needle.isEmpty() || !hit)
        return false;
    for (int i = qMax(0, from.index); i < items_.size(); ++i) {
        const CanvasItem &item = items_.at(i);
        if (item.kind == CanvasKind::Text) {
            const int start = (i == from.index && from.row < 0) ? qMax(0, from.pos) : 0;
            const int pos = item.text.indexOf(needle, start, Qt::CaseInsensitive);
            if (pos >= 0) {
                *hit = FindHit{ i, -1, -1, pos };
                return true;
            }
            continue;
        }
        if (item.kind != CanvasKind::Table)
            continue;
        const int rows = qMax(1, item.rows);
        const int cols = qMax(1, item.cols);
        int rBegin = 0;
        int cBegin = 0;
        int posBegin = 0;
        if (i == from.index && from.row >= 0) {
            rBegin = qBound(0, from.row, rows - 1);
            cBegin = (from.row == rBegin) ? qBound(0, from.col, cols - 1) : 0;
            posBegin = (from.row == rBegin && from.col == cBegin) ? qMax(0, from.pos) : 0;
        }
        for (int r = rBegin; r < rows; ++r) {
            for (int c = (r == rBegin ? cBegin : 0); c < cols; ++c) {
                const QString text = item.cellText(r, c);
                const int start = (i == from.index && r == rBegin && c == cBegin)
                                      ? posBegin : 0;
                const int pos = text.indexOf(needle, start, Qt::CaseInsensitive);
                if (pos >= 0) {
                    *hit = FindHit{ i, r, c, pos };
                    return true;
                }
            }
        }
    }
    return false;
}

bool LabelCanvas::replaceHit(const FindHit &hit, const QString &needle, const QString &after)
{
    if (hit.index < 0 || hit.index >= items_.size() || needle.isEmpty())
        return false;
    CanvasItem &item = items_[hit.index];
    if (hit.row < 0) {
        if (item.kind != CanvasKind::Text)
            return false;
        if (hit.pos < 0 || hit.pos + needle.size() > item.text.size())
            return false;
        pushUndo();
        // 写回经 items_[hit.index]：分离撤销快照（COW，同 tableSetRowHeightMm）。
        items_[hit.index].text.replace(hit.pos, needle.size(), after);
    } else {
        if (item.kind != CanvasKind::Table)
            return false;
        const int i = hit.row * item.cols + hit.col;
        if (hit.col < 0 || hit.col >= item.cols || hit.row >= item.rows
            || i < 0 || i >= item.cells.size()
            || hit.pos < 0 || hit.pos + needle.size() > item.cells.at(i).size())
            return false;
        pushUndo();
        items_[hit.index].cells[i].replace(hit.pos, needle.size(), after);
        cellSelTable_ = hit.index;
        cellSelection_ = QRect(hit.col, hit.row, 1, 1);
    }
    update();
    return true;
}

int LabelCanvas::replaceAllText(const QString &before, const QString &after)
{
    if (before.isEmpty())
        return 0;
    int count = 0;
    QVector<CanvasItem> updated = items_;
    for (CanvasItem &item : updated) {
        if (item.kind == CanvasKind::Text) {
            int pos = 0;
            while (true) {
                const int p = item.text.indexOf(before, pos, Qt::CaseInsensitive);
                if (p < 0)
                    break;
                item.text.replace(p, before.size(), after);
                pos = p + after.size();
                ++count;
            }
            continue;
        }
        if (item.kind != CanvasKind::Table)
            continue;
        for (QString &cell : item.cells) {
            int pos = 0;
            while (true) {
                const int p = cell.indexOf(before, pos, Qt::CaseInsensitive);
                if (p < 0)
                    break;
                cell.replace(p, before.size(), after);
                pos = p + after.size();
                ++count;
            }
        }
    }
    if (count == 0)
        return 0;
    pushUndo();
    items_ = updated;
    update();
    return count;
}

void LabelCanvas::setCellSelection(int tableIndex, const QRect &cells)
{
    if (tableIndex < 0 || tableIndex >= items_.size()
        || items_.at(tableIndex).kind != CanvasKind::Table) {
        cellSelTable_ = -1;
        cellSelection_ = QRect();
        update();
        return;
    }
    cellSelTable_ = tableIndex;
    cellSelection_ = cells;
    setSelection(QVector<int>{tableIndex}, tableIndex);
    update();
}

// §10.42 合并/拆分（菜单「表格」组，作用在单元选区上）。合并：选区 → 一个
// 合并区（锚 = 左上格，文本住锚格）；与现有区相交的先移除。覆盖格的残文
// 保留在 cells 里（原版 MergedCell 实证口径），拆分后复原。单格选区压在
// 已有区上时合并 = 拆掉那个区（不重建）。
bool LabelCanvas::tableMergeSelection()
{
    if (cellSelTable_ < 0 || cellSelTable_ >= items_.size()
        || items_.at(cellSelTable_).kind != CanvasKind::Table || cellSelection_.isNull())
        return false;
    const int c0 = qMin(cellSelection_.left(), cellSelection_.right());
    const int c1 = qMax(cellSelection_.left(), cellSelection_.right());
    const int r0 = qMin(cellSelection_.top(), cellSelection_.bottom());
    const int r1 = qMax(cellSelection_.top(), cellSelection_.bottom());
    CanvasItem &item = items_[cellSelTable_];
    const QRect sel(c0, r0, c1 - c0 + 1, r1 - r0 + 1);
    if (sel.width() == 1 && sel.height() == 1) {
        bool hits = false;
        for (const CanvasItem::TableMerge &merge : item.merges)
            if (merge.span.intersects(sel))
                hits = true;
        if (!hits)
            return false;
    }
    pushUndo();
    QVector<CanvasItem::TableMerge> kept;
    for (const CanvasItem::TableMerge &merge : item.merges)
        if (!merge.span.intersects(sel))
            kept.push_back(merge);
    // pushUndo 后写回须经 items_[cellSelTable_]：旧 item 引用与撤销快照共享
    // 缓冲，直写会把快照一起改掉（COW，同 tableSetRowHeightMm）。
    items_[cellSelTable_].merges = kept;
    CanvasItem::TableMerge merge;
    merge.span = sel;
    merge.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    items_[cellSelTable_].merges.push_back(merge);
    update();
    return true;
}

// 拆分：移除与单元选区相交的合并区。
bool LabelCanvas::tableSplitSelection()
{
    if (cellSelTable_ < 0 || cellSelTable_ >= items_.size()
        || items_.at(cellSelTable_).kind != CanvasKind::Table || cellSelection_.isNull())
        return false;
    const int c0 = qMin(cellSelection_.left(), cellSelection_.right());
    const int c1 = qMax(cellSelection_.left(), cellSelection_.right());
    const int r0 = qMin(cellSelection_.top(), cellSelection_.bottom());
    const int r1 = qMax(cellSelection_.top(), cellSelection_.bottom());
    CanvasItem &item = items_[cellSelTable_];
    const QRect sel(c0, r0, c1 - c0 + 1, r1 - r0 + 1);
    bool hit = false;
    for (const CanvasItem::TableMerge &merge : item.merges)
        if (merge.span.intersects(sel))
            hit = true;
    if (!hit)
        return false;
    pushUndo();
    QVector<CanvasItem::TableMerge> kept;
    for (const CanvasItem::TableMerge &merge : item.merges)
        if (!merge.span.intersects(sel))
            kept.push_back(merge);
    items_[cellSelTable_].merges = kept;
    update();
    return true;
}

bool LabelCanvas::tableMergeAvailable(int index) const
{
    if (index < 0 || index >= items_.size() || items_.at(index).kind != CanvasKind::Table)
        return false;
    if (!tableCellSelection(index))
        return false;
    const QRect sel = cellSelection_.normalized();
    if (sel.width() * sel.height() > 1)
        return true;
    for (const CanvasItem::TableMerge &merge : items_.at(index).merges)
        if (merge.span.intersects(sel))
            return true;
    return false;
}

bool LabelCanvas::tableSplitAvailable(int index) const
{
    if (index < 0 || index >= items_.size() || items_.at(index).kind != CanvasKind::Table)
        return false;
    if (!tableCellSelection(index))
        return false;
    const QRect sel = cellSelection_.normalized();
    for (const CanvasItem::TableMerge &merge : items_.at(index).merges)
        if (merge.span.intersects(sel))
            return true;
    return false;
}

// ---------------------------------------------------------- 工具与文字方向

void LabelCanvas::setTool(Tool tool)
{
    if (tool_ == tool)
        return;
    commitEdit();
    tool_ = tool;
    drawingShape_ = false;
    unsetCursor();
    emit toolChanged();
    update();
}

bool LabelCanvas::setSelectedRotationDeg(int deg)
{
    if (selected_ < 0 || selected_ >= items_.size())
        return false;
    const int norm = ((deg % 360) + 360) % 360;
    if (items_.at(selected_).rotationDeg == norm)
        return true;
    pushUndo();
    items_[selected_].rotationDeg = norm;
    update();
    return true;
}

int LabelCanvas::selectedRotationDeg() const
{
    if (selected_ < 0 || selected_ >= items_.size())
        return 0;
    return items_.at(selected_).rotationDeg;
}

bool LabelCanvas::toggleSelectedMirror(bool horizontal)
{
    if (selected_ < 0 || selected_ >= items_.size())
        return false;
    pushUndo();
    CanvasItem &item = items_[selected_];
    if (horizontal)
        item.mirrorH = !item.mirrorH;
    else
        item.mirrorV = !item.mirrorV;
    update();
    return true;
}

bool LabelCanvas::selectedMirrorH() const
{
    return selected_ >= 0 && selected_ < items_.size() && items_.at(selected_).mirrorH;
}

bool LabelCanvas::selectedMirrorV() const
{
    return selected_ >= 0 && selected_ < items_.size() && items_.at(selected_).mirrorV;
}

void LabelCanvas::clearTexts()
{
    commitEdit();
    pushUndo();
    items_.clear();
    // 辅助线是运行态：新建/清空页面时一并清掉。
    guides_.clear();
    guideDragIndex_ = -1;
    setSelection(QVector<int>(), -1);
}

void LabelCanvas::addTextCentered(const QString &text)
{
    const QRectF area = printableRectMm();
    const double w = qMin(kNewBoxWidthMm, area.width());
    const double h = qMin(kNewBoxHeightMm, area.height());
    addText(QRectF(area.center().x() - w / 2.0, area.center().y() - h / 2.0, w, h), text);
}

bool LabelCanvas::setSelectedBold(bool on)
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return false;
    if (items_.at(selected_).bold == on)
        return true;
    pushUndo();
    items_[selected_].bold = on;
    if (editor_)
        editor_->setFont(fontForItem(selected_));
    update();
    return true;
}

bool LabelCanvas::setSelectedItalic(bool on)
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return false;
    if (items_.at(selected_).italic == on)
        return true;
    pushUndo();
    items_[selected_].italic = on;
    if (editor_)
        editor_->setFont(fontForItem(selected_));
    update();
    return true;
}

bool LabelCanvas::setSelectedUnderline(bool on)
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return false;
    if (items_.at(selected_).underline == on)
        return true;
    pushUndo();
    items_[selected_].underline = on;
    if (editor_)
        editor_->setFont(fontForItem(selected_));
    update();
    return true;
}

bool LabelCanvas::setSelectedFontFamily(const QString &family)
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return false;
    if (items_.at(selected_).family == family)
        return true;
    pushUndo();
    items_[selected_].family = family;
    if (editor_)
        editor_->setFont(fontForItem(selected_));
    update();
    return true;
}

// 字效（§10.45）：菜单勾选/命令行都走这里。撤销由结构快照覆盖（CanvasItem
// 整体入栈），与加粗/字族同一套。
bool LabelCanvas::setSelectedTextEffect(int effect)
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return false;
    if (effect < 0 || effect >= textEffectCount())
        return false;
    if (items_.at(selected_).textEffect == effect)
        return true;
    pushUndo();
    items_[selected_].textEffect = effect;
    update();
    return true;
}

int LabelCanvas::selectedTextEffect() const
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return 0;
    return items_.at(selected_).textEffect;
}

// ---- A7 其余项（§10.46）：上下标 / 字间距 / 行间距 / 自动换行。与字效同一套：
// 只对 Text 生效、撤销走结构快照（CanvasItem 整体入栈）、编辑器字体跟着刷。
bool LabelCanvas::setSelectedTextScript(int script)
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return false;
    if (script < 0 || script > 2)
        return false;
    if (items_.at(selected_).textScript == script)
        return true;
    pushUndo();
    items_[selected_].textScript = script;
    if (editor_)
        editor_->setFont(fontForItem(selected_));
    update();
    return true;
}

int LabelCanvas::selectedTextScript() const
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return 0;
    return items_.at(selected_).textScript;
}

bool LabelCanvas::setSelectedLetterSpacingMm(double spacingMm)
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return false;
    if (spacingMm < 0.0 || spacingMm > 10.0)
        return false;
    if (qAbs(items_.at(selected_).letterSpacingMm - spacingMm) < 1e-9)
        return true;
    pushUndo();
    items_[selected_].letterSpacingMm = spacingMm;
    if (editor_)
        editor_->setFont(fontForItem(selected_));
    update();
    return true;
}

double LabelCanvas::selectedLetterSpacingMm() const
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return 0.0;
    return items_.at(selected_).letterSpacingMm;
}

bool LabelCanvas::setSelectedLineSpacing(double ratio)
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return false;
    if (ratio < 0.5 || ratio > 4.0)
        return false;
    if (qAbs(items_.at(selected_).lineSpacing - ratio) < 1e-9)
        return true;
    pushUndo();
    items_[selected_].lineSpacing = ratio;
    update();
    return true;
}

double LabelCanvas::selectedLineSpacing() const
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return 1.0;
    return items_.at(selected_).lineSpacing;
}

bool LabelCanvas::setSelectedWrapText(bool on)
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return false;
    if (items_.at(selected_).wrapText == on)
        return true;
    pushUndo();
    items_[selected_].wrapText = on;
    update();
    return true;
}

bool LabelCanvas::selectedWrapText() const
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return true;
    return items_.at(selected_).wrapText;
}

bool LabelCanvas::setSelectedTextHeightMm(double heightMm)
{
    if (selected_ < 0 || selected_ >= items_.size())
        return false;
    if (qAbs(selectedTextHeightMm() - heightMm) < 1e-9)
        return true;
    pushUndo();
    const QRectF area = printableRectMm();
    // 「字号」是单行字高：多行时框高 = 行数 × 字号 ÷ 0.7。
    const int lines = lineCount(items_.at(selected_).text);
    const double boxH = qBound(1.0, heightMm / kTextHeightRatio * lines, area.height());
    QRectF box = items_.at(selected_).boxMm;
    const QPointF center = box.center();
    box.setHeight(boxH);
    box.moveCenter(center);
    if (box.top() < area.top())
        box.moveTop(area.top());
    if (box.bottom() > area.bottom())
        box.moveBottom(area.bottom());
    // 字变大了就顺手把框放宽带一点，避免一上来就被「宽度不够自动缩字」抵掉。
    if (box.width() < boxH * 2.0)
        box.setWidth(qMin(area.width(), boxH * 2.0));
    box.moveLeft(qBound(area.left(), box.left(), qMax(area.left(), area.right() - box.width())));
    items_[selected_].boxMm = box;
    if (editor_ && editing_ == selected_) {
        editor_->setGeometry(itemRectPx(selected_).toRect());
        editor_->setFont(fontForItem(selected_));
    }
    update();
    return true;
}

bool LabelCanvas::selectedBold() const
{
    return selected_ >= 0 && selected_ < items_.size() && items_.at(selected_).bold;
}

bool LabelCanvas::selectedItalic() const
{
    return selected_ >= 0 && selected_ < items_.size() && items_.at(selected_).italic;
}

bool LabelCanvas::selectedUnderline() const
{
    return selected_ >= 0 && selected_ < items_.size() && items_.at(selected_).underline;
}

// 空串 = 默认字体栈（Noto Sans CJK SC 打头）。
QString LabelCanvas::selectedFontFamily() const
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return QString();
    return items_.at(selected_).family;
}

double LabelCanvas::selectedTextHeightMm() const
{
    if (selected_ < 0 || selected_ >= items_.size())
        return 0.0;
    return textHeightMmFor(items_.at(selected_).boxMm, items_.at(selected_).text);
}

double LabelCanvas::selectedFittedTextHeightMm() const
{
    if (selected_ < 0 || selected_ >= items_.size())
        return 0.0;
    const CanvasItem &item = items_.at(selected_);
    if (item.kind != CanvasKind::Text)
        return 0.0;
    return fittedTextHeightMm(item.boxMm, item.text, item.bold, item.italic, item.underline,
                              item.family);
}

// ---------------------------------------------------------------- 字号（B1 移植口径，§10.43）

bool LabelCanvas::setSelectedTextFontSizeMm(double fontSizeMm)
{
    // 下拉的 mm 是 .sef FontFormat.FontSize 的毫米值：框高 = 值 × 行距比 × 行数。
    // setSelectedTextHeightMm 收的是「单行字高」= 框高 × 0.7 ÷ 行数，把换算反推
    // 传过去，落框（中心不动、夹回可打印区、过窄放宽）与撤销快照共用一套。
    if (!(fontSizeMm > 0.0) || qIsNaN(fontSizeMm))
        return false;
    return setSelectedTextHeightMm(fontSizeMm * kFontSizeLinePitch * kTextHeightRatio);
}

double LabelCanvas::selectedTextFontSizeMm() const
{
    if (selected_ < 0 || selected_ >= items_.size() ||
        items_.at(selected_).kind != CanvasKind::Text)
        return 0.0;
    const CanvasItem &item = items_.at(selected_);
    return item.boxMm.height() / lineCount(item.text) / kFontSizeLinePitch;
}

double LabelCanvas::selectedFittedTextFontSizeMm() const
{
    // 实际字高（挤压后）→ 等效框高（÷0.7）→ ÷行距比。没有任何挤压时与
    // selectedTextFontSizeMm() 相等（0.7 比率在两式里正好约掉）。
    const double fitted = selectedFittedTextHeightMm();
    if (fitted <= 0.0)
        return 0.0;
    return fitted / kTextHeightRatio / kFontSizeLinePitch;
}

// ---------------------------------------------------------------- 撤销 / 剪贴板

// A6：快照带选中态——「粘贴后自动选中」这类操作改了选择集，撤销要连
// 选中态一起还原（否则撤销一次粘贴，粘贴对象还挂在选择集里）。
void LabelCanvas::pushUndoSnapshot(const QVector<CanvasItem> &snapshot)
{
    UndoEntry entry;
    entry.items = snapshot;
    entry.selected = selected_;
    entry.selection = selection_;
    undoStack_.append(entry);
    while (undoStack_.size() > kUndoLimit)
        undoStack_.removeFirst();
    redoStack_.clear();
}

void LabelCanvas::pushUndo()
{
    pushUndoSnapshot(items_);
}

bool LabelCanvas::undo()
{
    if (undoStack_.isEmpty())
        return false;
    // 正在输入时先把编辑框收掉：撤销后画布上是旧内容，编辑框不能还挂着新内容。
    if (editing_ >= 0) {
        const int index = editing_;
        editing_ = -1;
        if (editor_) {
            editor_->hide();
            editor_->clearFocus();
        }
        if (index < items_.size() && !editWasNew_)
            items_[index].text = editOriginalText_;
    }
    UndoEntry entry;
    entry.items = items_;
    entry.selected = selected_;
    entry.selection = selection_;
    redoStack_.append(entry);
    const UndoEntry restore = undoStack_.takeLast();
    items_ = restore.items;
    selection_ = restore.selection;
    selected_ = restore.selected;
    pruneSelection();
    emit selectionChanged();
    update();
    return true;
}

// 多页切页用（2026-12-04）：原型单画布切页，撤销栈的旧快照还混着上一页的
// 对象，回退会「串页」，所以切页时清空两栈。原版每页各自 DrawArea、各自
// 历史——原型口径已在 继续分析状态.md 注明。
void LabelCanvas::clearHistory()
{
    undoStack_.clear();
    redoStack_.clear();
}

bool LabelCanvas::redo()
{
    if (redoStack_.isEmpty())
        return false;
    if (editing_ >= 0) {
        editing_ = -1;
        if (editor_) {
            editor_->hide();
            editor_->clearFocus();
        }
    }
    UndoEntry entry;
    entry.items = items_;
    entry.selected = selected_;
    entry.selection = selection_;
    undoStack_.append(entry);
    const UndoEntry restore = redoStack_.takeLast();
    items_ = restore.items;
    selection_ = restore.selection;
    selected_ = restore.selected;
    pruneSelection();
    emit selectionChanged();
    update();
    return true;
}

bool LabelCanvas::hasSelection() const
{
    return selected_ >= 0 && selected_ < items_.size();
}

bool LabelCanvas::copySelection()
{
    if (!hasSelection())
        return false;
    clipboard_.clear();
    for (int i : activeSelection())
        clipboard_.push_back(items_.at(i));
    return true;
}

bool LabelCanvas::cutSelection()
{
    if (!copySelection())
        return false;
    pushUndo();
    QVector<int> indices = activeSelection();
    std::sort(indices.begin(), indices.end(), [](int a, int b) { return a > b; });
    for (int i : indices)
        items_.remove(i);
    setSelection(QVector<int>(), -1);
    return true;
}

bool LabelCanvas::pasteClipboard()
{
    if (clipboard_.isEmpty())
        return false;
    commitEdit();
    pushUndo();
    QVector<int> pasted;
    // 粘贴件的组号重映射（§10.47）：同一个源组内的对象粘贴后仍是一组，
    // 但不能和源组共用一个号（否则点粘贴件会把原件也选进来）。
    QMap<int, int> groupRemap;
    int maxGroup = 0;
    for (const CanvasItem &item : items_)
        maxGroup = qMax(maxGroup, item.groupId);
    for (const CanvasItem &src : clipboard_) {
        CanvasItem item = src;
        if (item.groupId != 0) {
            if (!groupRemap.contains(item.groupId))
                groupRemap[item.groupId] = ++maxGroup;
            item.groupId = groupRemap.value(item.groupId);
        }
        // 偏移 2 mm 再夹进可打印区，否则粘贴出来的对象正好盖住原件，看不出来。
        item.boxMm.translate(2.0, 2.0);
        item.boxMm = clampToPrintable(item.boxMm);
        items_.append(item);
        pasted.push_back(items_.size() - 1);
    }
    setSelection(pasted, pasted.isEmpty() ? -1 : pasted.last());
    return true;
}

bool LabelCanvas::removeSelection()
{
    if (!hasSelection())
        return false;
    commitEdit();
    pushUndo();
    QVector<int> indices = activeSelection();
    std::sort(indices.begin(), indices.end(), [](int a, int b) { return a > b; });
    for (int i : indices)
        items_.remove(i);
    setSelection(QVector<int>(), -1);
    return true;
}

// ---------- 锁定 / 解锁（2026-12-09，反编译 PaintDocument.Lock/Unlock）----

// 原版 IL：Lock() 遍历 SelectionObjects 逐个 set_Locked(true)+set_Selected(true)
// 后 Invalidate；Unlock() 只 set_Locked(false)。原型同口径作用于多选选择集；
// 入撤销栈（原型扩展——原版 AddCommandToHistory 同样记账）。
bool LabelCanvas::lockSelection()
{
    const QVector<int> indices = activeSelection();
    if (indices.isEmpty())
        return false;
    commitEdit();
    pushUndo();
    for (int i : indices) {
        items_[i].locked = true;
    }
    update();
    return true;
}

bool LabelCanvas::unlockSelection()
{
    const QVector<int> indices = activeSelection();
    if (indices.isEmpty())
        return false;
    commitEdit();
    pushUndo();
    for (int i : indices)
        items_[i].locked = false;
    update();
    return true;
}

bool LabelCanvas::itemLocked(int index) const
{
    return index >= 0 && index < items_.size() && items_.at(index).locked;
}

// ---------------------------------------------------------------- 对齐 / 层序

bool LabelCanvas::alignSelected(Qt::Alignment alignment)
{
    const QVector<int> indices = activeSelection();
    if (indices.isEmpty())
        return false;
    // 多选 = 「相对选区对齐」：以选中对象的外包框为基准，逐个贴齐/居中。
    // （单选才是贴可打印区；原版菜单里这两种语义都有，这里按选择个数区分。）
    if (indices.size() > 1) {
        const QRectF box = selectionBoxMm();
        pushUndo();
        for (int i : indices) {
            QRectF b = items_.at(i).boxMm;
            double x = b.left();
            double y = b.top();
            if (alignment & Qt::AlignLeft)
                x = box.left();
            else if (alignment & Qt::AlignRight)
                x = box.right() - b.width();
            else if (alignment & Qt::AlignHCenter)
                x = box.center().x() - b.width() / 2.0;
            if (alignment & Qt::AlignTop)
                y = box.top();
            else if (alignment & Qt::AlignBottom)
                y = box.bottom() - b.height();
            else if (alignment & Qt::AlignVCenter)
                y = box.center().y() - b.height() / 2.0;
            b.moveTo(x, y);
            items_[i].boxMm = clampToPrintable(b);
        }
        emit selectionChanged();
        update();
        return true;
    }
    selected_ = indices.first();
    QRectF box = items_.at(selected_).boxMm;
    const QRectF before = box;
    // 居中对齐按「文本框」中心算（用户 2026-12-01 证据：原版拖文本框到左右/上下
    // 居中时亮红色辅助线，对齐的是文本框中心，不是文字墨迹中心）。
    // 对齐到「可打印区」（画布那圈灰色虚线框），不是整张纸：
    // 贴左/贴右贴到虚线上，对象就正好落在打得到的范围里；
    // 按页边对齐会整出 1 mm 在虚线外，那一条打不出来（用户 2026-11-04 报的问题）。
    const QRectF area = printableRectMm();
    const double maxX = qMax(area.left(), area.right() - box.width());
    const double maxY = qMax(area.top(), area.bottom() - box.height());
    double x = box.left();
    double y = box.top();
    if (alignment & Qt::AlignLeft)
        x = area.left();
    else if (alignment & Qt::AlignRight)
        x = maxX;
    else if (alignment & Qt::AlignHCenter)
        x = area.center().x() - box.width() / 2.0;
    if (alignment & Qt::AlignTop)
        y = area.top();
    else if (alignment & Qt::AlignBottom)
        y = maxY;
    else if (alignment & Qt::AlignVCenter)
        y = area.center().y() - box.height() / 2.0;
    // 居中按框算，框本身在可打印区内；夹取兜底，防框比可打印区还大。
    x = qBound(area.left(), x, maxX);
    y = qBound(area.top(), y, maxY);
    box.moveTo(x, y);
    if (box == before)
        return true;
    pushUndo();
    items_[selected_].boxMm = box;
    if (editor_ && editing_ == selected_)
        editor_->setGeometry(itemRectPx(selected_).toRect());
    emit selectionChanged();
    update();
    return true;
}

bool LabelCanvas::bringSelectionToFront()
{
    if (!hasSelection())
        return false;
    QVector<int> indices = activeSelection();
    std::sort(indices.begin(), indices.end());
    if (indices.isEmpty())
        return false;
    if (indices.size() == 1 && indices.last() == items_.size() - 1)
        return true;
    pushUndo();
    QVector<CanvasItem> moved;
    for (int i : indices)
        moved.push_back(items_.at(i));
    for (int k = indices.size() - 1; k >= 0; --k)
        items_.remove(indices.at(k));
    QVector<int> newIndices;
    for (const CanvasItem &item : moved) {
        items_.append(item);
        newIndices.push_back(items_.size() - 1);
    }
    setSelection(newIndices, newIndices.last());
    return true;
}

bool LabelCanvas::sendSelectionToBack()
{
    if (!hasSelection())
        return false;
    QVector<int> indices = activeSelection();
    std::sort(indices.begin(), indices.end());
    if (indices.isEmpty())
        return false;
    if (indices.size() == 1 && indices.first() == 0)
        return true;
    pushUndo();
    QVector<CanvasItem> moved;
    for (int i : indices)
        moved.push_back(items_.at(i));
    for (int k = indices.size() - 1; k >= 0; --k)
        items_.remove(indices.at(k));
    for (int k = moved.size() - 1; k >= 0; --k)
        items_.prepend(moved.at(k));
    QVector<int> newIndices;
    for (int k = 0; k < moved.size(); ++k)
        newIndices.push_back(k);
    setSelection(newIndices, newIndices.last());
    return true;
}

// 层次：上移/下移一层（原型自定口径，原版只有置顶/置底两项）。多选整块一起
// 动：块内相邻的次序不变（降序/升序逐个与邻位交换），新选择集 = 原序号 ± 1。
// 已到顶/到底 → 不动、返回 false；一次 pushUndo。

bool LabelCanvas::raiseSelectionOneLevel()
{
    QVector<int> indices = activeSelection();
    std::sort(indices.begin(), indices.end());
    if (indices.isEmpty() || indices.last() >= items_.size() - 1)
        return false;
    pushUndo();
    for (int k = indices.size() - 1; k >= 0; --k) {
        const int i = indices.at(k);
        if (i + 1 < items_.size())
            std::swap(items_[i], items_[i + 1]);
    }
    QVector<int> moved;
    for (int i : indices)
        moved.push_back(i + 1);
    setSelection(moved, qBound(0, selected_ + 1, items_.size() - 1));
    update();
    return true;
}

bool LabelCanvas::lowerSelectionOneLevel()
{
    QVector<int> indices = activeSelection();
    std::sort(indices.begin(), indices.end());
    if (indices.isEmpty() || indices.first() <= 0)
        return false;
    pushUndo();
    for (int k = 0; k < indices.size(); ++k) {
        const int i = indices.at(k);
        if (i - 1 >= 0)
            std::swap(items_[i], items_[i - 1]);
    }
    QVector<int> moved;
    for (int i : indices)
        moved.push_back(i - 1);
    setSelection(moved, qBound(0, selected_ - 1, items_.size() - 1));
    update();
    return true;
}

// ---------------------------------------------------------------- 可打印区

// 画布上那圈灰色虚线框，纸面四边内缩 1 mm（原版截图 8 px @ 8 px/mm 实测）。
// 「设置」对话框写回了页边距覆盖值时按覆盖值四边内缩（原版 BuildPageBackground
// 的 Padding 语义）；覆盖值里任何一边 <0 都视为该边无覆盖，四边全负 = 默认 1 mm。
// 页很小时（自检的小页）最多缩到边长的四分之一，别让内缩把整页吃掉。
QRectF LabelCanvas::printableRectMm() const
{
    const bool hasOverride = paddingOverride_.top >= 0.0 || paddingOverride_.bottom >= 0.0
                             || paddingOverride_.left >= 0.0 || paddingOverride_.right >= 0.0;
    double insetT = kPrintableInsetMm;
    double insetB = kPrintableInsetMm;
    double insetL = kPrintableInsetMm;
    double insetR = kPrintableInsetMm;
    if (hasOverride) {
        insetT = paddingOverride_.top >= 0.0 ? paddingOverride_.top : kPrintableInsetMm;
        insetB = paddingOverride_.bottom >= 0.0 ? paddingOverride_.bottom : kPrintableInsetMm;
        insetL = paddingOverride_.left >= 0.0 ? paddingOverride_.left : kPrintableInsetMm;
        insetR = paddingOverride_.right >= 0.0 ? paddingOverride_.right : kPrintableInsetMm;
    }
    // 单边最多吃掉页边长的四分之一，四边合计不超过短边的一半（保住可打印区）。
    const double cap = qMin(widthMm_, heightMm_) / 4.0;
    insetT = qBound(0.0, insetT, cap);
    insetB = qBound(0.0, insetB, cap);
    insetL = qBound(0.0, insetL, cap);
    insetR = qBound(0.0, insetR, cap);
    return QRectF(insetL, insetT,
                  qMax(0.1, widthMm_ - insetL - insetR),
                  qMax(0.1, heightMm_ - insetT - insetB));
}

QRectF LabelCanvas::clampToPrintable(const QRectF &boxMm) const
{
    const QRectF area = printableRectMm();
    QRectF box = boxMm;
    box.setWidth(qMin(box.width(), area.width()));
    box.setHeight(qMin(box.height(), area.height()));
    const double maxX = area.right() - box.width();
    const double maxY = area.bottom() - box.height();
    box.moveTo(qBound(area.left(), box.left(), maxX),
               qBound(area.top(), box.top(), maxY));
    return box;
}

bool LabelCanvas::selfTest(QString *detail)
{
    auto fail = [detail](const QString &why) {
        if (detail)
            *detail = why;
        return false;
    };

    LabelCanvas canvas;
    canvas.resize(1000, 700);
    canvas.setPaper(QStringLiteral("自检"), 38.0, 25.0);
    canvas.setPaperShape(Qt::white, 1.0, false);
    canvas.setFoldLine(12.5);

    const QRectF page = canvas.pageRect();
    const QPointF inside(page.center().x(), page.center().y() + 12);

    // 0) 辅助线（「插入→线条→辅助线」）：交替加竖/横线、拖动、双击删除，
    //    全部走合成事件；测完删光，不影响后面用例的「双击空白新建」。
    {
        canvas.addGuide();
        canvas.addGuide();
        if (canvas.guides_.size() != 2)
            return fail(QStringLiteral("辅助线未入列：%1").arg(canvas.guides_.size()));
        if (!canvas.guides_.first().vertical || canvas.guides_.last().vertical)
            return fail(QStringLiteral("辅助线应先竖后横交替"));
        const QRectF area = canvas.printableRectMm();
        if (qAbs(canvas.guides_.first().posMm - area.center().x()) > 0.01
            || qAbs(canvas.guides_.last().posMm - area.center().y()) > 0.01)
            return fail(QStringLiteral("辅助线初始位置不在可打印区中心"));
        const double s = canvas.scale();
        const QPointF gp(page.left() + area.center().x() * s,
                         page.top() + area.center().y() * s);
        QMouseEvent gpress(QEvent::MouseButtonPress, gp, canvas.mapToGlobal(gp),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent grelease(QEvent::MouseButtonRelease, gp, canvas.mapToGlobal(gp),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        const double wantX = qBound(0.0, area.center().x() + 3.0, canvas.widthMm_);
        const QPointF gto(page.left() + wantX * s, gp.y());
        QMouseEvent gmove(QEvent::MouseMove, gto, canvas.mapToGlobal(gto),
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&canvas, &gpress);
        QCoreApplication::sendEvent(&canvas, &gmove);
        QCoreApplication::sendEvent(&canvas, &grelease);
        if (qAbs(canvas.guides_.first().posMm - wantX) > 0.01)
            return fail(QStringLiteral("辅助线拖动未生效：现 %1 mm（期望 %2 mm）")
                            .arg(canvas.guides_.first().posMm, 0, 'f', 2)
                            .arg(wantX, 0, 'f', 2));
        // 双击删除两条：按下（命中）→ 双击 → 松开，和真鼠标同一序列。
        QMouseEvent gdbl(QEvent::MouseButtonDblClick, gto, canvas.mapToGlobal(gto),
                         Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        for (int k = 0; k < 2; ++k) {
            QCoreApplication::sendEvent(&canvas, &gpress);
            QCoreApplication::sendEvent(&canvas, &gdbl);
            QCoreApplication::sendEvent(&canvas, &grelease);
        }
        if (!canvas.guides_.isEmpty())
            return fail(QStringLiteral("双击未删除辅助线：剩 %1 条").arg(canvas.guides_.size()));
    }

    // 0b) Ctrl+滚轮缩放：一格 ±10%；不带 Ctrl 的滚轮不动。合成 QWheelEvent 走
    //     真事件路径（缩放同步状态栏由主窗口测不了，这里只验证画布侧）。
    {
        const int zoom0 = canvas.zoomPercent();
        const QPointF wp(page.center());
        QWheelEvent up(wp, canvas.mapToGlobal(wp), QPoint(), QPoint(0, 120),
                       Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&canvas, &up);
        if (canvas.zoomPercent() != zoom0 + 10)
            return fail(QStringLiteral("Ctrl+滚轮上滚未 +10%：%1 → %2")
                            .arg(zoom0).arg(canvas.zoomPercent()));
        QWheelEvent down(wp, canvas.mapToGlobal(wp), QPoint(), QPoint(0, -360),
                         Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&canvas, &down);
        if (canvas.zoomPercent() != zoom0 - 20)
            return fail(QStringLiteral("Ctrl+滚轮下滚 3 格未 -30%：%1 → %2")
                            .arg(zoom0 + 10).arg(canvas.zoomPercent()));
        QWheelEvent plain(wp, canvas.mapToGlobal(wp), QPoint(), QPoint(0, 240),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&canvas, &plain);
        if (canvas.zoomPercent() != zoom0 - 20)
            return fail(QStringLiteral("不带 Ctrl 的滚轮不该动缩放：%1")
                            .arg(canvas.zoomPercent()));
        // 还原缩放，别影响后面用例的页面几何（page/inside 是 100% 时的快照）。
        canvas.setZoomPercent(zoom0);
    }

    // 1) 双击页面空白：新建默认文本框并进入编辑态。
    QMouseEvent press(QEvent::MouseButtonPress, inside, canvas.mapToGlobal(inside),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, inside, canvas.mapToGlobal(inside),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QMouseEvent dbl(QEvent::MouseButtonDblClick, inside, canvas.mapToGlobal(inside),
                    Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&canvas, &press);
    QCoreApplication::sendEvent(&canvas, &release);
    QCoreApplication::sendEvent(&canvas, &dbl);

    if (canvas.items_.size() != 1)
        return fail(QStringLiteral("双击空白未新建文本框：%1").arg(canvas.items_.size()));
    // 新框必须是空的：「输入文本」是空页面提示，不能变成文本内容。
    if (!canvas.items_.first().text.isEmpty())
        return fail(QStringLiteral("双击新建的文本框不应带占位字：%1").arg(canvas.items_.first().text));
    if (canvas.editing_ != 0)
        return fail(QStringLiteral("双击后未进入编辑态"));

    // 2) 在编辑框里接着打字（合成按键）。
    auto *editor = canvas.findChild<QTextEdit *>();
    if (!editor)
        return fail(QStringLiteral("编辑控件未创建"));
    if (editor->placeholderText() != canvas.placeholder_)
        return fail(QStringLiteral("空框没有显示「%1」灰字提示").arg(canvas.placeholder_));
    const QString typed = QStringLiteral("硕方 T51021");
    QKeyEvent typeKey(QEvent::KeyPress, 0, Qt::NoModifier, typed);
    QCoreApplication::sendEvent(editor, &typeKey);
    if (canvas.items_.first().text != typed)
        return fail(QStringLiteral("按键未写入文本：%1").arg(canvas.items_.first().text));

    // 2b) 边打字边改框：还没回车，框宽就已经跟着字长收放（用户 2026-11-05 要求）。
    {
        editor->selectAll();
        QKeyEvent oneChar(QEvent::KeyPress, 0, Qt::NoModifier, QStringLiteral("我"));
        QCoreApplication::sendEvent(editor, &oneChar);
        const double single = canvas.items_.first().boxMm.width();
        if (single < 3.0 || single > 5.5)
            return fail(QStringLiteral("打字时未实时收紧：单字框宽 %1 mm").arg(single, 0, 'f', 2));
        QCoreApplication::sendEvent(editor, &oneChar);
        if (canvas.items_.first().text != QStringLiteral("我我"))
            return fail(QStringLiteral("实时收放测试的文本不对：%1").arg(canvas.items_.first().text));
        const double twice = canvas.items_.first().boxMm.width();
        if (twice < single + 2.0)
            return fail(QStringLiteral("打字时未实时放宽：%1 → %2 mm")
                            .arg(single, 0, 'f', 2).arg(twice, 0, 'f', 2));
        if (canvas.items_.first().boxMm.height() < 4.4 || canvas.items_.first().boxMm.height() > 4.6)
            return fail(QStringLiteral("实时收放不该动框高：%1 mm").arg(canvas.items_.first().boxMm.height()));
    }

    // 2c) Alt+Enter 在文本框里换行：行数 +1、框高按行数翻倍、每行字号不变。
    {
        const double h1 = canvas.items_.first().boxMm.height();
        const double font1 = canvas.fittedTextHeightMm(canvas.items_.first().boxMm,
                                                       canvas.items_.first().text);
        const double w1 = canvas.items_.first().boxMm.width();
        QKeyEvent altEnter(QEvent::KeyPress, Qt::Key_Return, Qt::AltModifier);
        QCoreApplication::sendEvent(editor, &altEnter);
        const CanvasItem &item = canvas.items_.first();
        if (LabelCanvas::lineCount(item.text) != 2)
            return fail(QStringLiteral("Alt+Enter 没有换行：%1").arg(item.text));
        if (qAbs(item.boxMm.height() - h1 * 2.0) > 0.05)
            return fail(QStringLiteral("换行后框高没有翻倍：%1 → %2 mm")
                            .arg(h1, 0, 'f', 2).arg(item.boxMm.height(), 0, 'f', 2));
        if (qAbs(canvas.fittedTextHeightMm(item.boxMm, item.text) - font1) > 1e-6)
            return fail(QStringLiteral("换行后每行字号变了：%1 → %2 mm")
                            .arg(font1, 0, 'f', 3)
                            .arg(canvas.fittedTextHeightMm(item.boxMm, item.text), 0, 'f', 3));
        if (qAbs(item.boxMm.width() - w1) > 0.05)
            return fail(QStringLiteral("空行的换行不该改框宽：%1 → %2 mm")
                            .arg(w1, 0, 'f', 2).arg(item.boxMm.width(), 0, 'f', 2));
        // 第二行接着打字：框宽按最宽一行算，行数不变。
        QKeyEvent oneChar2(QEvent::KeyPress, 0, Qt::NoModifier, QStringLiteral("我"));
        QCoreApplication::sendEvent(editor, &oneChar2);
        if (canvas.items_.first().text != QStringLiteral("我我\n我"))
            return fail(QStringLiteral("换行后打字不对：%1").arg(canvas.items_.first().text));
        if (qAbs(canvas.items_.first().boxMm.height() - h1 * 2.0) > 0.05)
            return fail(QStringLiteral("同一行内打字又改了框高"));
    }

    // 3) 回车提交，文本框保留。
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(editor, &enter);
    if (canvas.editing_ != -1 || canvas.items_.size() != 1)
        return fail(QStringLiteral("回车提交后状态不对"));
    if (LabelCanvas::lineCount(canvas.items_.first().text) != 2)
        return fail(QStringLiteral("回车提交丢了换行：%1").arg(canvas.items_.first().text));

    // 3b) 单行文本框按内容收紧：一个「我」就是一格宽，不再保留建框时的 20 mm。
    {
        canvas.selected_ = 0;
        // 换成单行 4.5 mm 的框，量「收紧只改宽度」这一条。
        canvas.items_[0].boxMm =
            QRectF(canvas.items_[0].boxMm.left(), canvas.items_[0].boxMm.top(), 20.0, 4.5);
        canvas.items_[0].text = QStringLiteral("我");
        if (!canvas.fitSelectionToText())
            return fail(QStringLiteral("按内容收紧文本框失败"));
        const double w = canvas.items_[0].boxMm.width();
        if (w < 3.0 || w > 5.5)
            return fail(QStringLiteral("单字框宽 %1 mm，应为字宽 + 留白").arg(w, 0, 'f', 2));
        if (canvas.items_[0].boxMm.height() < 4.4 || canvas.items_[0].boxMm.height() > 4.6)
            return fail(QStringLiteral("收紧宽度不该动框高：%1 mm").arg(canvas.items_[0].boxMm.height()));
    }

    // 4) 拖右下角方柄：框变大，字号随之变大。
    const QRectF before = canvas.items_.first().boxMm;
    const int beforeFont = canvas.fontForItem(0).pixelSize();
    canvas.selected_ = 0;
    QRectF handle = canvas.handleRect(0, 2);
    const QPointF grab = handle.center();
    const QPointF target = grab + QPointF(40, 24);
    QMouseEvent hPress(QEvent::MouseButtonPress, grab, canvas.mapToGlobal(grab),
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent hMove(QEvent::MouseMove, target, canvas.mapToGlobal(target),
                      Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent hRelease(QEvent::MouseButtonRelease, target, canvas.mapToGlobal(target),
                         Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&canvas, &hPress);
    QCoreApplication::sendEvent(&canvas, &hMove);
    QCoreApplication::sendEvent(&canvas, &hRelease);
    const QRectF resized = canvas.items_.first().boxMm;
    if (!(resized.width() > before.width() + 1.0 && resized.height() > before.height() + 1.0))
        return fail(QStringLiteral("拖角未放大文本框：%1×%2 → %3×%4")
                        .arg(before.width()).arg(before.height())
                        .arg(resized.width()).arg(resized.height()));
    if (canvas.fontForItem(0).pixelSize() <= beforeFont)
        return fail(QStringLiteral("字号未随文本框放大"));

    // 5) 拖动框体：位置改变，尺寸不变。
    //    刚才拖角把框放大到了页面右边缘，所以往左上方向拖，避免被页面边界夹住。
    const QPointF center = canvas.itemRectPx(0).center();
    const QPointF moved = center + QPointF(-24, -16);
    QMouseEvent mPress(QEvent::MouseButtonPress, center, canvas.mapToGlobal(center),
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent mMove(QEvent::MouseMove, moved, canvas.mapToGlobal(moved),
                      Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent mRelease(QEvent::MouseButtonRelease, moved, canvas.mapToGlobal(moved),
                         Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&canvas, &mPress);
    QCoreApplication::sendEvent(&canvas, &mMove);
    QCoreApplication::sendEvent(&canvas, &mRelease);
    const QRectF afterMove = canvas.items_.first().boxMm;
    if (qAbs(afterMove.left() - resized.left()) < 0.5)
        return fail(QStringLiteral("拖动未移动文本框：命中=%1 起点=(%2,%3) 框=(%4,%5,%6,%7)")
                        .arg(canvas.itemAt(center))
                        .arg(center.x()).arg(center.y())
                        .arg(resized.left()).arg(resized.top())
                        .arg(resized.width()).arg(resized.height()));
    if (qAbs(afterMove.width() - resized.width()) > 0.01)
        return fail(QStringLiteral("拖动改变了文本框尺寸"));

    // 6) 文本对象换算成打印用的毫米坐标 + 磅值，位置与画布一致。
    const double hMm = LabelCanvas::textHeightMmFor(afterMove);
    if (qAbs(hMm - afterMove.height() * kTextHeightRatio) > 1e-6)
        return fail(QStringLiteral("字高换算不正确"));

    // 6b) 文本格式：加粗/倾斜/下划线进字体，字号改框高。
    canvas.selected_ = 0;
    if (!canvas.setSelectedBold(true) || !canvas.selectedBold())
        return fail(QStringLiteral("加粗开关无效"));
    if (!canvas.setSelectedItalic(true) || !canvas.selectedItalic())
        return fail(QStringLiteral("倾斜开关无效"));
    if (!canvas.setSelectedUnderline(true) || !canvas.selectedUnderline())
        return fail(QStringLiteral("下划线开关无效"));
    const QFont formatted = canvas.fontForItem(0);
    if (!formatted.bold() || !formatted.italic() || !formatted.underline())
        return fail(QStringLiteral("格式没有落到字体上"));
    // 6b-2) 字族：选了之后必须排在字体栈最前面，清空则回到默认栈。
    if (!canvas.setSelectedFontFamily(QStringLiteral("DejaVu Sans")) ||
        canvas.selectedFontFamily() != QStringLiteral("DejaVu Sans"))
        return fail(QStringLiteral("字体族没有落到对象上"));
    if (canvas.fontForItem(0).families().first() != QStringLiteral("DejaVu Sans"))
        return fail(QStringLiteral("字体族没有排到字体栈最前面"));
    canvas.setSelectedFontFamily(QString());
    if (!canvas.selectedFontFamily().isEmpty() ||
        canvas.fontForItem(0).families().first() == QStringLiteral("DejaVu Sans"))
        return fail(QStringLiteral("清空字体族没有回到默认字体"));
    if (!canvas.setSelectedTextHeightMm(6.0))
        return fail(QStringLiteral("设置字号无效"));
    if (qAbs(canvas.selectedTextHeightMm() - 6.0) > 0.15)
        return fail(QStringLiteral("字号未按目标值生效：%1").arg(canvas.selectedTextHeightMm()));

    // 6c) 居中按「文本框」中心算（用户 2026-12-01 证据：原版对齐文本框，不是文字墨迹）。
    {
        canvas.selected_ = 0;
        canvas.items_[0].boxMm = QRectF(2.0, 2.0, 10.0, 4.5);
        canvas.items_[0].text = QStringLiteral("WO");
        canvas.items_[0].bold = false;
        canvas.items_[0].italic = false;
        canvas.items_[0].underline = false;
        canvas.items_[0].family.clear();
        const QPointF boxBefore = canvas.items_[0].boxMm.center();
        canvas.alignSelected(Qt::AlignHCenter | Qt::AlignVCenter);
        const QRectF box = canvas.items_[0].boxMm;
        const QRectF area = canvas.printableRectMm();
        // 文本框中心 = 可打印区中心（框 10×4.5 能整框放进可打印区，夹取不干预）。
        if (qAbs(box.center().x() - area.center().x()) > 0.12 ||
            qAbs(box.center().y() - area.center().y()) > 0.12)
            return fail(QStringLiteral("居中未按文本框：框中心 (%1,%2)，可打印区中心 (%3,%4)")
                            .arg(box.center().x(), 0, 'f', 2).arg(box.center().y(), 0, 'f', 2)
                            .arg(area.center().x(), 0, 'f', 2).arg(area.center().y(), 0, 'f', 2));
        // 框确实从原位挪到了中心（防「没动还判过」）。
        if (qAbs(box.center().x() - boxBefore.x()) < 0.5 &&
            qAbs(box.center().y() - boxBefore.y()) < 0.5)
            return fail(QStringLiteral("居中后文本框没有移动"));
    }

    // 6d) 拖到页面中心 0.8 mm 内会吸附并亮红色辅助线（按文本框中心，不是墨迹）；松手线消失。
    {
        canvas.selected_ = 0;
        canvas.items_[0].boxMm = QRectF(2.0, 2.0, 10.0, 4.5);
        canvas.items_[0].text = QStringLiteral("WO");
        canvas.update();
        const QRectF area = canvas.printableRectMm();
        const QPointF grab = canvas.itemRectPx(0).center();
        // 把框中心移到可打印区中心 + 0.2 mm（0.2 < 0.8 阈值，触发吸附）。
        const QPointF wanted =
            area.center() - canvas.items_[0].boxMm.center() + QPointF(0.2, 0.2);
        const QPointF target = grab + wanted * canvas.scale();
        QMouseEvent gPress(QEvent::MouseButtonPress, grab, canvas.mapToGlobal(grab),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent gMove(QEvent::MouseMove, target, canvas.mapToGlobal(target),
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&canvas, &gPress);
        QCoreApplication::sendEvent(&canvas, &gMove);
        const QRectF snappedBox = canvas.items_[0].boxMm;
        if (qAbs(snappedBox.center().x() - area.center().x()) > 0.06 ||
            qAbs(snappedBox.center().y() - area.center().y()) > 0.06)
            return fail(QStringLiteral("中心吸附未按文本框：(%1,%2)")
                            .arg(snappedBox.center().x(), 0, 'f', 2)
                            .arg(snappedBox.center().y(), 0, 'f', 2));
        if (!canvas.guideX_ || !canvas.guideY_)
            return fail(QStringLiteral("吸附到中心后没有亮出红色辅助线"));
        QMouseEvent gRelease(QEvent::MouseButtonRelease, target, canvas.mapToGlobal(target),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&canvas, &gRelease);
        if (canvas.guideX_ || canvas.guideY_)
            return fail(QStringLiteral("松手后红色辅助线没有消失"));
    }

    // 7) Delete 删除选中文本框。
    QKeyEvent del(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QCoreApplication::sendEvent(&canvas, &del);
    if (!canvas.items_.isEmpty())
        return fail(QStringLiteral("Delete 未删除文本框"));

    // 8) Esc 取消：新建的空框按 Esc 应该一条都不留；已有文本按 Esc 应该退回原文。
    canvas.selected_ = -1;
    canvas.createTextAt(page.center());
    if (canvas.editing_ < 0)
        return fail(QStringLiteral("Esc 测试前未能进入编辑态"));
    QKeyEvent escNew(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(editor, &escNew);
    if (!canvas.items_.isEmpty() || canvas.editing_ != -1)
        return fail(QStringLiteral("Esc 未丢弃新建的空框：剩 %1 个").arg(canvas.items_.size()));

    canvas.addText(QRectF(4.0, 4.0, 20.0, 4.0), QStringLiteral("原文"));
    canvas.beginEdit(0);
    if (canvas.editing_ != 0)
        return fail(QStringLiteral("Esc 恢复测试未能进入编辑态"));
    editor->setText(QStringLiteral("改过了"));
    canvas.items_[0].text = QStringLiteral("改过了");
    QKeyEvent escEdit(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(editor, &escEdit);
    if (canvas.items_.isEmpty() || canvas.items_.first().text != QStringLiteral("原文"))
        return fail(QStringLiteral("Esc 未恢复原文：%1")
                        .arg(canvas.items_.isEmpty() ? QStringLiteral("<框被删了>")
                                                     : canvas.items_.first().text));

    // 9) 撤销 / 重做：改字号后撤销回原高度，重做再回来。
    canvas.selected_ = 0;
    const double heightBefore = canvas.items_.first().boxMm.height();
    if (!canvas.setSelectedTextHeightMm(9.0))
        return fail(QStringLiteral("撤销测试：设置字号失败"));
    const double heightAfter = canvas.items_.first().boxMm.height();
    if (qAbs(heightAfter - heightBefore) < 0.1)
        return fail(QStringLiteral("撤销测试：字号没有真的变化"));
    if (!canvas.undo() || qAbs(canvas.items_.first().boxMm.height() - heightBefore) > 0.01)
        return fail(QStringLiteral("撤销没有恢复改字号前的框高"));
    if (!canvas.redo() || qAbs(canvas.items_.first().boxMm.height() - heightAfter) > 0.01)
        return fail(QStringLiteral("重做没有恢复改后的框高"));
    if (!canvas.undo())
        return fail(QStringLiteral("第二次撤销失败"));

    // 10) 复制 / 粘贴：多出一个对象，位置偏移 2 mm。
    canvas.selected_ = 0;
    canvas.items_[0].boxMm = QRectF(4.0, 4.0, 20.0, 4.0);
    if (!canvas.copySelection() || !canvas.pasteClipboard())
        return fail(QStringLiteral("复制/粘贴失败"));
    if (canvas.items_.size() != 2)
        return fail(QStringLiteral("粘贴后对象数不对：%1").arg(canvas.items_.size()));
    const QRectF pasted = canvas.items_.at(1).boxMm;
    if (qAbs(pasted.left() - 6.0) > 0.01 || qAbs(pasted.top() - 6.0) > 0.01)
        return fail(QStringLiteral("粘贴位置没有偏移 2 mm：%1,%2").arg(pasted.left()).arg(pasted.top()));

    // 11) 对齐：贴右 → 右边 = 可打印区右边；贴顶 → 上边 = 可打印区上边。
    //    可打印区是画布那圈灰色虚线框（页面内缩 1 mm），不是整张纸——
    //    按页边对齐会留 1 mm 在虚线外，那一条打不出来。
    const QRectF area = canvas.printableRectMm();
    canvas.selected_ = 1;
    if (!canvas.alignSelected(Qt::AlignRight | Qt::AlignTop))
        return fail(QStringLiteral("对齐失败"));
    const QRectF aligned = canvas.items_.at(1).boxMm;
    if (qAbs(aligned.right() - area.right()) > 0.01 || qAbs(aligned.top() - area.top()) > 0.01)
        return fail(QStringLiteral("对齐位置不对：right=%1（应为 %2） top=%3（应为 %4）")
                        .arg(aligned.right()).arg(area.right())
                        .arg(aligned.top()).arg(area.top()));
    // 对齐也可以撤销（在对齐右+上之后立刻验，后面还有别的对齐会压栈）。
    if (!canvas.undo() || qAbs(canvas.items_.at(1).boxMm.left() - pasted.left()) > 0.01)
        return fail(QStringLiteral("对齐操作不可撤销"));
    // 贴左：左边压在虚线上，不能跑到纸边（0 mm）去。
    if (!canvas.alignSelected(Qt::AlignLeft))
        return fail(QStringLiteral("左对齐失败"));
    const QRectF leftAligned = canvas.items_.at(1).boxMm;
    if (qAbs(leftAligned.left() - area.left()) > 0.01)
        return fail(QStringLiteral("左对齐没有贴到可打印区：left=%1（应为 %2）")
                        .arg(leftAligned.left()).arg(area.left()));
    // 六向都过一遍，任何一次对齐都不能把框放到虚线外。
    for (Qt::Alignment a : {Qt::AlignLeft, Qt::AlignRight, Qt::AlignHCenter,
                            Qt::AlignTop, Qt::AlignBottom, Qt::AlignVCenter}) {
        canvas.alignSelected(a);
        const QRectF b = canvas.items_.at(1).boxMm;
        if (b.left() < area.left() - 0.01 || b.top() < area.top() - 0.01 ||
            b.right() > area.right() + 0.01 || b.bottom() > area.bottom() + 0.01)
            return fail(QStringLiteral("对齐把对象放到了可打印区外：%1,%2 %3×%4")
                            .arg(b.left()).arg(b.top()).arg(b.width()).arg(b.height()));
    }

    // 12) 命令条那批：拖动画线条/矩形、表格（插删行列、单元文本）、文字方向与镜像。
    {
        const double sc = canvas.scale();
        const auto drag = [&canvas, sc](const QPointF &fromMm, const QPointF &toMm) {
            const QPointF a(canvas.pageRect().left() + fromMm.x() * sc,
                            canvas.pageRect().top() + fromMm.y() * sc);
            const QPointF b(canvas.pageRect().left() + toMm.x() * sc,
                            canvas.pageRect().top() + toMm.y() * sc);
            QMouseEvent p(QEvent::MouseButtonPress, a, canvas.mapToGlobal(a),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent m(QEvent::MouseMove, b, canvas.mapToGlobal(b),
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent r(QEvent::MouseButtonRelease, b, canvas.mapToGlobal(b),
                          Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(&canvas, &p);
            QCoreApplication::sendEvent(&canvas, &m);
            QCoreApplication::sendEvent(&canvas, &r);
        };

        // 12a) 线条：按下拖动 → 生成线条；方向由拖动方向决定；松手回到指针工具。
        canvas.clearTexts();
        canvas.setTool(LabelCanvas::Tool::Line);
        drag(QPointF(5, 5), QPointF(15, 10));
        if (canvas.items_.size() != 1 || canvas.items_.first().kind != CanvasKind::Line)
            return fail(QStringLiteral("拖动画线没有生成线条对象（%1 个）").arg(canvas.items_.size()));
        if (canvas.items_.first().antiDiagonal)
            return fail(QStringLiteral("右下方向的线不该记成 antiDiagonal"));
        {
            const QRectF b = canvas.items_.first().boxMm;
            if (qAbs(b.left() - 5.0) > 0.05 || qAbs(b.top() - 5.0) > 0.05 ||
                qAbs(b.width() - 10.0) > 0.05 || qAbs(b.height() - 5.0) > 0.05)
                return fail(QStringLiteral("线条框不对：%1,%2 %3×%4")
                                .arg(b.left()).arg(b.top()).arg(b.width()).arg(b.height()));
        }
        // 线条按「点到线段距离」命中：线上点得到，离远了点不到。
        if (canvas.itemAt(QPointF(canvas.pageRect().left() + 10 * sc,
                                 canvas.pageRect().top() + 7.5 * sc)) < 0)
            return fail(QStringLiteral("线条中点命不中"));
        if (canvas.itemAt(QPointF(canvas.pageRect().left() + 15 * sc,
                                 canvas.pageRect().top() + 5 * sc)) >= 0)
            return fail(QStringLiteral("远离线条的位置不该命中"));
        if (canvas.tool() != LabelCanvas::Tool::Select)
            return fail(QStringLiteral("画完线条没有回到指针工具"));

        // 12b) 矩形：反向拖动（antiDiagonal 方向）也能画。
        canvas.setTool(LabelCanvas::Tool::Rect);
        drag(QPointF(20, 20), QPointF(10, 25));
        if (canvas.items_.size() != 2 || canvas.items_.at(1).kind != CanvasKind::Rect)
            return fail(QStringLiteral("拖动没有生成矩形对象"));
        if (qAbs(canvas.items_.at(1).boxMm.width() - 10.0) > 0.05 ||
            qAbs(canvas.items_.at(1).boxMm.height() - 5.0) > 0.05)
            return fail(QStringLiteral("矩形框不对：%1×%2")
                            .arg(canvas.items_.at(1).boxMm.width())
                            .arg(canvas.items_.at(1).boxMm.height()));

        // 12b2) 形状 5 种（2026-12-04）：逐个工具拖画 → kind 正确、松手回指针；
        // setStrokeMm 门控作用于选中的形状。
        {
            const struct { LabelCanvas::Tool tool; CanvasKind kind; const char *name; } shapes[] = {
                { LabelCanvas::Tool::RoundRect, CanvasKind::RoundRect, "圆角矩形" },
                { LabelCanvas::Tool::Ellipse, CanvasKind::Ellipse, "椭圆" },
                { LabelCanvas::Tool::FillPie, CanvasKind::FillPie, "圆形" },
                { LabelCanvas::Tool::Triangle, CanvasKind::Triangle, "三角形" },
                { LabelCanvas::Tool::Arrow, CanvasKind::Arrow, "直角箭头" },
            };
            for (const auto &s : shapes) {
                canvas.clearTexts();
                canvas.setTool(s.tool);
                drag(QPointF(6, 6), QPointF(20, 14));
                if (canvas.items_.size() != 1 || canvas.items_.first().kind != s.kind)
                    return fail(QStringLiteral("拖画%1没有生成对象").arg(QLatin1String(s.name)));
                if (canvas.tool() != LabelCanvas::Tool::Select)
                    return fail(QStringLiteral("%1画完没有回到指针工具").arg(QLatin1String(s.name)));
            }
            canvas.setStrokeMm(0.8);
            if (canvas.items_.first().kind != CanvasKind::Arrow ||
                qAbs(canvas.items_.first().strokeMm - 0.8) > 0.001)
                return fail(QStringLiteral("setStrokeMm 没有作用到选中的形状"));
            // clearHistory：清空后撤销必须不可用（多页切页口径）。
            canvas.clearTexts();
            canvas.clearHistory();
            if (canvas.undo())
                return fail(QStringLiteral("clearHistory 之后还能撤销"));
        }

        // 12c) Esc：绘制工具下按 Esc 退回指针工具。
        canvas.setTool(LabelCanvas::Tool::Rect);
        QKeyEvent escTool(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(&canvas, &escTool);
        if (canvas.tool() != LabelCanvas::Tool::Select)
            return fail(QStringLiteral("Esc 没有从绘制工具退回指针"));

        // 12d) 表格：3×4、单元文本、行高列宽均分、插删行列。
        canvas.clearTexts();
        canvas.addTable(QRectF(2.0, 2.0, 24.0, 12.0), 3, 4);
        if (canvas.items_.size() != 1 || canvas.items_.first().kind != CanvasKind::Table ||
            canvas.items_.first().rows != 3 || canvas.items_.first().cols != 4)
            return fail(QStringLiteral("表格没有按 3×4 建起来"));
        {
            const QRectF cell = canvas.tableCellRectMm(0, 1, 2);
            if (qAbs(cell.left() - 14.0) > 0.01 || qAbs(cell.top() - 6.0) > 0.01 ||
                qAbs(cell.width() - 6.0) > 0.01 || qAbs(cell.height() - 4.0) > 0.01)
                return fail(QStringLiteral("表格单元框不对：%1,%2 %3×%4")
                                .arg(cell.left()).arg(cell.top()).arg(cell.width()).arg(cell.height()));
        }
        if (!canvas.setTableCellText(0, 1, 2, QStringLiteral("单元")) ||
            canvas.tableCellText(0, 1, 2) != QStringLiteral("单元"))
            return fail(QStringLiteral("表格单元文本写不进/读不出"));
        if (!canvas.tableInsertRow(true) || canvas.items_.first().rows != 4)
            return fail(QStringLiteral("表格插入行失败"));
        if (canvas.tableCellText(0, 2, 2) != QStringLiteral("单元"))
            return fail(QStringLiteral("插入行后原单元内容串位了"));
        if (!canvas.tableInsertColumn(false) || canvas.items_.first().cols != 5)
            return fail(QStringLiteral("表格插入列失败"));
        if (canvas.tableCellText(0, 2, 2) != QStringLiteral("单元"))
            return fail(QStringLiteral("插入列后原单元内容串位了"));
        if (!canvas.tableDeleteRow() || canvas.items_.first().rows != 3)
            return fail(QStringLiteral("表格删除行失败"));
        if (!canvas.tableDeleteColumn() || canvas.items_.first().cols != 4)
            return fail(QStringLiteral("表格删除列失败"));

        // 12d2) 逐行/逐列行高列宽（原型自定模型）：分数几何、空 = 均分、插删
        //       行列分数同步、指定行高/列宽（其余保 mm、盒随之长、撤销回）、
        //       最合适、查找/替换、上移/下移一层。
        {
            canvas.clearTexts();
            canvas.addTable(QRectF(2.0, 2.0, 24.0, 12.0), 2, 2);
            canvas.items_[0].rowFracs = {0.75, 0.25};
            canvas.items_[0].colFracs = {0.25, 0.75};
            const QRectF c00 = canvas.tableCellRectMm(0, 0, 0);
            const QRectF c11 = canvas.tableCellRectMm(0, 1, 1);
            if (qAbs(c00.width() - 6.0) > 0.01 || qAbs(c00.height() - 9.0) > 0.01)
                return fail(QStringLiteral("分数几何：00 格应 6×9 mm"));
            if (qAbs(c11.left() - 8.0) > 0.01 || qAbs(c11.top() - 11.0) > 0.01
                || qAbs(c11.width() - 18.0) > 0.01 || qAbs(c11.height() - 3.0) > 0.01)
                return fail(QStringLiteral("分数几何：11 格应从 (8,11) 起 18×3 mm"));
            canvas.items_[0].rowFracs.clear();
            canvas.items_[0].colFracs.clear();
            const QRectF uni = canvas.tableCellRectMm(0, 0, 0);
            if (qAbs(uni.width() - 12.0) > 0.01 || qAbs(uni.height() - 6.0) > 0.01)
                return fail(QStringLiteral("分数空应回退均分 12×6 mm"));
            // 插行分数同步：底部插一行 → 3 行、分数和归一；删行 → 回 2 项。
            canvas.items_[0].rowFracs = {0.75, 0.25};
            if (!canvas.tableInsertRow(false) || canvas.items_.first().rows != 3
                || canvas.items_.first().rowFracs.size() != 3)
                return fail(QStringLiteral("插行没有同步行分数"));
            double fracSum = 0.0;
            for (double f : canvas.items_.first().rowFracs)
                fracSum += f;
            if (qAbs(fracSum - 1.0) > 1e-6)
                return fail(QStringLiteral("插行后行分数和应归一"));
            if (!canvas.tableDeleteRow() || canvas.items_.first().rowFracs.size() != 2)
                return fail(QStringLiteral("删行没有同步行分数"));
        }
        {
            // 指定行高/列宽：单元选区第 0 行 / 第 0 列，其余行/列保 mm；撤销回。
            canvas.clearTexts();
            canvas.addTable(QRectF(2.0, 2.0, 24.0, 12.0), 3, 2);
            canvas.selected_ = 0;
            canvas.cellSelTable_ = 0;
            canvas.cellSelection_ = QRect(0, 0, 1, 1);
            if (!canvas.tableSetRowHeightMm(9.0))
                return fail(QStringLiteral("指定行高失败"));
            if (qAbs(canvas.items_.first().boxMm.height() - 17.0) > 0.01)
                return fail(QStringLiteral("指定行高后盒高应 9+4+4=17 mm"));
            if (qAbs(canvas.items_.first().rowFracs.first() - 9.0 / 17.0) > 1e-6)
                return fail(QStringLiteral("指定行高后行分数不对"));
            if (!canvas.undo() || qAbs(canvas.items_.first().boxMm.height() - 12.0) > 0.01
                || !canvas.items_.first().rowFracs.isEmpty())
                return fail(QStringLiteral("撤销没有回到均分 12 mm"));
            canvas.cellSelection_ = QRect(0, 0, 1, 1);
            if (!canvas.tableSetColumnWidthMm(9.0))
                return fail(QStringLiteral("指定列宽失败"));
            if (qAbs(canvas.items_.first().boxMm.width() - 21.0) > 0.01)
                return fail(QStringLiteral("指定列宽后盒宽应 9+12=21 mm"));
            // 最合适：参考字号公式只验「会按文本放宽、且能撤销整组」。
            canvas.clearTexts();
            canvas.addTable(QRectF(2.0, 2.0, 8.0, 4.0), 1, 1);
            canvas.selected_ = 0;
            canvas.setTableCellText(0, 0, 0, QStringLiteral("最合适列宽测试文本"));
            const double w0 = canvas.items_.first().boxMm.width();
            if (!canvas.tableAutoFitColumnWidths()
                || canvas.items_.first().boxMm.width() <= w0)
                return fail(QStringLiteral("最合适列宽没有按文本放宽"));
            if (!canvas.tableAutoFitRowHeights())
                return fail(QStringLiteral("最合适行高失败"));
        }
        {
            // 查找/替换：文本对象 + 表格单元，大小写不敏感；全部替换计数、一次撤销。
            canvas.clearTexts();
            canvas.addText(QRectF(1.0, 1.0, 12.0, 4.0), QStringLiteral("Hello World"));
            canvas.addTable(QRectF(1.0, 6.0, 20.0, 6.0), 1, 2);
            canvas.setTableCellText(1, 0, 1, QStringLiteral("寻找Key"));
            LabelCanvas::FindHit hit;
            if (!canvas.findFrom(QStringLiteral("key"), LabelCanvas::FindHit{}, &hit)
                || hit.index != 1 || hit.row != 0 || hit.col != 1)
                return fail(QStringLiteral("查找应命中表格单元（不区分大小写）"));
            if (!canvas.replaceHit(hit, QStringLiteral("key"), QStringLiteral("锁"))
                || canvas.tableCellText(1, 0, 1) != QStringLiteral("寻找锁"))
                return fail(QStringLiteral("单元替换失败"));
            if (canvas.replaceAllText(QStringLiteral("o"), QStringLiteral("0")) != 2)
                return fail(QStringLiteral("全部替换计数应 2（Hello World 两个 o）"));
            if (canvas.texts().first().text != QStringLiteral("Hell0 W0rld"))
                return fail(QStringLiteral("全部替换结果不对"));
            if (canvas.findFrom(QStringLiteral("no-hit"), LabelCanvas::FindHit{}, &hit))
                return fail(QStringLiteral("不存在的内容不应命中"));
        }
        {
            // 上移/下移一层：到顶/底返回 false；新选择集 = 原序号 ± 1。
            canvas.clearTexts();
            canvas.addText(QRectF(1.0, 1.0, 4.0, 3.0), QStringLiteral("A"));
            canvas.addText(QRectF(6.0, 1.0, 4.0, 3.0), QStringLiteral("B"));
            canvas.addText(QRectF(11.0, 1.0, 4.0, 3.0), QStringLiteral("C"));
            canvas.setSelection(QVector<int>{1}, 1);
            if (!canvas.raiseSelectionOneLevel())
                return fail(QStringLiteral("上移一层失败"));
            if (canvas.texts().at(1).text != QStringLiteral("C")
                || canvas.texts().at(2).text != QStringLiteral("B"))
                return fail(QStringLiteral("上移一层后次序不对"));
            if (canvas.raiseSelectionOneLevel())
                return fail(QStringLiteral("已到顶再上移应返回 false"));
            if (!canvas.lowerSelectionOneLevel() || !canvas.lowerSelectionOneLevel())
                return fail(QStringLiteral("下移一层失败"));
            if (canvas.texts().at(0).text != QStringLiteral("B"))
                return fail(QStringLiteral("下移到层底后次序不对"));
            if (canvas.lowerSelectionOneLevel())
                return fail(QStringLiteral("已到底再下移应返回 false"));
        }

        // 12e) 表格单元编辑：进入编辑 → 打字 → 回车提交 → 文本落在那个单元里。
        //（自备表格：12d2 之后画布上只剩文本对象，不能再用 12d 的残留状态。）
        canvas.clearTexts();
        canvas.addTable(QRectF(2.0, 2.0, 24.0, 12.0), 2, 2);
        canvas.selected_ = 0;
        canvas.beginEdit(0, 0, 1);
        if (canvas.editing_ != 0 || canvas.editingRow_ != 0 || canvas.editingCol_ != 1)
            return fail(QStringLiteral("表格单元没有进入编辑态"));
        editor->setPlainText(QStringLiteral("A1"));
        QKeyEvent enterCell(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(editor, &enterCell);
        if (canvas.tableCellText(0, 0, 1) != QStringLiteral("A1"))
            return fail(QStringLiteral("单元编辑没有写回：%1").arg(canvas.tableCellText(0, 0, 1)));
        if (canvas.items_.size() != 1)
            return fail(QStringLiteral("单元编辑把表格对象弄丢了"));

        // 12f) 文字方向 / 镜像：90° 之后墨迹的宽高互换，镜像只翻墨迹不挪框。
        canvas.clearTexts();
        canvas.addText(QRectF(2.0, 2.0, 10.0, 4.5), QStringLiteral("AB"));
        canvas.selected_ = 0;
        const QRectF ink0 = canvas.itemInkRectMm(0);
        if (!canvas.setSelectedRotationDeg(90) || canvas.selectedRotationDeg() != 90)
            return fail(QStringLiteral("文字方向设置失败"));
        const QRectF ink90 = canvas.itemInkRectMm(0);
        if (qAbs(ink90.width() - ink0.height()) > 0.2 ||
            qAbs(ink90.height() - ink0.width()) > 0.2)
            return fail(QStringLiteral("转 90° 后墨迹没有宽高互换：%1×%2 → %3×%4")
                            .arg(ink0.width(), 0, 'f', 2).arg(ink0.height(), 0, 'f', 2)
                            .arg(ink90.width(), 0, 'f', 2).arg(ink90.height(), 0, 'f', 2));
        // 90° 是绕「框中心」转：字左对齐，所以墨迹中心不在框中心，
        // 转完应该是原墨迹中心绕框中心顺时针转 90°（Qt 的 rotate 正角度 = 顺时针）。
        {
            const QPointF c = canvas.items_.first().boxMm.center();
            const QPointF d = ink0.center() - c;
            const QPointF expected(c.x() - d.y(), c.y() + d.x());
            if (qAbs(ink90.center().x() - expected.x()) > 0.2 ||
                qAbs(ink90.center().y() - expected.y()) > 0.2)
                return fail(QStringLiteral("转 90° 后墨迹中心不对：%1,%2（应为 %3,%4）")
                                .arg(ink90.center().x(), 0, 'f', 2)
                                .arg(ink90.center().y(), 0, 'f', 2)
                                .arg(expected.x(), 0, 'f', 2)
                                .arg(expected.y(), 0, 'f', 2));
        }
        if (!canvas.toggleSelectedMirror(true) || !canvas.selectedMirrorH())
            return fail(QStringLiteral("镜像（水平）开关无效"));
        if (!canvas.toggleSelectedMirror(false) || !canvas.selectedMirrorV())
            return fail(QStringLiteral("翻转（垂直）开关无效"));
        if (qAbs(canvas.items_.first().boxMm.left() - 2.0) > 0.01)
            return fail(QStringLiteral("镜像/翻转不该动对象框"));
    }

    // 12h) 字效（§10.45）：helper 直画 QImage 断言反白/阴影/轮廓墨迹；画布
    // setter 只对 Text 生效、非法值拒绝、撤销回退到无效果。各项视觉语义是
    // 按菜单名重构的（未取证），这里锁的是「确实画出了对应形态的墨迹」。
    {
        const QStringList lines{QStringLiteral("AB")};
        QFont font;
        font.setPixelSize(64);
        font.setBold(true);

        // 颜色翻转：整块黑底（四角全黑）+ 字反白（中带找得到白墨）。
        QImage invert(200, 80, QImage::Format_RGB32);
        invert.fill(Qt::white);
        {
            QPainter p(&invert);
            drawTextWithEffect(p, font, lines, {QRectF(0, 0, 200, 80)},
                               QRectF(0, 0, 200, 80), int(TextEffect::Invert), 2.0, 1.0);
        }
        if (qGray(invert.pixel(5, 5)) > 60)
            return fail(QStringLiteral("字效「颜色翻转」没有黑底"));
        bool whiteInk = false;
        for (int y = 24; y < 56 && !whiteInk; ++y)
            for (int x = 8; x < 120; ++x)
                if (qGray(invert.pixel(x, y)) > 200) { whiteInk = true; break; }
        if (!whiteInk)
            return fail(QStringLiteral("字效「颜色翻转」没有反白字墨"));

        // 阴影：黑正文 + 灰影子（右下偏移），两者墨迹都要找得到。
        QImage shadow(300, 110, QImage::Format_RGB32);
        shadow.fill(Qt::white);
        {
            QPainter p(&shadow);
            drawTextWithEffect(p, font, lines, {QRectF(0, 0, 300, 110)},
                               QRectF(0, 0, 300, 110), int(TextEffect::Shadow), 6.0, 1.0);
        }
        int blackInk = 0;
        int grayInk = 0;
        for (int y = 0; y < 110; ++y)
            for (int x = 0; x < 300; ++x) {
                const int gray = qGray(shadow.pixel(x, y));
                if (gray < 60) ++blackInk;
                else if (gray < 180) ++grayInk;
            }
        if (blackInk < 50 || grayInk < 20)
            return fail(QStringLiteral("字效「阴影」缺正文或影子墨迹：%1/%2")
                            .arg(blackInk).arg(grayInk));

        // 轮廓线：空心描边——黑墨比同字号实心字少（描边只是沿字廓一圈）。
        const auto darkCount = [](const QImage &image) {
            int count = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (qGray(image.pixel(x, y)) < 60) ++count;
            return count;
        };
        QImage solid(300, 110, QImage::Format_RGB32);
        solid.fill(Qt::white);
        {
            QPainter p(&solid);
            drawTextWithEffect(p, font, lines, {QRectF(0, 0, 300, 110)},
                               QRectF(0, 0, 300, 110), int(TextEffect::None), 0.0, 1.0);
        }
        QImage outline(300, 110, QImage::Format_RGB32);
        outline.fill(Qt::white);
        {
            QPainter p(&outline);
            drawTextWithEffect(p, font, lines, {QRectF(0, 0, 300, 110)},
                               QRectF(0, 0, 300, 110), int(TextEffect::Outline), 0.0, 1.0);
        }
        const int solidInk = darkCount(solid);
        const int outlineInk = darkCount(outline);
        if (outlineInk <= 0 || outlineInk >= solidInk)
            return fail(QStringLiteral("字效「轮廓线」墨迹异常：空心 %1 vs 实心 %2")
                            .arg(outlineInk).arg(solidInk));

        // 画布 setter：只对 Text 生效、非法值拒绝、撤销回退到无效果。
        //（条码的 kind 检查放在字效设置之前，undo 才能恰好回退字效那一步。）
        canvas.clearTexts();
        canvas.addText(QRectF(2.0, 2.0, 10.0, 4.5), QStringLiteral("AB"));
        canvas.addBarcode(QRectF(2.0, 8.0, 20.0, 8.0), QStringLiteral("123456"), 16);
        canvas.selected_ = 1;
        if (canvas.setSelectedTextEffect(int(TextEffect::Outline)))
            return fail(QStringLiteral("非文本对象不该接受字效"));
        canvas.selected_ = 0;
        if (!canvas.setSelectedTextEffect(int(TextEffect::Shadow)) ||
            canvas.selectedTextEffect() != int(TextEffect::Shadow))
            return fail(QStringLiteral("字效设置失败"));
        if (canvas.setSelectedTextEffect(99) || canvas.setSelectedTextEffect(-1))
            return fail(QStringLiteral("非法字效值被接受"));
        if (!canvas.undo() || canvas.selectedTextEffect() != int(TextEffect::None))
            return fail(QStringLiteral("字效撤销没有回到无效果"));
    }

    // 12i) A7 其余项（§10.46）：折行关/字间距的量宽收敛 + 上下标/行间距的
    // 画布真渲染墨迹（grab）+ 四个 setter 的非法值拒绝与撤销回退。控件布点
    // 未取证（文档注明），这里锁的是几何口径本身。
    {
        // 折行关：超宽文本不再折行——整行缩字装框宽，字高比折行时更矮，
        // 显示行只保留显式 '\n'。
        const QRectF narrowBox(0.0, 0.0, 10.0, 8.0);
        const QString longLine = QStringLiteral("ABCDEFGHIJKLMNOP");
        const double wrappedH = LabelCanvas::fittedTextHeightMm(narrowBox, longLine);
        const double unwrappedH = LabelCanvas::fittedTextHeightMm(
            narrowBox, longLine, false, false, false, QString(), 0.0, false);
        if (!(unwrappedH > 0.0 && unwrappedH < wrappedH))
            return fail(QStringLiteral("折行关没有整行缩字装宽：%1 vs 折行 %2")
                            .arg(unwrappedH, 0, 'f', 2).arg(wrappedH, 0, 'f', 2));
        if (LabelCanvas::displayLinesFor(narrowBox, longLine, false, false, false,
                                         QString(), 0.0, false).size() != 1)
            return fail(QStringLiteral("折行关仍然折出了多行"));

        // 字间距：uiFont 带间距后步进变宽；关折行时字高按「含间距的最宽行」
        // 收敛，间距越大字高越小。
        const QFontMetricsF fmPlain(uiFont(200, false, false, false, QString()));
        const QFontMetricsF fmSpaced(uiFont(200, false, false, false, QString(), 40.0));
        if (fmSpaced.horizontalAdvance(QStringLiteral("WWWW")) <=
            fmPlain.horizontalAdvance(QStringLiteral("WWWW")))
            return fail(QStringLiteral("uiFont 字间距没有加宽步进"));
        const QRectF spacingBox(0.0, 0.0, 12.0, 4.5);
        const double hPlain = LabelCanvas::fittedTextHeightMm(
            spacingBox, QStringLiteral("WWWW"), false, false, false, QString(),
            0.0, false);
        const double hSpaced = LabelCanvas::fittedTextHeightMm(
            spacingBox, QStringLiteral("WWWW"), false, false, false, QString(),
            1.6, false);
        if (!(hSpaced > 0.0 && hSpaced < hPlain))
            return fail(QStringLiteral("字间距没有压低字高：%1 vs 无间距 %2")
                            .arg(hSpaced, 0, 'f', 2).arg(hPlain, 0, 'f', 2));

        // 上下标 / 行间距：画布 grab 量墨迹。折线（黑色虚线，12.5 mm）会穿过
        // 行间距下移后的行槽，先关掉，测完恢复；选中虚线先清掉再 grab。
        const auto inkTopBottom = [&canvas](const QRectF &scanPx, int *topY, int *bottomY) {
            const QImage shot = canvas.grab().toImage();
            const double dpr = shot.devicePixelRatio();
            const int x0 = qMax(0, qRound(scanPx.left() * dpr));
            const int x1 = qMin(shot.width() - 1, qRound(scanPx.right() * dpr));
            const int y0 = qMax(0, qRound(scanPx.top() * dpr));
            const int y1 = qMin(shot.height() - 1, qRound(scanPx.bottom() * dpr));
            *topY = INT_MAX;
            *bottomY = -1;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                    if (qGray(shot.pixel(x, y)) < 100) {
                        if (*topY == INT_MAX)
                            *topY = y;
                        *bottomY = y;
                        break;
                    }
        };
        canvas.setFoldLine(-1.0);
        canvas.clearTexts();
        canvas.addText(QRectF(4.0, 4.0, 20.0, 6.0), QStringLiteral("H"));
        canvas.clearSelection();
        const QRectF itemPx = canvas.itemRectPx(0);
        const QRectF scanPx = itemPx.adjusted(-4.0, -4.0, 4.0, 4.0);
        // 抬升/下沉量几何上 = 槽高×0.2（行盒偏移）+ 字形缩小差的一半 ≈ 框高
        // 的 30%；阈值取框高 12%、至少 4 px，给字体度量留足余量。
        const int minShift = qMax(4, qRound(itemPx.height() * 0.12));
        int nTop = 0, nBottom = 0, top = 0, bottom = 0;
        canvas.items_[0].textScript = 0;
        inkTopBottom(scanPx, &nTop, &nBottom);
        canvas.items_[0].textScript = 1;
        inkTopBottom(scanPx, &top, &bottom);
        if (nBottom < 0 || bottom < 0 || bottom > nBottom - minShift)
            return fail(QStringLiteral("上标墨迹没有抬高：底 %1 → %2（阈 %3 px）")
                            .arg(nBottom).arg(bottom).arg(minShift));
        canvas.items_[0].textScript = 2;
        inkTopBottom(scanPx, &top, &bottom);
        if (nTop == INT_MAX || top == INT_MAX || top < nTop + minShift)
            return fail(QStringLiteral("下标墨迹没有降低：顶 %1 → %2（阈 %3 px）")
                            .arg(nTop).arg(top).arg(minShift));

        // 行间距：两行「A\nB」倍率 2.0，第二行行槽 y = 2×槽高，墨迹底边正好
        // 下移一个槽高；扫描区向下扩一个槽（行落到框外，画布不裁、PDF 靠
        // lineHeightMm 同步携带）。
        canvas.items_[0].textScript = 0;
        canvas.items_[0].text = QStringLiteral("A\nB");
        const int slotPx = qRound(itemPx.height() / 2.0);
        const QRectF scan2 = itemPx.adjusted(-4.0, -4.0, 4.0, slotPx + 8.0);
        canvas.items_[0].lineSpacing = 1.0;
        inkTopBottom(scan2, &nTop, &nBottom);
        canvas.items_[0].lineSpacing = 2.0;
        inkTopBottom(scan2, &top, &bottom);
        if (nBottom < 0 || bottom < 0 || bottom - nBottom < qMax(8, slotPx / 2))
            return fail(QStringLiteral("行间距没有撑高墨迹：底 %1 → %2（槽 %3 px）")
                            .arg(nBottom).arg(bottom).arg(slotPx));
        canvas.items_[0].lineSpacing = 1.0;
        canvas.setFoldLine(12.5);

        // setter：非文本对象拒绝、非法值拒绝、合法值生效、四次撤销回默认
        //（四个 setter 各压一帧结构快照，新字段随 CanvasItem 整体入栈）。
        canvas.clearTexts();
        canvas.addText(QRectF(2.0, 2.0, 10.0, 4.5), QStringLiteral("AB"));
        canvas.addBarcode(QRectF(2.0, 8.0, 20.0, 8.0), QStringLiteral("123456"), 16);
        canvas.selected_ = 1;
        if (canvas.setSelectedTextScript(1) || canvas.setSelectedLetterSpacingMm(0.4) ||
            canvas.setSelectedLineSpacing(1.5) || canvas.setSelectedWrapText(false))
            return fail(QStringLiteral("非文本对象不该接受 A7 设置"));
        canvas.selected_ = 0;
        if (canvas.setSelectedTextScript(3) || canvas.setSelectedTextScript(-1))
            return fail(QStringLiteral("非法上下标值被接受"));
        if (canvas.setSelectedLetterSpacingMm(-0.1) || canvas.setSelectedLetterSpacingMm(99))
            return fail(QStringLiteral("非法字间距被接受"));
        if (canvas.setSelectedLineSpacing(0.0) || canvas.setSelectedLineSpacing(-1.0) ||
            canvas.setSelectedLineSpacing(4.5))
            return fail(QStringLiteral("非法行间距被接受"));
        if (!canvas.setSelectedTextScript(1) || canvas.selectedTextScript() != 1)
            return fail(QStringLiteral("上标设置失败"));
        if (!canvas.setSelectedLetterSpacingMm(1.6) ||
            qAbs(canvas.selectedLetterSpacingMm() - 1.6) > 1e-9)
            return fail(QStringLiteral("字间距设置失败"));
        if (!canvas.setSelectedLineSpacing(2.0) ||
            qAbs(canvas.selectedLineSpacing() - 2.0) > 1e-9)
            return fail(QStringLiteral("行间距设置失败"));
        if (!canvas.setSelectedWrapText(false) || canvas.selectedWrapText())
            return fail(QStringLiteral("自动换行关闭失败"));
        for (int i = 0; i < 4; ++i)
            canvas.undo();
        if (canvas.selectedTextScript() != 0 ||
            canvas.selectedLetterSpacingMm() != 0.0 ||
            qAbs(canvas.selectedLineSpacing() - 1.0) > 1e-9 ||
            !canvas.selectedWrapText())
            return fail(QStringLiteral("A7 撤销 4 步没有回到默认值"));
    }

    // 12j) 组合（§10.47，B5）：groupId 扩选 + 组合/取消组合/撤销 + 粘贴重映射
    // + 原版 DrawGroup 的导入展开（11019-T-1 实证：子项与顶层同构、页面绝对坐标）。
    {
        canvas.clearTexts();
        canvas.addText(QRectF(2.0, 2.0, 8.0, 4.0), QStringLiteral("A"));
        canvas.addText(QRectF(12.0, 2.0, 8.0, 4.0), QStringLiteral("B"));
        canvas.setSelection({0, 1}, 1);
        if (!canvas.groupSelection())
            return fail(QStringLiteral("两个对象组合失败"));
        const int gid = canvas.items_.at(0).groupId;
        if (gid == 0 || canvas.items_.at(1).groupId != gid)
            return fail(QStringLiteral("组合没有打上同一个组号"));
        // 选中其一 = 选中全组（selectItem 单点也经 setSelection 扩选）。
        canvas.selectItem(0);
        if (canvas.activeSelection().size() != 2)
            return fail(QStringLiteral("选中组内一个对象没有扩选全组"));
        // 取消组合恢复单选；undo 回组合态、再 undo 回未分组。
        if (!canvas.ungroupSelection())
            return fail(QStringLiteral("取消组合失败"));
        canvas.selectItem(0);
        if (canvas.activeSelection().size() != 1)
            return fail(QStringLiteral("取消组合后仍扩选"));
        if (!canvas.undo() || canvas.items_.at(0).groupId != gid)
            return fail(QStringLiteral("撤销取消组合没有恢复组号"));
        if (!canvas.undo() || canvas.items_.at(0).groupId != 0)
            return fail(QStringLiteral("撤销组合没有回到未分组"));
        // 粘贴件组号重映射：同一源组粘贴后仍是一组，但不与源组同号。
        canvas.setSelection({0, 1}, 1);
        canvas.groupSelection();
        canvas.copySelection();
        canvas.pasteClipboard();
        if (canvas.items_.size() != 4)
            return fail(QStringLiteral("粘贴后对象数不对：%1").arg(canvas.items_.size()));
        const int newGid = canvas.items_.at(3).groupId;
        if (newGid == 0 || newGid == canvas.items_.at(0).groupId ||
            canvas.items_.at(2).groupId != newGid)
            return fail(QStringLiteral("粘贴件组号没有重映射"));
        canvas.clearTexts();

        // DrawGroup 导入展开：1 个 DrawGroup 包 2 个 DrawRectangle → 2 个扁平对象、
        // 同一组号、skipped 为空；子项 bounds 按页面绝对 px（DPI=8）换算。
        const auto makeRect = [](double x, double y) {
            return QJsonObject{
                {QStringLiteral("$type"),
                 QStringLiteral("Supvan.LibCore.DrawObjects.DrawRectangle, Supvan.LibCore")},
                {QStringLiteral("bounds"),
                 QJsonObject{{QStringLiteral("X"), x}, {QStringLiteral("Y"), y},
                             {QStringLiteral("Width"), 160.0}, {QStringLiteral("Height"), 80.0}}},
                {QStringLiteral("PenWidth"), 1.0}};
        };
        const QJsonObject group{
            {QStringLiteral("$type"),
             QStringLiteral("Supvan.LibCore.DrawObjects.DrawGroup, Supvan.LibCore")},
            {QStringLiteral("Childs"),
             QJsonObject{{QStringLiteral("$values"), QJsonArray{makeRect(80.0, 80.0),
                                                                 makeRect(80.0, 160.0)}}}},
            {QStringLiteral("bounds"),
             QJsonObject{{QStringLiteral("X"), 80.0}, {QStringLiteral("Y"), 80.0},
                         {QStringLiteral("Width"), 160.0}, {QStringLiteral("Height"), 160.0}}}};
        const QJsonObject entry{
            {QStringLiteral("ClassName"), QStringLiteral("Supvan.LibCore.DrawObjects.DrawGroup")},
            {QStringLiteral("Json"),
             QString::fromUtf8(QJsonDocument(group).toJson(QJsonDocument::Compact))}};
        const QJsonObject page{
            {QStringLiteral("PageModel"), QJsonValue::Null},
            {QStringLiteral("IsAutoSize"), false},
            {QStringLiteral("PageLength"), 50.0}, {QStringLiteral("PageWidth"), 30.0},
            {QStringLiteral("Name"), QStringLiteral("布局页1")},
            {QStringLiteral("Items"), QJsonArray{entry}},
            {QStringLiteral("IsEmpty"), false}};
        const QJsonObject root{
            {QStringLiteral("Pages"), QJsonArray{page}},
            {QStringLiteral("OpenedPageIndex"), 0},
            {QStringLiteral("PageOrderCounter"), 1},
            {QStringLiteral("DPI"), 8.0}};
        QFile groupFile(QStringLiteral("/tmp/st-group.sef"));
        if (!groupFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return fail(QStringLiteral("写不出组合测试文件"));
        groupFile.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        groupFile.close();
        const SefImport imp = importSef(QStringLiteral("/tmp/st-group.sef"));
        if (!imp.ok || imp.items.size() != 2)
            return fail(QStringLiteral("DrawGroup 没有展开成 2 个对象：ok=%1 n=%2")
                            .arg(imp.ok).arg(imp.items.size()));
        if (imp.items.at(0).groupId == 0 ||
            imp.items.at(0).groupId != imp.items.at(1).groupId)
            return fail(QStringLiteral("DrawGroup 子项没有打上同一组号"));
        if (!imp.skipped.isEmpty())
            return fail(QStringLiteral("DrawGroup 展开仍有 skipped：%1")
                            .arg(imp.skipped.join(QStringLiteral("、"))));
        if (imp.items.at(0).kind != CanvasKind::Rect ||
            qAbs(imp.items.at(0).boxMm.left() - 10.0) > 1e-6 ||
            qAbs(imp.items.at(0).boxMm.width() - 20.0) > 1e-6 ||
            qAbs(imp.items.at(1).boxMm.top() - 20.0) > 1e-6)
            return fail(QStringLiteral("DrawGroup 子项坐标没有按绝对 px 换算"));
    }

    // 13) 多选：Ctrl 加选、框选、全选、相对选区对齐、等距分布、整组拖动、整组删除。
    {
        canvas.clearTexts();
        canvas.addText(QRectF(2.0, 2.0, 6.0, 4.0), QStringLiteral("A"));
        canvas.addText(QRectF(12.0, 2.0, 6.0, 4.0), QStringLiteral("B"));
        canvas.addText(QRectF(22.0, 8.0, 6.0, 4.0), QStringLiteral("C"));
        canvas.clearSelection();
        const double sc = canvas.scale();
        const QRectF pagePx = canvas.pageRect();
        const auto atMm = [&pagePx, sc](double xMm, double yMm) {
            return QPointF(pagePx.left() + xMm * sc, pagePx.top() + yMm * sc);
        };
        const auto click = [&canvas, atMm](double xMm, double yMm, Qt::KeyboardModifiers mods) {
            const QPointF p = atMm(xMm, yMm);
            QMouseEvent press(QEvent::MouseButtonPress, p, canvas.mapToGlobal(p),
                              Qt::LeftButton, Qt::LeftButton, mods);
            QMouseEvent release(QEvent::MouseButtonRelease, p, canvas.mapToGlobal(p),
                                Qt::LeftButton, Qt::NoButton, mods);
            QCoreApplication::sendEvent(&canvas, &press);
            QCoreApplication::sendEvent(&canvas, &release);
        };

        click(5.0, 4.0, Qt::NoModifier);
        if (canvas.selectionCount() != 1)
            return fail(QStringLiteral("单击没有选中 1 个：%1").arg(canvas.selectionCount()));
        click(15.0, 4.0, Qt::ControlModifier);
        click(25.0, 12.0, Qt::ControlModifier);
        if (canvas.selectionCount() != 3)
            return fail(QStringLiteral("Ctrl+点加选没凑够 3 个：%1").arg(canvas.selectionCount()));

        // 相对选区对齐：三者的左边都贴到最左那个。
        const double leftMost = canvas.items_.at(0).boxMm.left();
        canvas.alignSelected(Qt::AlignLeft);
        for (int i = 0; i < canvas.items_.size(); ++i) {
            if (qAbs(canvas.items_.at(i).boxMm.left() - leftMost) > 0.01)
                return fail(QStringLiteral("相对选区左对齐没对齐：第 %1 个 left=%2（应为 %3）")
                                .arg(i).arg(canvas.items_.at(i).boxMm.left()).arg(leftMost));
        }

        // 等距分布：先摆成不等距，分布后相邻间距要相等。
        canvas.items_[0].boxMm = QRectF(2.0, 2.0, 6.0, 4.0);
        canvas.items_[1].boxMm = QRectF(9.0, 2.0, 6.0, 4.0);
        canvas.items_[2].boxMm = QRectF(40.0, 2.0, 6.0, 4.0);
        canvas.setSelection(QVector<int>{0, 1, 2}, 1);
        if (!canvas.distributeSelection(true))
            return fail(QStringLiteral("横向分布失败"));
        const double gap1 = canvas.items_.at(1).boxMm.left() - canvas.items_.at(0).boxMm.right();
        const double gap2 = canvas.items_.at(2).boxMm.left() - canvas.items_.at(1).boxMm.right();
        if (qAbs(gap1 - gap2) > 0.05)
            return fail(QStringLiteral("分布后间距不等：%1 / %2").arg(gap1).arg(gap2));

        // 整组拖动：拖住其中一个，三个一起走同样的位移。
        canvas.items_[0].boxMm = QRectF(2.0, 2.0, 6.0, 4.0);
        canvas.items_[1].boxMm = QRectF(12.0, 2.0, 6.0, 4.0);
        canvas.items_[2].boxMm = QRectF(22.0, 2.0, 6.0, 4.0);
        canvas.setSelection(QVector<int>{0, 1, 2}, 0);
        const QVector<QRectF> before = {canvas.items_.at(0).boxMm, canvas.items_.at(1).boxMm,
                                        canvas.items_.at(2).boxMm};
        {
            const QPointF from = atMm(5.0, 4.0);
            const QPointF to = atMm(8.0, 6.0);
            QMouseEvent press(QEvent::MouseButtonPress, from, canvas.mapToGlobal(from),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent move(QEvent::MouseMove, to, canvas.mapToGlobal(to),
                             Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease, to, canvas.mapToGlobal(to),
                                Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(&canvas, &press);
            QCoreApplication::sendEvent(&canvas, &move);
            QCoreApplication::sendEvent(&canvas, &release);
        }
        for (int i = 0; i < before.size(); ++i) {
            const QPointF delta = canvas.items_.at(i).boxMm.topLeft() - before.at(i).topLeft();
            if (qAbs(delta.x() - 3.0) > 0.05 || qAbs(delta.y() - 2.0) > 0.05)
                return fail(QStringLiteral("整组拖动第 %1 个位移不对：%2,%3")
                                .arg(i).arg(delta.x(), 0, 'f', 2).arg(delta.y(), 0, 'f', 2));
        }

        // 全选 + 整组删除。
        canvas.selectAll();
        if (canvas.selectionCount() != 3)
            return fail(QStringLiteral("全选没选满：%1").arg(canvas.selectionCount()));
        if (!canvas.removeSelection() || !canvas.items_.isEmpty())
            return fail(QStringLiteral("整组删除没删干净：剩 %1 个").arg(canvas.items_.size()));

        // 橡皮筋框选：空白处按下拖过前两个。
        canvas.addText(QRectF(2.0, 2.0, 6.0, 4.0), QStringLiteral("A"));
        canvas.addText(QRectF(12.0, 2.0, 6.0, 4.0), QStringLiteral("B"));
        canvas.addText(QRectF(30.0, 20.0, 6.0, 4.0), QStringLiteral("C"));
        canvas.clearSelection();
        {
            const QPointF from = atMm(1.0, 1.0);
            const QPointF to = atMm(20.0, 8.0);
            QMouseEvent press(QEvent::MouseButtonPress, from, canvas.mapToGlobal(from),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent move(QEvent::MouseMove, to, canvas.mapToGlobal(to),
                             Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease, to, canvas.mapToGlobal(to),
                                Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(&canvas, &press);
            QCoreApplication::sendEvent(&canvas, &move);
            QCoreApplication::sendEvent(&canvas, &release);
        }
        if (canvas.selectionCount() != 2)
            return fail(QStringLiteral("框选没选中 2 个：%1").arg(canvas.selectionCount()));
        canvas.clearSelection();
        if (canvas.selectionCount() != 0)
            return fail(QStringLiteral("清空选择失败"));

        // 12g) 符号对象：路径等比放进框，而且真的画出了墨迹
        //（「框算对了但一个像素没画」这类错，光看几何断言查不出来）。
        canvas.clearTexts();
        SymbolPath triangle;
        triangle.category = QStringLiteral("自检");
        triangle.name = QStringLiteral("直角三角形");
        triangle.points = {QPointF(0, 0), QPointF(100, 0), QPointF(0, 100)};
        triangle.types = {0, 1, 0x81};
        canvas.addSymbol(QRectF(4.0, 4.0, 12.0, 12.0), triangle);
        if (canvas.items_.size() != 1 || canvas.items_.first().kind != CanvasKind::Symbol)
            return fail(QStringLiteral("addSymbol 没有生成符号对象"));
        {
            const QRectF b = canvas.items_.first().boxMm;
            if (qAbs(b.width() - b.height()) > 0.01)
                return fail(QStringLiteral("符号框没有按路径比例收：%1×%2").arg(b.width()).arg(b.height()));
        }
        {
            const QImage shot = canvas.grab().toImage();
            const double dpr = shot.devicePixelRatio();
            const QRectF r = canvas.itemRectPx(0);
            int ink = 0;
            for (int y = qMax(0, int(r.top() * dpr)); y < qMin(shot.height(), int(r.bottom() * dpr)); ++y)
                for (int x = qMax(0, int(r.left() * dpr)); x < qMin(shot.width(), int(r.right() * dpr)); ++x)
                    if (qGray(shot.pixel(x, y)) < 100)
                        ++ink;
            if (ink < 20)
                return fail(QStringLiteral("符号画出来是空的（框内只有 %1 个黑像素）").arg(ink));
        }

        // 12h) 装饰框：沿四边铺花边（不是中间一张图），墨迹要落在四边带里。
        canvas.clearTexts();
        SymbolPath tile;
        tile.category = QStringLiteral("自检");
        tile.name = QStringLiteral("小方块");
        tile.points = {QPointF(0, 0), QPointF(10, 0), QPointF(10, 10), QPointF(0, 10)};
        tile.types = {0, 1, 1, 0x81};
        canvas.addFrame(canvas.printableRectMm(), symbolFrameMotif(tile));
        if (canvas.items_.size() != 1 || canvas.items_.first().kind != CanvasKind::Frame)
            return fail(QStringLiteral("addFrame 没有生成装饰框对象"));
        {
            const QImage shot = canvas.grab().toImage();
            const double dpr = shot.devicePixelRatio();
            const QRectF r = canvas.itemRectPx(0);
            const double bandX = r.width() * 0.25;
            const double bandY = r.height() * 0.25;
            int ink = 0;
            int inBand = 0;
            for (int y = qMax(0, int(r.top() * dpr)); y < qMin(shot.height(), int(r.bottom() * dpr)); ++y) {
                for (int x = qMax(0, int(r.left() * dpr)); x < qMin(shot.width(), int(r.right() * dpr)); ++x) {
                    if (qGray(shot.pixel(x, y)) >= 100)
                        continue;
                    ++ink;
                    const double fx = (x / dpr - r.left()) / qMax(1.0, r.width());
                    const double fy = (y / dpr - r.top()) / qMax(1.0, r.height());
                    if (fx < 0.25 || fx > 0.75 || fy < 0.25 || fy > 0.75)
                        ++inBand;
                }
            }
            if (ink < 50)
                return fail(QStringLiteral("装饰框画出来是空的（%1 个黑像素）").arg(ink));
            if (inBand < ink * 0.5)
                return fail(QStringLiteral("装饰框没有铺在四边：墨迹 %1，四边带内只有 %2")
                                .arg(ink).arg(inBand));
        }
    }

    // 15) Excel 自动分配：只有文本/条码吃列，外层矩形/装饰框不许抢。
    {
        LabelCanvas sheet;
        sheet.resize(1000, 700);
        sheet.setPaper(QStringLiteral("自检"), 50.0, 30.0);
        CanvasItem frameItem;                       // 外框：顶边 2mm，排在最上面
        frameItem.kind = CanvasKind::Rect;
        frameItem.boxMm = QRectF(2.0, 2.0, 45.0, 26.0);
        CanvasItem nameItem;                        // 名称：顶边 4mm
        nameItem.boxMm = QRectF(3.5, 4.0, 40.0, 8.0);
        nameItem.text = QStringLiteral("占位");
        CanvasItem ipItem;                          // IP：顶边 15mm、左边 3.5mm
        ipItem.boxMm = QRectF(3.5, 15.0, 30.0, 6.0);
        ipItem.text = QStringLiteral("占位");
        CanvasItem seqItem;                         // 序号：顶边同 15mm、左边 38mm
        seqItem.boxMm = QRectF(38.0, 15.0, 8.0, 6.0);
        seqItem.text = QStringLiteral("占位");
        sheet.setItems({frameItem, nameItem, ipItem, seqItem});
        const int bound = sheet.autoBindExcelColumns(
            QStringList{QStringLiteral("设备名"), QStringLiteral("IP"), QStringLiteral("序号")},
            QStringList{QStringLiteral("SW-CORE-01"), QStringLiteral("10.20.30.41"), QStringLiteral("1")});
        if (bound != 3)
            return fail(QStringLiteral("Excel 自动分配应绑 3 个文本，实际 %1").arg(bound));
        const QVector<CanvasItem> &got = sheet.texts();
        if (!got.at(0).dataColumn.isEmpty() || !got.at(0).text.isEmpty())
            return fail(QStringLiteral("外框不该吃列：%1 / %2")
                            .arg(got.at(0).dataColumn, got.at(0).text));
        if (got.at(1).text != QStringLiteral("SW-CORE-01") ||
            got.at(2).text != QStringLiteral("10.20.30.41") ||
            got.at(3).text != QStringLiteral("1"))
            return fail(QStringLiteral("Excel 自动分配配错了：%1 / %2 / %3")
                            .arg(got.at(1).text, got.at(2).text, got.at(3).text));
    }

    // A2 折行：窄框长文本先折行再均分字高；宽框同文本不折行、字高回到标称值。
    {
        LabelCanvas sheet;
        sheet.setPaper(QStringLiteral("自检"), 50.0, 30.0);
        const QRectF narrow(2.0, 2.0, 14.0, 9.0);
        const QString longText = QStringLiteral("硕方标签打印原型文本折行测试用例");
        const double narrowH = LabelCanvas::fittedTextHeightMm(narrow, longText);
        const QStringList narrowLines =
            LabelCanvas::displayLinesFor(narrow, longText);
        const double nominalH = LabelCanvas::textHeightMmFor(narrow, longText);
        if (narrowLines.size() < 2)
            return fail(QStringLiteral("窄框应折成 ≥2 行，实际 %1").arg(narrowLines.size()));
        if (narrowH >= nominalH || narrowH < 0.3)
            return fail(QStringLiteral("折行后字高应变小：%1 → %2")
                            .arg(nominalH, 0, 'f', 3).arg(narrowH, 0, 'f', 3));
        // 渲染安全：字高 ≤（框高 ÷ 显示行数）× 0.7——行与行不打架。
        // （折行数在临界点振荡时字高取安全的小值，所以只断言上界不断言相等。）
        const double slotMm = narrow.height() / narrowLines.size();
        if (narrowH > slotMm * kTextHeightRatio + 1e-6)
            return fail(QStringLiteral("折行字高超出槽高×0.7：%1 > %2")
                            .arg(narrowH, 0, 'f', 3).arg(slotMm * kTextHeightRatio, 0, 'f', 3));
        // 折行不丢字：拼回显示行应等于原文（空行除外，此用例没有）。
        if (narrowLines.join(QString()) != longText)
            return fail(QStringLiteral("折行拼回应等于原文：%1").arg(narrowLines.join(QString())));
        // 宽框装得下：显示行就是显式行本身，字高 = 标称值（与旧口径一致）。
        const QRectF wide(2.0, 2.0, 120.0, 6.0);
        if (LabelCanvas::displayLinesFor(wide, longText).size() != 1)
            return fail(QStringLiteral("宽框不应折行"));
        if (qAbs(LabelCanvas::fittedTextHeightMm(wide, longText) -
                 LabelCanvas::textHeightMmFor(wide, longText)) > 1e-9)
            return fail(QStringLiteral("宽框字高应回到标称值"));
    }

    // B3 日期时间：渲染文本走格式串 + 偏移；live/固定两态；写回入撤销栈。
    {
        LabelCanvas sheet;
        sheet.setPaper(QStringLiteral("自检"), 50.0, 30.0);
        DateTimeValue value;
        value.live = false;
        value.dateFormat = QStringLiteral("yyyy年MM月dd日");
        value.timeFormat = QStringLiteral("HH:mm:ss");
        value.date = QDate(2026, 11, 19);
        value.time = QTime(17, 7, 19);
        value.offsetMinutes = 90;
        const int idx = sheet.addDateTime(QRectF(2.0, 2.0, 38.0, 6.0), value);
        if (idx < 0 || sheet.items_.at(idx).kind != CanvasKind::DateTime)
            return fail(QStringLiteral("日期时间对象未建出来"));
        CanvasItem probe = sheet.items_.at(idx);
        const QString text = LabelCanvas::formatDateTimeText(
            probe, QDateTime(QDate(2026, 1, 1), QTime(0, 0, 0)));
        if (text != QStringLiteral("2026年11月19日 18:37:19"))
            return fail(QStringLiteral("固定时间 + 90 分偏移应 = 18:37:19，实际 %1").arg(text));
        probe.dateTimeLive = true;
        const QString liveText = LabelCanvas::formatDateTimeText(
            probe, QDateTime(QDate(2026, 1, 1), QTime(0, 0, 0)));
        // 实时：取传入时刻 + 偏移（00:00 + 90 分 = 01:30:00），日期按格式串补零。
        if (liveText != QStringLiteral("2026年01月01日 01:30:00"))
            return fail(QStringLiteral("实时时间应取传入时刻+偏移：%1").arg(liveText));
        DateTimeValue next;
        next.live = true;
        next.offsetMinutes = 0;
        if (!sheet.updateDateTime(idx, next))
            return fail(QStringLiteral("updateDateTime 应成功"));
        if (!sheet.items_.at(idx).dateTimeLive)
            return fail(QStringLiteral("写回后应切换到实时"));
        if (!sheet.canUndo())
            return fail(QStringLiteral("日期时间写回应入撤销栈"));
        sheet.undo();
        if (sheet.items_.at(idx).dateTimeLive || sheet.items_.at(idx).offsetMinutes != 90)
            return fail(QStringLiteral("撤销后应回到固定 + 90 分"));
    }

    // §10.40 序号：计数公式、SNText 各样式格式化、Length==1 提示行、
    // 命中 Values 原样返回、写回入撤销栈、标识不入夹取。
    {
        SerialValue v;
        v.start = QStringLiteral("0");
        v.end = QStringLiteral("999");
        if (LabelCanvas::serialNumberCount(v) != 1000)
            return fail(QStringLiteral("数字(0-999) 计数应为 1000"));
        if (LabelCanvas::serialNumberText(v, 0) != QStringLiteral("0\n数据仅供参数，若仍有白条需手动调节参数"))
            return fail(QStringLiteral("单字符结果应追加白条提示行"));
        if (LabelCanvas::serialNumberText(v, 999) != QStringLiteral("999"))
            return fail(QStringLiteral("SNText(999) 应为 999"));
        if (LabelCanvas::serialNumberText(v, 1234) != QStringLiteral("999"))
            return fail(QStringLiteral("SNIndex 越界应夹到 count-1"));
        v.prefix = QStringLiteral("P-");
        v.suffix = QStringLiteral("-S");
        if (LabelCanvas::serialNumberText(v, 3) != QStringLiteral("P-3-S"))
            return fail(QStringLiteral("前后缀拼接不符"));
        v.prefix.clear();
        v.suffix.clear();
        v.interval = 2.0;
        v.end = QStringLiteral("10");
        if (LabelCanvas::serialNumberCount(v) != 6)
            return fail(QStringLiteral("间隔 2 计数应为 6（|10-0|/2+1）"));
        // "6" 是单字符结果 → 与 L3066 的 "0" 同口径，末尾带白条提示行（IL 802）。
        if (LabelCanvas::serialNumberText(v, 3) !=
            QStringLiteral("6\n数据仅供参数，若仍有白条需手动调节参数"))
            return fail(QStringLiteral("值计算应使用原始 Interval（0+3×2），单字符带提示行"));
        v.interval = 0.0;
        v.end = QStringLiteral("4");
        if (LabelCanvas::serialNumberCount(v) != 5)
            return fail(QStringLiteral("间隔 0 计数应按 GetSafeStep=1 算（应为 5）"));
        if (LabelCanvas::serialNumberText(v, 2) != QStringLiteral("0\n数据仅供参数，若仍有白条需手动调节参数"))
            return fail(QStringLiteral("值计算不用 GetSafeStep（0+2×0=0）"));
        v.interval = 1.0;
        v.end = QStringLiteral("999");
        v.style = 2;
        if (LabelCanvas::serialNumberText(v, 7) != QStringLiteral("007"))
            return fail(QStringLiteral("样式 2 应补足 3 位"));
        v.style = 5;
        if (LabelCanvas::serialNumberText(v, 7) != QStringLiteral("07"))
            return fail(QStringLiteral("样式 5 应补足 2 位"));
        v.style = 11;
        if (LabelCanvas::serialNumberText(v, 7) != QStringLiteral("0007"))
            return fail(QStringLiteral("样式 11 应补足 4 位（IL 438 ToString「0000」）"));
        v.style = 3;
        v.start = QStringLiteral("A");
        v.end = QStringLiteral("Z");
        if (LabelCanvas::serialNumberCount(v) != 26)
            return fail(QStringLiteral("大写字母计数应为 26"));
        // "C" 是单字符结果 → 与上面 "0"/"6" 同口径，末尾带白条提示行（IL 802）。
        if (LabelCanvas::serialNumberText(v, 2) !=
            QStringLiteral("C\n数据仅供参数，若仍有白条需手动调节参数"))
            return fail(QStringLiteral("字母样式应按码点推进，单字符带提示行"));
        v.style = 6;
        v.start = QStringLiteral("0");
        v.end = QStringLiteral("077");
        if (LabelCanvas::serialNumberCount(v) != 64)
            return fail(QStringLiteral("八进制(000-077) 计数应为 64"));
        if (LabelCanvas::serialNumberText(v, 8) != QStringLiteral("010"))
            return fail(QStringLiteral("样式 6 应为八进制补足 3 位"));
        v.style = 8;
        if (LabelCanvas::serialNumberText(v, 8) != QStringLiteral("10"))
            return fail(QStringLiteral("样式 8 应为八进制补足 2 位"));
        v.style = 7;
        v.start = QStringLiteral("0x00");
        v.end = QStringLiteral("0xFF");
        if (LabelCanvas::serialNumberCount(v) != 256)
            return fail(QStringLiteral("十六进制(0x00-0xFF) 计数应为 256"));
        if (LabelCanvas::serialNumberText(v, 255) != QStringLiteral("0XFF"))
            return fail(QStringLiteral("样式 7 应为 0X + 大写十六进制 2 位"));
        if (LabelCanvas::serialNumberText(v, 9) != QStringLiteral("0X09"))
            return fail(QStringLiteral("样式 7 应补足 2 位"));
        v.style = 9;
        if (LabelCanvas::serialNumberText(v, 255) != QStringLiteral("FF"))
            return fail(QStringLiteral("样式 9 应为大写十六进制 2 位"));
        v.style = 0;
        v.values = QVector<QString>{QStringLiteral("甲"), QStringLiteral("乙")};
        if (LabelCanvas::serialNumberCount(v) != 2)
            return fail(QStringLiteral("多行文字计数应为 Values.Count"));
        v.prefix = QStringLiteral("P-");
        if (LabelCanvas::serialNumberText(v, 1) != QStringLiteral("乙"))
            return fail(QStringLiteral("命中 Values 应原样返回（不拼前后缀）"));
        // 越界：原版 IL 8-50 先把 SNIndex 夹进 [0, count-1]，IL 86 才查
        // Values.Count > i → 非空 Values 永不回落：index=5 夹成 1 → 仍命中 "乙"。
        if (LabelCanvas::serialNumberText(v, 5) != QStringLiteral("乙"))
            return fail(QStringLiteral("Values 越界应夹回末元素（原版夹取在先）"));
        // 回落到 StartValue 只在 Values 空时发生（IL 67-92：null / Count<=i）；
        // start 仍是 hex 用例的 "0x00"、prefix 仍是 "P-" → "P-0x00"。
        v.values.clear();
        if (LabelCanvas::serialNumberText(v, 5) != QStringLiteral("P-0x00"))
            return fail(QStringLiteral("Values 空应落到 StartValue 走拼接"));

        LabelCanvas sheet;
        sheet.setPaper(QStringLiteral("自检"), 50.0, 30.0);
        SerialValue insert;
        const int idx = sheet.addSerial(QRectF(2.0, 2.0, 44.0, 24.0), insert);
        if (idx < 0 || sheet.items_.at(idx).kind != CanvasKind::Serial)
            return fail(QStringLiteral("序号对象未建出来"));
        if (sheet.items_.at(idx).snStyle != 1 || sheet.items_.at(idx).snInterval != 1.0
                || sheet.items_.at(idx).snIndex != 0)
            return fail(QStringLiteral("序号默认值应与 DrawSerialNumber .ctor 一致"));
        insert.style = 3;
        insert.start = QStringLiteral("A");
        insert.end = QStringLiteral("Z");
        if (!sheet.updateSerial(idx, insert))
            return fail(QStringLiteral("updateSerial 应成功"));
        if (sheet.items_.at(idx).snStart != QStringLiteral("A"))
            return fail(QStringLiteral("序号写回应全字段生效"));
        if (!sheet.canUndo())
            return fail(QStringLiteral("序号写回应入撤销栈"));
        sheet.undo();
        if (sheet.items_.at(idx).snStyle != 1)
            return fail(QStringLiteral("撤销后应回到默认样式"));
        sheet.setSerialRowOffset(2);
        if (sheet.serialRowOffset() != 2)
            return fail(QStringLiteral("serialRowOffset 应可设置"));
        sheet.setSerialRowOffset(0);

        // 标识：路径合法即可入栈；原版 InsertObject 不做可打印区夹取。
        SymbolPath triangle;
        triangle.category = QStringLiteral("自检");
        triangle.name = QStringLiteral("三角");
        triangle.points = QVector<QPointF>{QPointF(0, 0), QPointF(100, 0), QPointF(0, 100)};
        triangle.types = QVector<int>{0, 1, 0x80};
        const QRectF markBox(45.0, 25.0, 20.0, 10.0); // 超出可打印区也原样落框
        const int markIdx = sheet.addMark(markBox, triangle, true);
        if (markIdx < 0 || sheet.items_.at(markIdx).kind != CanvasKind::Mark)
            return fail(QStringLiteral("标识对象未建出来"));
        if (!sheet.items_.at(markIdx).markHollow
                || sheet.items_.at(markIdx).boxMm != markBox)
            return fail(QStringLiteral("标识应保留空心标志与原框（不夹取）"));
        if (sheet.addMark(markBox, SymbolPath(), false) != -1)
            return fail(QStringLiteral("非法路径的标识应被拒绝"));
    }

    if (detail)
        *detail = QStringLiteral("双击建空框、打字、回车提交、拖角放大、拖动、Delete、"
                                 "Esc 取消、撤销/重做、复制粘贴、对齐、"
                                 "线条/矩形/表格/文字方向/镜像、多选、Excel 自动分配、"
                                 "文本折行、日期时间、序号、标识 全部通过");
    return true;
}

void LabelCanvas::beginEdit(int index, int row, int col)
{
    if (index < 0 || index >= items_.size())
        return;
    const bool cell = items_.at(index).kind == CanvasKind::Table && row >= 0 && col >= 0;
    if (items_.at(index).kind != CanvasKind::Text && !cell)
        return; // 条码/图片/线条/矩形没有内联编辑
    commitEdit();
    if (index >= items_.size())
        return;
    editing_ = index;
    editingRow_ = cell ? row : -1;
    editingCol_ = cell ? col : -1;
    selected_ = index;
    selection_ = QVector<int>{index};
    // 记下进入编辑时的状态：Esc 要能退回这里，提交时也好判断有没有真的改过。
    preEditSnapshot_ = items_;
    editOriginalText_ = cell ? items_.at(index).cellText(row, col) : items_.at(index).text;
    editWasNew_ = false;

    if (!editor_) {
        // 用 QTextEdit 而不是 QLineEdit：要装得下 Alt+Enter 换出来的多行。
        // 透明无框、不换行、不要滚动条，看上去和画布上的字一样。
        editor_ = new QTextEdit(this);
        editor_->setFrameShape(QFrame::NoFrame);
        editor_->setStyleSheet(QStringLiteral(
            "QTextEdit{background:transparent;border:none;padding:0;margin:0;}"));
        editor_->setAcceptRichText(false);
        editor_->setLineWrapMode(QTextEdit::NoWrap);
        editor_->setWordWrapMode(QTextOption::NoWrap);
        editor_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        editor_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        editor_->setContentsMargins(0, 0, 0, 0);
        editor_->document()->setDocumentMargin(0);
        // 空框时显示的灰字提示（只显示，不进文本；原版空页面上那句「输入文本」）。
        editor_->setPlaceholderText(placeholder_);
        QPalette pal = editor_->palette();
        pal.setColor(QPalette::PlaceholderText, QColor(0x68, 0x68, 0x68));
        editor_->setPalette(pal);
        editor_->setAttribute(Qt::WA_MacShowFocusRect, false);
        editor_->installEventFilter(this);
        // 边打字边改框：文本变了就按内容收紧/放宽框宽，行数变了就把框高等比加/减一行
        // （每行字号不变），编辑框跟着挪、字号跟着换（字被夹到页宽时会变小）。
        connect(editor_, &QTextEdit::textChanged, this, [this] {
            if (editing_ < 0 || editing_ >= items_.size())
                return;
            const QString text = editor_->toPlainText();
            if (editingRow_ >= 0 && editingCol_ >= 0) {
                // 表格单元：就地写回单元文本，不动框的大小。
                CanvasItem &item = items_[editing_];
                const int i = editingRow_ * item.cols + editingCol_;
                if (i >= 0 && i < item.cells.size())
                    item.cells[i] = text;
                update();
                return;
            }
            const int before = lineCount(items_.at(editing_).text);
            items_[editing_].text = text;
            fitTextWidth(editing_, before);
            editor_->setFont(fontForItem(editing_));
            editor_->setGeometry(itemRectPx(editing_).toRect());
            update();
        });
    }
    // 外面写进来的文本（不是编辑器里敲的）不能反过来再触发一次 textChanged。
    const bool blocked = editor_->blockSignals(true);
    editor_->setPlainText(editOriginalText_);
    editor_->blockSignals(blocked);
    if (cell) {
        // 单元编辑：编辑框就贴在那个单元上，字号 = 行高 × 0.5（与 paintTable 同源）。
        // §10.42：锚格（合并区）时贴区矩形、字号按区盒算（原版区文本住锚格）。
        editor_->setPlaceholderText(QString());
        QRectF cellMm = tableCellRectMm(index, row, col);
        QFont cellFont = fontForTableCell(index, row, col);
        for (const CanvasItem::TableMerge &merge : items_.at(index).merges) {
            if (merge.span.topLeft() == QPoint(col, row)) {
                cellMm = tableRegionRectMm(index, merge.span);
                cellFont = fontForTableCellBox(index, cellMm,
                                               items_.at(index).cellText(row, col));
                break;
            }
        }
        editor_->setFont(cellFont);
        const QRectF page = pageRect();
        const double s = scale();
        editor_->setGeometry(QRectF(page.left() + cellMm.left() * s, page.top() + cellMm.top() * s,
                                    cellMm.width() * s, cellMm.height() * s)
                                 .toRect());
    } else {
        editor_->setPlaceholderText(placeholder_);
        editor_->setFont(fontForItem(index));
        editor_->setGeometry(itemRectPx(index).toRect());
    }
    editor_->show();
    editor_->setFocus(Qt::OtherFocusReason);
    editor_->moveCursor(QTextCursor::End);
    update();
}

void LabelCanvas::commitEdit()
{
    if (editing_ < 0)
        return;
    const int index = editing_;
    const int cellRow = editingRow_;
    const int cellCol = editingCol_;
    const bool wasNew = editWasNew_;
    const QString original = editOriginalText_;
    editing_ = -1;
    editingRow_ = -1;
    editingCol_ = -1;
    editWasNew_ = false;
    if (editor_) {
        editor_->hide();
        editor_->clearFocus();
    }
    // 表格单元：打字时已经就地写回（见 textChanged），这里只记撤销。
    if (index < items_.size() && cellRow >= 0 && cellCol >= 0 &&
        items_.at(index).kind == CanvasKind::Table) {
        if (items_.at(index).cellText(cellRow, cellCol) != original)
            pushUndoSnapshot(preEditSnapshot_);
        emit selectionChanged();
        update();
        return;
    }
    bool removed = false;
    if (index < items_.size() && items_.at(index).text.trimmed().isEmpty()) {
        items_.remove(index);
        selected_ = -1;
        selection_.clear();
        removed = true;
    }
    // 提交后按内容收紧文本框（原版文本框跟着字长，不保留建框时的 20 mm 空宽）。
    bool boxChanged = false;
    if (!removed && index < items_.size()) {
        const QRectF before = items_.at(index).boxMm;
        fitTextWidth(index);
        boxChanged = items_.at(index).boxMm != before;
    }
    // 只有内容（或这次收紧）真的变了才记一步撤销：新建空框被丢弃、原样提交都不算改动。
    if (!removed && index < items_.size() &&
        (wasNew || items_.at(index).text != original || boxChanged))
        pushUndoSnapshot(preEditSnapshot_);
    emit selectionChanged();
    update();
}

// Esc：放弃这次输入。新建的空框直接删掉（等价于没建过），已有文本框恢复原文。
void LabelCanvas::cancelEdit()
{
    if (editing_ < 0)
        return;
    const int index = editing_;
    const int cellRow = editingRow_;
    const int cellCol = editingCol_;
    const bool wasNew = editWasNew_;
    const QString original = editOriginalText_;
    editing_ = -1;
    editingRow_ = -1;
    editingCol_ = -1;
    editWasNew_ = false;
    if (editor_) {
        editor_->hide();
        editor_->clearFocus();
    }
    if (index < items_.size()) {
        if (cellRow >= 0 && cellCol >= 0 && items_.at(index).kind == CanvasKind::Table) {
            // 表格单元：退回进入编辑前的单元文本（表格对象本身不动）。
            const int i = cellRow * items_.at(index).cols + cellCol;
            if (i >= 0 && i < items_.at(index).cells.size())
                items_[index].cells[i] = original;
            selected_ = index;
            selection_ = QVector<int>{index};
        } else if (wasNew) {
            items_.remove(index);
            selected_ = -1;
            selection_.clear();
        } else {
            items_[index].text = original;
            selected_ = index;
            selection_ = QVector<int>{index};
        }
    }
    emit selectionChanged();
    update();
}

void LabelCanvas::paintRulers(QPainter &p, const QRectF &page, double scale)
{
    // 截图中刻度与数字是纯黑（边框线仍是 #686868）。
    const QColor ink(0, 0, 0);
    QFont f = uiFont(kRulerTextPixelSize);
    p.setFont(f);
    p.setPen(Qt::NoPen);
    p.setBrush(ink);

    // 横向标尺：刻度贴底边，10 mm 处标 0,1,2…（cm），数字在刻度右侧 2 px。
    for (int mm = 0;; ++mm) {
        const double x = page.left() + mm * scale;
        if (x > width() - 1)
            break;
        if (x < kRulerV)
            continue;
        const int len = mm % 10 == 0 ? kTickMajor : (mm % 5 == 0 ? kTickMid : kTickMinor);
        p.drawRect(QRectF(x, kRulerH - len, 1, len));
        if (mm % 10 == 0) {
            p.setPen(QPen(ink));
            p.drawText(QRectF(x + 2, 3, 34, 12), Qt::AlignLeft | Qt::AlignVCenter,
                       QString::number(mm / 10));
            p.setPen(Qt::NoPen);
        }
    }

    // 竖向标尺：刻度贴右边，数字在刻度下方 2 px、旋转 90°。
    for (int mm = 0;; ++mm) {
        const double y = page.top() + mm * scale;
        if (y > height() - 1)
            break;
        if (y < kRulerH)
            continue;
        const int len = mm % 10 == 0 ? kTickMajor : (mm % 5 == 0 ? kTickMid : kTickMinor);
        p.drawRect(QRectF(kRulerV - len, y, len, 1));
        if (mm % 10 == 0) {
            p.save();
            p.translate(kRulerV - kTickMajor + 5, y + 2);
            p.rotate(-90);
            p.setPen(QPen(ink));
            p.drawText(QRectF(0, -6, 34, 12), Qt::AlignLeft | Qt::AlignVCenter,
                       QString::number(mm / 10));
            p.restore();
            p.setPen(Qt::NoPen);
        }
    }
}

void LabelCanvas::paintPage(QPainter &p, const QRectF &page)
{
    const double s = page.width() / qMax(0.1, widthMm_);
    const double radiusMm = cornerRadiusMm_ >= 0.0
                                ? cornerRadiusMm_
                                : (paperHasImage_ ? kCornerRadiusMm : 0.0);
    const double radius = radiusMm * s;

    // 不浪费版线缆标签：主体满高、右上角缺一块、尾巴带横挂在主体右侧。
    // 轮廓取自原版画布截图的 1 px 黑边（8 px/mm 实测坐标），不描 #686868。
    const bool noWaste = outline_ == PaperOutline::NoWasteCable;
    double bodyMm = 0.0;
    double notchMm = 0.0;
    double bandMm = 0.0;
    double bodyX = page.left();
    double notchY = page.top();
    if (noWaste) {
        bodyMm = outlineBodyMm_ > 0.0 ? qMin(outlineBodyMm_, widthMm_) : widthMm_;
        notchMm = outlineNotchMm_ >= 0.0 ? outlineNotchMm_ : heightMm_ * 0.12;
        bandMm = outlineBandMm_ > 0.0 ? outlineBandMm_ : heightMm_ * 0.24;
        bodyX = page.left() + bodyMm * s;
        notchY = page.top() + notchMm * s;
    }

    p.setPen(Qt::NoPen);
    p.setBrush(paperColor_);
    if (noWaste) {
        QPainterPath path;
        path.moveTo(page.left(), page.top());
        path.lineTo(bodyX, page.top());
        path.lineTo(bodyX, notchY);
        path.lineTo(page.right(), notchY);
        path.lineTo(page.right(), page.bottom());
        path.lineTo(page.left(), page.bottom());
        path.closeSubpath();
        p.drawPath(path);

        // 轮廓与尾巴带下沿：原版是 1 px 纯黑硬边，关抗锯齿并对齐半像素。
        // 原版还从尾巴带下沿起，在主体右缘补一条竖线直到页底，
        // 于是尾巴带以下是「另一块」独立的白区（截图里可见两块叠放的纸面）。
        p.save();
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::black, 1.0));
        p.drawPath(path);
        const double bandY = std::floor(notchY + bandMm * s) + 0.5;
        p.drawLine(QPointF(std::floor(bodyX) + 0.5, bandY),
                   QPointF(std::floor(page.right()) + 0.5, bandY));
        p.drawLine(QPointF(std::floor(bodyX) + 0.5, bandY),
                   QPointF(std::floor(bodyX) + 0.5, std::floor(page.bottom()) + 0.5));
        p.restore();
    } else if (radius > 0.5) {
        QPainterPath path;
        path.addRoundedRect(page, radius, radius);
        p.drawPath(path);
    } else {
        p.drawRect(page);
    }

    // 边框：证据里无 backgroundImg 的分支用 "#686868" 描边；
    // 有背景图时纸面外缘不画硬边（截图里也看不到边框线）。
    if (drawBorder_ && !noWaste) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0x68, 0x68, 0x68), 1));
        p.drawRect(page);
    }

    // 折线：02F/03F 的旗形页面在竖直中线处有一条虚线折线，横贯整页宽。
    // 不浪费版的折线只在主体范围内（原版截图里到主体右缘就结束）。
    // 截图里占位文字压在折线之上，所以先画折线再画文字。
    if (foldAtMm_ >= 0.0) {
        const double z = s / kPxPerMm; // 1.0 = 100%
        QPen dash(Qt::black, 1.0);
        // 自定义虚线的长度以笔宽为单位；笔宽 1 px，故直接用像素数。
        dash.setDashPattern({kFoldDashPx * z, kFoldGapPx * z});
        // 相位：截图首段划前空 3.5 px，Qt 实测落点比计算晚约 1.5 px，
        // 故按 kFoldPhasePx = 2.0 反推 dashOffset，缩放后相位一致。
        dash.setDashOffset((kFoldDashPx + kFoldGapPx - kFoldPhasePx) * z);
        dash.setCapStyle(Qt::FlatCap);
        p.save();
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(dash);
        const double fy = std::floor(page.top() + foldAtMm_ * s) + 0.5;
        const double x0 = std::floor(page.left()) + 0.5;
        const double x1 = noWaste ? std::floor(bodyX) + 0.5 : x0 + page.width();
        p.drawLine(QPointF(x0, fy), QPointF(x1, fy));
        p.restore();
    }

    if (items_.isEmpty() && editing_ < 0) {
        QFont f = uiFont(15);
        p.setFont(f);
        p.setPen(QColor(0x68, 0x68, 0x68));
        // 截图里占位文字比页面几何中心高 2 px。
        p.drawText(page.translated(0, -2), Qt::AlignCenter, placeholder_);
    }
}

void LabelCanvas::paintPrintableFrame(QPainter &p, const QRectF &page)
{
    // 截图实测：可打印区在纸面内侧 8 px（8 px/mm 下 1 mm），
    // 线宽 2 px、颜色 #818181、6 px 实 / 2 px 虚，四角为直角。
    // 这条虚线就是可打印区：对齐、粘贴、拖动夹取都用同一个矩形（printableRectMm）。
    const double s = page.width() / qMax(0.1, widthMm_);
    const QRectF area = printableRectMm();
    const QRectF frame(page.left() + area.left() * s, page.top() + area.top() * s,
                       area.width() * s, area.height() * s);
    QPen dash(QColor(0x81, 0x81, 0x81), 2.0, Qt::CustomDashLine);
    dash.setDashPattern({3.0, 1.0});
    dash.setCapStyle(Qt::FlatCap);
    p.setPen(dash);
    p.setBrush(Qt::NoBrush);
    p.drawRect(frame);
}

void LabelCanvas::paintCenterGuides(QPainter &p, const QRectF &page)
{
    if (!guideX_ && !guideY_)
        return;
    // 原版截图：拖动到页面中心时出现红色虚线，横贯纸面；中心与可打印区中心重合。
    const QRectF area = printableRectMm();
    const double s = page.width() / qMax(0.1, widthMm_);
    const QPointF c(page.left() + area.center().x() * s,
                    page.top() + area.center().y() * s);
    QPen pen(QColor(0xFF, 0x00, 0x00), 1.0, Qt::CustomDashLine);
    pen.setDashPattern({4.0, 3.0});
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(pen);
    if (guideX_)
        p.drawLine(QPointF(c.x(), page.top()), QPointF(c.x(), page.bottom()));
    if (guideY_)
        p.drawLine(QPointF(page.left(), c.y()), QPointF(page.right(), c.y()));
    p.restore();
}

// 定位辅助线（tsmInsertGuideLine）：横贯纸面的蓝虚线。颜色/线型未取证
//（原版辅助线样式无截图），用常见的定位线蓝与 1 px 虚线，属自定外观。
void LabelCanvas::paintGuides(QPainter &p, const QRectF &page)
{
    if (guides_.isEmpty())
        return;
    const double s = page.width() / qMax(0.1, widthMm_);
    QPen pen(QColor(0x00, 0x78, 0xD7), 1.0, Qt::CustomDashLine);
    pen.setDashPattern({4.0, 3.0});
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(pen);
    for (const Guide &g : guides_) {
        if (g.vertical) {
            const double x = page.left() + g.posMm * s;
            p.drawLine(QPointF(x, page.top()), QPointF(x, page.bottom()));
        } else {
            const double y = page.top() + g.posMm * s;
            p.drawLine(QPointF(page.left(), y), QPointF(page.right(), y));
        }
    }
    p.restore();
}

// 点击一次加一条：竖/横交替，落在可打印区中心（= 原版 tsmInsertGuideLine
// 的入口语义；「交替」与「中心」为本工程按入口名的合理化，原版细节未取证）。
void LabelCanvas::addGuide()
{
    const QRectF area = printableRectMm();
    Guide guide;
    guide.vertical = nextGuideVertical_;
    guide.posMm = guide.vertical ? area.center().x() : area.center().y();
    nextGuideVertical_ = !nextGuideVertical_;
    guides_.push_back(guide);
    update();
}

// 命中辅助线（±4 px，且只在纸面范围内算数），返回索引或 -1。
int LabelCanvas::guideAt(const QPointF &pos) const
{
    if (guides_.isEmpty())
        return -1;
    const QRectF page = pageRect();
    const double s = page.width() / qMax(0.1, widthMm_);
    for (int i = 0; i < guides_.size(); ++i) {
        const Guide &g = guides_.at(i);
        const double px = g.vertical ? page.left() + g.posMm * s : page.top() + g.posMm * s;
        const double d = g.vertical ? qAbs(pos.x() - px) : qAbs(pos.y() - px);
        if (d > 4.0)
            continue;
        if (g.vertical && pos.y() >= page.top() && pos.y() <= page.bottom())
            return i;
        if (!g.vertical && pos.x() >= page.left() && pos.x() <= page.right())
            return i;
    }
    return -1;
}

void LabelCanvas::paintDimension(QPainter &p, const QRectF &page, double scale)
{
    Q_UNUSED(scale);
    // 截图中尺寸文字是页面下方居中的灰色 "50 mm"，页面底边到文字顶部 9 px。
    const double y = page.bottom() + 5.0;
    if (y > height() - 4)
        return;

    const QString text = QStringLiteral("%1 mm").arg(widthMm_, 0, 'g', 4);
    QFont f = uiFont(15);
    p.setFont(f);
    const QFontMetricsF fm(f);
    const double tw = fm.horizontalAdvance(text) + 10;
    const QRectF label(page.center().x() - tw / 2.0, y, tw, 15);
    p.setPen(QColor(0x68, 0x68, 0x68));
    p.drawText(label, Qt::AlignHCenter | Qt::AlignTop, text);
}

// 网格线（原型自定画法）：间距 = 原版 GridLinesWidth / 8 mm——DPI=8 即内部
// 单位 1/8 mm，原型 kPxPerMm 同为 8，100% 缩放下屏幕间距恰等于原版像素值。
// 画在纸面之上、对象之下；线色自定（原版画法在 _paperBackground，不在语料）。
void LabelCanvas::paintGrid(QPainter &p, const QRectF &page)
{
    const double stepPx = (gridWidth_ / 8.0) * scale();
    if (stepPx < 2.0)
        return; // 缩得太小不画，避免糊成一片（自定）
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QPen(QColor(0xc2, 0xca, 0xd4), 0));
    for (double x = page.left(); x <= page.right() + 0.25; x += stepPx)
        p.drawLine(QPointF(x, page.top()), QPointF(x, page.bottom()));
    for (double y = page.top(); y <= page.bottom() + 0.25; y += stepPx)
        p.drawLine(QPointF(page.left(), y), QPointF(page.right(), y));
    p.restore();
}

// 区域反色（原版 ReverseColor 的屏显方案，自定）：把对象画到白底 offscreen
// 图上再整体 RGB 反相——对象外框区域变黑底、墨迹取反（白字）。原版绘制细节
// 未取证；选中高亮在对象层之外画，不受影响。
void LabelCanvas::paintItemReversed(QPainter &p, int index)
{
    const QRectF r = itemRectPx(index);
    if (r.isEmpty()) {
        paintTextItem(p, index);
        return;
    }
    const QRectF area = r.adjusted(-4, -4, 4, 4);
    QImage img(int(std::ceil(area.width())), int(std::ceil(area.height())),
               QImage::Format_ARGB32);
    img.fill(Qt::white);
    {
        QPainter ip(&img);
        ip.setRenderHint(QPainter::Antialiasing, true);
        ip.setRenderHint(QPainter::TextAntialiasing, true);
        ip.translate(-area.topLeft());
        paintTextItem(ip, index);
    }
    img.invertPixels(QImage::InvertRgb); // RGB 反相，alpha 不动
    p.drawImage(area.topLeft(), img);
}

void LabelCanvas::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (editor_ && editing_ >= 0)
        editor_->setGeometry(itemRectPx(editing_).toRect());
    update();
}

void LabelCanvas::focusOutEvent(QFocusEvent *event)
{
    QWidget::focusOutEvent(event);
}

bool LabelCanvas::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == editor_) {
        if (event->type() == QEvent::FocusOut && editing_ >= 0) {
            // 焦点被别的控件拿走（点功能区、页面下拉等）就结束编辑；
            // 排队执行，避免在焦点切换过程中隐藏控件。
            QMetaObject::invokeMethod(this, [this] { commitEdit(); }, Qt::QueuedConnection);
        } else if (event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Escape) {
                // Esc = 取消这次输入，不是提交（提交是回车/点别处）。
                cancelEdit();
                setFocus(Qt::OtherFocusReason);
                return true;
            }
            // Alt+Enter = 文本框里换行（多行文本）；单独的 Enter / 小键盘 Enter = 提交。
            // 换行走文档真正插一个块，textChanged 会顺手把框高加一行、字号不变。
            if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
                if (key->modifiers() & Qt::AltModifier) {
                    editor_->textCursor().insertBlock();
                    return true;
                }
                commitEdit();
                setFocus(Qt::OtherFocusReason);
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void LabelCanvas::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QPointF pos = event->position();
    if (editing_ >= 0)
        commitEdit();

    // 线条/矩形/形状 5 种/剪切框 5 种工具：按下开始拖画，松手成对象（拖动中画虚线预览）。
    if (tool_ == Tool::Line || tool_ == Tool::Rect || tool_ == Tool::RoundRect ||
        tool_ == Tool::Ellipse || tool_ == Tool::FillPie || tool_ == Tool::Triangle ||
        tool_ == Tool::Arrow || tool_ == Tool::ShearRect || tool_ == Tool::ShearRoundRect ||
        tool_ == Tool::ShearEllipse || tool_ == Tool::ShearTriangle ||
        tool_ == Tool::ShearFillPie) {
        const QRectF page = pageRect();
        drawFromMm_ = QPointF((pos.x() - page.left()) / scale(),
                              (pos.y() - page.top()) / scale());
        drawToMm_ = drawFromMm_;
        drawingShape_ = true;
        selected_ = -1;
        emit selectionChanged();
        update();
        return;
    }

    // 辅助线命中：按下即进入拖动（在对象之前判，线在对象层之上）。
    const int guide = guideAt(pos);
    if (guide >= 0) {
        dragMode_ = DragGuide;
        guideDragIndex_ = guide;
        return;
    }

    // 先判四角方柄（只在单选时给柄），再判对象本体。
    const int corner = selectionCount() == 1 ? cornerAt(pos) : -1;
    if (corner >= 0) {
        // 锁定对象不给角柄（原版缩放命令 !Locked 过滤）：角柄在选中集上
        // 判断，主选锁定就当没有柄，点下去只会走到下面的选中分支。
        if (!itemLocked(selected_)) {
            dragMode_ = DragCorner0 + corner;
            dragStart_ = pos;
            dragBoxMm_ = items_.at(selected_).boxMm;
            guideX_ = guideY_ = false;
            preDragSnapshot_ = items_;
            return;
        }
    }
    const int index = itemAt(pos);
    const bool ctrl = event->modifiers() & Qt::ControlModifier;
    const bool shift = event->modifiers() & Qt::ShiftModifier;
    // §10.42 表格单元选区（交互未取证，按多选同款近似）：单选表格上
    // Ctrl+按下 = 起选区（按住拖动连选）、Shift+点击 = 从锚格扩选；
    // 普通按下仍走对象拖动。Esc 清除。
    if (ctrl || shift) {
        int selIdx = -1;
        if (cellSelTable_ >= 0 && cellSelTable_ < items_.size()
            && items_.at(cellSelTable_).kind == CanvasKind::Table)
            selIdx = cellSelTable_;
        else if (selectionCount() == 1 && selected_ >= 0 && selected_ < items_.size()
                 && items_.at(selected_).kind == CanvasKind::Table)
            selIdx = selected_;
        if (selIdx >= 0 && index == selIdx) {
            const QRectF page = pageRect();
            const QPointF mm((pos.x() - page.left()) / scale(),
                             (pos.y() - page.top()) / scale());
            const CanvasItem &titem = items_.at(selIdx);
            const int row = qFloor((mm.y() - titem.boxMm.top()) /
                                   (titem.boxMm.height() / qMax(1, titem.rows)));
            const int col = qFloor((mm.x() - titem.boxMm.left()) /
                                   (titem.boxMm.width() / qMax(1, titem.cols)));
            if (row >= 0 && row < titem.rows && col >= 0 && col < titem.cols) {
                if (shift && cellSelTable_ == selIdx && !cellSelection_.isNull()) {
                    cellSelection_ = QRect(cellSelAnchor_, QPoint(col, row));
                } else {
                    cellSelTable_ = selIdx;
                    cellSelAnchor_ = QPoint(col, row);
                    cellSelection_ = QRect(col, row, 1, 1);
                }
                cellSelecting_ = ctrl;
                selected_ = selIdx;
                selection_ = QVector<int>{selIdx};
                emit selectionChanged();
                update();
                return;
            }
        }
    }
    // 普通按下：点到别处（空白/别的对象）就把单元选区收掉。
    if (!ctrl && !shift && cellSelTable_ >= 0
        && (index != cellSelTable_ || index < 0)) {
        cellSelTable_ = -1;
        cellSelection_ = QRect();
        cellSelecting_ = false;
    }
    if (index >= 0) {
        if (ctrl) {
            // Ctrl+点：把对象加进/移出选择集。
            toggleInSelection(index);
        } else if (shift) {
            QVector<int> next = activeSelection();
            next.push_back(index);
            setSelection(next, index);
        } else if (!inSelection(index)) {
            selectItem(index);
        } else {
            // 已经选中：保持整组，只把主选切到它（这样能拖动整组）。
            selected_ = index;
            emit selectionChanged();
            update();
        }
        dragMode_ = DragMove;
        dragStart_ = pos;
        dragBoxMm_ = items_.at(selected_).boxMm;
        // 锁定对象不可拖（原版移动命令 !Locked 过滤）：仍可选中/换主选，
        // 但不进入拖动态——这里只回退 dragMode_，选择逻辑照走。
        if (itemLocked(selected_))
            dragMode_ = DragNone;
        // 多选一起拖：记下每个选中对象按下时的框。
        dragGroupBoxes_.clear();
        for (int i : activeSelection())
            dragGroupBoxes_.push_back(items_.at(i).boxMm);
        guideX_ = guideY_ = false;
        preDragSnapshot_ = items_;
        setCursor(Qt::SizeAllCursor);
        return;
    }
    // 空白处：拉橡皮筋框选（Ctrl/Shift 则加选）。
    bandSelecting_ = true;
    bandFromPx_ = pos;
    bandToPx_ = pos;
    dragMode_ = DragNone;
    guideX_ = guideY_ = false;
    if (!ctrl && !shift) {
        selection_.clear();
        selected_ = -1;
        emit selectionChanged();
    }
    update();
}

void LabelCanvas::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF pos = event->position();
    const double s = scale();
    // §10.42 单元选区拖选中：选区拉到当前格（夹在网格内）。
    if (cellSelecting_ && cellSelTable_ >= 0 && cellSelTable_ < items_.size()) {
        const QRectF page = pageRect();
        const QPointF mm((pos.x() - page.left()) / s, (pos.y() - page.top()) / s);
        const CanvasItem &titem = items_.at(cellSelTable_);
        const int row = qBound(0, qFloor((mm.y() - titem.boxMm.top()) /
                                         (titem.boxMm.height() / qMax(1, titem.rows))),
                               titem.rows - 1);
        const int col = qBound(0, qFloor((mm.x() - titem.boxMm.left()) /
                                         (titem.boxMm.width() / qMax(1, titem.cols))),
                               titem.cols - 1);
        cellSelection_ = QRect(cellSelAnchor_, QPoint(col, row));
        update();
        return;
    }
    if (drawingShape_) {
        const QRectF page = pageRect();
        drawToMm_ = QPointF((pos.x() - page.left()) / s, (pos.y() - page.top()) / s);
        update();
        return;
    }
    if (bandSelecting_) {
        bandToPx_ = pos;
        update();
        return;
    }
    if (dragMode_ == DragNone) {
        // 悬停反馈：辅助线上显示左右/上下移动光标；方柄上显示缩放光标，文本框内显示移动光标。
        const int guide = guideAt(pos);
        if (guide >= 0) {
            setCursor(guides_.at(guide).vertical ? Qt::SizeHorCursor : Qt::SizeVerCursor);
            return;
        }
        const int corner = selectionCount() == 1 ? cornerAt(pos) : -1;
        if (corner == 0 || corner == 2)
            setCursor(Qt::SizeFDiagCursor);
        else if (corner == 1 || corner == 3)
            setCursor(Qt::SizeBDiagCursor);
        else if (itemAt(pos) >= 0)
            setCursor(Qt::SizeAllCursor);
        else
            unsetCursor();
        return;
    }

    if (dragMode_ == DragGuide) {
        // 拖辅助线：线跟随鼠标，夹在页面范围内（0..页宽 / 0..页高）。
        if (guideDragIndex_ >= 0 && guideDragIndex_ < guides_.size()) {
            const QRectF page = pageRect();
            Guide &g = guides_[guideDragIndex_];
            if (g.vertical)
                g.posMm = qBound(0.0, (pos.x() - page.left()) / s, page.width());
            else
                g.posMm = qBound(0.0, (pos.y() - page.top()) / s, page.height());
        }
        update();
        return;
    }

    const QPointF deltaMm((pos.x() - dragStart_.x()) / s, (pos.y() - dragStart_.y()) / s);
    QRectF box = dragBoxMm_;
    if (dragMode_ == DragMove) {
        box.translate(deltaMm);
        // 多选：整组一起走——先按主选算出位移，再把整组夹进可打印区。
        if (dragGroupBoxes_.size() > 1) {
            const QVector<int> indices = activeSelection();
            if (indices.size() == dragGroupBoxes_.size()) {
                QPointF groupDelta = box.topLeft() - dragBoxMm_.topLeft();
                QRectF group;
                for (int k = 0; k < indices.size(); ++k) {
                    const QRectF moved = dragGroupBoxes_.at(k).translated(groupDelta);
                    group = group.isNull() ? moved : group.united(moved);
                }
                const QRectF area = printableRectMm();
                double dx = 0.0;
                double dy = 0.0;
                if (group.left() < area.left())
                    dx = area.left() - group.left();
                else if (group.right() > area.right())
                    dx = area.right() - group.right();
                if (group.top() < area.top())
                    dy = area.top() - group.top();
                else if (group.bottom() > area.bottom())
                    dy = area.bottom() - group.bottom();
                groupDelta += QPointF(dx, dy);
                for (int k = 0; k < indices.size(); ++k) {
                    items_[indices.at(k)].boxMm = dragGroupBoxes_.at(k).translated(groupDelta);
                    if (editor_ && editing_ == indices.at(k))
                        editor_->setGeometry(itemRectPx(indices.at(k)).toRect());
                }
                // 主选的框也按同一个位移走，后面的吸附用得到。
                box = dragBoxMm_.translated(groupDelta);
                guideX_ = guideY_ = false;
                update();
                return;
            }
        }
    } else {
        const int corner = dragMode_ - DragCorner0;
        if (corner == 0) box.setTopLeft(box.topLeft() + deltaMm);
        else if (corner == 1) box.setTopRight(box.topRight() + deltaMm);
        else if (corner == 2) box.setBottomRight(box.bottomRight() + deltaMm);
        else box.setBottomLeft(box.bottomLeft() + deltaMm);
    }
    // 夹在可打印区里（虚线外的部分打不出来），并保证最小 2 × 1 mm。
    const QRectF area = printableRectMm();
    const double minW = qMin(2.0, area.width());
    const double minH = qMin(1.0, area.height());
    if (box.width() < minW) box.setWidth(minW);
    if (box.height() < minH) box.setHeight(minH);
    box.setWidth(qMin(box.width(), area.width()));
    box.setHeight(qMin(box.height(), area.height()));
    double x = qBound(area.left(), box.left(), qMax(area.left(), area.right() - box.width()));
    double y = qBound(area.top(), box.top(), qMax(area.top(), area.bottom() - box.height()));
    box.moveTo(x, y);

    // 中心吸附：原版拖文本框时，拖到页面中心会出现红色辅助线，对齐的是
    // 「文本框」中心（不是文字墨迹中心，用户 2026-12-01 证据）。0.8 mm 以内吸到中心。
    guideX_ = guideY_ = false;
    if (dragMode_ == DragMove) {
        constexpr double kSnapMm = 0.8;
        const QPointF target = area.center();
        const QPointF boxCenter = box.center();
        if (qAbs(target.x() - boxCenter.x()) <= kSnapMm)
            box.translate(target.x() - boxCenter.x(), 0.0);
        if (qAbs(target.y() - boxCenter.y()) <= kSnapMm)
            box.translate(0.0, target.y() - boxCenter.y());
        // 吸完再夹一次；被虚线框夹动的那一轴没真正居中，就不亮线。
        box.moveTo(qBound(area.left(), box.left(), qMax(area.left(), area.right() - box.width())),
                   qBound(area.top(), box.top(), qMax(area.top(), area.bottom() - box.height())));
        const QPointF snapped = box.center();
        guideX_ = qAbs(snapped.x() - target.x()) < 0.05;
        guideY_ = qAbs(snapped.y() - target.y()) < 0.05;
    }

    if (selected_ >= 0) {
        items_[selected_].boxMm = box;
        if (editor_ && editing_ == selected_) {
            editor_->setGeometry(itemRectPx(selected_).toRect());
            editor_->setFont(fontForItem(selected_));
        }
        update();
    }
}

void LabelCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    // 橡皮筋框选：松手时把与框相交的对象收进选择集。
    if (bandSelecting_) {
        bandSelecting_ = false;
        const QRectF band = QRectF(bandFromPx_, bandToPx_).normalized();
        const bool additive = event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier);
        QVector<int> picked = additive ? activeSelection() : QVector<int>();
        if (band.width() > 2.0 || band.height() > 2.0) {
            for (int i = 0; i < items_.size(); ++i) {
                if (itemRectPx(i).intersects(band) && !picked.contains(i))
                    picked.push_back(i);
            }
        }
        setSelection(picked, picked.isEmpty() ? -1 : picked.last());
        return;
    }
    // 拖画线条/矩形：松手才真正生成对象；拖得太小当误点，什么都不留。
    if (drawingShape_) {
        drawingShape_ = false;
        const QRectF page = pageRect();
        const QPointF to((event->position().x() - page.left()) / scale(),
                         (event->position().y() - page.top()) / scale());
        const QPointF from = drawFromMm_;
        const QRectF box = QRectF(from, to).normalized();
        const bool antiDiagonal = (to.x() - from.x()) * (to.y() - from.y()) < 0;
        if (tool_ == Tool::Line) {
            if (box.width() > 0.8 || box.height() > 0.8)
                addLine(box, antiDiagonal);
        } else if (tool_ == Tool::ShearRect || tool_ == Tool::ShearRoundRect ||
                   tool_ == Tool::ShearEllipse || tool_ == Tool::ShearTriangle ||
                   tool_ == Tool::ShearFillPie) {
            // 剪切框五工具（PaintToolbarGroupShearBox）：1.0 mm 误点阈值同形状。
            if (box.width() > 1.0 && box.height() > 1.0)
                addShearBox(box, int(tool_) - int(Tool::ShearRect));
        } else if (box.width() > 1.0 && box.height() > 1.0) {
            // 矩形与形状 5 种共用 1.0×1.0 mm 误点阈值（线条/矩形先例）。
            switch (tool_) {
            case Tool::Rect: addRect(box); break;
            case Tool::RoundRect: addRoundRect(box); break;
            case Tool::Ellipse: addEllipse(box); break;
            case Tool::FillPie: addFillPie(box); break;
            case Tool::Triangle: addTriangle(box); break;
            case Tool::Arrow: addArrow(box); break;
            default: break;
            }
        }
        setTool(Tool::Select); // 画完回到指针工具，和原版「用完即回」一致
        update();
        return;
    }
    if (dragMode_ == DragGuide) {
        dragMode_ = DragNone;
        guideDragIndex_ = -1;
        update();
        return;
    }
    const int mode = dragMode_;
    dragMode_ = DragNone;
    guideX_ = guideY_ = false;
    // §10.42 单元选区拖选收尾：选区已在 move 里拉好，这里只复位状态。
    if (cellSelecting_) {
        cellSelecting_ = false;
        update();
        return;
    }
    // 拖动/拖角结束后才记撤销：只是点一下没移动的操作不该占一步。
    if ((mode == DragMove || mode >= DragCorner0) && selected_ >= 0 &&
        selected_ < items_.size() && items_.at(selected_).boxMm != dragBoxMm_) {
        pushUndoSnapshot(preDragSnapshot_);
        // 框高变了，功能区「字号」的勾要跟着变，所以借选中变化信号再同步一次。
        emit selectionChanged();
    }
    if (itemAt(event->position()) >= 0)
        setCursor(Qt::SizeAllCursor);
    else
        unsetCursor();
    // 辅助线只在拖动过程中出现，松手就消失（原版截图同样是临时线）。
    update();
}

void LabelCanvas::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    // 绘制工具下双击不建文本框（不然画线时手一抖就多出一个空框）。
    if (tool_ != Tool::Select) {
        drawingShape_ = false;
        setTool(Tool::Select);
        return;
    }
    const QRectF page = pageRect();
    const QPointF pos = event->position();
    // 双击辅助线：删除该线（自定交互；原版删除方式未取证）。
    const int guide = guideAt(pos);
    if (guide >= 0) {
        guides_.removeAt(guide);
        guideDragIndex_ = -1;
        update();
        return;
    }
    if (!page.contains(pos))
        return;

    const int index = itemAt(pos);
    if (index >= 0) {
        const CanvasItem &item = items_.at(index);
        if (item.kind == CanvasKind::DateTime) {
            // B3:双击日期时间对象不进内联编辑（渲染文本是算出来的），
            // 发信号让主窗口弹「日期和时间」对话框回填编辑。
            emit dateTimeEditRequested(index);
            return;
        }
        if (item.kind == CanvasKind::Serial) {
            // §10.40:双击序号对象同理——渲染文本是算出来的，发信号让主窗口
            // 弹「序号」对话框回填编辑（= 原版 InitViewByDrawObject）。标识
            // 对象原版没有双击编辑，落到底下 beginEdit 的「不可编辑」早退。
            emit serialEditRequested(index);
            return;
        }
        if (item.kind == CanvasKind::ArrangeText) {
            // 排列文本（2026-12-04）：字形是算出来的，双击弹「排列文本」对话框
            // 重排（原版双击无编辑，原型扩展口径，文档已注明）。
            emit arrangeTextEditRequested(index);
            return;
        }
        if (item.kind == CanvasKind::Cable) {
            // 线缆标签（2026-12-06）：双击弹「线缆标签」对话框重排（原版双击
            // 进 CableForm 编辑模式 = InitViewByDrawObject，口径相同）。
            emit cableEditRequested(index);
            return;
        }
        // 「属性」入口（2026-12-09，ShowDrawObjectProperty 按类型分发还原）：
        // 其余类型双击 = 弹各自的属性对话框（主窗口按 kind 分发）。文本对象
        // 原版双击进内联编辑（TextForm 是编辑/管理菜单「属性」的弹窗）——原型
        // 保持内联编辑，属性走编辑菜单入口；这里只发非文本类型。
        if (item.kind != CanvasKind::Text) {
            emit objectPropertyRequested(index);
            return;
        }
        if (item.kind == CanvasKind::Table) {
            // 双击落在哪个单元就编辑哪个单元（行高列宽均分）；落在合并区里
            // 映射到锚格（编辑框贴区矩形，见 beginEdit）。
            const double mmX = (pos.x() - page.left()) / scale();
            const double mmY = (pos.y() - page.top()) / scale();
            int row = -1;
            int col = -1;
            tableAnchorCellAt(index, QPointF(mmX, mmY), &row, &col);
            if (row < 0 || col < 0) {
                const int rows = qMax(1, item.rows);
                const int cols = qMax(1, item.cols);
                row = qBound(0, int((mmY - item.boxMm.top()) / (item.boxMm.height() / rows)), rows - 1);
                col = qBound(0, int((mmX - item.boxMm.left()) / (item.boxMm.width() / cols)), cols - 1);
            }
            beginEdit(index, row, col);
            return;
        }
        beginEdit(index);
        return;
    }
    createTextAt(pos);
}

// 在画布坐标 pos 处建一个空文本框并进入编辑态。
// 「输入文本」只是空页面的灰字提示：框里不放任何字符，编辑框用自己的
// placeholder 显示同一句灰字，提交时仍然是空文本（空框会被丢弃）。
void LabelCanvas::createTextAt(const QPointF &pos)
{
    const QRectF page = pageRect();
    const double w = qMin(kNewBoxWidthMm, printableRectMm().width());
    const double h = qMin(kNewBoxHeightMm, printableRectMm().height());
    const double px = (pos.x() - page.left()) / scale();
    const double py = (pos.y() - page.top()) / scale();
    const QRectF area = printableRectMm();
    const double x = qBound(area.left(), px, qMax(area.left(), area.right() - w));
    const double y = qBound(area.top(), py, qMax(area.top(), area.bottom() - h));
    const QVector<CanvasItem> before = items_;
    items_.append(CanvasItem{QRectF(x, y, w, h), QString()});
    selected_ = items_.size() - 1;
    selection_ = QVector<int>{selected_};
    dragMode_ = DragNone;
    beginEdit(selected_);
    // beginEdit 又把快照设成「已含空框」，这里改回建框之前的状态：
    // 提交时才决定这次新建要不要进撤销栈。
    preEditSnapshot_ = before;
    editWasNew_ = true;
    editOriginalText_.clear();
    emit selectionChanged();
    update();
}

void LabelCanvas::beginNewTextAtCenter()
{
    createTextAt(pageRect().center());
}

// Ctrl+滚轮缩放（自定交互，原版缩放行为未取证）：每格 ±10%，范围同
// setZoomPercent 的钳制（10–800%）。左上锚定——画布没有平移能力（无滚动条、
// pageRect 从控件原点画），做不了「以光标为中心」，与菜单/滑轨缩放口径一致。
// 高分辨率触摸板的 angleDelta 是小步进，用累计器凑满 120 才走一格。
// 不带 Ctrl 不消费：画布没有滚动条，事件照常上抛。
void LabelCanvas::wheelEvent(QWheelEvent *event)
{
    if (!(event->modifiers() & Qt::ControlModifier)) {
        wheelRemainderY_ = 0;
        QWidget::wheelEvent(event);
        return;
    }
    wheelRemainderY_ += event->angleDelta().y();
    int steps = 0;
    while (wheelRemainderY_ >= 120) {
        ++steps;
        wheelRemainderY_ -= 120;
    }
    while (wheelRemainderY_ <= -120) {
        --steps;
        wheelRemainderY_ += 120;
    }
    if (steps == 0)
        return;
    event->accept();
    setZoomPercent(zoom_ + steps * 10);
    emit zoomChanged(zoom_);
}

void LabelCanvas::keyPressEvent(QKeyEvent *event)
{
    // Esc：正在拖画或处在绘制工具上时，先退回指针工具（和原版「Esc 取消当前操作」一致）。
    if (event->key() == Qt::Key_Escape && editing_ < 0 &&
        (drawingShape_ || tool_ != Tool::Select)) {
        drawingShape_ = false;
        setTool(Tool::Select);
        update();
        return;
    }
    if (selected_ >= 0 && editing_ < 0) {
        if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
            // 锁定对象删不掉（原版 DrawArea 所有对象命令 !Locked 过滤，实证
            // CommandDelete 前置判断）；状态栏提示由主窗口接 statusMessage。
            if (itemLocked(selected_)) {
                emit statusMessage(QStringLiteral("对象已锁定，无法删除"));
                return;
            }
            removeSelection();
            return;
        }
        if (event->key() == Qt::Key_Escape) {
            // §10.42：先清单元选区（更内层的状态），没有再清对象选择集。
            if (cellSelTable_ >= 0 && !cellSelection_.isNull()) {
                cellSelTable_ = -1;
                cellSelection_ = QRect();
                cellSelecting_ = false;
                update();
                return;
            }
            clearSelection();
            return;
        }
    }
    QWidget::keyPressEvent(event);
}
