#include "tablepropertydialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QVBoxLayout>

namespace {

// 行/列数写回（口径同原版 ChangeTableRowsColumns：差值 → AddRows/删行，尾部
// 增删）。分数向量同步：加行 → 旧行整体缩 oldCount/newCount、新行各占
// 1/newCount（Σ=1，相对比例不变）；删行 → 余行重归一摊回整框（自定口径）。
void resizeAxis(QVector<double> *fracs, int oldCount, int newCount)
{
    newCount = qMax(1, newCount);
    QVector<double> next;
    if (fracs->isEmpty()) {
        // 原 = 均分：直接按新 count 均分。
        for (int i = 0; i < newCount; ++i)
            next.append(1.0 / newCount);
    } else if (newCount >= oldCount) {
        const double k = double(oldCount) / double(newCount);
        for (int i = 0; i < oldCount; ++i)
            next.append(fracs->at(i) * k);
        for (int i = oldCount; i < newCount; ++i)
            next.append(1.0 / newCount);
    } else {
        for (int i = 0; i < newCount; ++i)
            next.append(fracs->at(i));
        double sum = 0.0;
        for (double f : next)
            sum += f;
        if (sum > 0)
            for (double &f : next)
                f /= sum;
    }
    *fracs = next;
}

// 行优先单元数组按新行列数取值：越界（被删的行/列）丢弃，新增补空串。
void resizeCells(QVector<QString> *cells, int oldRows, int oldCols, int rows, int cols)
{
    QVector<QString> next;
    next.reserve(rows * cols);
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c)
            next.append((r < oldRows && c < oldCols) ? cells->at(r * oldCols + c)
                                                     : QString());
    *cells = next;
}

} // namespace

TablePropertyDialog::TablePropertyDialog(const CanvasItem &item, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("表格属性"));

    auto *form = new QFormLayout;
    tabWidth_ = new QDoubleSpinBox(this);
    tabWidth_->setRange(5.0, 500.0);
    tabWidth_->setDecimals(1);
    tabWidth_->setSuffix(QStringLiteral(" mm"));
    tabWidth_->setValue(qBound(5.0, item.boxMm.width(), 500.0));
    tabHeight_ = new QDoubleSpinBox(this);
    tabHeight_->setRange(5.0, 500.0);
    tabHeight_->setDecimals(1);
    tabHeight_->setSuffix(QStringLiteral(" mm"));
    tabHeight_->setValue(qBound(5.0, item.boxMm.height(), 500.0));
    nudRowNum_ = new QSpinBox(this);
    nudRowNum_->setRange(1, 99);
    nudRowNum_->setValue(qMax(1, item.rows));
    nudColumnNum_ = new QSpinBox(this);
    nudColumnNum_->setRange(1, 99);
    nudColumnNum_->setValue(qMax(1, item.cols));
    // LibCore LineStyle 成员序：None/Solid/Dash/Dot/DashDot/DashDotDot。语料里
    // 只有「（无）」有显示名串，其余中文文案自定。
    cmbLineStyle_ = new QComboBox(this);
    cmbLineStyle_->addItems({QStringLiteral("（无）"), QStringLiteral("实线"),
                             QStringLiteral("虚线"), QStringLiteral("点线"),
                             QStringLiteral("点划线"), QStringLiteral("双点划线")});
    cmbLineStyle_->setCurrentIndex(qBound(0, item.lineStyle, 5));
    nudLineWidht_ = new QDoubleSpinBox(this);
    nudLineWidht_->setRange(0.05, 5.0);
    nudLineWidht_->setDecimals(2);
    nudLineWidht_->setSingleStep(0.05);
    nudLineWidht_->setSuffix(QStringLiteral(" mm"));
    nudLineWidht_->setValue(qBound(0.05, item.strokeMm, 5.0));
    cbKeepSize_ = new QCheckBox(QStringLiteral("保持尺寸"), this);
    cbKeepSize_->setChecked(item.keepBounds);
    cbPrint_ = new QCheckBox(QStringLiteral("打印该表格"), this);
    cbPrint_->setChecked(item.printed);

    form->addRow(QStringLiteral("宽度"), tabWidth_);
    form->addRow(QStringLiteral("高度"), tabHeight_);
    form->addRow(QStringLiteral("行数"), nudRowNum_);
    form->addRow(QStringLiteral("列数"), nudColumnNum_);
    form->addRow(QStringLiteral("线型"), cmbLineStyle_);
    form->addRow(QStringLiteral("线宽"), nudLineWidht_);
    form->addRow(QString(), cbKeepSize_);
    form->addRow(QString(), cbPrint_);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(buttons);
}

void TablePropertyDialog::applyTo(CanvasItem *item) const
{
    const double oldW = item->boxMm.width();
    const double oldH = item->boxMm.height();
    const double w = tabWidth_->value();
    const double h = tabHeight_->value();
    const int rows = nudRowNum_->value();
    const int cols = nudColumnNum_->value();

    // IsKeepTableBounds（cbKeepSize）写回口径（自定，原版行为未取证）：
    // 勾选 =「保持表格边界」→ 盒子用输入值、行列分数不变（格子随盒等比缩放）；
    // 不勾 → 单元毫米尺寸不变、盒子按单元尺寸加长（输入 < 单元和时取单元和），
    // 盒比单元和大出的差额并入最后一行/列。
    if (cbKeepSize_->isChecked()) {
        item->boxMm = QRectF(item->boxMm.topLeft(), QSizeF(w, h));
    } else {
        QVector<double> colF = item->colFracs;
        QVector<double> rowF = item->rowFracs;
        if (colF.isEmpty())
            for (int i = 0; i < item->cols; ++i)
                colF.append(1.0 / item->cols);
        if (rowF.isEmpty())
            for (int i = 0; i < item->rows; ++i)
                rowF.append(1.0 / item->rows);
        double sumColMm = 0.0;
        double sumRowMm = 0.0;
        for (double f : colF)
            sumColMm += f * oldW;
        for (double f : rowF)
            sumRowMm += f * oldH;
        const double w2 = qMax(w, sumColMm);
        const double h2 = qMax(h, sumRowMm);
        item->boxMm = QRectF(item->boxMm.topLeft(), QSizeF(w2, h2));
        for (double &f : colF)
            f = f * oldW / w2;
        for (double &f : rowF)
            f = f * oldH / h2;
        double colSum = 0.0;
        double rowSum = 0.0;
        for (double f : colF)
            colSum += f;
        for (double f : rowF)
            rowSum += f;
        if (!colF.isEmpty())
            colF.last() += 1.0 - colSum;
        if (!rowF.isEmpty())
            rowF.last() += 1.0 - rowSum;
        item->colFracs = colF;
        item->rowFracs = rowF;
    }

    // 行列数（ChangeTableRowsColumns：差值 → AddRows/删行）。
    if (rows != item->rows || cols != item->cols) {
        resizeAxis(&item->rowFracs, item->rows, rows);
        resizeAxis(&item->colFracs, item->cols, cols);
        resizeCells(&item->cells, item->rows, item->cols, rows, cols);
        item->rows = rows;
        item->cols = cols;
    }

    item->lineStyle = cmbLineStyle_->currentIndex();     // 0..5 ↔ LineStyle
    item->strokeMm = nudLineWidht_->value();             // FillFormat.LineWeight
    item->printed = cbPrint_->isChecked();               // IsPrinted
    item->keepBounds = cbKeepSize_->isChecked();         // IsKeepTableBounds
}
