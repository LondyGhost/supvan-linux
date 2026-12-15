#include "newlabeldialog.h"

#include "theme.h"

#include <QComboBox>
#include <QEnterEvent>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>
#include <functional>

namespace {

constexpr int kCardW = 200;
constexpr int kCardH = 100;
constexpr int kCellH = 143;
constexpr int kCaptionTop = 2;
constexpr int kCaptionLine = 14;

QFont dialogFont(int pixelSize, bool bold = false)
{
    QFont f;
    f.setFamilies({QStringLiteral("Noto Sans CJK SC"),
                   QStringLiteral("Source Han Sans SC"),
                   QStringLiteral("WenQuanYi Zen Hei"),
                   QStringLiteral("Microsoft YaHei")});
    f.setPixelSize(pixelSize);
    f.setBold(bold);
    return f;
}

bool isWhite(const QColor &c)
{
    return c.red() > 240 && c.green() > 240 && c.blue() > 240;
}

// 纸色按比例压暗：0.75 相当于 25% 黑压在纸上，0.5 相当于 50%。
// 原版缩略图里的淡边/中线就是这么被位图缩出来的。
QColor tone(const QColor &paper, double keep)
{
    return QColor(int(paper.red() * keep), int(paper.green() * keep),
                  int(paper.blue() * keep));
}

// 顶部蓝色横幅：渐变 + 截图里可见的几块淡色方块 + 白色 SUPVAN 字标。
class BannerWidget final : public QWidget {
public:
    explicit BannerWidget(QWidget *parent = nullptr) : QWidget(parent) { setFixedHeight(96); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        QLinearGradient g(0, 0, width(), 0);
        g.setColorAt(0.0, QColor(0x42, 0xa7, 0xdb));
        g.setColorAt(0.42, QColor(0x9c, 0xda, 0xf4));
        g.setColorAt(0.68, QColor(0xcd, 0xf1, 0xfc));
        g.setColorAt(1.0, QColor(0xcd, 0xf1, 0xfc));
        p.fillRect(rect(), g);

        const double w = width();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 30));
        p.drawRoundedRect(QRectF(w * 0.33, 54, 44, 22), 2, 2);
        p.drawRoundedRect(QRectF(w * 0.40, 8, 58, 24), 2, 2);
        p.drawRoundedRect(QRectF(w * 0.47, 46, 44, 24), 2, 2);
        p.drawRoundedRect(QRectF(w * 0.52, 20, 30, 32), 2, 2);
        p.drawRoundedRect(QRectF(w * 0.58, 58, 54, 18), 2, 2);
        p.setBrush(QColor(255, 255, 255, 18));
        p.drawRoundedRect(QRectF(w * 0.36, 26, 26, 26), 2, 2);
        p.drawRoundedRect(QRectF(w * 0.62, 12, 40, 30), 2, 2);

        QFont f = dialogFont(34, true);
        f.setItalic(true);
        f.setLetterSpacing(QFont::AbsoluteSpacing, 1.5);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(QRectF(36, 0, 460, height()), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("SUPVAN"));
    }
};

// 缩略图里的图案全部按用户截图重画，只求位置和配色接近，不是原版位图。
void drawSeal(QPainter &p, const QRectF &paper)
{
    const QColor gold(0xd8, 0xb4, 0x4a);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(gold, 1.0));
    p.drawRect(paper.adjusted(1.5, 3.0, -1.5, -3.0));
    p.setPen(QPen(gold, 0.8));
    p.drawLine(QPointF(paper.left() + 2.0, paper.top() + paper.height() * 0.42),
               QPointF(paper.right() - 2.0, paper.top() + paper.height() * 0.42));
    p.setBrush(gold);
    p.setPen(Qt::NoPen);
    const double d = qMin(paper.width(), paper.height() * 0.10);
    p.drawEllipse(QPointF(paper.center().x(), paper.top() + paper.height() * 0.86), d, d);
}

void drawBars(QPainter &p, const QRectF &area, int count, const QColor &color)
{
    if (count <= 0 || area.height() <= 0)
        return;
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    const double gap = area.height() / (count + 1.0);
    const double th = qMax(0.8, gap * 0.28);
    for (int i = 0; i < count; ++i) {
        const double y = area.top() + gap * (i + 1) - th / 2.0;
        const double w = area.width() * (i % 3 == 2 ? 0.62 : 0.86);
        p.drawRect(QRectF(area.left(), y, w, th));
    }
}

void drawPriceTag(QPainter &p, const QRectF &paper)
{
    const QColor red(0xd0, 0x2a, 0x1e);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(red, 1.2));
    p.drawRect(paper.adjusted(1.0, 1.0, -1.0, -1.0));

    QFont f = dialogFont(qMax(4, int(paper.height() * 0.11)), true);
    p.setFont(f);
    p.setPen(red);
    p.drawText(QRectF(paper.left() + 2.5, paper.top() + 1.5, paper.width(), paper.height() * 0.16),
               Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("商品价格签"));

    p.setPen(QPen(red, 0.7));
    const double splitX = paper.left() + paper.width() * 0.74;
    p.drawLine(QPointF(splitX, paper.top() + paper.height() * 0.20),
               QPointF(splitX, paper.bottom() - 1.0));

    drawBars(p, QRectF(paper.left() + 2.5, paper.top() + paper.height() * 0.22,
                       paper.width() * 0.66, paper.height() * 0.72),
             4, QColor(0x5a, 0x5f, 0x66));

    p.setPen(red);
    QFont yen = dialogFont(qMax(5, int(paper.height() * 0.16)), true);
    p.setFont(yen);
    p.drawText(QRectF(splitX, paper.bottom() - paper.height() * 0.34,
                      paper.right() - splitX - 2.0, paper.height() * 0.28),
               Qt::AlignHCenter | Qt::AlignVCenter, QStringLiteral("¥"));
}

void drawCertificate(QPainter &p, const QRectF &paper)
{
    const QColor green(0x1a, 0x7a, 0x3c);
    const QRectF head(paper.left() + 1.2, paper.top() + 1.2,
                      paper.width() - 2.4, paper.height() * 0.20);
    p.setPen(Qt::NoPen);
    p.setBrush(green);
    p.drawRect(head);

    p.setFont(dialogFont(qMax(4, int(paper.height() * 0.09)), true));
    p.setPen(Qt::white);
    p.drawText(head, Qt::AlignCenter, QStringLiteral("农产品合格证"));

    drawBars(p, QRectF(paper.left() + 2.5, paper.top() + paper.height() * 0.26,
                       paper.width() - 5.0, paper.height() * 0.62),
             3, QColor(0x6b, 0x70, 0x77));

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(green.red(), green.green(), green.blue(), 140));
    const double r = qMin(paper.width(), paper.height()) * 0.09;
    p.drawEllipse(QPointF(paper.right() - r - 3.0, paper.bottom() - r - 3.0), r, r);
}

void drawCigarette(QPainter &p, const QRectF &paper)
{
    const QColor green(0x2e, 0x7d, 0x4f);
    const QRectF head(paper.left() + 1.2, paper.top() + 1.2,
                      paper.width() - 2.4, paper.height() * 0.20);
    p.setPen(Qt::NoPen);
    p.setBrush(green);
    p.drawRect(head);

    p.setFont(dialogFont(qMax(4, int(paper.height() * 0.085)), true));
    p.setPen(Qt::white);
    p.drawText(head, Qt::AlignCenter, QStringLiteral("卷烟零售价格标签"));

    drawBars(p, QRectF(paper.left() + 2.5, paper.top() + paper.height() * 0.26,
                       paper.width() - 5.0, paper.height() * 0.66),
             4, QColor(0x6b, 0x70, 0x77));
}

// 02F / 03F 线缆标签：左边旗形主体，右边一条窄尾，折线在主体高度的中线。
// 截图实测：02F 主体 38×25 mm、尾巴 40 mm 长、7.5 mm 高，尾巴在主体下半区居中；
// 03F 的尺寸来自 IL（30×45+50），尾巴高度按主体高度等比取 9 mm（无 03F 截图，属推断）。
void drawFlag(QPainter &p, const LabelTile &tile, const QSize &box)
{
    // 普通旗形（02F/03F）：widthMm 是主体，尾巴额外挂在页外；
    // 不浪费版：widthMm 是整条（含 40/50 mm 尾巴），主体 = widthMm − 尾巴。
    const double bodyMm = tile.tailInPage ? qMax(1.0, tile.widthMm - tile.tailLengthMm)
                                          : tile.widthMm;
    const double totalMm = bodyMm + tile.tailLengthMm;
    const double scale = qMin((box.width() - 10.0) / qMax(1.0, totalMm),
                              (box.height() - 10.0) / qMax(1.0, tile.heightMm));
    const double bodyW = bodyMm * scale;
    const double bodyH = tile.heightMm * scale;
    const double tailW = qMax(0.0, tile.tailLengthMm * scale);
    const double totalPx = bodyW + tailW;
    const double left = (box.width() - totalPx) / 2.0;
    const double top = (box.height() - bodyH) / 2.0;
    const QRectF body(left, top, bodyW, bodyH);

    const double tailH = qMin(bodyH * 0.8, tile.tailHeightMm * scale);
    const double foldY = body.top() + bodyH / 2.0;
    const double tailTop = body.top() + (0.75 * tile.heightMm - tile.tailHeightMm / 2.0) * scale;
    const double radius = qMax(1.0, 1.2 * scale);
    const bool atLeft = tile.tailAtLeft;
    const double outerX = atLeft ? body.left() - tailW : body.right() + tailW;

    // 原版的主体 + 尾巴是**一条合并的轮廓**：尾巴接上来的那段主体竖边不画。
    // 这里按同一套折线生成填充与描边两个版本（描边版对齐半像素，见下）。
    auto buildFlagPath = [&](bool snap) {
        auto S = [snap](double v) { return snap ? std::floor(v) + 0.5 : v; };
        const double L = S(body.left());
        const double R = S(body.right());
        const double T = S(body.top());
        const double B = S(body.bottom());
        const double TT = S(tailTop);
        const double TB = S(tailTop + tailH);
        const double TO = S(outerX);

        QPainterPath path;
        if (!atLeft) {
            path.moveTo(L, T);
            path.lineTo(R, T);
            path.lineTo(R, TT);
            path.lineTo(TO - radius, TT);
            path.quadTo(TO, TT, TO, TT + radius);
            path.lineTo(TO, TB - radius);
            path.quadTo(TO, TB, TO - radius, TB);
            path.lineTo(R, TB);
            path.lineTo(R, B);
            path.lineTo(L, B);
        } else {
            path.moveTo(L, T);
            path.lineTo(R, T);
            path.lineTo(R, B);
            path.lineTo(L, B);
            path.lineTo(L, TB);
            path.lineTo(TO + radius, TB);
            path.quadTo(TO, TB, TO, TB - radius);
            path.lineTo(TO, TT + radius);
            path.quadTo(TO, TT, TO + radius, TT);
            path.lineTo(L, TT);
        }
        path.closeSubpath();
        return path;
    };

    const QColor fill = tile.paperColor;
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawPath(buildFlagPath(false));

    const QColor outline = isWhite(fill) ? QColor(0x1f, 0x1f, 0x1f)
                                         : QColor(fill.red(), fill.green(), fill.blue(), 235);
    // 原版是 1 px 硬边。若边线正好落在整数坐标上，开抗锯齿会被拆成两行 50% 灰
    // （02F 的主体高度带小数看不出来，03F 的 30 mm 主体就会变淡），所以关抗锯齿
    // 并对齐半像素，让所有分类都得到同一条实边。
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(outline, 1.0));
    p.drawPath(buildFlagPath(true));
    p.restore();

    if (tile.foldAtMm >= 0.0 || tile.kind == TileKind::Flag) {
        const double fy = tile.foldAtMm >= 0.0 ? body.top() + tile.foldAtMm * scale : foldY;
        QPen dash(isWhite(fill) ? QColor(0x3f, 0x3f, 0x3f) : QColor(60, 40, 30, 190), 1.0);
        // 截图里 02F 的折线是约 3.7 mm 实、0.85 mm 空的短划；按当前缩略图比例换算。
        dash.setDashPattern({3.7 * scale, 0.85 * scale});
        // 原版折线是 1 px 实线；关掉抗锯齿并对齐半像素，避免拖成 2 px 灰边。
        p.save();
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(dash);
        const double sy = std::floor(fy) + 0.5;
        p.drawLine(QPointF(std::floor(body.left()) + 0.5, sy),
                   QPointF(std::floor(body.right()) + 0.5, sy));
        p.restore();
    }
}

// 45mm*65mm / 38mm*60mm 的缩略图：一块竖长的黄色片材。
// 原版「新建」窗口里这两项用的是**同一张位图**（截图上逐像素相同），所以这里
// 也按同一套固定几何画，不随 mm 比例变化，只换尺寸文字。
// 原版位图量回（1.png，200×100 白卡）：整块 63×90 px——
//   纸面 61×89（#FFE100），左侧 1 px 淡边（纸色 75%）、右侧 1 px 中线（纸色 50%），
//   顶边 1 px 实线，底边不描线（纸直接接白卡）；
//   纸面内距顶 20.5 px 一条很淡的虚线折线（约纸色 80%）；
//   距顶 41 px 一条中线分切：左边 25 px、缺口 12 px、右边 24 px；
//   缺口左端（距左 26 px）折成一条黑竖线，一直落到底边。
void drawWrapSheet(QPainter &p, const LabelTile &tile, const QSize &box)
{
    const double boxW = 63.0;
    const double boxH = 90.0;
    const double s = qMax(0.1, qMin((box.width() - 10.0) / boxW, (box.height() - 10.0) / boxH));
    const double left = (box.width() - boxW * s) / 2.0;
    const double top = (box.height() - boxH * s) / 2.0;
    auto X = [&](double u) { return left + u * s; };
    auto Y = [&](double u) { return top + u * s; };

    const QColor paper = tile.paperColor;
    const QColor ink(0x14, 0x14, 0x14);   // 顶边、折下竖线
    const QColor faint = tone(paper, 0.80);      // 上部虚折线
    const QColor half = tone(paper, 0.50);       // 右侧边、分切线
    const QColor quarter = tone(paper, 0.75);    // 左侧边

    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.fillRect(QRectF(X(1), Y(1), 61 * s, 89 * s), paper);

    // 顶边（只在纸面宽度上，不越过左右两侧边）。
    p.setPen(QPen(ink, 1.0));
    p.drawLine(QPointF(X(1), Y(0.5)), QPointF(X(62), Y(0.5)));

    // 左右两侧边：左淡右中，底端都不封口。
    p.setPen(QPen(quarter, 1.0));
    p.drawLine(QPointF(X(0.5), Y(1)), QPointF(X(0.5), Y(90)));
    p.setPen(QPen(half, 1.0));
    p.drawLine(QPointF(X(62.5), Y(1)), QPointF(X(62.5), Y(90)));

    // 上部虚折线。
    QPen dash(faint, 1.0, Qt::CustomDashLine);
    dash.setDashPattern({2.0, 2.0});
    p.setPen(dash);
    p.drawLine(QPointF(X(1), Y(20.5)), QPointF(X(62), Y(20.5)));

    // 中部分切线：左 25 px、缺口 12 px、右 24 px。
    p.setPen(QPen(half, 1.0));
    p.drawLine(QPointF(X(0), Y(41)), QPointF(X(25), Y(41)));
    p.drawLine(QPointF(X(37), Y(41)), QPointF(X(62), Y(41)));

    // 缺口左端折下的黑竖线，落到底边。
    p.setPen(QPen(ink, 1.0));
    p.drawLine(QPointF(X(26), Y(41)), QPointF(X(26), Y(90)));
    p.restore();
}

// 73mm*25mm 不浪费版：环状展开图，尺寸取自原版截图 189×61 px（≡ 78×25 mm 的画布几何）：
//   · 右半是主体（40…78 mm，满高 25 mm），左半是尾巴（0…40 mm，从 3 mm 起）；
//   · 尾巴有一条 9 mm 的实线（与画布上尾巴带下沿同高）；
//   · 主体中间一条虚线折线（12.5 mm，与画布折线同高）；
//   · 正面（尾巴 + 底边）画黑实线，背面（主体的上/右/分隔边）画淡一档的线。
// 淡黄 / 白两种花色只有纸色不同，几何完全一样。
void drawNoWasteLoop(QPainter &p, const LabelTile &tile, const QSize &box)
{
    const double wMm = 78.0;
    const double hMm = 25.0;
    const double s = qMax(0.1, qMin((box.width() - 10.0) / wMm, (box.height() - 10.0) / hMm));
    const double left = (box.width() - wMm * s) / 2.0;
    const double top = (box.height() - hMm * s) / 2.0;
    auto X = [&](double mm) { return left + mm * s; };
    auto Y = [&](double mm) { return top + mm * s; };

    const QColor paper = tile.paperColor;
    // 原版正面线：黄纸上是纯黑，白纸上是被缩图抗锯齿过的中灰 (50,50,50)。
    const QColor front = isWhite(paper) ? QColor(0x32, 0x32, 0x32) : QColor(0, 0, 0);
    const QColor back = tone(paper, 0.75);

    QPainterPath shape;
    shape.moveTo(X(0), Y(3));
    shape.lineTo(X(40), Y(3));
    shape.lineTo(X(40), Y(0));
    shape.lineTo(X(78), Y(0));
    shape.lineTo(X(78), Y(25));
    shape.lineTo(X(0), Y(25));
    shape.closeSubpath();

    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(Qt::NoPen);
    p.setBrush(paper);
    p.drawPath(shape);

    // 背面：主体上边、右边，以及主体与尾巴之间的分隔线。
    p.setPen(QPen(back, 1.0));
    p.drawLine(QPointF(X(40), Y(0)), QPointF(X(78), Y(0)));
    p.drawLine(QPointF(X(78), Y(0)), QPointF(X(78), Y(25)));
    p.drawLine(QPointF(X(40), Y(0)), QPointF(X(40), Y(25)));

    // 正面：尾巴左边、上边与整条底边。
    p.setPen(QPen(front, 1.0));
    p.drawLine(QPointF(X(0), Y(3)), QPointF(X(0), Y(25)));
    p.drawLine(QPointF(X(0), Y(3)), QPointF(X(40), Y(3)));
    p.drawLine(QPointF(X(0), Y(25)), QPointF(X(78), Y(25)));

    // 尾巴上的 9 mm 实线（原版是黑实线）。
    p.drawLine(QPointF(X(0), Y(9)), QPointF(X(40), Y(9)));

    // 主体中间的虚线折线（原版约 2 px 实 / 1 px 空，颜色同背面）。
    QPen dash(back, 1.0, Qt::CustomDashLine);
    dash.setDashPattern({2.0, 1.0});
    p.setPen(dash);
    p.drawLine(QPointF(X(40), Y(12.5)), QPointF(X(78), Y(12.5)));
    p.restore();
}

// 78mm*25mm / 95mm*30mm 不浪费版：尺寸文字照原版，几何与线色按 3×3 截图（image-1）量回。
// 取像素的结论（1 mm = 2.42 px，白卡 200×100）：
//   · 主体在左、满高，宽 = 页宽 − 尾巴长（78−40=38、95−50=45）；
//   · 尾巴带在右，缺角高 = 0.12×页高（25→3、30→3.6），带下沿再低 0.24×页高
//     （25→9、30→10.8），与画布上的 9 mm 带线同高；
//   · 左边、远端边（非翻转时的底边）、主体/尾巴分界都是 1 px 纯黑；
//     近端边（非翻转时的顶边）只画在主体上、颜色是纸色的 75%（白纸 → `#BFBFBF`）；
//   · 分界在尾巴带那一段断开（原版在带子经过的地方不画）；
//   · 尾巴带两条横线是 1 px 80% 黑（白纸上量到 `(50,50,50)`，淡黄纸上 `(50,47,16)`）；
//     **翻转的那一版只有一条**（靠缺口那条），原版 3×3 里 95/78 两个翻转项都是这样；
//   · 主体中央一条 75% 纸色的 2/2 虚折线；右边（尾巴外端）不描线；
//   · 尾巴带贴下沿的一项（stepAtBottom）整体上下翻转。
void drawNoWasteStep(QPainter &p, const LabelTile &tile, const QSize &box)
{
    const double wMm = qMax(1.0, tile.widthMm);
    const double hMm = qMax(1.0, tile.heightMm);
    const double s = qMax(0.1, qMin((box.width() - 10.0) / wMm, (box.height() - 10.0) / hMm));
    const double left = (box.width() - wMm * s) / 2.0;
    const double top = (box.height() - hMm * s) / 2.0;
    const bool flip = tile.stepAtBottom;
    auto X = [&](double mm) { return left + mm * s; };
    auto Y = [&](double mm) { return top + (flip ? hMm - mm : mm) * s; };

    const double body = qMax(1.0, wMm - qMax(0.0, tile.tailLengthMm));
    const double notch = hMm * 0.12;
    const double band = hMm * 0.24;

    const QColor paper = tile.paperColor;
    const QColor edge(0, 0, 0);               // 硬边：纯黑
    const QColor faint = tone(paper, 0.75);   // 近端边、虚折线：纸色 75%
    const QColor bandInk(0, 0, 0, 204);       // 尾巴带横线：80% 黑

    QPainterPath shape;
    shape.moveTo(X(0), Y(0));
    shape.lineTo(X(body), Y(0));
    shape.lineTo(X(body), Y(notch));
    shape.lineTo(X(wMm), Y(notch));
    shape.lineTo(X(wMm), Y(hMm));
    shape.lineTo(X(0), Y(hMm));
    shape.closeSubpath();

    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(Qt::NoPen);
    p.setBrush(paper);
    p.drawPath(shape);

    p.setPen(QPen(edge, 1.0));
    p.drawLine(QPointF(X(0), Y(0)), QPointF(X(0), Y(hMm)));        // 左边
    p.drawLine(QPointF(X(0), Y(hMm)), QPointF(X(wMm), Y(hMm)));    // 远端通宽边
    // 主体/尾巴分界：尾巴带经过的那一段空开，原版就是这样断开的。
    p.drawLine(QPointF(X(body), Y(0)), QPointF(X(body), Y(notch)));
    p.drawLine(QPointF(X(body), Y(notch + band)),
               QPointF(X(body), Y(hMm)));

    // 近端边（非翻转时是页顶那条）只画在主体上，纸色 75%。
    // 原版翻转项（95/78 各一）这条边整个没有，所以翻转时不画。
    if (!flip) {
        p.setPen(QPen(faint, 1.0));
        p.drawLine(QPointF(X(0), Y(0)), QPointF(X(body), Y(0)));
    }

    p.setPen(QPen(bandInk, 1.0));
    p.drawLine(QPointF(X(body), Y(notch)), QPointF(X(wMm), Y(notch))); // 靠缺口那条
    if (!flip) {
        p.drawLine(QPointF(X(body), Y(notch + band)),
                   QPointF(X(wMm), Y(notch + band)));              // 非翻转版才有第二条
    }

    // 主体中央的淡虚折线（只画在主体上）。原版白卡上量到 3 px 实 / 1 px 空。
    QPen dash(faint, 1.0, Qt::CustomDashLine);
    dash.setDashPattern({3.0, 1.0});
    p.setPen(dash);
    p.drawLine(QPointF(X(0), Y(hMm / 2.0)), QPointF(X(body), Y(hMm / 2.0)));
    p.restore();
}

QPixmap makePreview(const LabelTile &tile, const QSize &box)
{
    QPixmap pm(box);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    // 截图里每个缩略图是一张 200×100 的白卡，图案居中留 5 px。
    p.fillRect(QRect(0, 0, box.width(), box.height()), Qt::white);

    if (tile.kind == TileKind::Flag) {
        drawFlag(p, tile, box);
        p.end();
        return pm;
    }
    if (tile.kind == TileKind::WrapSheet) {
        drawWrapSheet(p, tile, box);
        p.end();
        return pm;
    }
    if (tile.kind == TileKind::NoWasteLoop) {
        drawNoWasteLoop(p, tile, box);
        p.end();
        return pm;
    }
    if (tile.kind == TileKind::NoWasteStep) {
        drawNoWasteStep(p, tile, box);
        p.end();
        return pm;
    }

    double scale = qMin((box.width() - 10.0) / qMax(1.0, tile.widthMm),
                        (box.height() - 10.0) / qMax(1.0, tile.heightMm));
    double w = tile.widthMm * scale;
    double h = tile.heightMm * scale;
    // 极窄耗材（3mm 封口贴）按真实比例会细成一根线，原版截图里也不是等比的。
    if (h > 0 && w < h * 0.22)
        w = h * 0.22;
    const QRectF paper((box.width() - w) / 2.0, (box.height() - h) / 2.0, w, h);

    const double radius = tile.rounded ? qMin(4.0, qMin(w, h) * 0.12) : 0.0;
    QPainterPath path;
    if (tile.kind == TileKind::Round)
        path.addEllipse(paper);
    else if (radius > 0.5)
        path.addRoundedRect(paper, radius, radius);
    else
        path.addRect(paper);

    // 白纸画深色轮廓；彩色纸面按截图不描深边。
    p.setPen(isWhite(tile.paperColor) ? QPen(QColor(0x3a, 0x3f, 0x45), 0.9) : QPen(Qt::NoPen));
    p.setBrush(tile.paperColor);
    p.drawPath(path);

    p.save();
    p.setClipPath(path);
    switch (tile.art) {
    case 1:
        drawSeal(p, paper);
        break;
    case 2:
        drawPriceTag(p, paper);
        break;
    case 3:
        drawCertificate(p, paper);
        break;
    case 4:
        drawCigarette(p, paper);
        break;
    default:
        break;
    }
    p.restore();

    p.end();
    return pm;
}

QString tileCaption(const LabelTile &tile)
{
    QString first = tile.sizeText;
    if (!tile.name.isEmpty())
        first += QStringLiteral("  ") + tile.name;
    if (tile.model.isEmpty())
        return first;
    return first + QStringLiteral("\n") + tile.model;
}

// 一张缩略图 = 白卡 + 下方两行说明。选中框只画在白卡四周，和截图一致。
class TileCell final : public QWidget {
public:
    explicit TileCell(const LabelTile &tile, QWidget *parent = nullptr)
        : QWidget(parent), tile_(tile), caption_(tileCaption(tile)), preview_(makePreview(tile, QSize(kCardW, kCardH)))
    {
        setFixedSize(kCardW, kCellH);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover, true);
    }

    void setChosen(bool chosen)
    {
        chosen_ = chosen;
        update();
    }

    const LabelTile &tile() const { return tile_; }
    std::function<void()> onClick;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.drawPixmap(0, 0, preview_);
        if (chosen_) {
            p.setRenderHint(QPainter::Antialiasing, false);
            p.setPen(QPen(QColor(0x1a, 0x7c, 0xc6), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(1, 1, kCardW - 2, kCardH - 2));
        } else if (hover_) {
            p.setRenderHint(QPainter::Antialiasing, false);
            p.setPen(QPen(QColor(0x9d, 0xc6, 0xe0), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(0.5, 0.5, kCardW - 1, kCardH - 1));
        }

        p.setFont(dialogFont(12));
        p.setPen(QColor(0x1f, 0x23, 0x28));
        const QStringList lines = caption_.split(QLatin1Char('\n'));
        int y = kCardH + kCaptionTop;
        for (const QString &line : lines) {
            p.drawText(QRect(0, y, kCardW, kCaptionLine),
                       Qt::AlignHCenter | Qt::AlignVCenter, line);
            y += kCaptionLine;
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && onClick)
            onClick();
    }

    void enterEvent(QEnterEvent *) override
    {
        hover_ = true;
        update();
    }

    void leaveEvent(QEvent *) override
    {
        hover_ = false;
        update();
    }

private:
    LabelTile tile_;
    QString caption_;
    QPixmap preview_;
    bool chosen_ = false;
    bool hover_ = false;
};

QStringList categories()
{
    return {QStringLiteral("常用标签"), QStringLiteral("平面标签"), QStringLiteral("商品价签"),
            QStringLiteral("烟草价签"), QStringLiteral("医药价签"), QStringLiteral("索引标签"),
            QStringLiteral("珠宝标签"), QStringLiteral("T型珠宝标签"), QStringLiteral("02F线缆标签"),
            QStringLiteral("双排线缆标签"), QStringLiteral("03F线缆标签"), QStringLiteral("T型线缆标签"),
            QStringLiteral("不浪费版线缆标签"), QStringLiteral("花色标签"), QStringLiteral("连续标签"),
            QStringLiteral("限定花色")};
}

QVector<LabelTile> tilesFor(const QString &category)
{
    if (category == QStringLiteral("02F线缆标签"))
        return cable02FTiles();
    if (category == QStringLiteral("03F线缆标签"))
        return cable03FTiles();
    if (category.contains(QStringLiteral("不浪费")))
        return noWasteTiles();
    if (category == QStringLiteral("常用标签"))
        return commonLabelTiles();
    if (category == QStringLiteral("平面标签")) {
        return {{QStringLiteral("40mm*30mm"), QString(), QStringLiteral("T53019"), 40, 30, QColor(255, 255, 255), true, 0, TileKind::Rect},
                {QStringLiteral("50mm*40mm"), QString(), QStringLiteral("T53025"), 50, 40, QColor(255, 255, 255), true, 0, TileKind::Rect},
                {QStringLiteral("60mm*40mm"), QString(), QStringLiteral("T53030"), 60, 40, QColor(255, 255, 255), true, 0, TileKind::Rect}};
    }
    if (category == QStringLiteral("商品价签")) {
        return {{QStringLiteral("30mm*20mm"), QString(), QString(), 30, 20, QColor(255, 255, 255), true, 2, TileKind::Rect},
                {QStringLiteral("40mm*25mm"), QString(), QString(), 40, 25, QColor(255, 255, 255), true, 2, TileKind::Rect},
                {QStringLiteral("38mm*70mm"), QString(), QString(), 38, 70, QColor(255, 255, 255), false, 2, TileKind::Rect}};
    }
    if (category.contains(QStringLiteral("线缆"))) {
        return {{QStringLiteral("3mm*85mm"), QString(), QStringLiteral("T53167"), 3, 85, QColor(255, 255, 255), true, 0, TileKind::Rect},
                {QStringLiteral("6mm*40mm"), QString(), QString(), 6, 40, QColor(255, 255, 255), true, 0, TileKind::Rect},
                {QStringLiteral("3mm*60mm"), QString(), QString(), 3, 60, QColor(255, 255, 255), true, 0, TileKind::Rect}};
    }
    if (category.contains(QStringLiteral("珠宝"))) {
        return {{QStringLiteral("12mm*30mm"), QString(), QString(), 12, 30, QColor(255, 255, 255), true, 5, TileKind::Round},
                {QStringLiteral("20mm*40mm"), QString(), QString(), 20, 40, QColor(255, 255, 255), true, 5, TileKind::Round}};
    }
    if (category == QStringLiteral("连续标签")) {
        return {{QStringLiteral("40mm*连续"), QString(), QString(), 40, 200, QColor(255, 255, 255), false, 0, TileKind::Rect},
                {QStringLiteral("50mm*连续"), QString(), QString(), 50, 200, QColor(255, 255, 255), false, 0, TileKind::Rect}};
    }
    return {{QStringLiteral("40mm*30mm"), QString(), QStringLiteral("T53019"), 40, 30, QColor(255, 255, 255), true, 0, TileKind::Rect},
            {QStringLiteral("40mm*60mm"), QString(), QStringLiteral("T53022"), 40, 60, QColor(255, 255, 255), true, 0, TileKind::Rect}};
}

LabelTile flagTile(const QString &model, double bodyW, double bodyH, double tailMm, double tailH,
                   const QColor &color, bool tailAtLeft = false)
{
    LabelTile t;
    t.model = model;
    t.widthMm = bodyW;
    t.heightMm = bodyH;
    t.tailLengthMm = tailMm;
    t.tailHeightMm = tailH;
    t.tailAtLeft = tailAtLeft;
    t.paperColor = color;
    t.kind = TileKind::Flag;
    t.sizeText = QStringLiteral("%1mm*%2mm+%3mm")
                     .arg(bodyH, 0, 'g', 3)
                     .arg(bodyW, 0, 'g', 3)
                     .arg(tailMm, 0, 'g', 3);
    // 折线实测在主体高度的中线；这里显式给出，绘制时不再依赖默认值。
    t.foldAtMm = bodyH / 2.0;
    // 画布上的旗形纸面：用户画布截图实测约 8 px（1 mm）圆角、外缘不描边。
    t.cornerRadiusMm = 1.0;
    t.drawBorder = false;
    return t;
}

} // namespace

QVector<LabelTile> commonLabelTiles()
{
    QVector<LabelTile> tiles;
    LabelTile seal;
    seal.sizeText = QStringLiteral("3mm*85mm");
    seal.name = QStringLiteral("封口贴");
    seal.model = QStringLiteral("T53167");
    seal.widthMm = 3;
    seal.heightMm = 85;
    seal.paperColor = QColor(0xb8, 0x27, 0x2d);
    seal.rounded = true;
    seal.art = 1;
    tiles.append(seal);

    LabelTile plain40x30;
    plain40x30.sizeText = QStringLiteral("40mm*30mm");
    plain40x30.model = QStringLiteral("T53019");
    plain40x30.widthMm = 40;
    plain40x30.heightMm = 30;
    plain40x30.rounded = true;
    tiles.append(plain40x30);

    LabelTile plain40x60;
    plain40x60.sizeText = QStringLiteral("40mm*60mm");
    plain40x60.model = QStringLiteral("T53022");
    plain40x60.widthMm = 40;
    plain40x60.heightMm = 60;
    plain40x60.rounded = true;
    tiles.append(plain40x60);

    LabelTile plain50x30;
    plain50x30.sizeText = QStringLiteral("50mm*30mm");
    plain50x30.model = QStringLiteral("T53028");
    plain50x30.widthMm = 50;
    plain50x30.heightMm = 30;
    plain50x30.rounded = true;
    tiles.append(plain50x30);

    // 截图里这块 50mm*30mm 是纯黄圆角、无型号：纸面色取样 #FFF000。
    LabelTile yellow;
    yellow.sizeText = QStringLiteral("50mm*30mm");
    yellow.widthMm = 50;
    yellow.heightMm = 30;
    yellow.paperColor = QColor(0xff, 0xf0, 0x00);
    yellow.rounded = true;
    tiles.append(yellow);

    LabelTile priceTag;
    priceTag.sizeText = QStringLiteral("38mm*70mm");
    priceTag.widthMm = 38;
    priceTag.heightMm = 70;
    priceTag.art = 2;
    tiles.append(priceTag);

    LabelTile certificate;
    certificate.sizeText = QStringLiteral("50mm*30mm");
    certificate.widthMm = 50;
    certificate.heightMm = 30;
    certificate.art = 3;
    tiles.append(certificate);

    LabelTile cigarette;
    cigarette.sizeText = QStringLiteral("50mm*30mm");
    cigarette.widthMm = 50;
    cigarette.heightMm = 30;
    cigarette.art = 4;
    tiles.append(cigarette);

    LabelTile round;
    round.sizeText = QStringLiteral("⌀50");
    round.widthMm = 50;
    round.heightMm = 50;
    round.kind = TileKind::Round;
    round.art = 5;
    tiles.append(round);

    return tiles;
}

QVector<LabelTile> labelTilesFor(const QString &category)
{
    return tilesFor(category);
}

QVector<LabelTile> cable02FTiles()
{
    // 顺序、型号、尺寸与 IL 的 BuildT50Plus02FCableKindVO 一致。
    // 前 9 项是用户截图里可见的；后 6 项来自同一方法的 PageModel，截图中被滚动区挡住。
    QVector<LabelTile> tiles;
    tiles.append(flagTile(QStringLiteral("T51021"), 38, 25, 40, 7.5, QColor(0xff, 0xff, 0xff)));
    tiles.append(flagTile(QStringLiteral("T51022"), 38, 25, 40, 7.5, QColor(0xff, 0x00, 0x00)));
    tiles.append(flagTile(QStringLiteral("T51023"), 38, 25, 40, 7.5, QColor(0xff, 0xf0, 0x00)));
    tiles.append(flagTile(QStringLiteral("T51024"), 38, 25, 40, 7.5, QColor(0x1d, 0x5d, 0xff)));
    tiles.append(flagTile(QStringLiteral("T51025"), 38, 25, 40, 7.5, QColor(0x00, 0xc0, 0x12)));
    tiles.append(flagTile(QStringLiteral("T51123"), 38, 25, 40, 7.5, QColor(0xfd, 0xf1, 0x50)));
    tiles.append(flagTile(QStringLiteral("T51124"), 38, 25, 40, 7.5, QColor(0x00, 0x74, 0xc2)));
    tiles.append(flagTile(QStringLiteral("T51125"), 38, 25, 40, 7.5, QColor(0x00, 0x99, 0x66)));
    tiles.append(flagTile(QStringLiteral("T51121"), 38, 25, 40, 7.5, QColor(0xff, 0xff, 0xff)));
    // 下面这些没有截图中可见的缩略图，纸面色只取白色，不臆造花色。
    tiles.append(flagTile(QStringLiteral("T51122"), 38, 25, 40, 7.5, QColor(0xff, 0xff, 0xff)));
    tiles.append(flagTile(QStringLiteral("T51133"), 38, 25, 40, 7.5, QColor(0xff, 0xff, 0xff)));
    tiles.append(flagTile(QStringLiteral("T81001"), 38, 25, 35, 7.5, QColor(0xff, 0xff, 0xff)));
    tiles.append(flagTile(QStringLiteral("T81002"), 38, 25, 35, 7.5, QColor(0xff, 0xff, 0xff)));
    tiles.append(flagTile(QStringLiteral("T81100"), 38, 25, 35, 7.5, QColor(0xff, 0xff, 0xff), true));
    tiles.append(flagTile(QStringLiteral("T81101"), 38, 25, 35, 7.5, QColor(0xff, 0xff, 0xff), true));
    return tiles;
}

QVector<LabelTile> cable03FTiles()
{
    // IL: TapeWidth 30 / TapeLength 45 / TapeTailLength 50。
    // 没有 03F 的截图，形状按 02F 同一 GeneralShape 家族等比放大；尾巴高度 9 mm 为推断值。
    QVector<LabelTile> tiles;
    const QStringList models = {QStringLiteral("T51029"), QStringLiteral("T51031"),
                                QStringLiteral("T51129"), QStringLiteral("T51131"),
                                QStringLiteral("T51132")};
    for (const QString &model : models)
        tiles.append(flagTile(model, 45, 30, 50, 9, QColor(0xff, 0xff, 0xff)));
    return tiles;
}

QVector<LabelTile> noWasteTiles()
{
    // 用户 2026-11-04 给的原版「新建」窗口截图（808×312）里这一栏只有 4 项，
    // 顺序是 45mm*65mm、38mm*60mm、73mm*25mm（淡黄）、73mm*25mm（白）。
    // 前两项是竖长片材，原版用的是同一张位图（截图上逐像素相同，见 drawWrapSheet）；
    // 73 的两项是环状展开图，只有纸色不同（见 drawNoWasteLoop）。
    // 型号原版这里不显示，留空。
    QVector<LabelTile> tiles;

    struct WrapSpec {
        const char *size;
        double pageW;
        double pageH;
    };
    const WrapSpec wraps[] = {
        {"45mm*65mm", 45, 65},
        {"38mm*60mm", 38, 60},
    };
    for (const WrapSpec &spec : wraps) {
        LabelTile tile;
        tile.sizeText = QString::fromUtf8(spec.size);
        tile.kind = TileKind::WrapSheet;
        tile.widthMm = spec.pageW;
        tile.heightMm = spec.pageH;
        tile.paperColor = QColor(0xff, 0xe1, 0x00);
        // 原版画布没有这一型的截图，按白纸开；不发明材质色。
        tile.canvasColor = QColor(0xff, 0xff, 0xff);
        tiles.append(tile);
    }

    // 73mm*25mm：尺寸文字照原版；原版点开后的画布量回是 78×25 mm
    // （ref-nowaste-canvas-original.png 底部尺寸文字写着 78 mm），所以页宽给 78。
    // 主体 38 + 尾巴 40，尾巴在页内——与 papers.json 的 (25,78) mp50_nw 记录一致。
    const QRgb loopColors[] = {0xfdf150, 0xffffff};
    for (QRgb color : loopColors) {
        LabelTile tile;
        tile.sizeText = QStringLiteral("73mm*25mm");
        tile.kind = TileKind::NoWasteLoop;
        tile.widthMm = 78;
        tile.heightMm = 25;
        tile.tailLengthMm = 40;
        tile.tailHeightMm = 7.5;
        tile.tailInPage = true;
        tile.foldAtMm = 12.5;
        tile.cornerRadiusMm = 1.0;
        tile.drawBorder = false;
        tile.noWastePaper = true;
        tile.paperColor = QColor::fromRgb(color);
        tile.canvasColor = QColor(0xff, 0xff, 0xff);
        tiles.append(tile);
    }

    // 原有的 9 项（原版 image-1 的 3×3 截图）：78mm*25mm ×6、95mm*30mm ×3。
    // 颜色按截图取样：白、红 #FF0000、淡黄 #FDF150、蓝 #1E60FF、绿 #00C012。
    // 尾巴长：78 页 40 mm、95 页 50 mm；带下沿 = 0.12+0.24 页高（25→9、30→10.8）；
    // 折线在页高一半（12.5 / 15）。最后两项原版是上下翻转的（stepAtBottom）。
    struct StepSpec {
        const char *size;
        double w;
        double h;
        QRgb color;
        bool flipped;
    };
    const StepSpec steps[] = {
        {"78mm*25mm", 78, 25, 0xffffff, false},
        {"78mm*25mm", 78, 25, 0xff0000, false},
        {"78mm*25mm", 78, 25, 0xfdf150, false},
        {"78mm*25mm", 78, 25, 0x1e60ff, false},
        {"78mm*25mm", 78, 25, 0x00c012, false},
        {"95mm*30mm", 95, 30, 0xffffff, false},
        {"95mm*30mm", 95, 30, 0xfdf150, false},
        {"95mm*30mm", 95, 30, 0xfdf150, true},
        {"78mm*25mm", 78, 25, 0xfdf150, true},
    };
    for (const StepSpec &spec : steps) {
        LabelTile tile;
        tile.sizeText = QString::fromUtf8(spec.size);
        tile.kind = TileKind::NoWasteStep;
        tile.widthMm = spec.w;
        tile.heightMm = spec.h;
        tile.tailLengthMm = spec.w > 80 ? 50 : 40;
        tile.tailInPage = true;
        tile.foldAtMm = spec.h / 2.0;
        tile.tailHeightMm = spec.h * 0.36;
        tile.cornerRadiusMm = 1.0;
        tile.drawBorder = false;
        tile.noWastePaper = true;
        tile.stepAtBottom = spec.flipped;
        tile.paperColor = QColor::fromRgb(spec.color);
        // 原版画布是白纸（95×30 画布截图里就是白形状），缩略图才上色。
        tile.canvasColor = QColor(0xff, 0xff, 0xff);
        tiles.append(tile);
    }
    return tiles;
}

NewLabelDialog::NewLabelDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(QStringLiteral("新建"));
    resize(1092, 645);
    setMinimumSize(900, 600);
    setSizeGripEnabled(false);
    setStyleSheet(QStringLiteral("QDialog { background:#ffffff; }"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    root->addWidget(buildBanner());
    root->addWidget(buildPrinterBar());

    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(buildSideBar());
    body->addWidget(buildTree());

    auto *right = new QVBoxLayout;
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(0);
    right->addWidget(buildGallery(), 1);
    right->addWidget(buildFooter());
    body->addLayout(right, 1);

    root->addLayout(body, 1);

    fillGallery(QStringLiteral("常用标签"));
}

QWidget *NewLabelDialog::buildBanner()
{
    return new BannerWidget(this);
}

QWidget *NewLabelDialog::buildPrinterBar()
{
    auto *bar = new QFrame(this);
    bar->setFixedHeight(45);
    bar->setStyleSheet(QStringLiteral(
        "background:#ffffff; border-bottom:1px solid #828790;"));

    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 40, 1);
    row->setSpacing(8);
    row->addStretch(1);

    auto *printerLabel = new QLabel(QStringLiteral("打印机(E):"), bar);
    printerLabel->setFont(dialogFont(13));
    printerLabel->setStyleSheet(QStringLiteral("color:#1f2328; background:transparent; border:none;"));
    row->addWidget(printerLabel);

    printer_ = new QComboBox(bar);
    printer_->setFixedSize(208, 26);
    printer_->setFont(dialogFont(13));
    printer_->setStyleSheet(QStringLiteral(
        "QComboBox { background:#ffffff; color:#1f2328; border:1px solid #7f8b96; padding:1px 5px; }"
        "QComboBox::drop-down { width:17px; border:none; }"));
    // 截图里下拉框的完整列表。
    printer_->addItem(QStringLiteral("HP220/CH203"));
    printer_->addItem(QStringLiteral("KP系列打印机"));
    printer_->addItem(QStringLiteral("SP系列打印机"));
    printer_->addItem(QStringLiteral("TP线号机系列"));
    printer_->addItem(QStringLiteral("TP2000打印机"));
    printer_->addItem(QStringLiteral("T50打印机"));
    printer_->addItem(QStringLiteral("T50/T80系列打印机"));
    printer_->addItem(QStringLiteral("BP/BA系列打印机"));
    printer_->setCurrentIndex(printer_->findText(QStringLiteral("T50/T80系列打印机")));
    row->addWidget(printer_, 0, Qt::AlignVCenter);

    connect(printer_, &QComboBox::currentIndexChanged, this, [this] {
        if (!category_.isEmpty())
            fillGallery(category_);
    });
    return bar;
}

QWidget *NewLabelDialog::buildSideBar()
{
    auto *bar = new QFrame(this);
    bar->setFixedWidth(100);
    bar->setStyleSheet(QStringLiteral("background:#99b4d1; border:none;"));

    auto *column = new QVBoxLayout(bar);
    column->setContentsMargins(4, 14, 4, 10);
    column->setSpacing(8);

    struct Entry {
        QString text;
        QString icon;
        QColor color;
    };
    const QVector<Entry> actions = {
        {QStringLiteral("新建"), QStringLiteral("text"), QColor(0x1a, 0x7c, 0xc6)},
        {QStringLiteral("打开"), QStringLiteral("image"), QColor(0x2e, 0x8b, 0x57)},
        {QStringLiteral("关闭"), QStringLiteral("frame"), QColor(0xd0, 0x2a, 0x1e)},
    };

    for (const Entry &entry : actions) {
        auto *button = new QToolButton(bar);
        button->setText(entry.text);
        button->setIcon(Theme::objectIcon(entry.icon, entry.color, 40));
        button->setIconSize(QSize(40, 40));
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setFont(dialogFont(13));
        button->setFixedSize(92, 80);
        button->setAutoRaise(true);
        button->setStyleSheet(QStringLiteral(
            "QToolButton { color:#1f2328; background:transparent; border:1px solid transparent; }"
            "QToolButton:hover { background:rgba(255,255,255,90); border-color:#7ea7c8; }"));
        if (entry.text == QStringLiteral("关闭"))
            connect(button, &QToolButton::clicked, this, &QDialog::reject);
        column->addWidget(button);
    }
    column->addStretch(1);
    return bar;
}

QWidget *NewLabelDialog::buildTree()
{
    tree_ = new QTreeWidget(this);
    tree_->setHeaderHidden(true);
    tree_->setFixedWidth(178);
    tree_->setIndentation(10);
    tree_->setRootIsDecorated(false);
    tree_->setFont(dialogFont(13));
    tree_->setStyleSheet(QStringLiteral(
        "QTreeWidget { background:#ffffff; border:none; border-right:1px solid #828790;"
        " padding-top:2px; }"
        "QTreeWidget::item { height:28px; border:1px solid transparent; }"
        "QTreeWidget::item:selected { background:#e2f6ff; color:#1f2328; border:1px solid #3299ff; }"));

    for (const QString &category : categories()) {
        auto *item = new QTreeWidgetItem(tree_);
        item->setText(0, category);
        item->setIcon(0, Theme::objectIcon(QStringLiteral("frame"), QColor(0x6b, 0x7a, 0x8c), 16));
    }
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        if (item)
            fillGallery(item->text(0));
    });
    tree_->setCurrentItem(tree_->topLevelItem(0));
    return tree_;
}

QWidget *NewLabelDialog::buildGallery()
{
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet(QStringLiteral("background:#f0f0f0;"));

    gridHost_ = new QWidget(scroll);
    gridHost_->setStyleSheet(QStringLiteral("background:#f0f0f0;"));
    grid_ = new QGridLayout(gridHost_);
    grid_->setContentsMargins(22, 3, 0, 0);
    grid_->setHorizontalSpacing(43);
    grid_->setVerticalSpacing(0);
    scroll->setWidget(gridHost_);
    return scroll;
}

QString NewLabelDialog::currentCategory() const
{
    return tree_ && tree_->currentItem() ? tree_->currentItem()->text(0) : category_;
}

void NewLabelDialog::fillGallery(const QString &category)
{
    if (!grid_ || !gridHost_)
        return;

    category_ = category;
    while (QLayoutItem *item = grid_->takeAt(0)) {
        delete item->widget();
        delete item;
    }

    const QVector<LabelTile> tiles = tilesFor(category);
    int index = 0;
    for (const LabelTile &tile : tiles) {
        auto *cell = new TileCell(tile, gridHost_);
        cell->onClick = [this, cell] {
            for (int i = 0; i < grid_->count(); ++i) {
                auto *other = static_cast<TileCell *>(grid_->itemAt(i)->widget());
                if (other)
                    other->setChosen(other == cell);
            }
            selectTile(cell->tile());
        };
        grid_->addWidget(cell, index / 3, index % 3, Qt::AlignLeft | Qt::AlignTop);
        ++index;
    }

    grid_->setColumnStretch(3, 1);
    grid_->setRowStretch(grid_->rowCount(), 1);
    if (!tiles.isEmpty())
        selectTile(tiles.first());
}

void NewLabelDialog::selectCategory(const QString &category)
{
    if (!tree_)
        return;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = tree_->topLevelItem(i);
        if (item->text(0) == category) {
            tree_->setCurrentItem(item);
            tree_->scrollToItem(item);
            return;
        }
    }
}

void NewLabelDialog::selectTile(const LabelTile &tile)
{
    selected_ = tile;
}

QWidget *NewLabelDialog::buildFooter()
{
    auto *footer = new QFrame(this);
    footer->setFixedHeight(83);
    footer->setStyleSheet(QStringLiteral(
        "background:#ffffff; border-top:1px solid #828790;"));

    auto *row = new QHBoxLayout(footer);
    row->setContentsMargins(9, 10, 7, 10);
    row->setSpacing(10);

    hint_ = new QLabel(QStringLiteral(
                           "注意：请保证当前所选择耗材规格与当前机器安装规格一致，否则打印效果出现偏差！"),
                       footer);
    hint_->setFont(dialogFont(13, true));
    hint_->setStyleSheet(QStringLiteral("color:#e60000; background:transparent; border:none;"));
    row->addWidget(hint_, 1, Qt::AlignTop | Qt::AlignLeft);

    // 截图里底部只有「确定」一个按钮，约 88×63，带蓝色焦点框。
    auto *ok = new QPushButton(QStringLiteral("确定"), footer);
    ok->setFont(dialogFont(14));
    ok->setFixedSize(88, 63);
    ok->setDefault(true);
    ok->setStyleSheet(QStringLiteral(
        "QPushButton { background:#e1e1e1; color:#000000; border:1px solid #0078d7; }"
        "QPushButton:hover { background:#ededed; }"
        "QPushButton:pressed { background:#d0d0d0; }"));
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    row->addWidget(ok, 0, Qt::AlignTop | Qt::AlignRight);
    return footer;
}

QString NewLabelDialog::selectedPrinter() const
{
    return printer_ ? printer_->currentText() : QStringLiteral("T50/T80系列打印机");
}
