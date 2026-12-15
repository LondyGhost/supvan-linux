#include "markdialog.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QListWidget>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

// CreatePathPreview 的复刻参数：ImageList 90×90（IL 实证），可绘区=90-10=80
//（四边 5px），抗锯齿、黑实心、透明底。
constexpr int kPreviewPx = 90;
constexpr int kPreviewMarginPx = 5;
constexpr int kButtonHeight = 23;  // InitNavButtons set_Height(23)
constexpr int kStripHeight = 29;   // panelButtons 531×29 @ (8,13)

QIcon makePreview(const SymbolPath &symbol)
{
    QPixmap pm(kPreviewPx, kPreviewPx);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    drawSymbol(p, symbol, QRectF(kPreviewMarginPx, kPreviewMarginPx,
                                 kPreviewPx - 2 * kPreviewMarginPx,
                                 kPreviewPx - 2 * kPreviewMarginPx),
               QColor(0, 0, 0));
    p.end();
    return QIcon(pm);
}

} // namespace

MarkDialog::MarkDialog(const QVector<MarkCategory> &categories, QWidget *parent)
    : QDialog(parent)
    , categories_(categories)
{
    setWindowTitle(QStringLiteral("标识"));
    // 原版 ClientSize=(591,512)（IL 实证），外框按 Win10 估算（同序号对话框 +16/+39）；
    // MinimumSize=(367,406) 因固定尺寸一并作废。
    setFixedSize(607, 551);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(9, 14, 9, 11);
    layout->setSpacing(5);

    // ---- 分类按钮行。原版：按钮逐个排进 panelButtons（x=5 起、间距 5、高 23、
    // 宽=MeasureString+24），超出面板的部分靠一条 1px 高的隐形 HScrollBar 滚动，
    // ◀▶ 两个 PictureBox 驱动它。这里用 QScrollArea 等价实现（横向滚动条隐藏）。
    auto *stripRow = new QHBoxLayout;
    stripRow->setSpacing(4);
    buttonStrip_ = new QScrollArea(this);
    buttonStrip_->setFrameShape(QFrame::NoFrame);
    buttonStrip_->setWidgetResizable(true);
    buttonStrip_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    buttonStrip_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    buttonStrip_->setFocusPolicy(Qt::NoFocus);
    buttonStrip_->setFixedHeight(kStripHeight);
    auto *stripContent = new QWidget;
    auto *stripLayout = new QHBoxLayout(stripContent);
    stripLayout->setContentsMargins(5, 3, 5, 3);
    stripLayout->setSpacing(5);
    for (int i = 0; i < categories_.size(); ++i) {
        auto *btn = new QPushButton(categories_.at(i).title, stripContent);
        btn->setFixedHeight(kButtonHeight);
        connect(btn, &QPushButton::clicked, this, [this, i] { selectCategory(i); });
        stripLayout->addWidget(btn);
        categoryButtons_.append(btn);
    }
    buttonStrip_->setWidget(stripContent);
    stripRow->addWidget(buttonStrip_, 1);
    leftArrow_ = new QToolButton(this);
    leftArrow_->setArrowType(Qt::LeftArrow);
    leftArrow_->setAutoRaise(true);
    leftArrow_->setFixedSize(20, 20);
    rightArrow_ = new QToolButton(this);
    rightArrow_->setArrowType(Qt::RightArrow);
    rightArrow_->setAutoRaise(true);
    rightArrow_->setFixedSize(20, 20);
    stripRow->addWidget(leftArrow_);
    stripRow->addWidget(rightArrow_);
    layout->addLayout(stripRow);

    connect(leftArrow_, &QToolButton::clicked, this, [this] { scrollButtons(-1); });
    connect(rightArrow_, &QToolButton::clicked, this, [this] { scrollButtons(+1); });
    // 可用状态跟随滚动条（原版 HScrollBar1_ValueChanged 尾部：左=Value>0、
    // 右=Value<Maximum；仅初始一瞬与原版不同——原版初始两个都亮）。
    connect(buttonStrip_->horizontalScrollBar(), &QScrollBar::valueChanged, this,
            &MarkDialog::updateArrows);
    connect(buttonStrip_->horizontalScrollBar(), &QScrollBar::rangeChanged, this,
            [this](int, int) { updateArrows(); });

    // ---- 缩略图列表（listViewTagMark 574×380 @ (8,48)：单选、无多选）。
    list_ = new QListWidget(this);
    list_->setViewMode(QListView::IconMode);
    list_->setIconSize(QSize(kPreviewPx, kPreviewPx));
    list_->setMovement(QListView::Static);
    list_->setResizeMode(QListView::Adjust);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setFixedHeight(380);
    layout->addWidget(list_);

    // ---- 空心填充（chkFillMode「空心填充」@ (9,434)，仅影响插入的对象）。
    hollow_ = new QCheckBox(QStringLiteral("空心填充"), this);
    layout->addWidget(hollow_);

    layout->addStretch(1);

    // ---- 右下 插入(&I)/完成（原版 (442,477)/(514,477) 各 68×24、间距 4）。
    auto *buttonRow = new QHBoxLayout;
    buttonRow->setSpacing(4);
    buttonRow->addStretch(1);
    auto *insertBtn = new QPushButton(QStringLiteral("插入(&I)"), this);
    insertBtn->setFixedSize(68, 24);
    auto *closeBtn = new QPushButton(QStringLiteral("完成"), this);
    closeBtn->setFixedSize(68, 24);
    buttonRow->addWidget(insertBtn);
    buttonRow->addWidget(closeBtn);
    layout->addLayout(buttonRow);

    connect(insertBtn, &QPushButton::clicked, this, [this] {
        const QListWidgetItem *item = list_->currentItem();
        if (!item)
            return;  // 原版无选中时的行为未取证：不动作
        const int row = item->data(Qt::UserRole).toInt();
        if (row < 0 || row >= categories_.at(category_).symbols.size())
            return;
        emit insertRequested(categories_.at(category_).symbols.at(row),
                             hollow_->isChecked());
    });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    // 原版 Load：第 0 类选中并灌列表（初始白底实证于 InitNavButtons IL 173-207）。
    selectCategory(0);
}

void MarkDialog::selectCategory(int index)
{
    if (index < 0 || index >= categories_.size())
        return;
    category_ = index;
    // 选中类白底、其余浅灰（InitNavButtons 初始态；点击处理按此推定）。
    for (int i = 0; i < categoryButtons_.size(); ++i) {
        categoryButtons_.at(i)->setStyleSheet(i == index
            ? QStringLiteral("QPushButton { background-color: white; }")
            : QStringLiteral("QPushButton { background-color: lightgray; }"));
    }
    list_->clear();
    const MarkCategory &cat = categories_.at(index);
    for (int row = 0; row < cat.symbols.size(); ++row) {
        const SymbolPath &symbol = cat.symbols.at(row);
        // 原版 ImageKey="分类-名称"、Text=符号名（中文模式）；ImageList 全程缓存，
        // 这里每次重画（单类最多几百个 90×90 小路径，代价可忽略）。
        auto *item = new QListWidgetItem(makePreview(symbol), symbol.name);
        item->setData(Qt::UserRole, row);
        list_->addItem(item);
    }
}

void MarkDialog::scrollButtons(int direction)
{
    QScrollBar *bar = buttonStrip_->horizontalScrollBar();
    const int current = bar->value();
    int target = current;
    if (direction < 0) {
        // pcbLeft_Click：从右往左找第一个 x < 当前值的按钮，滚到它的 x；
        // 滚到第一个按钮（原版 x==5）时归 0；找不到归 0。
        target = 0;
        for (int i = categoryButtons_.size() - 1; i >= 0; --i) {
            const QPushButton *btn = categoryButtons_.at(i);
            if (btn->geometry().x() < current) {
                target = (i == 0) ? 0 : btn->geometry().x();
                break;
            }
        }
    } else {
        // pcbRight_Click：从左往右找第一个 x > 当前值的按钮，滚到它的右缘
        //（x+宽，IL 74-83 的怪公式照录）；找不到停在 Maximum。
        target = bar->maximum();
        for (const QPushButton *btn : categoryButtons_) {
            if (btn->geometry().x() > current) {
                target = btn->geometry().x() + btn->width();
                break;
            }
        }
    }
    bar->setValue(qBound(bar->minimum(), target, bar->maximum()));
}

void MarkDialog::updateArrows()
{
    const QScrollBar *bar = buttonStrip_->horizontalScrollBar();
    leftArrow_->setEnabled(bar->value() > 0);
    rightArrow_->setEnabled(bar->value() < bar->maximum());
}
