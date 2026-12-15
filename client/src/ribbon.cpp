#include "ribbon.h"

#include "theme.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

QFont ribbonFont(int pixelSize, bool bold = false)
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

QFrame *separator(QWidget *parent)
{
    auto *line = new QFrame(parent);
    line->setFrameShape(QFrame::VLine);
    line->setFrameShadow(QFrame::Plain);
    line->setStyleSheet(QStringLiteral("color:#c9ced6;"));
    return line;
}

} // namespace

Ribbon::Ribbon(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("ribbon"));
    setAutoFillBackground(false);

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(4, 3, 4, 3);
    root->setSpacing(2);

    root->addWidget(buildGroup(QStringLiteral("打印"), {
        {QStringLiteral("print.open"), QStringLiteral("打印"), QStringLiteral("printer")},
    }));
    root->addWidget(separator(this));
    root->addWidget(buildGroup(QStringLiteral("材料"), {
        {QStringLiteral("material.size"), QStringLiteral("标签尺寸"), QStringLiteral("frame")},
        {QStringLiteral("material.landscape"), QStringLiteral("横向"), QStringLiteral("paperlandscape")},
        {QStringLiteral("material.portrait"), QStringLiteral("纵向"), QStringLiteral("paperportrait")},
    }));
    root->addWidget(separator(this));
    root->addWidget(buildGroup(QStringLiteral("文本"), {
        // 字体/字号不再走按钮挂菜单（B1，§10.43）：原版这两样是文本组里
        // 的真控件（comboBoxFontFamilies / comboBoxFontSize + tsbIncrease /
        // tsbDiscrease 上下箭头），由 MainWindow::buildTextFontControls 塞进
        // groupRow("文本")，排在加粗/倾斜/下划线前面。
        {QStringLiteral("text.bold"), QStringLiteral("加粗"), QStringLiteral("mark")},
        {QStringLiteral("text.italic"), QStringLiteral("倾斜"), QStringLiteral("curve")},
        {QStringLiteral("text.underline"), QStringLiteral("下划线"), QStringLiteral("line")},
        // 字效（§10.45，2026-11-25 用户整条 ribbon 截图订正）：原版文本组
        // 没有独立「颜色」钮，A▾ 是「字效」下拉（8 项，MainWindow 挂菜单）。
        {QStringLiteral("text.effect"), QStringLiteral("字效"), QStringLiteral("text")},
        // A7 其余项（§10.46，布点未取证）：REA 葡语表有 Sobrescrito/Subscrito
        //（上下标）、Espaçamento de caracteres（字间距）、Quebra automática
        // de linha（自动换行）等串佐证；控件布点与档位是合理重构。
        {QStringLiteral("text.script"), QStringLiteral("上下标"), QStringLiteral("text")},
        {QStringLiteral("text.spacing"), QStringLiteral("字间距"), QStringLiteral("alignobjects")},
        {QStringLiteral("text.lspacing"), QStringLiteral("行间距"), QStringLiteral("valign")},
        {QStringLiteral("text.wrap"), QStringLiteral("自动换行"), QStringLiteral("square")},
    }));
    root->addWidget(separator(this));
    root->addWidget(buildGroup(QStringLiteral("布局"), {
        {QStringLiteral("layout.table"), QStringLiteral("表格"), QStringLiteral("table")},
        {QStringLiteral("layout.barcode"), QStringLiteral("条码"), QStringLiteral("barcode")},
        {QStringLiteral("layout.image"), QStringLiteral("图片"), QStringLiteral("image")},
        {QStringLiteral("layout.datetime"), QStringLiteral("日期"), QStringLiteral("datetime")},
    }));
    root->addWidget(separator(this));
    root->addWidget(buildGroup(QStringLiteral("表格"), {
        {QStringLiteral("table.row"), QStringLiteral("插入行"), QStringLiteral("excel")},
        {QStringLiteral("table.col"), QStringLiteral("插入列"), QStringLiteral("excel")},
        {QStringLiteral("table.merge"), QStringLiteral("合并"), QStringLiteral("table")},
        {QStringLiteral("table.split"), QStringLiteral("拆分"), QStringLiteral("frame")},
    }));
    root->addWidget(separator(this));
    root->addWidget(buildGroup(QStringLiteral("对齐"), {
        {QStringLiteral("align.left"), QStringLiteral("左对齐"), QStringLiteral("line")},
        {QStringLiteral("align.center"), QStringLiteral("居中"), QStringLiteral("symbol")},
        {QStringLiteral("align.vcenter"), QStringLiteral("上下居中"), QStringLiteral("valign")},
        {QStringLiteral("align.right"), QStringLiteral("右对齐"), QStringLiteral("line")},
        {QStringLiteral("align.flip"), QStringLiteral("翻转"), QStringLiteral("quicktag")},
    }));
    root->addWidget(separator(this));
    // 剪切框组（2026-12-09，原版 PaintToolbarGroupShearBox 五工具钮还原）：
    // 矩形/圆角矩形/椭圆/三角/圆形剪切框（原文 tsbRectangle 等 .Text）。
    // 原版同组的「转换成剪切框/添加剪切框/边饰」三钮不挂（原型剪切框 = 占位
    // 框口径，无路径可转换，文档注明）。显隐开关 = 视图→工具栏→剪切框
    //（view/toolbar.shearbox，QSettings，同材料/文本组）。
    root->addWidget(buildGroup(QStringLiteral("剪切框"), {
        {QStringLiteral("shear.rect"), QStringLiteral("矩形剪切框"), QStringLiteral("frame")},
        {QStringLiteral("shear.roundrect"), QStringLiteral("圆角矩形剪切框"), QStringLiteral("frame")},
        {QStringLiteral("shear.ellipse"), QStringLiteral("椭圆剪切框"), QStringLiteral("curve")},
        {QStringLiteral("shear.triangle"), QStringLiteral("三角剪切框"), QStringLiteral("frame")},
        {QStringLiteral("shear.fillpie"), QStringLiteral("圆形剪切框"), QStringLiteral("symbol")},
    }));

    root->addStretch(1);
    root->addWidget(buildBrand());
}

QWidget *Ribbon::buildGroup(const QString &title, const QVector<Item> &items)
{
    auto *group = new QWidget(this);
    auto *column = new QVBoxLayout(group);
    column->setContentsMargins(4, 2, 4, 1);
    column->setSpacing(0);

    auto *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(1);
    for (const Item &item : items) {
        auto *button = new QToolButton(group);
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setAutoRaise(true);
        button->setIconSize(QSize(22, 22));
        button->setIcon(Theme::objectIcon(item.iconId, Theme::iconStroke(), 22));
        button->setText(item.label);
        button->setFont(ribbonFont(11));
        button->setFixedWidth(56);
        button->setCursor(Qt::PointingHandCursor);
        // 方向两枚是互斥的「状态」按钮（原版 PaintToolbarGroupPage tsbVertical/Horizontal）：
        // 按下的那枚按原版截图画浅蓝底蓝框，tooltip 用原版原文「纸张垂直（纵向）」等。
        // 按下态由 MainWindow::syncOrientationButtons 维护，这里只管长得像。
        const QString id = item.id;
        if (id == QLatin1String("material.landscape") || id == QLatin1String("material.portrait")) {
            button->setCheckable(true);
            button->setToolTip(id == QLatin1String("material.landscape")
                                   ? QStringLiteral("纸张水平（横向）")
                                   : QStringLiteral("纸张垂直（纵向）"));
            button->setStyleSheet(QStringLiteral(
                "QToolButton:checked{background:#cce8ff;border:1px solid #7ea7c8;border-radius:2px;}"));
        }
        connect(button, &QToolButton::clicked, this, [this, id] { emit commandTriggered(id); });
        buttons_.insert(id, button);
        row->addWidget(button);
    }
    groupRows_.insert(title, row);
    groups_.insert(title, group);
    column->addLayout(row, 1);

    auto *caption = new QLabel(title, group);
    caption->setAlignment(Qt::AlignCenter);
    caption->setFont(ribbonFont(10));
    caption->setStyleSheet(QStringLiteral("color:#4c535c;"));
    column->addWidget(caption);
    return group;
}

QWidget *Ribbon::buildBrand()
{
    auto *brand = new QWidget(this);
    brand->setFixedWidth(132);
    brand->setMinimumHeight(64);
    auto *layout = new QVBoxLayout(brand);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *label = new QLabel(QStringLiteral("SUPVAN"), brand);
    label->setAlignment(Qt::AlignCenter);
    label->setFont(ribbonFont(20, true));
    label->setStyleSheet(QStringLiteral("color:#ffffff; background: transparent;"));
    layout->addWidget(label);
    brand->setStyleSheet(QStringLiteral(
        "background: qlineargradient(x1:0, y1:0, x2:1, y2:1,"
        " stop:0 #1a7cc6, stop:1 #3fb2e6); border-radius: 3px;"));
    return brand;
}

QToolButton *Ribbon::button(const QString &id) const
{
    return buttons_.value(id, nullptr);
}

void Ribbon::setChecked(const QString &id, bool checked)
{
    if (QToolButton *b = button(id))
        b->setChecked(checked);
}

QSize Ribbon::sizeHint() const
{
    // 截图里功能区（含标签条）从 y=23 到 y=142，约 120 px 高。
    return QSize(1200, 120);
}

void Ribbon::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    QLinearGradient g(0, 0, 0, height());
    g.setColorAt(0.0, Theme::ribbonBand());
    g.setColorAt(1.0, Theme::ribbonBack());
    p.fillRect(rect(), g);
    p.setPen(QPen(Theme::paneBorder(), 1));
    p.drawLine(0, height() - 1, width(), height() - 1);
}
