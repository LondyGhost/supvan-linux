#include "symboldialog.h"

#include <QHBoxLayout>
#include <QHash>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QFont dialogFont(int pixelSize, bool bold = false)
{
    QFont f;
    f.setFamilies({QStringLiteral("Noto Sans CJK SC"), QStringLiteral("Source Han Sans SC"),
                   QStringLiteral("WenQuanYi Zen Hei"), QStringLiteral("Microsoft YaHei"),
                   QStringLiteral("DejaVu Sans")});
    f.setPixelSize(pixelSize);
    f.setBold(bold);
    return f;
}

} // namespace

SymbolDialog::SymbolDialog(const QVector<SymbolPath> &symbols, QWidget *parent, bool framesOnly)
    : QDialog(parent), symbols_(symbols)
{
    setWindowTitle(framesOnly ? QStringLiteral("插入装饰框") : QStringLiteral("插入符号"));
    resize(760, 560);
    setFont(dialogFont(12));

    // 只要框类（边框 / 特殊边框 / KatasymbolFrame）：给对象面板的「装饰框」用。
    if (framesOnly) {
        QVector<SymbolPath> kept;
        // 只收「边框 / 特殊边框」这两组（56 + 45 条）；KatasymbolFrame 是整版版式
        // （标题栏 + 分区那种），不是四周花边，混进来会让人更糊涂。
        for (const SymbolPath &s : symbols_) {
            if (s.category == QStringLiteral("边框") || s.category == QStringLiteral("特殊边框"))
                kept.push_back(s);
        }
        symbols_ = kept;
    }
    // 按分类把符号排在一起（原版资源名本身就带分类，这里只做稳定排序）。
    std::sort(symbols_.begin(), symbols_.end(), [](const SymbolPath &a, const SymbolPath &b) {
        // 「特殊边框」是带花边的，排在普通「边框」前面，选择器一打开就是它们。
        if (a.category != b.category) {
            if (a.category == QStringLiteral("特殊边框"))
                return true;
            if (b.category == QStringLiteral("特殊边框"))
                return false;
            return a.category < b.category;
        }
        return a.name < b.name;
    });
    for (int i = 0; i < symbols_.size(); ++i) {
        if (categories_.isEmpty() || categories_.last() != symbols_.at(i).category) {
            categories_ << symbols_.at(i).category;
            categoryRows_.push_back(i);
            categoryEnds_.push_back(i);
        } else {
            categoryEnds_.last() = i;
        }
    }

    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(10, 10, 10, 8);
    row->setSpacing(8);

    categoryList_ = new QListWidget(this);
    categoryList_->setFont(dialogFont(12));
    categoryList_->setFixedWidth(190);
    row->addWidget(categoryList_);

    auto *right = new QVBoxLayout;
    right->setSpacing(6);
    grid_ = new QListWidget(this);
    grid_->setViewMode(QListView::IconMode);
    grid_->setIconSize(QSize(48, 48));
    grid_->setGridSize(QSize(62, 66));
    grid_->setResizeMode(QListView::Adjust);
    grid_->setMovement(QListView::Static);
    grid_->setWordWrap(true);
    grid_->setFont(dialogFont(11));
    right->addWidget(grid_, 1);

    hint_ = new QLabel(this);
    hint_->setFont(dialogFont(11));
    hint_->setStyleSheet(QStringLiteral("color:#4c535c;"));
    right->addWidget(hint_);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto *ok = new QPushButton(QStringLiteral("确定"), this);
    ok->setDefault(true);
    ok->setFixedWidth(96);
    auto *cancel = new QPushButton(QStringLiteral("取消"), this);
    cancel->setFixedWidth(96);
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    right->addLayout(buttons);
    row->addLayout(right, 1);

    // 分类切换 → 重画那一页的缩略图（只画当前分类，3330 个不会一次性铺满内存）。
    connect(categoryList_, &QListWidget::currentRowChanged, this, [this](int rowIndex) {
        fillGrid(rowIndex);
    });
    connect(grid_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) { accept(); });
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

    fillCategories();
    categoryList_->setCurrentRow(0);
}

QPixmap SymbolDialog::thumbnail(const SymbolPath &symbol, int px)
{
    QPixmap pix(px, px);
    pix.fill(Qt::white);
    QPainter painter(&pix);
    drawSymbol(painter, symbol, QRectF(1, 1, px - 2, px - 2), QColor(0, 0, 0));
    painter.end();
    return pix;
}

void SymbolDialog::fillCategories()
{
    categoryList_->clear();
    for (int i = 0; i < categories_.size(); ++i) {
        const int count = categoryEnds_.at(i) - categoryRows_.at(i) + 1;
        auto *item = new QListWidgetItem(QStringLiteral("%1（%2）").arg(categories_.at(i)).arg(count));
        item->setData(Qt::UserRole, i);
        categoryList_->addItem(item);
    }
}

void SymbolDialog::fillGrid(int categoryRow)
{
    grid_->clear();
    selected_ = -1;
    if (categoryRow < 0 || categoryRow >= categories_.size()) {
        hint_->clear();
        return;
    }
    const int first = categoryRows_.at(categoryRow);
    const int last = categoryEnds_.at(categoryRow);
    // 同一缩略图缓存：重复打开同一个分类不用重画。
    static QHash<QString, QPixmap> cache;
    for (int i = first; i <= last; ++i) {
        const SymbolPath &symbol = symbols_.at(i);
        const QString key = symbol.category + QLatin1Char('|') + symbol.name;
        if (!cache.contains(key))
            cache.insert(key, thumbnail(symbol, 48));
        auto *item = new QListWidgetItem(QIcon(cache.value(key)), symbol.name);
        item->setData(Qt::UserRole, i);
        item->setToolTip(QStringLiteral("%1 / %2").arg(symbol.category, symbol.name));
        grid_->addItem(item);
    }
    hint_->setText(QStringLiteral("分类「%1」共 %2 个；双击或选中后点「确定」插入到页面中央")
                       .arg(categories_.at(categoryRow))
                       .arg(last - first + 1));
}

void SymbolDialog::accept()
{
    if (QListWidgetItem *item = grid_->currentItem())
        selected_ = item->data(Qt::UserRole).toInt();
    if (selected_ < 0) {
        hint_->setText(QStringLiteral("先在上面选一个符号"));
        return;
    }
    QDialog::accept();
}
