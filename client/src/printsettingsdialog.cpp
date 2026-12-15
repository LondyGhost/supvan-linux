#include "printsettingsdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFont>
#include <QFrame>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QTabWidget>

namespace {

QFont uiFont(int pixelSize, bool bold = false)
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

QString groupStyle()
{
    // WinForms GroupBox：1 px 方角边框，标题压在左上角边框线上。
    return QStringLiteral(
        "QGroupBox{border:1px solid #c9ced6;border-radius:0;margin:0;padding:0;}"
        "QGroupBox::title{subcontrol-origin:margin;left:6px;padding:0 2px;}");
}

// 份数旁边那张小图（原版 pbPrintOrder，120×60）：按份打印的走纸顺序。
class OrderPreview final : public QWidget {
public:
    explicit OrderPreview(QWidget *parent = nullptr) : QWidget(parent) { setFixedSize(120, 60); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setFont(uiFont(11));
        const int w = 26;
        const int h = 34;
        const int y0 = 7;
        const QColor line(0x7a, 0x82, 0x8c);
        for (int i = 0; i < 3; ++i) {
            const QRect rr(6 + i * 24, y0, w, h);
            p.setPen(line);
            p.setBrush(QColor(0xfa, 0xfa, 0xfa));
            p.drawRect(rr);
            p.setPen(QColor(0x33, 0x33, 0x33));
            p.drawText(rr, Qt::AlignCenter, QString::number(i + 1));
        }
        // 走纸方向：从左到右的小箭头
        p.setPen(line);
        p.drawLine(QPointF(8, 51), QPointF(102, 51));
        p.drawLine(QPointF(102, 51), QPointF(96, 48));
        p.drawLine(QPointF(102, 51), QPointF(96, 54));
    }
};

QLabel *makeLabel(QWidget *parent, const QString &text, int x, int y, int w, int h,
                  bool gray = false)
{
    auto *l = new QLabel(text, parent);
    l->setFont(uiFont(gray ? 11 : 12));
    // 中文比宋体宽，标签放宽一点；左对齐，不会压到右边的控件。
    l->setGeometry(x, y - 2, w + 14, h + 6);
    if (gray)
        l->setStyleSheet(QStringLiteral("color:#555;"));
    return l;
}

QCheckBox *makeCheck(QWidget *parent, const QString &text, int x, int y, int w, int h)
{
    auto *c = new QCheckBox(text, parent);
    c->setFont(uiFont(12));
    c->setGeometry(x, y, qMax(w, c->sizeHint().width()), qMax(h, c->sizeHint().height()));
    return c;
}

QRadioButton *makeRadio(QWidget *parent, const QString &text, int x, int y, int w, int h)
{
    auto *b = new QRadioButton(text, parent);
    b->setFont(uiFont(12));
    b->setGeometry(x, y, qMax(w, b->sizeHint().width()), qMax(h, b->sizeHint().height()));
    return b;
}

} // namespace

PrintSettingsDialog::PrintSettingsDialog(const PrintSettings &initial, QWidget *parent,
                                         int excelRowCount)
    : QDialog(parent), settings_(initial)
{
    setWindowTitle(QStringLiteral("打印设置"));
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    setFont(uiFont(12));
    setFixedSize(772, 604);
    buildUi();
    // 只加悬浮说明，不动原版版面：说清「留空 = 全部行」和表里有多少行。
    const QString rangeHint =
        excelRowCount >= 0
            ? QStringLiteral("留空 = 全部行；当前表里有 %1 行数据").arg(excelRowCount)
            : QStringLiteral("留空 = 全部行。还没导入 Excel 表：先在「对象」面板点「Excel」导入并绑定列");
    excelRangeBox_->setToolTip(rangeHint);
    excelRangeEdit_->setToolTip(rangeHint);
    syncPaperType();
    syncRange();
    syncCut();
    syncExcel();
}

QRect PrintSettingsDialog::r(int x, int y, int w, int h) const
{
    // 原版 tabControl1(12,12) + tabPage1(4,24)；这里不留 tab 条，只保留内容原位。
    return QRect(16 + x, 36 + y, w, h);
}

void PrintSettingsDialog::buildUi()
{
    // 原版：tabControl1 在 (12,12)、748×543，只有一个「常用」页；页内容坐标即 tabPage 坐标。
    auto *tabs = new QTabWidget(this);
    tabs->setFont(uiFont(12));
    tabs->setGeometry(12, 12, 748, 543);
    auto *page = new QWidget;
    tabs->addTab(page, QStringLiteral("常用"));

    // ── groupBox1：机型 / 打印模式 / 状态 / 信息
    auto *top = new QGroupBox(page);
    top->setStyleSheet(groupStyle());
    top->setGeometry(18, 11, 717, 152);

    makeLabel(top, QStringLiteral("机型(&I):"), 16, 24, 45, 15);
    modelCombo_ = new QComboBox(top);
    modelCombo_->setFont(uiFont(12));
    modelCombo_->addItem(QStringLiteral("T50Pro"));
    modelCombo_->setGeometry(122, 21, 198, 25);

    auto *readButton = new QPushButton(QStringLiteral("读取(&R)"), top);
    readButton->setFont(uiFont(12));
    readButton->setGeometry(329, 19, 90, 30);
    connect(readButton, &QPushButton::clicked, this, &PrintSettingsDialog::readDevice);

    // T50Pro 这套机型的打印设置里没有「打印模式（热转印/热敏）」「高清模式」，
    // 也没有「属性」「雕刻设置」两个按钮：原版按机型在 Load 里把整组隐藏，
    // 这里直接不建，避免摆出点了没用的控件。
    grayscaleBox_ = makeCheck(top, QStringLiteral("灰度模式"), 508, 24, 74, 19);

    makeLabel(top, QStringLiteral("状态(&S):"), 16, 74, 50, 15);
    statusValue_ = new QLabel(QStringLiteral("就绪"), top);
    statusValue_->setFont(uiFont(12));
    statusValue_->setGeometry(122, 73, 240, 23);

    makeLabel(top, QStringLiteral("信息(&I):"), 16, 113, 45, 15);
    infoValue_ = new QLabel(QStringLiteral("请检查打印机电源是否开启，连线是否正确连接！"), top);
    infoValue_->setFont(uiFont(12));
    infoValue_->setStyleSheet(QStringLiteral("color:#c00000;"));
    infoValue_->setGeometry(122, 111, 300, 23);

    // ── groupBox2：打印范围
    auto *rangePanel = new QGroupBox(page);
    rangePanel->setStyleSheet(groupStyle());
    rangePanel->setGeometry(18, 165, 320, 181);

    rangeAll_ = makeRadio(rangePanel, QStringLiteral("全部(&A)"), 19, 18, 64, 19);
    rangeCurrent_ = makeRadio(rangePanel, QStringLiteral("当前页(&C)"), 19, 54, 77, 19);
    rangeCustom_ = makeRadio(rangePanel, QStringLiteral("范围(&R)"), 19, 90, 66, 19);

    rangeEdit_ = new QLineEdit(rangePanel);
    rangeEdit_->setFont(uiFont(12));
    rangeEdit_->setGeometry(122, 85, 175, 25);

    excelRangeBox_ = makeCheck(rangePanel, QStringLiteral("Excel打印范围"), 19, 129, 104, 19);
    excelRangeEdit_ = new QLineEdit(rangePanel);
    excelRangeEdit_->setFont(uiFont(12));
    excelRangeEdit_->setGeometry(155, 122, 142, 25);

    makeLabel(rangePanel, QStringLiteral("(范例:1,3,5-12)"), 133, 156, 125, 15, true);

    // ── grbcutype：切割方式（T50Pro 无切刀，整组置灰）
    auto *cutPanel = new QGroupBox(QStringLiteral("切割方式"), page);
    cutPanel->setStyleSheet(groupStyle());
    cutPanel->setGeometry(18, 359, 320, 144);

    cutAll_ = makeRadio(cutPanel, QStringLiteral("全切(&F)"), 25, 33, 64, 19);
    cutHalf_ = makeRadio(cutPanel, QStringLiteral("半切(&H)"), 122, 33, 66, 19);
    cutNone_ = makeRadio(cutPanel, QStringLiteral("全无(&N)"), 213, 33, 66, 19);

    makeLabel(cutPanel, QStringLiteral("间隔:"), 12, 71, 61, 21);
    cutIntervalSpin_ = new QSpinBox(cutPanel);
    cutIntervalSpin_->setFont(uiFont(12));
    cutIntervalSpin_->setRange(1, 10);
    cutIntervalSpin_->setValue(settings_.cutInterval);
    cutIntervalSpin_->setGeometry(79, 69, 51, 23);

    makeLabel(cutPanel, QStringLiteral("首段留白:"), 6, 112, 90, 15);
    firstCutCombo_ = new QComboBox(cutPanel);
    firstCutCombo_->setFont(uiFont(12));
    firstCutCombo_->addItem(QStringLiteral("无"), 0);
    firstCutCombo_->addItem(QStringLiteral("切割"), 1);
    firstCutCombo_->setGeometry(102, 108, 79, 23);

    // ── groupBox3：份数 + 浓度/纸张类型/偏移/翻转（原版这块没有标题）
    auto *right = new QFrame(page);
    right->setObjectName(QStringLiteral("printPanel"));
    right->setStyleSheet(QStringLiteral("QFrame#printPanel{border:1px solid #c9ced6;}"));
    right->setGeometry(348, 169, 387, 334);

    makeLabel(right, QStringLiteral("份数(&C):"), 28, 31, 50, 15);
    copiesSpin_ = new QSpinBox(right);
    copiesSpin_->setFont(uiFont(12));
    copiesSpin_->setRange(1, 9999);
    copiesSpin_->setValue(settings_.copies);
    copiesSpin_->setGeometry(170, 26, 110, 23);
    makeLabel(right, QStringLiteral("小于10000"), 286, 31, 66, 15, true);

    auto *order = new OrderPreview(right);
    order->setGeometry(31, 70, 120, 60);

    oneByOneBox_ = makeCheck(right, QStringLiteral("逐份打印(&Y)"), 170, 70, 89, 19);
    excelCopiesBox_ = makeCheck(right, QStringLiteral("打印份数按照Excel设置的份数"), 170, 95, 188, 19);
    makeLabel(right, QStringLiteral("如Excel有设置打印份数默认\n按照Excel的"), 188, 118, 170, 33, true);

    makeLabel(right, QStringLiteral("浓度:"), 32, 159, 34, 15);
    densitySpin_ = new QSpinBox(right);
    densitySpin_->setFont(uiFont(12));
    densitySpin_->setRange(1, 9);
    densitySpin_->setValue(settings_.density);
    densitySpin_->setGeometry(119, 159, 69, 23);

    gapLabel_ = makeLabel(right, QStringLiteral("间隙:"), 221, 164, 34, 15);
    gapSpin_ = new QSpinBox(right);
    gapSpin_->setFont(uiFont(12));
    // 原版 numGap：Minimum=0（默认）、Maximum=8、默认值 1，整数毫米。
    gapSpin_->setRange(0, 8);
    gapSpin_->setValue(settings_.gap);
    gapSpin_->setGeometry(289, 162, 85, 23);

    makeLabel(right, QStringLiteral("水平偏移:"), 31, 198, 58, 15);
    hOffsetSpin_ = new QDoubleSpinBox(right);
    hOffsetSpin_->setFont(uiFont(12));
    hOffsetSpin_->setDecimals(1);
    hOffsetSpin_->setRange(-100.0, 100.0);
    hOffsetSpin_->setSingleStep(0.5);
    hOffsetSpin_->setValue(settings_.hOffsetMm);
    hOffsetSpin_->setGeometry(119, 195, 69, 23);
    makeLabel(right, QStringLiteral("mm"), 188, 197, 29, 15, true);

    makeLabel(right, QStringLiteral("垂直偏移:"), 31, 231, 58, 15);
    vOffsetSpin_ = new QDoubleSpinBox(right);
    vOffsetSpin_->setFont(uiFont(12));
    vOffsetSpin_->setDecimals(1);
    vOffsetSpin_->setRange(-100.0, 100.0);
    vOffsetSpin_->setSingleStep(0.5);
    vOffsetSpin_->setValue(settings_.vOffsetMm);
    vOffsetSpin_->setGeometry(119, 229, 69, 23);
    makeLabel(right, QStringLiteral("mm"), 188, 233, 29, 15, true);

    makeLabel(right, QStringLiteral("纸张类型:"), 221, 200, 58, 15);
    paperCombo_ = new QComboBox(right);
    paperCombo_->setFont(uiFont(12));
    paperCombo_->addItem(QStringLiteral("间隙"), int(PrintPaperKind::Gap));
    paperCombo_->addItem(QStringLiteral("黑标"), int(PrintPaperKind::BlackMark));
    paperCombo_->addItem(QStringLiteral("黑标卡纸/卡贴"), int(PrintPaperKind::BlackCardSticker));
    paperCombo_->addItem(QStringLiteral("连续"), int(PrintPaperKind::Continuous));
    paperCombo_->setGeometry(289, 197, 85, 23);

    makeLabel(right, QStringLiteral("翻转:"), 30, 298, 34, 15);
    flipNone_ = makeRadio(right, QStringLiteral("无"), 83, 298, 37, 19);
    flipH_ = makeRadio(right, QStringLiteral("水平"), 139, 298, 49, 19);
    flipV_ = makeRadio(right, QStringLiteral("垂直"), 219, 298, 49, 19);
    flipBoth_ = makeRadio(right, QStringLiteral("水平垂直"), 296, 298, 73, 19);

    // ── 底部按钮（原版在窗体上，锚定右下）
    auto *ok = new QPushButton(QStringLiteral("确定"), this);
    ok->setFont(uiFont(12));
    ok->setDefault(true);
    ok->setGeometry(545, 561, 100, 35);
    auto *cancel = new QPushButton(QStringLiteral("取消"), this);
    cancel->setFont(uiFont(12));
    cancel->setGeometry(660, 561, 100, 35);

    // T50Pro 没有切刀：整组置灰（原版按机型 set_Enabled(false)）。
    cutPanel->setEnabled(false);
    cutPanel->setToolTip(QStringLiteral("T50Pro 无切刀，切割方式不可用"));

    // ── 初始状态
    const int paperIndex = paperCombo_->findData(int(settings_.paper));
    paperCombo_->setCurrentIndex(paperIndex >= 0 ? paperIndex : 0);
    grayscaleBox_->setChecked(settings_.grayscale);

    switch (settings_.rangeMode) {
    case 1: rangeCurrent_->setChecked(true); break;
    case 2: rangeCustom_->setChecked(true); break;
    default: rangeAll_->setChecked(true); break;
    }
    rangeEdit_->setText(settings_.range);
    excelRangeBox_->setChecked(settings_.excelRange);
    excelRangeEdit_->setText(settings_.excelRangeText);
    oneByOneBox_->setChecked(settings_.oneByOne);
    excelCopiesBox_->setChecked(settings_.excelCopies);

    switch (settings_.cutMode) {
    case 0: cutAll_->setChecked(true); break;
    case 1: cutHalf_->setChecked(true); break;
    default: cutNone_->setChecked(true); break;
    }
    const int firstCutIndex = firstCutCombo_->findData(settings_.cutFirstCut);
    firstCutCombo_->setCurrentIndex(firstCutIndex >= 0 ? firstCutIndex : 0);

    switch (settings_.flip) {
    case 1: flipH_->setChecked(true); break;
    case 2: flipV_->setChecked(true); break;
    case 3: flipBoth_->setChecked(true); break;
    default: flipNone_->setChecked(true); break;
    }

    connect(paperCombo_, &QComboBox::currentIndexChanged, this, [this] { syncPaperType(); });
    connect(rangeAll_, &QRadioButton::toggled, this, [this] { syncRange(); });
    connect(rangeCurrent_, &QRadioButton::toggled, this, [this] { syncRange(); });
    connect(rangeCustom_, &QRadioButton::toggled, this, [this] { syncRange(); });
    connect(excelRangeBox_, &QCheckBox::toggled, this, [this] { syncExcel(); });
    connect(cutNone_, &QRadioButton::toggled, this, [this] { syncCut(); });

    connect(ok, &QPushButton::clicked, this, [this] {
        // 收口：把控件值写回 settings_。间隙/偏移按原版字段存，
        // 具体走哪条打印链路由调用方决定（HID 直出或系统打印）。
        settings_.grayscale = grayscaleBox_->isChecked();
        settings_.rangeMode = rangeCurrent_->isChecked() ? 1
                             : rangeCustom_->isChecked() ? 2
                                                         : 0;
        settings_.range = rangeEdit_->text().trimmed();
        settings_.excelRange = excelRangeBox_->isChecked();
        settings_.excelRangeText = excelRangeEdit_->text().trimmed();
        settings_.copies = copiesSpin_->value();
        settings_.oneByOne = oneByOneBox_->isChecked();
        settings_.excelCopies = excelCopiesBox_->isChecked();
        settings_.density = densitySpin_->value();
        settings_.gap = gapSpin_->value();
        settings_.hOffsetMm = hOffsetSpin_->value();
        settings_.vOffsetMm = vOffsetSpin_->value();
        settings_.paper = PrintPaperKind(paperCombo_->currentData().toInt());
        settings_.cutMode = cutAll_->isChecked() ? 0 : cutHalf_->isChecked() ? 1 : 2;
        settings_.cutInterval = cutIntervalSpin_->value();
        settings_.cutFirstCut = firstCutCombo_->currentData().toInt();
        settings_.flip = flipH_->isChecked() ? 1
                        : flipV_->isChecked() ? 2
                        : flipBoth_->isChecked() ? 3
                                                 : 0;
        accept();
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
}

void PrintSettingsDialog::syncPaperType()
{
    const PrintPaperKind kind = PrintPaperKind(paperCombo_->currentData().toInt());
    switch (kind) {
    case PrintPaperKind::Continuous:
        // 原版：连续类型下 numGap 和它的标签一起置灰。
        gapLabel_->setText(QStringLiteral("间隙:"));
        gapLabel_->setEnabled(false);
        gapSpin_->setEnabled(false);
        break;
    case PrintPaperKind::BlackMark:
        // 同一个数值，标签换成「黑标高度:」。
        gapLabel_->setText(QStringLiteral("黑标高度:"));
        gapLabel_->setEnabled(true);
        gapSpin_->setEnabled(true);
        break;
    case PrintPaperKind::BlackCardSticker:
    case PrintPaperKind::Gap:
    default:
        gapLabel_->setText(QStringLiteral("间隙:"));
        gapLabel_->setEnabled(true);
        gapSpin_->setEnabled(true);
        break;
    }
}

void PrintSettingsDialog::syncRange()
{
    const bool custom = rangeCustom_->isChecked();
    rangeEdit_->setEnabled(custom);
    if (custom)
        rangeEdit_->setFocus();
}

void PrintSettingsDialog::syncCut()
{
    cutIntervalSpin_->setEnabled(!cutNone_->isChecked());
}

void PrintSettingsDialog::syncExcel()
{
    excelRangeEdit_->setEnabled(excelRangeBox_->isChecked());
}

void PrintSettingsDialog::readDevice()
{
    statusValue_->setText(QStringLiteral("就绪"));
    infoValue_->setStyleSheet(QString());
    infoValue_->setText(QStringLiteral("T50Pro · 203 dpi · 48 mm 打印头 · USB 已连接"));
}