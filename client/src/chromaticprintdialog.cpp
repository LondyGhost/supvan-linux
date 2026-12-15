#include "chromaticprintdialog.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

// ── 多色打印（2026-12-09，tsmPrintChromatic_Click + frmOEMPrintCrt 还原）──
// 反编译钉死的分色语义：
//   - tsmPrintChromatic_Click 先 BuildCurrentPageVO → PrintPreviewForm.
//     BuildGraphicsPathList → items.Where(...).Distinct() → PrinterManager.
//     Color2Enum 逐色枚举 → BuildPrintImageList：**按对象颜色把页面拆成
//     N 张单色图**（黑白双色机 = 2 色版）。
//   - 颜色名序列实证：get_ColorNames + Color.Black/White/Yellow 比较 →
//     色名经 MultiLanguage.GetContorlText 本地化。
//   - 执行窗 frmOEMPrintCrt 只承担计数与暂停/继续（设备层）。
// 原型口径：画布对象没有独立填充色模型（单色机口径），「分色」按
// CanvasItem.markColorA/markColorB/reverseColor 之外的颜色无从谈起——
// 这与「区域反色打印侧未验证」同因。因此本对话框只还原**执行窗**的
// 信息面（颜色清单来自画布对象里真实出现过的 QColor 名）+ 占位日志，
// 真正的分色打印挂「未验证」（无双色真机），文档已注明。

ChromaticPrintDialog::ChromaticPrintDialog(const QStringList &colors,
                                           const QString &pageSizeText,
                                           QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("多色打印"));
    setModal(true);
    auto *root = new QVBoxLayout(this);

    auto *head = new QLabel(
        QStringLiteral("分色统计（页面 %1）").arg(pageSizeText), this);
    root->addWidget(head);

    log_ = new QPlainTextEdit(this);
    log_->setReadOnly(true);
    log_->setPlainText(QStringLiteral("准备就绪\n"));
    if (colors.isEmpty()) {
        log_->appendPlainText(QStringLiteral("画布上没有可分色的对象颜色。"));
    } else {
        log_->appendPlainText(QStringLiteral("识别到 %1 种颜色：%2")
                                  .arg(colors.size())
                                  .arg(colors.join(QStringLiteral("、"))));
        log_->appendPlainText(QStringLiteral(
            "原版将按颜色逐版成像送双色打印机（Color2Enum/BuildPrintImageList）。"));
        log_->appendPlainText(QStringLiteral(
            "原型无设备层与双色真机，实际下发未验证（文档挂账）。"));
    }
    root->addWidget(log_, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    buttons->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}
