#include "cabledialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

namespace {
// 原版 nudCableSize：min 2 max 200 步 0.1（InitializeComponent；InitWrapLayout
// 把最小抬到 5、InitFoldedLayout 抬回 0 —— 原型统一 2..200，缠绕最小 5 由
// syncPages 抬，文档已注明）。nudBlockCount 1..50、nudBlockWidth 2..200 步 0.1。
constexpr double kSizeMinMm = 2.0;
constexpr double kFoldedSizeMinMm = 0.0; // InitFoldedLayout: nudCableSize.Minimum = 0m
constexpr double kSizeMaxMm = 200.0;
constexpr double kWrapSizeMinMm = 5.0;   // InitWrapLayout: nudCableSize.Minimum = 5m
constexpr int kBlockCountMin = 1;
constexpr int kBlockCountMax = 50;
constexpr double kBlockWidthMinMm = 2.0;
constexpr double kBlockWidthMaxMm = 200.0;
} // namespace

// LastUsedStyle = CableForm 静态字段（跨对话框实例），只记新建模式确认的样式。
int CableDialog::lastUsedStyle_ = 0;

CableDialog::CableDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("线缆标签"));
    resize(528, 520);

    auto *root = new QVBoxLayout(this);

    // ── 标签类型（cbbCableStyles 4 项 + LastUsedStyle 记忆）──
    auto *typeRow = new QHBoxLayout;
    typeRow->addWidget(new QLabel(QStringLiteral("标签类型(&T):"), this));
    styleCombo_ = new QComboBox(this);
    styleCombo_->addItems({ QStringLiteral("对折标签"), QStringLiteral("缠绕标签"),
                            QStringLiteral("面板标签"), QStringLiteral("端口标签") });
    typeRow->addWidget(styleCombo_);
    typeRow->addStretch(1);
    root->addLayout(typeRow);

    // ── 预览（pbPreview 476×125，实时重画）──
    auto *previewBox = new QGroupBox(QStringLiteral("预览"), this);
    auto *previewLayout = new QVBoxLayout(previewBox);
    preview_ = new QLabel(previewBox);
    preview_->setMinimumHeight(125);
    preview_->setStyleSheet(QStringLiteral("background:#ffffff; border:1px solid #c8cdd4;"));
    previewLayout->addWidget(preview_);
    root->addWidget(previewBox);

    // ── 对折/缠绕：计量单位 + 数值（cableContainer1 那组）──
    unitBox_ = new QGroupBox(this);
    auto *unitRow = new QHBoxLayout(unitBox_);
    unitRow->addWidget(new QLabel(QStringLiteral("计量单位(&U):"), unitBox_));
    perimeterBtn_ = new QRadioButton(QStringLiteral("电缆周长"), unitBox_);
    diameterBtn_ = new QRadioButton(QStringLiteral("电缆直径"), unitBox_);
    auto *unitGroup = new QButtonGroup(this);
    unitGroup->addButton(perimeterBtn_);
    unitGroup->addButton(diameterBtn_);
    unitRow->addWidget(perimeterBtn_);
    unitRow->addWidget(diameterBtn_);
    unitRow->addStretch(1);
    root->addWidget(unitBox_);

    auto *sizeRow = new QHBoxLayout;
    auto *sizeLabel = new QLabel(QStringLiteral("数值(&L):"), this);
    sizeRowLabels_.append(sizeLabel);
    sizeRow->addWidget(sizeLabel);
    sizeSpin_ = new QDoubleSpinBox(this);
    sizeSpin_->setDecimals(1);
    sizeSpin_->setSingleStep(0.1);
    sizeRow->addWidget(sizeSpin_);
    auto *sizeMmLabel = new QLabel(QStringLiteral("mm"), this);
    sizeRowLabels_.append(sizeMmLabel);
    sizeRow->addWidget(sizeMmLabel);
    repeatText_ = new QCheckBox(QStringLiteral("重复文本(&R)"), this);
    sizeRow->addWidget(repeatText_);
    sizeRow->addStretch(1);
    root->addLayout(sizeRow);

    // ── 缠绕：样式一/样式二（panel2，原版只在缠绕可见）──
    styleBox_ = new QGroupBox(QStringLiteral("样式(&S):"), this);
    auto *styleRow = new QHBoxLayout(styleBox_);
    styleFullBtn_ = new QRadioButton(QStringLiteral("样式一"), styleBox_);
    styleHalfBtn_ = new QRadioButton(QStringLiteral("样式二"), styleBox_);
    auto *styleGroup = new QButtonGroup(this);
    styleGroup->addButton(styleFullBtn_);
    styleGroup->addButton(styleHalfBtn_);
    styleRow->addWidget(styleFullBtn_);
    styleRow->addWidget(styleHalfBtn_);
    styleRow->addStretch(1);
    root->addWidget(styleBox_);

    // ── 对折：布局 4 钮（gbCableLayout，原版图标钮 AAAA/AABB/AAAAV/AABBV）──
    layoutBox_ = new QGroupBox(QStringLiteral("布局(&L)"), this);
    auto *layoutRow = new QHBoxLayout(layoutBox_);
    const char *layoutNames[] = { "AAAA", "AABB", "AAAAV", "AABBV" };
    auto *layoutGroup = new QButtonGroup(this);
    for (int i = 0; i < 4; ++i) {
        auto *btn = new QRadioButton(QString::fromUtf8(layoutNames[i]), layoutBox_);
        layoutGroup->addButton(btn, i);
        layoutRow->addWidget(btn);
        layoutBtns_.append(btn);
    }
    layoutRow->addStretch(1);
    root->addWidget(layoutBox_);

    // ── 对折：AB 段文本（原型扩展输入；原版段落双击画布改，AA/BB 默认）──
    textBox_ = new QGroupBox(this);
    auto *textForm = new QFormLayout(textBox_);
    textAEdit_ = new QLineEdit(textBox_);
    textBEdit_ = new QLineEdit(textBox_);
    textForm->addRow(QStringLiteral("A 段文本:"), textAEdit_);
    textForm->addRow(QStringLiteral("B 段文本:"), textBEdit_);
    root->addWidget(textBox_);

    // ── 面板/端口：方向 + 分割线 + 对象设置（cableContainer2 那组）──
    dirBox_ = new QGroupBox(QStringLiteral("方向"), this);
    auto *dirRow = new QHBoxLayout(dirBox_);
    portraitBtn_ = new QRadioButton(QStringLiteral("纵向(&V)"), dirBox_);
    landscapeBtn_ = new QRadioButton(QStringLiteral("横向(&H)"), dirBox_);
    auto *dirGroup = new QButtonGroup(this);
    dirGroup->addButton(portraitBtn_);
    dirGroup->addButton(landscapeBtn_);
    dirRow->addWidget(portraitBtn_);
    dirRow->addWidget(landscapeBtn_);
    dirRow->addStretch(1);
    root->addWidget(dirBox_);

    splitBox_ = new QGroupBox(QStringLiteral("分割线(&I)"), this);
    auto *splitRow = new QHBoxLayout(splitBox_);
    const char *splitNames[] = { "无", "点线", "划线", "实线" };
    auto *splitGroup = new QButtonGroup(this);
    for (int i = 0; i < 4; ++i) {
        auto *btn = new QRadioButton(QString::fromUtf8(splitNames[i]), splitBox_);
        splitGroup->addButton(btn, i);
        splitRow->addWidget(btn);
        splitBtns_.append(btn);
    }
    splitRow->addStretch(1);
    root->addWidget(splitBox_);

    objBox_ = new QGroupBox(QStringLiteral("对象设置"), this);
    auto *objForm = new QFormLayout(objBox_);
    blockWidthSpin_ = new QDoubleSpinBox(objBox_);
    blockWidthSpin_->setDecimals(1);
    blockWidthSpin_->setSingleStep(0.1);
    objForm->addRow(QStringLiteral("模块长度(&L):"), blockWidthSpin_);
    blockCountSpin_ = new QSpinBox(objBox_);
    objForm->addRow(QStringLiteral("块数(&N):"), blockCountSpin_);
    root->addWidget(objBox_);

    // ── 确定/取消 ──
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         Qt::Horizontal, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    // Done()：New 模式确定才写 LastUsedStyle（静态，跨实例）；Edit 模式不写。
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        stashCurrent();
        if (!editMode_)
            lastUsedStyle_ = styleCombo_->currentIndex();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    // ── 初值（原版 CreateNewDrawObject：各类型槽 = 各自 .ctor 默认——Wrap
    // CableSize=2f、FacePlate Horizontal/Dot、Panel Vertical/Dash（Panel 子类
    // 仅 .ctor 改默认）；新建样式记忆 = LastUsedStyle 静态字段）──
    slots_[1].cableSizeMm = 2.0;  // DrawCableWrap .ctor: CableSize = 2f
    slots_[3].orientation = 1;    // DrawCablePanel .ctor: Orientation = Vertical
    slots_[3].splitStyle = 2;     // DrawCablePanel .ctor: SplitStyle = Dash
    value_ = slots_[qBound(0, lastUsedStyle_, 3)];
    sizeSpin_->setRange(kFoldedSizeMinMm, kSizeMaxMm);
    blockCountSpin_->setRange(kBlockCountMin, kBlockCountMax);
    blockWidthSpin_->setRange(kBlockWidthMinMm, kBlockWidthMaxMm);
    perimeterBtn_->setChecked(value_.unit == 0);
    diameterBtn_->setChecked(value_.unit == 1);
    sizeSpin_->setValue(value_.cableSizeMm);
    repeatText_->setChecked(value_.repeatText);
    styleFullBtn_->setChecked(value_.styleFull);
    styleHalfBtn_->setChecked(!value_.styleFull);
    layoutBtns_.at(value_.layout)->setChecked(true);
    portraitBtn_->setChecked(value_.orientation == 1);
    landscapeBtn_->setChecked(value_.orientation == 0);
    splitBtns_.at(value_.splitStyle)->setChecked(true);
    blockCountSpin_->setValue(value_.blockCount);
    blockWidthSpin_->setValue(value_.blockWidthMm);
    textAEdit_->setText(value_.textA);
    textBEdit_->setText(value_.textB);
    styleCombo_->setCurrentIndex(value_.style);    // ── 事件（AddEvents：全部控件改动 → 预览重画；数值/参数改动同时暂存进
    // 类型参数槽，切类型再切回不丢——原版 _drawCable* 三对象并持口径）──
    connect(styleCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        stashCurrent();       // 把当前页参数存回旧类型的槽
        syncPages();
        stashCurrent();       // 换页后立刻记新类型的初值（下回切回用）
        syncPreview();
    });
    connect(perimeterBtn_, &QRadioButton::toggled, this, [this](bool on) {
        // 原版只接 btnPerimeter.CheckedChanged：勾上 ×π、取消 ÷π（一次切换
        // 恰好一次换算）；两个钮的 toggled 都接会双次换算，故只接这一个。
        syncUnitValue(on);
        stashCurrent();
        syncPreview();
    });
    connect(diameterBtn_, &QRadioButton::toggled, this, [this](bool) {
        // diameter 的 toggled 只为刷新预览（换算已在 perimeter 里做过）。
        stashCurrent();
        syncPreview();
    });
    connect(sizeSpin_, &QDoubleSpinBox::valueChanged, this, [this](double) {
        stashCurrent();
        syncPreview();
    });
    connect(repeatText_, &QCheckBox::toggled, this, [this](bool) {
        stashCurrent();
        syncPreview();
    });
    connect(styleFullBtn_, &QRadioButton::toggled, this, [this](bool on) {
        styleHalfBtn_->setChecked(!on);
        syncPreview();
    });
    connect(styleHalfBtn_, &QRadioButton::toggled, this, [this](bool on) {
        styleFullBtn_->setChecked(!on);
        syncPreview();
    });
    for (int i = 0; i < layoutBtns_.size(); ++i) {
        connect(layoutBtns_.at(i), &QRadioButton::toggled, this, [this](bool) {
            stashCurrent();
            syncPreview();
        });
    }
    connect(portraitBtn_, &QRadioButton::toggled, this, [this](bool) {
        stashCurrent();
        syncPreview();
    });
    connect(landscapeBtn_, &QRadioButton::toggled, this, [this](bool) {
        stashCurrent();
        syncPreview();
    });
    for (int i = 0; i < splitBtns_.size(); ++i) {
        connect(splitBtns_.at(i), &QRadioButton::toggled, this, [this](bool) {
            stashCurrent();
            syncPreview();
        });
    }
    connect(blockCountSpin_, &QSpinBox::valueChanged, this, [this](int) {
        stashCurrent();
        syncPreview();
    });
    connect(blockWidthSpin_, &QDoubleSpinBox::valueChanged, this, [this](double) {
        stashCurrent();
        syncPreview();
    });
    connect(textAEdit_, &QLineEdit::textChanged, this, [this](const QString &) {
        stashCurrent();
        syncPreview();
    });
    connect(textBEdit_, &QLineEdit::textChanged, this, [this](const QString &) {
        stashCurrent();
        syncPreview();
    });

    syncPages();
}

void CableDialog::setValues(const CableValue &v)
{
    // 双击编辑 = 原版 InitViewByDrawObject：把对象参数灌进对应类型槽再上屏
    //（其他类型的槽保持默认 = CableValue{}，同原版 _drawCable* 各自 .ctor）。
    editMode_ = true; // FormMode.Edit：Done() 不写 LastUsedStyle
    slots_[v.style] = v;
    value_ = v;
    // 灌值期间屏蔽信号：setChecked/setValue 会触发 toggled/valueChanged，
    // 周长换算和 stash 会被中途带跑（原版 InitView 是直接赋控件值不走事件）。
    const QSignalBlocker b1(perimeterBtn_);
    const QSignalBlocker b2(diameterBtn_);
    const QSignalBlocker b3(sizeSpin_);
    const QSignalBlocker b4(repeatText_);
    const QSignalBlocker b5(styleFullBtn_);
    const QSignalBlocker b6(styleHalfBtn_);
    const QSignalBlocker b7(styleCombo_);
    const QSignalBlocker b8(blockCountSpin_);
    const QSignalBlocker b9(blockWidthSpin_);
    const QSignalBlocker b10(textAEdit_);
    const QSignalBlocker b11(textBEdit_);
    QVector<QSignalBlocker *> layoutBlockers;
    for (QRadioButton *btn : layoutBtns_)
        layoutBlockers.append(new QSignalBlocker(btn));
    QVector<QSignalBlocker *> splitBlockers;
    for (QRadioButton *btn : splitBtns_)
        splitBlockers.append(new QSignalBlocker(btn));
    const QSignalBlocker b12(portraitBtn_);
    const QSignalBlocker b13(landscapeBtn_);
    styleCombo_->setCurrentIndex(v.style);
    perimeterBtn_->setChecked(v.unit == 0);
    diameterBtn_->setChecked(v.unit == 1);
    sizeSpin_->setValue(v.cableSizeMm);
    repeatText_->setChecked(v.repeatText);
    styleFullBtn_->setChecked(v.styleFull);
    styleHalfBtn_->setChecked(!v.styleFull);
    layoutBtns_.at(qBound(0, v.layout, 3))->setChecked(true);
    portraitBtn_->setChecked(v.orientation == 1);
    landscapeBtn_->setChecked(v.orientation == 0);
    splitBtns_.at(qBound(0, v.splitStyle, 3))->setChecked(true);
    blockCountSpin_->setValue(v.blockCount);
    blockWidthSpin_->setValue(v.blockWidthMm);
    textAEdit_->setText(v.textA);
    textBEdit_->setText(v.textB);
    qDeleteAll(layoutBlockers);
    qDeleteAll(splitBlockers);
    syncPages();
    syncPreview();
}

CableValue CableDialog::values() const
{
    // 当前页控件 → CableValue（value_ 已被 stashCurrent 同步，这里只需兜底
    // 文本空值回退 AA/BB——原版空段落文本 = 默认 AA/BB）。
    CableValue out = value_;
    out.style = styleCombo_->currentIndex();
    out.textA = textAEdit_->text().isEmpty() ? QStringLiteral("AA") : textAEdit_->text();
    out.textB = textBEdit_->text().isEmpty() ? QStringLiteral("BB") : textBEdit_->text();
    return out;
}

// 控件 → 当前类型槽（原版 BuildDrawCable 每次从控件新建对象，原型改用槽暂存，
// 切类型不丢参数——与 _drawCable* 三对象并持同口径）。
void CableDialog::stashCurrent()
{
    const int style = styleCombo_->currentIndex();
    if (style < 0 || style > 3)
        return;
    CableValue &out = slots_[style];
    out.style = style;
    out.unit = perimeterBtn_->isChecked() ? 0 : 1;
    out.cableSizeMm = sizeSpin_->value();
    out.layout = 0;
    for (int i = 0; i < layoutBtns_.size(); ++i) {
        if (layoutBtns_.at(i)->isChecked())
            out.layout = i;
    }
    out.repeatText = repeatText_->isChecked();
    out.styleFull = styleFullBtn_->isChecked();
    out.orientation = portraitBtn_->isChecked() ? 1 : 0;
    out.splitStyle = 1;
    for (int i = 0; i < splitBtns_.size(); ++i) {
        if (splitBtns_.at(i)->isChecked())
            out.splitStyle = i;
    }
    out.blockCount = blockCountSpin_->value();
    out.blockWidthMm = blockWidthSpin_->value();
    out.textA = textAEdit_->text().isEmpty() ? QStringLiteral("AA") : textAEdit_->text();
    out.textB = textBEdit_->text().isEmpty() ? QStringLiteral("BB") : textBEdit_->text();
}

// 显隐切换 = cbbCableStyles_SelectedIndexChanged 的四个 case：
//   对折：容器1 可见、布局可见、样式行隐藏、重复文本隐藏；
//   缠绕：容器1 可见、重复文本可见、样式行可见；
//   面板/端口：容器2 那组可见（方向/分割线/对象设置），计量单位/数值隐藏。
// 缠绕数值最小 5（InitWrapLayout nudCableSize.Minimum=5）；对折回 2。
void CableDialog::syncPages()
{
    const int style = styleCombo_->currentIndex();
    const bool folded = style == 0;
    const bool wrap = style == 1;
    const bool faceOrPanel = style == 2 || style == 3;
    layoutBox_->setVisible(folded);
    textBox_->setVisible(folded);
    repeatText_->setVisible(wrap);
    styleBox_->setVisible(wrap);
    unitBox_->setVisible(!faceOrPanel);
    // 数值行 = sizeSpin_ 的宿主行：直接藏行里的 spin/checkbox 的父窗体不行，
    // 用「数值行」的可见性挂在 sizeSpin_ 上（行不是 QWidget，藏 Label+spin+
    // checkbox 三个控件）。
    sizeSpin_->setVisible(!faceOrPanel);
    for (int i = 0; i < sizeRowLabels_.size(); ++i)
        sizeRowLabels_.at(i)->setVisible(!faceOrPanel);
    repeatText_->setVisible(wrap && !faceOrPanel);
    dirBox_->setVisible(faceOrPanel);
    splitBox_->setVisible(faceOrPanel);
    objBox_->setVisible(faceOrPanel);
    // 数值下限按类型：InitFoldedLayout Minimum=0 / InitWrapLayout Minimum=5
    //（面板/端口不显示数值钮，不动）。上下界 200 同原版 nudCableSize.Maximum。
    if (wrap) {
        sizeSpin_->setMinimum(kWrapSizeMinMm);
        // 原版把当前值夹进 [5,200]（Minimum 赋值自动夹）。
        sizeSpin_->setValue(qBound(kWrapSizeMinMm, sizeSpin_->value(), kSizeMaxMm));
    } else if (folded) {
        sizeSpin_->setMinimum(kFoldedSizeMinMm);
        sizeSpin_->setValue(qBound(kFoldedSizeMinMm, sizeSpin_->value(), kSizeMaxMm));
    }
}

// 计量单位切档换算 = btnPerimeter_CheckedChanged：勾上（周长）值 ×π、取消 ÷π。
void CableDialog::syncUnitValue(bool perimeter)
{
    if (perimeter)
        sizeSpin_->setValue(sizeSpin_->value() * M_PI);
    else
        sizeSpin_->setValue(sizeSpin_->value() / M_PI);
}

// 预览重画 = pbPreview_Paint：BuildDrawCable + BuildCableLayouts + Draw 的
// 原型版 —— cableLayoutGeom 按预览框切格，格文本居中、轴/分割线全画。
void CableDialog::syncPreview()
{
    if (!preview_)
        return;
    const CableValue v = values();
    QPixmap pix(preview_->size());
    pix.fill(Qt::white);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    // 预览框 = 页面系画布（原版 SetBounds(pbPreview.ClientRectangle)）。
    const QRectF box(4.0, 3.0, pix.width() - 8.0, pix.height() - 6.0);
    const LabelCanvas::CableLayoutGeom geom = LabelCanvas::cableLayoutGeom(v, box);
    for (const LabelCanvas::CableCell &cell : geom.cells) {
        p.save();
        if (cell.rotationDeg) {
            p.translate(cell.boxMm.center());
            p.rotate(cell.rotationDeg);
            p.translate(-cell.boxMm.center());
        }
        p.setPen(Qt::black);
        QFont f = font();
        f.setBold(true);
        f.setPixelSize(qMax(6, qRound(qMin(cell.boxMm.width(), cell.boxMm.height()) * 0.7)));
        p.setFont(f);
        p.drawText(cell.boxMm, Qt::AlignHCenter | Qt::AlignVCenter, cell.text);
        p.restore();
    }
    if (!geom.splitLines.isEmpty()) {
        for (const LabelCanvas::CableLayoutGeom::LineSeg &seg : geom.splitLines) {
            Qt::PenStyle style = Qt::DotLine;
            if (seg.splitStyle == 2)
                style = Qt::DashLine;
            else if (seg.splitStyle == 3)
                style = Qt::SolidLine;
            p.setPen(QPen(Qt::black, 1.0, style));
            p.drawLine(seg.from, seg.to);
        }
    }
    if (v.style == 0) {
        if (geom.axisMidlineOnly) {
            p.setPen(QPen(Qt::lightGray, 1.0, Qt::DashDotLine));
            p.drawLine(geom.axisMidFrom, geom.axisMidTo);
        } else {
            p.setPen(QPen(Qt::lightGray, 1.0, Qt::DashLine));
            for (const LabelCanvas::CableLayoutGeom::LineSeg &seg : geom.axisLines)
                p.drawLine(seg.from, seg.to);
            p.setPen(QPen(Qt::black, 1.0, Qt::DashDotLine));
            p.drawLine(geom.axisMidFrom, geom.axisMidTo);
        }
    }
    p.end();
    preview_->setPixmap(pix);
}
