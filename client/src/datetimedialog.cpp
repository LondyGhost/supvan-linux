#include "datetimedialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTimeEdit>
#include <QTimer>
#include <QVBoxLayout>

namespace {

// 格式候选项：常用集合（原版下拉完整清单未取证；选定后按字符串存进对象，
// 画布/打印/.sef 降级都认这串）。Qt 格式串逐字面输出，中文场景无需本地化。
const QStringList kDateFormats = {
    QStringLiteral("yyyy年MM月dd日"),
    QStringLiteral("yyyy-MM-dd"),
    QStringLiteral("yyyy/MM/dd"),
    QStringLiteral("yyyy年M月d日"),
    QStringLiteral("MM月dd日"),
    QStringLiteral("MM-dd"),
    QStringLiteral("dd/MM/yyyy"),
};

const QStringList kTimeFormats = {
    QStringLiteral("HH:mm:ss"),
    QStringLiteral("HH:mm"),
    QStringLiteral("HH时mm分ss秒"),
    QStringLiteral("h:mm:ss AP"),
    QStringLiteral("hh:mm AP"),
};

} // namespace

DateTimeDialog::DateTimeDialog(const DateTimeValue &initial, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("日期和时间"));
    setFixedSize(470, 541);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    auto *tabs = new QTabWidget(this);
    tabs->addTab(buildDatePage(), QStringLiteral("日期"));
    layout->addWidget(tabs, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         Qt::Horizontal, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    liveCheck_->setChecked(initial.live);
    dateFormat_->setEditText(initial.dateFormat);
    timeFormat_->setEditText(initial.timeFormat);
    dateEdit_->setDate(initial.date.isValid() ? initial.date : QDate::currentDate());
    timeEdit_->setTime(initial.time.isValid() ? initial.time : QTime::currentTime());
    offsetSpin_->setValue(initial.offsetMinutes);

    syncEnabled();
    syncPreview();
}

QWidget *DateTimeDialog::buildDatePage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(12, 14, 12, 8);
    layout->setSpacing(12);

    liveCheck_ = new QCheckBox(QStringLiteral("实时时间"), page);
    layout->addWidget(liveCheck_);

    auto addRow = [this, page, layout](const QString &name, QWidget *field,
                                       QWidget *value) {
        auto *row = new QHBoxLayout();
        row->setSpacing(8);
        auto *label = new QLabel(name, page);
        label->setFixedWidth(36);
        row->addWidget(label);
        field->setFixedWidth(190);
        row->addWidget(field);
        row->addSpacing(6);
        row->addWidget(value, 1);
        layout->addLayout(row);
    };

    // 日期行：格式下拉 + 固定日期（显示格式固定 ISO，与截图一致；下拉管输出格式）。
    dateFormat_ = new QComboBox(page);
    dateFormat_->setEditable(true);
    dateFormat_->addItems(kDateFormats);
    dateEdit_ = new QDateEdit(page);
    dateEdit_->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    dateEdit_->setCalendarPopup(false);
    addRow(QStringLiteral("日期"), dateFormat_, dateEdit_);

    // 时间行：格式下拉 + 固定时间。
    timeFormat_ = new QComboBox(page);
    timeFormat_->setEditable(true);
    timeFormat_->addItems(kTimeFormats);
    timeEdit_ = new QTimeEdit(page);
    timeEdit_->setDisplayFormat(QStringLiteral("HH:mm:ss"));
    addRow(QStringLiteral("时间"), timeFormat_, timeEdit_);

    // 时间偏移组：单位只有「分」一档（控件按截图呈禁用态），数值可负。
    auto *offsetGroup = new QGroupBox(QStringLiteral("时间偏移"), page);
    auto *offsetLayout = new QHBoxLayout(offsetGroup);
    offsetLayout->setContentsMargins(10, 8, 10, 8);
    offsetLayout->setSpacing(8);
    auto *unitLabel = new QLabel(QStringLiteral("单位"), offsetGroup);
    offsetLayout->addWidget(unitLabel);
    auto *unitBox = new QComboBox(offsetGroup);
    unitBox->addItem(QStringLiteral("分"));
    unitBox->setEnabled(false);
    offsetLayout->addWidget(unitBox);
    offsetLayout->addSpacing(16);
    auto *valueLabel = new QLabel(QStringLiteral("数值"), offsetGroup);
    offsetLayout->addWidget(valueLabel);
    offsetSpin_ = new QSpinBox(offsetGroup);
    offsetSpin_->setRange(-9999, 9999);
    offsetLayout->addWidget(offsetSpin_, 1);
    layout->addWidget(offsetGroup);

    // 预览组：随格式/固定值/偏移即时刷新；实时时间勾着时按当前时刻每秒刷。
    auto *previewGroup = new QGroupBox(QStringLiteral("预览"), page);
    auto *previewLayout = new QVBoxLayout(previewGroup);
    preview_ = new QLabel(previewGroup);
    QFont pf = preview_->font();
    pf.setPixelSize(22);
    pf.setBold(true);
    preview_->setFont(pf);
    preview_->setTextInteractionFlags(Qt::NoTextInteraction);
    previewLayout->addWidget(preview_);
    previewLayout->addStretch(1);
    layout->addWidget(previewGroup, 1);

    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &DateTimeDialog::syncPreview);
    timer->start(1000);

    connect(liveCheck_, &QCheckBox::toggled, this, [this] {
        syncEnabled();
        syncPreview();
    });
    connect(dateFormat_, &QComboBox::currentTextChanged, this, &DateTimeDialog::syncPreview);
    connect(timeFormat_, &QComboBox::currentTextChanged, this, &DateTimeDialog::syncPreview);
    connect(dateEdit_, &QDateEdit::dateChanged, this, &DateTimeDialog::syncPreview);
    connect(timeEdit_, &QTimeEdit::timeChanged, this, &DateTimeDialog::syncPreview);
    connect(offsetSpin_, qOverload<int>(&QSpinBox::valueChanged), this,
            &DateTimeDialog::syncPreview);
    return page;
}

void DateTimeDialog::syncEnabled()
{
    // 实时时间勾上后固定日期/时间不再有意义（打印/显示按当前时刻 + 偏移）。
    const bool live = liveCheck_->isChecked();
    dateFormat_->setEnabled(!live);
    dateEdit_->setEnabled(!live);
    timeFormat_->setEnabled(!live);
    timeEdit_->setEnabled(!live);
}

void DateTimeDialog::syncPreview()
{
    const QDateTime at = liveCheck_->isChecked()
                             ? QDateTime::currentDateTime()
                             : QDateTime(dateEdit_->date(), timeEdit_->time());
    const QDateTime shown = at.addSecs(qint64(offsetSpin_->value()) * 60);
    preview_->setText(shown.toString(dateFormat_->currentText() + QLatin1Char(' ') +
                                     timeFormat_->currentText()));
}

DateTimeValue DateTimeDialog::values() const
{
    DateTimeValue v;
    v.live = liveCheck_->isChecked();
    v.dateFormat = dateFormat_->currentText();
    v.timeFormat = timeFormat_->currentText();
    v.date = dateEdit_->date();
    v.time = timeEdit_->time();
    v.offsetMinutes = offsetSpin_->value();
    return v;
}
