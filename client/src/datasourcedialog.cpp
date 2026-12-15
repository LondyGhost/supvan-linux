#include "datasourcedialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

DataSourceDialog::DataSourceDialog(const DataSourceValues &initial, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("数据源"));
    setMinimumWidth(360);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 10);
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(10);
    layout->addLayout(grid);

    // 行 0：「数据源：」{常量, 变量}。
    grid->addWidget(new QLabel(QStringLiteral("数据源："), this), 0, 0);
    sourceCombo_ = new QComboBox(this);
    sourceCombo_->addItem(QStringLiteral("常量"));
    sourceCombo_->addItem(QStringLiteral("变量"));
    sourceCombo_->setFixedWidth(112);
    grid->addWidget(sourceCombo_, 0, 1);
    grid->setColumnStretch(2, 1);

    // 行 1/2（palDataColumn）：「变量名：」{'1'..'9'} + 灰字提示。
    // constData = cmbDataType 的 '1'..'9'（SaveDrawObjectProperty 把它写进
    // VarElement；打印预览再变成层配置的 Var 名，ZPL 发 ^FN<变量名>）。
    dataColumnPanel_ = new QWidget(this);
    auto *dataGrid = new QGridLayout(dataColumnPanel_);
    dataGrid->setContentsMargins(0, 0, 0, 0);
    dataGrid->setHorizontalSpacing(8);
    dataGrid->setVerticalSpacing(4);
    dataGrid->addWidget(new QLabel(QStringLiteral("变量名："), this), 0, 0);
    dataTypeCombo_ = new QComboBox(dataColumnPanel_);
    for (int i = 1; i <= 9; ++i)
        dataTypeCombo_->addItem(QString::number(i));
    dataTypeCombo_->setFixedWidth(112);
    dataGrid->addWidget(dataTypeCombo_, 0, 1);
    dataGrid->setColumnStretch(2, 1);
    varNameTip_ = new QLabel(QStringLiteral("应用于ZPL协议模板，指定启用的变量名。"),
                             dataColumnPanel_);
    varNameTip_->setStyleSheet(QStringLiteral("color:#8a8a8a;"));
    varNameTip_->setWordWrap(true);
    dataGrid->addWidget(varNameTip_, 1, 0, 1, 3);
    grid->addWidget(dataColumnPanel_, 1, 0, 1, 3);

    // 行 3（palCommon）：「变量共享名称：」{"Rfid TID"} —— 原版下拉仅此一项，
    // SharedVariableType = 下拉索引（RFID_TID=0）。
    grid->addWidget(new QLabel(QStringLiteral("变量共享名称："), this), 3, 0);
    sharedListCombo_ = new QComboBox(this);
    sharedListCombo_->addItem(QStringLiteral("Rfid TID"));
    sharedListCombo_->setFixedWidth(112);
    grid->addWidget(sharedListCombo_, 3, 1);

    // 行 4：多行示例框（txtSharedVariableExample）：纯展示，内容原版按共享
    // 变量类型填（"Rfid TID" 的示例文本未取证）——本工程留空。
    exampleEdit_ = new QPlainTextEdit(this);
    exampleEdit_->setReadOnly(true);
    exampleEdit_->setMinimumHeight(48);
    exampleEdit_->setMaximumHeight(72);
    grid->addWidget(exampleEdit_, 4, 0, 1, 3);

    // 行 5：「源自其他变量」复选框（checkSharedVariable）。
    sharedCheck_ = new QCheckBox(QStringLiteral("源自其他变量"), this);
    grid->addWidget(sharedCheck_, 5, 0, 1, 3);

    // 右下 确定/取消。
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         Qt::Horizontal, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    // 联动先接上再灌初值（setCurrentIndex 触发 syncSourceUi，等价原版 InitView
    // 尾部显式调 SelectedIndexChanged）；复选框→下拉启停单独接。
    connect(sourceCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &DataSourceDialog::syncSourceUi);
    connect(sharedCheck_, &QCheckBox::toggled, sharedListCombo_, &QComboBox::setEnabled);

    // 灌初值：变量名反查（原版反查不到落第 0 项）→ 复选框 → 数据源档。
    // sharedVariableType 下拉只有一项，原版同样落第 0 项（索引即类型值）。
    const int varIndex = dataTypeCombo_->findText(initial.varElement);
    dataTypeCombo_->setCurrentIndex(varIndex >= 0 ? varIndex : 0);
    sharedCheck_->setChecked(initial.isSharedVariable);
    sourceCombo_->setCurrentIndex(initial.isVariable ? 1 : 0);
    // setCurrentIndex(0) 在索引本就是 0 时不发信号（常量档漏联动）、toggled 在
    // 初值未勾选时同样不发——显式补一次（= 原版 InitView 尾部显式调
    // SelectedIndexChanged），保证常量档面板隐藏、下拉启停跟复选框一致。
    syncSourceUi();
    sharedListCombo_->setEnabled(sharedCheck_->isChecked());
}

void DataSourceDialog::syncSourceUi()
{
    const bool variable = sourceCombo_->currentIndex() == 1;
    // 变量档 → 「源自其他变量」取消勾 + 禁用（IL 变量分支）；常量档 → 启用。
    // 变量名组只在这档显示，灰字提示同（Excel/序列号档隐藏提示的分支本工程
    // 没有对应档位）。
    if (variable)
        sharedCheck_->setChecked(false);
    sharedCheck_->setEnabled(!variable);
    dataColumnPanel_->setVisible(variable);
    varNameTip_->setVisible(variable);
}

DataSourceValues DataSourceDialog::values() const
{
    DataSourceValues v;
    v.isVariable = sourceCombo_->currentIndex() == 1;
    v.varElement = v.isVariable ? dataTypeCombo_->currentText() : QString();
    v.isSharedVariable = sharedCheck_->isChecked();
    v.sharedVariableType = sharedListCombo_->currentIndex();
    return v;
}
