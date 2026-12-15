#include "excelbinddialog.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

QFont excelFont(int pixelSize, bool bold = false)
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

ExcelBindDialog::ExcelBindDialog(const ExcelTable &table, const QString &currentColumn,
                                 QWidget *parent)
    : QDialog(parent), table_(table)
{
    setWindowTitle(QStringLiteral("Excel 数据绑定"));
    resize(720, 460);
    setFont(excelFont(12));

    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(10, 10, 10, 8);
    row->setSpacing(10);

    auto *left = new QVBoxLayout;
    left->setSpacing(6);
    left->addWidget(new QLabel(QStringLiteral("列（表头）："), this));
    columns_ = new QListWidget(this);
    columns_->setFont(excelFont(12));
    columns_->setFixedWidth(200);
    for (int i = 0; i < table_.headers.size(); ++i) {
        const QString header = table_.headers.at(i);
        columns_->addItem(header.isEmpty() ? QStringLiteral("（第 %1 列）").arg(i + 1) : header);
    }
    left->addWidget(columns_, 1);
    row->addLayout(left);

    auto *right = new QVBoxLayout;
    right->setSpacing(6);
    right->addWidget(new QLabel(QStringLiteral("数据预览："), this));
    preview_ = new QTableWidget(this);
    preview_->setFont(excelFont(12));
    preview_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    const int previewRows = qMin(8, table_.rows.size());
    preview_->setRowCount(previewRows);
    preview_->setColumnCount(table_.headers.size());
    QStringList headers;
    for (int i = 0; i < table_.headers.size(); ++i)
        headers << (table_.headers.at(i).isEmpty() ? QStringLiteral("列%1").arg(i + 1)
                                                   : table_.headers.at(i));
    preview_->setHorizontalHeaderLabels(headers);
    preview_->verticalHeader()->setVisible(false);
    for (int r = 0; r < previewRows; ++r) {
        for (int c = 0; c < table_.headers.size(); ++c) {
            const QStringList &dataRow = table_.rows.at(r);
            preview_->setItem(r, c, new QTableWidgetItem(c < dataRow.size() ? dataRow.at(c)
                                                                            : QString()));
        }
    }
    preview_->resizeColumnsToContents();
    right->addWidget(preview_, 1);

    autoAssign_ = new QCheckBox(
        QStringLiteral("按画布对象从上到下自动分配（第 1 列给最上面的对象，依此类推）"), this);
    autoAssign_->setFont(excelFont(11));
    right->addWidget(autoAssign_);

    hint_ = new QLabel(this);
    hint_->setFont(excelFont(11));
    hint_->setStyleSheet(QStringLiteral("color:#4c535c;"));
    hint_->setText(QStringLiteral("共 %1 行数据；选一列后点「确定」，把画布上选中的对象绑到该列，"
                                  "并显示第 1 行的值")
                       .arg(table_.rows.size()));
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

    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

    // 已经绑过列的对象：默认选中它原来那一列。
    const int current = table_.columnIndex(currentColumn);
    columns_->setCurrentRow(current >= 0 ? current : 0);
    column_ = current >= 0 ? current : 0;
    connect(columns_, &QListWidget::currentRowChanged, this,
            [this](int rowIndex) { column_ = rowIndex; });
}

QString ExcelBindDialog::selectedColumn() const
{
    if (column_ < 0 || column_ >= table_.headers.size())
        return QString();
    return table_.headers.at(column_);
}

bool ExcelBindDialog::autoAssign() const
{
    return autoAssign_ != nullptr && autoAssign_->isChecked();
}

void ExcelBindDialog::accept()
{
    if (column_ < 0 || column_ >= table_.headers.size()) {
        hint_->setText(QStringLiteral("先在上面选一列"));
        return;
    }
    QDialog::accept();
}
