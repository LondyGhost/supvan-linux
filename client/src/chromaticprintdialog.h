#pragma once

#include <QDialog>

class QPlainTextEdit;
class QPushButton;
class QLineEdit;

// 「多色打印」执行对话框（2026-12-09，两窗还原）：
// 入口 tsmPrintChromatic_Click（274 IL）：PrintSettingsForm 选打印机（原型无
// 设备层 → 跳过）→ 按对象颜色分色（Color2Enum + Distinct）→ BuildPrintImageList
// 逐色成像 → frmOEMPrintCrt 执行窗。原型还原分色统计 + 执行窗布点。
// 执行窗 frmOEMPrintCrt（UsbDev.dll 反编译）：标题「打印」ClientSize 315×152，
// 控件：lblmsg「准备就绪」、label2「已打印数量：」PrtCntEdit、label11「总共页数：」
// PrtContIn、btnAssStop「暂停打印」、picReDo「继续打印」。原型无设备 → 打印计数
// 不走真机，只做分色清单展示 +「关闭」。
class ChromaticPrintDialog final : public QDialog {
    Q_OBJECT
public:
    // colors：画布上统计出的去重颜色名列表（黑白红蓝绿黄…）；pageSizeMm
    // 是当前页尺寸（状态行显示用）。
    explicit ChromaticPrintDialog(const QStringList &colors,
                                  const QString &pageSizeText,
                                  QWidget *parent = nullptr);

private:
    QPlainTextEdit *log_ = nullptr;
};
