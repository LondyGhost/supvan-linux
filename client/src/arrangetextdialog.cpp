#include "arrangetextdialog.h"

#include "symbolcatalog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

// 预览缩放：原版按字数在 0.25..0.8 挑（ScaleTransform），预观感自定口径取常量。
static constexpr double kPreviewScale = 0.55;

ArrangeTextDialog::ArrangeTextDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("排列文本"));
    resize(663, 380);

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);

    // 左：预览（label8「预览」+ 370×340 面板，反编译实证尺寸）。
    auto *left = new QVBoxLayout;
    left->addWidget(new QLabel(QStringLiteral("预览"), this));
    preview_ = new QLabel(this);
    preview_->setFixedSize(370, 340);
    preview_->setFrameShape(QFrame::StyledPanel);
    preview_->setAlignment(Qt::AlignCenter);
    left->addWidget(preview_);
    root->addLayout(left, 1);

    // 右：「设置」页签（原版 tabControl1 一页）。
    auto *tabs = new QGroupBox(QStringLiteral("设置"), this);
    auto *form = new QVBoxLayout(tabs);
    form->setContentsMargins(8, 14, 8, 8);

    // 6 个路径类型钮（原版 38×40 图标钮一排、GroupId 单选；原型用文字钮）。
    auto *paths = new QHBoxLayout;
    const char *pathNames[] = { "直线", "折线", "曲线", "矩形", "弧", "圆" };
    for (int i = 0; i < 6; ++i) {
        auto *btn = new QPushButton(QString::fromUtf8(pathNames[i]), this);
        btn->setCheckable(true);
        btn->setFixedSize(38, 34);
        btn->setProperty("pathStyle", i + 1);
        connect(btn, &QPushButton::clicked, this, [this, btn] {
            pathStyle_ = btn->property("pathStyle").toInt();
            syncButtons();
            syncAngles();
            syncPreview();
        });
        paths->addWidget(btn);
        pathButtons_.push_back(btn);
    }
    form->addLayout(paths);

    // 「文本」组：grbtext + tbContent（默认 ABCD1234，宋体 16 → 原型默认字族）。
    auto *textBox = new QGroupBox(QStringLiteral("文本"), this);
    auto *boxLayout = new QVBoxLayout(textBox);
    content_ = new QLineEdit(QStringLiteral("ABCD1234"), this);
    connect(content_, &QLineEdit::textChanged, this, [this] { syncPreview(); });
    boxLayout->addWidget(content_);
    form->addWidget(textBox);

    // 「开始/结束」角度行（numStart/numEnd 0..360，仅弧/圆可用）。
    auto *angles = new QHBoxLayout;
    angles->addWidget(new QLabel(QStringLiteral("开始"), this));
    startSpin_ = new QSpinBox(this);
    startSpin_->setRange(0, 360);
    angles->addWidget(startSpin_);
    angles->addWidget(new QLabel(QStringLiteral("结束"), this));
    endSpin_ = new QSpinBox(this);
    endSpin_->setRange(0, 360);
    angles->addWidget(endSpin_);
    connect(startSpin_, &QSpinBox::valueChanged, this, [this](int) { syncPreview(); });
    connect(endSpin_, &QSpinBox::valueChanged, this, [this](int) { syncPreview(); });
    form->addLayout(angles);

    // 显示基准线（chkShowBaseline 默认勾上；只进预览，FormClosing 落对象恒 false）。
    showBaseline_ = new QCheckBox(QStringLiteral("显示基准线(&G)"), this);
    showBaseline_->setChecked(true);
    connect(showBaseline_, &QCheckBox::toggled, this, [this] { syncPreview(); });
    form->addWidget(showBaseline_);
    form->addStretch(1);

    root->addWidget(tabs);

    // 确定/取消（原版按钮 68×24 右下角）。
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         Qt::Horizontal, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    syncButtons();
    syncAngles();
    syncPreview();
}

ArrangeTextValue ArrangeTextDialog::values() const
{
    ArrangeTextValue v;
    v.pathStyle = pathStyle_;
    v.startDeg = startSpin_->value();
    v.endDeg = endSpin_->value();
    v.showBaseline = showBaseline_->isChecked();
    v.text = content_->text();
    return v;
}

// 双击编辑：带出对象参数（原版无此流程，原型扩展）。
void ArrangeTextDialog::setValues(const ArrangeTextValue &v)
{
    content_->setText(v.text);
    showBaseline_->setChecked(v.showBaseline);
    if (v.pathStyle >= 1 && v.pathStyle <= 6)
        pathStyle_ = v.pathStyle;
    syncButtons();
    syncAngles();
    startSpin_->setValue(v.startDeg);
    endSpin_->setValue(v.pathStyle == 6 ? qMax(v.endDeg, 1) : v.endDeg);
    syncPreview();
}

void ArrangeTextDialog::syncButtons()
{
    for (QPushButton *btn : pathButtons_)
        btn->setChecked(btn->property("pathStyle").toInt() == pathStyle_);
}

// 原版 PathBtns_CheckedChanged：5/6 才启用角度（5 默认 0..180、6 默认 0..360，
// 切换时重置为这两个默认）。
void ArrangeTextDialog::syncAngles()
{
    const bool angleStyle = pathStyle_ == 5 || pathStyle_ == 6;
    startSpin_->setEnabled(angleStyle);
    endSpin_->setEnabled(angleStyle);
    if (angleStyle) {
        startSpin_->blockSignals(true);
        endSpin_->blockSignals(true);
        startSpin_->setValue(0);
        endSpin_->setValue(pathStyle_ == 6 ? 360 : 180);
        startSpin_->blockSignals(false);
        endSpin_->blockSignals(false);
        syncPreview();
    }
}

// 预览 = TestTextOnPath：原版直接把 350×350 工作区画进 370×340 面板再整体
// 缩放居中；基准线 = ShowPath 时画红路径。字形用画布同一套 arrangeTextGlyphs。
void ArrangeTextDialog::syncPreview()
{
    ArrangeTextValue v = values();
    v.showBaseline = showBaseline_->isChecked(); // 预览要画基准线

    QPixmap pm(preview_->size());
    pm.fill(Qt::white);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.translate(pm.width() * (1.0 - kPreviewScale) / 2.0,
                pm.height() * (1.0 - kPreviewScale) / 2.0);
    p.scale(kPreviewScale, kPreviewScale);

    // 基准线（原版 DrawText 里 ShowPath 分支画 _pathData 红线）。
    if (v.showBaseline) {
        const QVector<QPointF> path = LabelCanvas::arrangePreviewPath(v);
        if (path.size() >= 2) {
            QPen pen(Qt::red, 1.0);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(path);
        }
    }

    // 字形：预览盒 = 面板 px ÷ 8（mm×8 坐标系正好铺满面板，同原版比例）。
    const QRectF boxMm(0, 0, preview_->width() / 8.0, preview_->height() / 8.0);
    const SymbolPath glyphs = LabelCanvas::arrangeTextGlyphs(v, boxMm);
    p.setPen(QPen(Qt::black, 1.0));
    p.setBrush(Qt::NoBrush);
    if (glyphs.isValid())
        p.drawPath(symbolPath(glyphs));
    p.end();
    preview_->setPixmap(pm);
}
