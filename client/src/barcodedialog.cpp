#include "barcodedialog.h"

#include "barcode.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <cmath>

// 预览面板：白底细灰边框（截图就是这样一块），黑条 + 居中的人眼可读行。
// 条码用与画布/PDF 同一份模块串（barcodeModules），不是另画一份近似图。
class BarcodePreview final : public QFrame {
public:
    explicit BarcodePreview(QWidget *parent = nullptr)
        : QFrame(parent)
    {
        setFixedSize(188, 116);
        setFrameStyle(QFrame::StyledPanel | QFrame::Plain);
        setAutoFillBackground(true);
        QPalette pal = palette();
        pal.setColor(QPalette::Window, Qt::white);
        setPalette(pal);
    }

    void setSample(const QString &modules, bool supported, const QString &displayText,
                   const QString &message = QString())
    {
        modules_ = modules;
        supported_ = supported;
        displayText_ = displayText;
        message_ = message;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect().adjusted(1, 1, -1, -1), Qt::white);

        if (!supported_ || (!message_.isEmpty() && modules_.isEmpty())) {
            p.setPen(QColor(110, 110, 110));
            QFont f = font();
            f.setPixelSize(12);
            p.setFont(f);
            p.drawText(rect().adjusted(6, 6, -6, -6), Qt::AlignCenter,
                       supported_ ? message_ : QStringLiteral("该码制暂未实现"));
            return;
        }
        if (modules_.isEmpty())
            return;

        // 条区：左右各留 10px；下面一行留给人眼可读的编码字符（截图里数字居中）。
        const QRect area = rect().adjusted(11, 8, -11, -8);
        const int textH = 13;
        const int barH = qMax(12, area.height() - textH - 6);
        const double mw = double(area.width()) / modules_.size();

        p.setPen(Qt::NoPen);
        p.setBrush(Qt::black);
        p.setRenderHint(QPainter::Antialiasing, false);
        int i = 0;
        const int n = modules_.size();
        while (i < n) {
            if (modules_.at(i) != QLatin1Char('1')) {
                ++i;
                continue;
            }
            int j = i;
            while (j < n && modules_.at(j) == QLatin1Char('1'))
                ++j;
            const double x0 = std::floor(area.left() + i * mw);
            const double x1 = std::floor(area.left() + j * mw);
            p.drawRect(QRectF(x0, area.top(), qMax(1.0, x1 - x0), barH));
            i = j;
        }

        p.setRenderHint(QPainter::TextAntialiasing, true);
        QFont f = font();
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(Qt::black);
        p.drawText(QRect(area.left(), area.top() + barH + 4, area.width(), textH),
                   Qt::AlignHCenter | Qt::AlignTop, displayText_);
    }

private:
    QString modules_;
    QString displayText_;
    QString message_;
    bool supported_ = false;
};

namespace {

// 输入页 470×455（§10.36 截图对表）；设置页内容更高（§10.37 截图整窗 497×523，
// 客户区估高 ≈495。两图同属 BarCodeFormEx 应为同宽；ClientSize 是数值常量，
// REA #US 取证拿不到，470/497 差异按截图裁剪差处理，代码保持 470，切页签只切高度）。
constexpr int kInputHeight = 455;
constexpr int kSettingsHeight = 495;
constexpr int kDialogWidth = 470;

// 「字符大小」8 档候选（REA cbbSize #US 取证，原文 0.2倍/0.5倍/0.8倍/1倍/
// 1.5倍/2倍/2.5倍/3倍）；第 4 档 1倍 = DrawBarCode.cs 默认 CharSize=1f。
constexpr double kCharSizeSteps[8] = {0.2, 0.5, 0.8, 1.0, 1.5, 2.0, 2.5, 3.0};

} // namespace

BarcodeDialog::BarcodeDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("条码"));
    setFixedSize(kDialogWidth, kInputHeight);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);

    tabs_ = new QTabWidget(this);
    QTabWidget *tabs = tabs_;

    // ── 输入页（按 §10.36 截图）──────────────────────────────────────
    auto *inputPage = new QWidget(this);
    auto *form = new QVBoxLayout(inputPage);
    form->setContentsMargins(20, 20, 20, 10);
    form->setSpacing(0);

    contentEdit_ = new QLineEdit(inputPage);

    typeList_ = new QListWidget(inputPage);
    typeList_->setFixedSize(166, 145);
    for (const BarcodeTypeInfo &type : barcodeTypeCatalog())
        typeList_->addItem(QLatin1String(type.name));
    typeList_->setCurrentRow(0); // 截图状态：CODE39 选中

    preview_ = new BarcodePreview(inputPage);

    serialSpin_ = new QSpinBox(inputPage);
    serialSpin_->setRange(1, 9999);
    serialSpin_->setValue(1);
    serialSpin_->setFixedWidth(64);

    form->addWidget(contentEdit_);
    form->addSpacing(42);
    auto *middle = new QHBoxLayout;
    middle->setSpacing(24);
    middle->addWidget(typeList_, 0, Qt::AlignTop);
    auto *right = new QVBoxLayout;
    right->setSpacing(10);
    right->addWidget(preview_, 0, Qt::AlignTop);
    auto *serialRow = new QHBoxLayout;
    serialRow->setSpacing(6);
    serialRow->addWidget(new QLabel(QStringLiteral("序号："), inputPage)); // REA 原文全角冒号
    serialRow->addWidget(serialSpin_);
    serialRow->addStretch(1);
    right->addLayout(serialRow);
    right->addStretch(1);
    middle->addLayout(right);
    middle->addStretch(1);
    form->addLayout(middle);
    form->addStretch(1);

    tabs->addTab(inputPage, QStringLiteral("输入"));
    tabs->addTab(buildSettingsPage(), QStringLiteral("设置"));
    root->addWidget(tabs, 1);

    auto *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    root->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(contentEdit_, &QLineEdit::textEdited, this, &BarcodeDialog::updatePreview);
    connect(typeList_, &QListWidget::currentRowChanged,
            this, [this](int) { updatePreview(); });
    // 切页签切高度：设置页五组更高（§10.37），输入页回到 §10.36 的 455。
    connect(tabs, &QTabWidget::currentChanged, this, [this, tabs](int) {
        setFixedHeight(tabs->currentIndex() == 1 ? kSettingsHeight : kInputHeight);
    });
    updatePreview();
}

QWidget *BarcodeDialog::buildSettingsPage()
{
    auto *page = new QWidget(this);
    auto *root = new QVBoxLayout(page);
    root->setContentsMargins(12, 10, 12, 6);
    root->setSpacing(8);

    // ── 供人识读字符（条码）：字符显示 / 垂直偏移 / 对齐方式 / 字符大小 ──
    // 字段对应反编译 DrawBarCode.cs：PureBarcode / Excursion / Align / CharSize。
    // 标签与候选项原文按 REA #US 取证定案（BarCodeFormEx，§10.37）：
    // cbbPlace=显示/隐藏、cbbAlign=左齐/居中/右齐/分散、cbbSize=0.2~3倍 8 档，
    // 四个标签原文均无冒号。
    auto *hri = new QGroupBox(QStringLiteral("供人识读字符（条码）"), page);
    auto *grid = new QGridLayout(hri);
    grid->setContentsMargins(12, 14, 12, 8);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(6);

    charShow_ = new QComboBox(hri);
    charShow_->addItem(QStringLiteral("显示")); // REA cbbPlace 第 1 项（PureBarcode=false）
    charShow_->addItem(QStringLiteral("隐藏")); // 第 2 项（PureBarcode=true）
    alignBox_ = new QComboBox(hri);
    alignBox_->addItem(QStringLiteral("左齐")); // REA cbbAlign 第 1 项 = Align 0（Near）
    alignBox_->addItem(QStringLiteral("居中")); // 第 2 项 = Align 1（类默认，截图当前值）
    alignBox_->addItem(QStringLiteral("右齐")); // 第 3 项 = Align 2（Far）
    alignBox_->addItem(QStringLiteral("分散")); // 第 4 项 = Align>2 逐字符均分（cs:1104-1116）
    alignBox_->setCurrentIndex(1);
    charSize_ = new QComboBox(hri);
    for (double step : kCharSizeSteps)
        charSize_->addItem(QStringLiteral("%1倍").arg(step)); // REA cbbSize 8 档
    charSize_->setCurrentIndex(3); // 默认「1倍」（DrawBarCode.cs CharSize=1f）
    excursion_ = new QDoubleSpinBox(hri);
    excursion_->setRange(0.0, 100.0);
    excursion_->setDecimals(1);
    excursion_->setSingleStep(0.5);
    excursion_->setSuffix(QStringLiteral("mm")); // 截图「0.0mm」
    excursion_->setValue(0.0);

    // 标签原文无冒号（REA：'字符显示'/'垂直偏移'/'对齐方式'/'字符大小'）。
    grid->addWidget(new QLabel(QStringLiteral("字符显示"), hri), 0, 0);
    grid->addWidget(charShow_, 0, 1);
    grid->addWidget(new QLabel(QStringLiteral("垂直偏移"), hri), 0, 2);
    grid->addWidget(excursion_, 0, 3);
    grid->addWidget(new QLabel(QStringLiteral("对齐方式"), hri), 1, 0);
    grid->addWidget(alignBox_, 1, 1);
    grid->addWidget(new QLabel(QStringLiteral("字符大小"), hri), 1, 2);
    grid->addWidget(charSize_, 1, 3);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);
    root->addWidget(hri);

    // ── 左上位置 / 尺寸（§10.37 截图：12.5 / ≈12.5 / 25 / 13）─────────
    auto *posSize = new QHBoxLayout;
    posSize->setSpacing(8);
    auto *pos = new QGroupBox(QStringLiteral("左上位置"), page);
    auto *posForm = new QGridLayout(pos);
    posForm->setContentsMargins(12, 14, 12, 8);
    posForm->setHorizontalSpacing(8);
    posForm->setVerticalSpacing(6);
    posX_ = new QDoubleSpinBox(pos);
    posY_ = new QDoubleSpinBox(pos);
    for (QDoubleSpinBox *box : {posX_, posY_}) {
        box->setRange(0.0, 1000.0);
        box->setDecimals(1);
        box->setSingleStep(0.5);
        box->setSuffix(QStringLiteral("mm"));
    }
    posX_->setValue(12.5); // 反编译 ctor bounds=(100,100,…)px@8dpi → 12.5mm
    posY_->setValue(12.5); // 截图垂直位被浮层遮住，按 ctor 默认 12.5（记档待证）
    // 「水平」「垂直」无冒号（REA grbLocation 标签原文，浮层遮挡项就此定案）。
    posForm->addWidget(new QLabel(QStringLiteral("水平"), pos), 0, 0);
    posForm->addWidget(posX_, 0, 1);
    posForm->addWidget(new QLabel(QStringLiteral("垂直"), pos), 1, 0);
    posForm->addWidget(posY_, 1, 1);
    posSize->addWidget(pos, 1);

    auto *size = new QGroupBox(QStringLiteral("尺寸"), page);
    auto *sizeForm = new QGridLayout(size);
    sizeForm->setContentsMargins(12, 14, 12, 8);
    sizeForm->setHorizontalSpacing(8);
    sizeForm->setVerticalSpacing(6);
    sizeW_ = new QDoubleSpinBox(size);
    sizeH_ = new QDoubleSpinBox(size);
    for (QDoubleSpinBox *box : {sizeW_, sizeH_}) {
        box->setRange(0.1, 1000.0);
        box->setDecimals(1);
        box->setSingleStep(0.5);
        box->setSuffix(QStringLiteral("mm"));
    }
    sizeW_->setValue(25.0);  // 截图宽度 25
    sizeH_->setValue(13.0);  // 截图高度 13（ctor 默认 12.5，按截图）
    keepRatio_ = new QCheckBox(QStringLiteral("保持横纵比例(&M)"), size); // REA 原文
    // 「宽度」「高度」无冒号（REA grbSize 标签原文，浮层遮挡项就此定案）。
    sizeForm->addWidget(new QLabel(QStringLiteral("宽度"), size), 0, 0);
    sizeForm->addWidget(sizeW_, 0, 1);
    sizeForm->addWidget(new QLabel(QStringLiteral("高度"), size), 1, 0);
    sizeForm->addWidget(sizeH_, 1, 1);
    sizeForm->addWidget(keepRatio_, 2, 0, 1, 2);
    posSize->addWidget(size, 2);
    root->addLayout(posSize);

    // ── 旋转（§10.37 截图四选一；默认 0° = RotationAngle.Angle_0 类默认）──
    auto *rot = new QGroupBox(QStringLiteral("旋转"), page);
    auto *rotRow = new QHBoxLayout(rot);
    rotRow->setContentsMargins(12, 12, 12, 8);
    rotRow->setSpacing(14);
    // 原文带尾空格（REA：'0° '/'90° '/'180° '/'270° '）。
    const char *rotNames[4] = { "0° ", "90° ", "180° ", "270° " };
    for (int i = 0; i < 4; ++i) {
        // fromUtf8 而不是 QLatin1String：字面量是 UTF-8 字节，Latin-1 会把
        // °(C2 B0) 解成 Â°（§10.37 对表截图实际踩到）。
        rot_[i] = new QRadioButton(QString::fromUtf8(rotNames[i]), rot);
        rotRow->addWidget(rot_[i]);
    }
    rot_[0]->setChecked(true); // 新对象默认 0°；截图中选中项记档按 0° 处理
    rotRow->addStretch(1);
    root->addWidget(rot);

    // ── 符号体系特殊选项：显示起始/终止字符（原版仅 CODE39 包 *，cs:1089-1093）──
    auto *special = new QGroupBox(QStringLiteral("符号体系特殊选项"), page);
    auto *specialRow = new QVBoxLayout(special);
    specialRow->setContentsMargins(12, 12, 12, 8);
    showStartEnd_ = new QCheckBox(QStringLiteral("显示起始/终止字符"), special);
    showStartEnd_->setChecked(false); // 截图未勾选；反编译 bool 默认 false
    specialRow->addWidget(showStartEnd_);
    root->addWidget(special);

    root->addStretch(1);
    return page;
}

QString BarcodeDialog::content() const
{
    return contentEdit_->text().trimmed();
}

int BarcodeDialog::zxingFormat() const
{
    const int row = typeList_->currentRow();
    const QVector<BarcodeTypeInfo> &catalog = barcodeTypeCatalog();
    if (row < 0 || row >= catalog.size())
        return 4; // 原版类默认 CODE_39（反编译 DrawBarCode.cs 属性初始值）
    return catalog.at(row).zxing;
}

int BarcodeDialog::serial() const
{
    return serialSpin_->value();
}

bool BarcodeDialog::pureBarcode() const
{
    return charShow_->currentIndex() == 1; // 「隐藏」→ 原版 PureBarcode=true
}

double BarcodeDialog::excursionMm() const
{
    return excursion_->value();
}

int BarcodeDialog::align() const
{
    return alignBox_->currentIndex(); // 0 左齐 / 1 居中 / 2 右齐 / 3 分散
}

double BarcodeDialog::charSize() const
{
    const int idx = charSize_->currentIndex();
    if (idx < 0 || idx >= charSize_->count())
        return 1.0; // DrawBarCode.cs 默认 CharSize=1f
    return kCharSizeSteps[idx]; // 8 档倍数（REA cbbSize）
}

QPointF BarcodeDialog::positionMm() const
{
    return QPointF(posX_->value(), posY_->value());
}

QSizeF BarcodeDialog::sizeMm() const
{
    return QSizeF(sizeW_->value(), sizeH_->value());
}

bool BarcodeDialog::keepRatio() const
{
    return keepRatio_->isChecked();
}

int BarcodeDialog::rotationDeg() const
{
    for (int i = 0; i < 4; ++i) {
        if (rot_[i] && rot_[i]->isChecked())
            return i * 90;
    }
    return 0;
}

bool BarcodeDialog::showStartEndChars() const
{
    return showStartEnd_->isChecked();
}

void BarcodeDialog::setContent(const QString &text)
{
    contentEdit_->setText(text);
    updatePreview();
}

void BarcodeDialog::setZxingFormat(int format)
{
    const QVector<BarcodeTypeInfo> &catalog = barcodeTypeCatalog();
    for (int i = 0; i < catalog.size(); ++i) {
        if (catalog.at(i).zxing == format) {
            typeList_->setCurrentRow(i);
            return;
        }
    }
}

void BarcodeDialog::setSerial(int serial)
{
    serialSpin_->setValue(serial);
}

void BarcodeDialog::setPureBarcode(bool pure)
{
    charShow_->setCurrentIndex(pure ? 1 : 0);
}

void BarcodeDialog::setExcursionMm(double mm)
{
    excursion_->setValue(mm);
}

void BarcodeDialog::setAlign(int align)
{
    alignBox_->setCurrentIndex(qBound(0, align, 3));
}

void BarcodeDialog::setCharSize(double size)
{
    // 导入值取最接近档位（原版 UI 只有 8 档；.sef 里 CharSize 理论上可任意 float）。
    int best = 0;
    double bestDiff = qAbs(kCharSizeSteps[0] - size);
    for (int i = 1; i < 8; ++i) {
        const double diff = qAbs(kCharSizeSteps[i] - size);
        if (diff < bestDiff) {
            best = i;
            bestDiff = diff;
        }
    }
    charSize_->setCurrentIndex(best);
}

void BarcodeDialog::setPositionMm(const QPointF &pos)
{
    posX_->setValue(pos.x());
    posY_->setValue(pos.y());
}

void BarcodeDialog::setSizeMm(const QSizeF &size)
{
    sizeW_->setValue(size.width());
    sizeH_->setValue(size.height());
}

void BarcodeDialog::setKeepRatio(bool keep)
{
    keepRatio_->setChecked(keep);
}

void BarcodeDialog::setRotationDeg(int deg)
{
    const int i = qBound(0, deg / 90, 3);
    if (rot_[i])
        rot_[i]->setChecked(true);
}

void BarcodeDialog::setShowStartEndChars(bool show)
{
    showStartEnd_->setChecked(show);
}

void BarcodeDialog::setCurrentTab(int index)
{
    if (tabs_)
        tabs_->setCurrentIndex(index);
}

namespace {

// 内容为空时的预览样例：按码制给一个能编的串（截图口径 CODE39 = 0123456789）。
QString sampleBarcodeData(int zxingFormat)
{
    switch (zxingFormat) {
    case 2: return QStringLiteral("A01234567B");       // Codabar 要 A/B/C/D 起止
    case 16384: return QStringLiteral("036000291452"); // UPC-A（12 位）
    case 32768: return QStringLiteral("01234565");     // UPC-E
    case 64: return QStringLiteral("12345670");        // EAN-8
    case 128: return QStringLiteral("5901234123457");  // EAN-13
    default: return QStringLiteral("0123456789");
    }
}

} // namespace

void BarcodeDialog::updatePreview()
{
    const int format = zxingFormat();
    const bool supported = barcodeTypeSupported(format);
    // 截图取证：内容为空时预览显示样例串（CODE39 是 0123456789）。
    QString data = contentEdit_->text().trimmed();
    if (data.isEmpty())
        data = sampleBarcodeData(format);
    bool ok = false;
    QString modules;
    QString message;
    if (supported) {
        if (barcodeDataValid(data, format, &message))
            modules = barcodeModules(data, format, &ok);
    }
    preview_->setSample(ok ? modules : QString(), supported, data, message);
}
