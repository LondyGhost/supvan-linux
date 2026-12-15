#include "pagesettingsdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QButtonGroup>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <cmath>

namespace {

// 连续纸类名单 = 反编译 cbbModels_SelectedIndexChanged 的启用判断原文：
// Continuous / LaminatedWrapContinuous / ShrinkTube / Tube / ContinuousHole /
// ReflectLight / LaminatedAluminum / MarkerTap / BoxShrinkTube_4_8 —— 名单内
// 「长度+自动」可用，其余（模切纸等）长度只读、值 = TapeLength。
// PaperType 数值来自反编译 Supvan.LibCore.DrawObjects.PageBackgrounds.PaperType。
bool paperTypeIsContinuous(int paperType)
{
    switch (paperType) {
    case 0:  // Continuous
    case 21: // LaminatedWrapContinuous
    case 7:  // ShrinkTube
    case 6:  // Tube
    case 9:  // ContinuousHole
    case 10: // ReflectLight
    case 11: // LaminatedAluminum
    case 8:  // MarkerTap
    case 15: // BoxShrinkTube_4_8
        return true;
    default:
        return false;
    }
}

constexpr double kLengthMinMm = kSettingsLengthMinMm;
constexpr double kLengthMaxMm = kSettingsLengthMaxMm;
// 页边距范围 = UpdatePaddingRange：0.2 .. (TapeLength−2)/2，步 0.1、两位小数。
constexpr double kPaddingMinMm = 0.2;
constexpr double kPaddingStepMm = 0.1;

} // namespace

bool PageSettingsDialog::lengthAuto() const
{
    return lengthAutoCheck_ && lengthAutoCheck_->isChecked();
}

bool PageSettingsDialog::lengthEnabled() const
{
    return lengthAutoCheck_ && lengthAutoCheck_->isEnabled();
}

PageSettingsDialog::PageSettingsDialog(const QVector<PaperPreset> &presets,
                                       const PaperPreset &currentPreset,
                                       double pageWidthMm, double pageHeightMm,
                                       QWidget *parent)
    : QDialog(parent)
    , presets_(presets)
    , current_(currentPreset)
    , pageLengthMm_(pageHeightMm)
    , pageWidthMm_(pageWidthMm)
    , pageHeightMm_(pageHeightMm)
{
    setWindowTitle(QStringLiteral("材料选项"));
    resize(568, 498);

    auto *root = new QVBoxLayout(this);
    auto *tabs = new QTabWidget(this);
    root->addWidget(tabs, 1);

    // ── 「材料」页：类型列表 + 规格下拉 + 长度 + 自动 + 读取（禁用）──
    auto *material = new QWidget(this);
    auto *mForm = new QVBoxLayout(material);

    // 类型列表：原版 lvKindList 41 项按 LabelKindVO（服务端下发）组织，静态语料
    // 只有 KindName 名单、没有各类覆盖的 PaperType 全集 —— 原型按 papers.json 里
    // 实际存在的 PaperType 聚合，项名取 41 清单里该类型的代表项（自定口径，
    // 状态档已注明）。paperType 数值 = 反编译 PaperType 枚举。
    mForm->addWidget(new QLabel(QStringLiteral("类型(&U):"), material));
    kindList_ = new QListWidget(material);
    struct KindEntry {
        const char *name;
        int paperType;
    };
    const KindEntry kindEntries[] = {
        { "间隙标签", 0 },        // Continuous
        { "普通标签", 1 },        // DieCut（papers.json 主力，919 条）
        { "医药标签", 3 },        // MarkerCard
        { "旗形标签", 4 },        // Flag
        { "标牌", 5 },            // Plate
        { "套管", 6 },            // Tube
        { "热缩管", 7 },          // ShrinkTube
        { "标记条", 8 },          // MarkerTap
        { "连续标签", 9 },        // ContinuousHole
        { "铜版纸", 12 },         // BlackMark
        { "黑色标记卡", 13 },     // BlackCard
        { "哑银纸", 14 },         // BlackSticker
        { "缠绕覆膜", 21 },       // LaminatedWrapContinuous
        { "缠绕覆膜(模切)", 22 }, // LaminatedWrapDieCut
    };
    int kindMatch = -1;
    for (const KindEntry &entry : kindEntries) {
        bool have = false;
        for (const PaperPreset &p : presets_) {
            if (p.paperType == entry.paperType) {
                have = true;
                break;
            }
        }
        if (!have)
            continue; // 目录里没有的类型不显示（原版 InitMaterial 也按机型过滤）
        kindList_->addItem(QString::fromUtf8(entry.name));
        kindList_->item(kindList_->count() - 1)
            ->setData(Qt::UserRole, entry.paperType);
        if (entry.paperType == current_.paperType)
            kindMatch = kindList_->count() - 1;
    }
    mForm->addWidget(kindList_, 1);

    auto *specRow = new QHBoxLayout;
    specRow->addWidget(new QLabel(QStringLiteral("规格(&I):"), material));
    modelCombo_ = new QComboBox(material);
    specRow->addWidget(modelCombo_, 1);
    mForm->addLayout(specRow);

    auto *lenRow = new QHBoxLayout;
    lenRow->addWidget(new QLabel(QStringLiteral("长度(&L):"), material));
    lengthSpin_ = new QDoubleSpinBox(material);
    lengthSpin_->setDecimals(1);
    lenRow->addWidget(lengthSpin_);
    lenRow->addWidget(new QLabel(QStringLiteral("mm"), material));
    lengthAutoCheck_ = new QCheckBox(QStringLiteral("自动(&A)"), material);
    lenRow->addWidget(lengthAutoCheck_);
    lenRow->addStretch(1);
    mForm->addLayout(lenRow);

    // 原版 btnRead_Click 从打印机读当前耗材（HID/USB/网络四条通道）；
    // 原型无设备层 → 恒禁用，tooltip 注明（原版 Load 里 SP/BP 禁用同口径）。
    auto *readRow = new QHBoxLayout;
    auto *btnRead = new QPushButton(QStringLiteral("读取(&R)"), material);
    btnRead->setEnabled(false);
    btnRead->setToolTip(QStringLiteral("从打印机读取当前耗材：原型无设备层，不可用"));
    readRow->addWidget(btnRead);
    readRow->addStretch(1);
    mForm->addLayout(readRow);
    tabs->addTab(material, QStringLiteral("材料"));

    // ── 「布局」页：方向 + 页边距 + 拼接 ──
    auto *layoutPage = new QWidget(this);
    auto *lForm = new QVBoxLayout(layoutPage);

    // 方向（反编译 FormClosed：Orientation ← 方向钮；Horizontal = 横向）。
    auto *dirBox = new QGroupBox(QStringLiteral("方向"), layoutPage);
    auto *dirRow = new QHBoxLayout(dirBox);
    auto *portraitBtn = new QRadioButton(QStringLiteral("纵向(&V)"), dirBox);
    auto *landscapeBtn = new QRadioButton(QStringLiteral("横向(&H)"), dirBox);
    dirRow->addWidget(portraitBtn);
    dirRow->addWidget(landscapeBtn);
    dirRow->addStretch(1);
    lForm->addWidget(dirBox);
    // 原型口径（与 syncOrientationButtons 一致）：纵向 = 页宽是带宽（tapeWidth），
    // 横向 = 页宽是标签长（tapeLength）。初值按画布页宽与预设两维的关系推，
    // 推不出（方纸/目录没有）默认纵向。
    bool landscapeNow = false;
    if (pageWidthMm_ > 0.1 && pageHeightMm_ > 0.1
        && qAbs(current_.tapeWidthMm - current_.tapeLengthMm) > 0.5) {
        landscapeNow = qAbs(pageWidthMm_ - current_.tapeLengthMm) < 0.5
                       && qAbs(pageHeightMm_ - current_.tapeWidthMm) < 0.5;
    }
    portraitBtn->setChecked(!landscapeNow);
    landscapeBtn->setChecked(landscapeNow);
    auto *orientationGroup = new QButtonGroup(this);
    orientationGroup->addButton(portraitBtn);
    orientationGroup->addButton(landscapeBtn);

    // 页边距 = groupBox2「页边距」：左/右/上/下四个数值框（原版顺序 左右上/下）。
    auto *padBox = new QGroupBox(QStringLiteral("页边距"), layoutPage);
    auto *padGrid = new QGridLayout(padBox);
    auto makePad = [this, padBox, padGrid](int row, int col, const QString &name,
                                           QDoubleSpinBox *&spin) {
        padGrid->addWidget(new QLabel(name, padBox), row, col * 2);
        spin = new QDoubleSpinBox(padBox);
        spin->setDecimals(2);
        spin->setSingleStep(kPaddingStepMm);
        spin->setMinimum(kPaddingMinMm);
        spin->setSuffix(QStringLiteral(" mm"));
        padGrid->addWidget(spin, row, col * 2 + 1);
    };
    makePad(0, 0, QStringLiteral("左(&L):"), paddingLeft_);
    makePad(0, 1, QStringLiteral("右(&R):"), paddingRight_);
    makePad(1, 0, QStringLiteral("上(&T):"), paddingTop_);
    makePad(1, 1, QStringLiteral("下(&B):"), paddingBottom_);
    lForm->addWidget(padBox);

    // 拼接 = grbspell「拼接」：垂直数量/垂直间距/水平数量/水平间距
    //（数量 1..8，间距 0..10 步 0.2）。原型只落字段随 .sef ModelJson 往返，
    // 画布多联绘制不接（状态档已注明）。
    auto *spellBox = new QGroupBox(QStringLiteral("拼接"), layoutPage);
    auto *spellForm = new QFormLayout(spellBox);
    auto makeCount = [spellBox](QSpinBox *&spin) {
        spin = new QSpinBox(spellBox);
        spin->setRange(1, 8);
    };
    auto makeSpace = [spellBox](QDoubleSpinBox *&spin) {
        spin = new QDoubleSpinBox(spellBox);
        spin->setRange(0.0, 10.0);
        spin->setDecimals(1);
        spin->setSingleStep(0.2);
        spin->setSuffix(QStringLiteral(" mm"));
    };
    makeCount(vCountSpin_);
    makeSpace(vSpaceSpin_);
    makeCount(hCountSpin_);
    makeSpace(hSpaceSpin_);
    spellForm->addRow(QStringLiteral("垂直数量:"), vCountSpin_);
    spellForm->addRow(QStringLiteral("垂直间距:"), vSpaceSpin_);
    spellForm->addRow(QStringLiteral("水平数量:"), hCountSpin_);
    spellForm->addRow(QStringLiteral("水平间距:"), hSpaceSpin_);
    lForm->addWidget(spellBox);
    lForm->addStretch(1);
    tabs->addTab(layoutPage, QStringLiteral("布局"));

    // 确定/取消（原版 btnOK/btnCancel 68×24 右下）。
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         Qt::Horizontal, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    // 确定 = 原版 FormClosed（OK）写回序的第一步：Orientation ← 方向钮
    //（反编译：Horizontal = 1；然后 padding → 拼接 → 页长——padding/拼接由
    // MainWindow 从 values() 副本取走）。
    connect(buttons, &QDialogButtonBox::accepted, this, [this, landscapeBtn] {
        current_.orientation = landscapeBtn->isChecked() ? 1 : 0;
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    // 初值（原版 InitPageLayout / cbbModels_SelectedIndexChanged 的只读兜底口径）：
    // 现值超出范围时夹到范围内（原版 InitPageLayout 同款）。
    const double padMax = qMax(kPaddingMinMm, (current_.tapeLengthMm - 2.0) / 2.0);
    for (QDoubleSpinBox *spin : { paddingLeft_, paddingRight_, paddingTop_, paddingBottom_ }) {
        spin->setMaximum(padMax);
    }
    paddingLeft_->setValue(qBound(kPaddingMinMm, current_.padding.left, padMax));
    paddingRight_->setValue(qBound(kPaddingMinMm, current_.padding.right, padMax));
    paddingTop_->setValue(qBound(kPaddingMinMm, current_.padding.top, padMax));
    paddingBottom_->setValue(qBound(kPaddingMinMm, current_.padding.bottom, padMax));
    vCountSpin_->setValue(qBound(1, current_.vCount, 8));
    vSpaceSpin_->setValue(qBound(0.0, current_.vSpaceMm, 10.0));
    hCountSpin_->setValue(qBound(1, current_.hCount, 8));
    hSpaceSpin_->setValue(qBound(0.0, current_.hSpaceMm, 10.0));

    kindList_->setCurrentRow(kindMatch >= 0 ? kindMatch : 0);
    connect(kindList_, &QListWidget::itemSelectionChanged, this,
            &PageSettingsDialog::syncModels);
    connect(modelCombo_, &QComboBox::currentIndexChanged, this,
            &PageSettingsDialog::syncLengthEnabled);
    connect(lengthSpin_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        pageLengthMm_ = v;
    });

    syncModels();
}

// 规格下拉 = papers.json 里同 PaperType 的全部预设（原版按 LabelKindVO.PageModels
// 下发，原型本地反查，自定口径）。最接近当前页尺寸的一条为初选。
void PageSettingsDialog::syncModels()
{
    const int paperType =
        kindList_->currentItem()
            ? kindList_->currentItem()->data(Qt::UserRole).toInt()
            : current_.paperType;
    modelCombo_->blockSignals(true);
    modelCombo_->clear();
    presetIndex_ = -1;
    int bestCombo = -1;
    double bestDist = 1e18;
    for (int i = 0; i < presets_.size(); ++i) {
        const PaperPreset &p = presets_.at(i);
        if (p.paperType != paperType)
            continue;
        modelCombo_->addItem(p.label());
        modelCombo_->setItemData(modelCombo_->count() - 1, i); // 目录真下标
        const double dist = std::abs(p.tapeWidthMm - pageWidthMm_) +
                            std::abs(p.tapeLengthMm - pageHeightMm_);
        if (dist < bestDist) {
            bestDist = dist;
            bestCombo = modelCombo_->count() - 1;
        }
    }
    if (bestCombo >= 0)
        modelCombo_->setCurrentIndex(bestCombo);
    modelCombo_->blockSignals(false);
    syncLengthEnabled();
}

// 长度/自动的启停 = cbbModels_SelectedIndexChanged：连续纸类可用、模切只读
// （值 = TapeLength）；范围 = T50/T80 分支 20..120。
void PageSettingsDialog::syncLengthEnabled()
{
    presetIndex_ = modelCombo_->currentData().isValid()
                       ? modelCombo_->currentData().toInt()
                       : -1;
    PaperPreset preset = current_;
    if (presetIndex_ >= 0 && presetIndex_ < presets_.size())
        preset = presets_.at(presetIndex_);
    const bool continuous = paperTypeIsContinuous(preset.paperType);
    lengthSpin_->setRange(kLengthMinMm, kLengthMaxMm);
    lengthSpin_->setEnabled(continuous);
    lengthAutoCheck_->setEnabled(continuous);
    if (continuous) {
        // 连续纸：长度初值 = 画布页高（走纸向长度，原版 = 页面纸宽 px ÷ DPI），
        // 超出 20..120 时夹到范围（页面字段 PageLength 是整数，原型保留小数）。
        const double len = pageLengthMm_ > 0.1 ? pageLengthMm_ : preset.tapeLengthMm;
        lengthSpin_->setValue(qBound(kLengthMinMm, len, kLengthMaxMm));
    } else {
        lengthSpin_->setValue(qBound(kLengthMinMm, preset.tapeLengthMm, kLengthMaxMm));
    }
    pageLengthMm_ = lengthSpin_->value();
}
