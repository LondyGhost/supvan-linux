#pragma once

#include "markcatalog.h"

#include <QDialog>
#include <QVector>

class QCheckBox;
class QListWidget;
class QPushButton;
class QScrollArea;
class QToolButton;

// 「标识」对话框（原版 TagMarkForm 逐方法反编译还原，UI 原文以 IL/#US 为准）：
// 顶部一条可横向滚动的分类按钮行（◀▶ 两个 20×20 箭头按钮逐个滚动），中间大图标
// 缩略图列表（90×90 黑实心预览），左下「空心填充」，右下 插入(&I)/完成。
// 反编译证据里的三处不可见遗留，不搬（详见 画布渲染证据.md §10.40）：
//   - label1「类型(&T):」/label2「标志列表(&L):」创建并设了全部属性，但从未加进
//     任何容器（孤儿控件，全量 InitializeComponent 仅 10 处容器 Add，无它们）——
//     此前交互定案里"显示两行标签"是误判，已修正；
//   - cbbTagMarkList 下拉（挂在 tpTagMark 里）被 pnlPage 整个盖住；
//   - tpTagMark 容器本身：z 序最底、面积被 pnlPage 覆盖。
// 行为定案（IL 实证，除注明外）：
//   - 分类按钮：x 从 5 起、间距 5、高 23、宽=文字实测宽+24，第 0 类白底其余浅灰
//     （点击处理 0x060019b3 未逐行取证，"本类白底其余浅灰并重灌列表"按初始状态
//     与列表数据流推定）；滚动用一条 1px 高隐形 HScrollBar，◀▶ 每次滚约一个按钮；
//   - 缩略图：ImageList 90×90（ColorDepth 32、透明），CreatePathPreview 把路径
//     等比缩进 80×80 居中、抗锯齿、FillPath 黑色——空心勾选不影响缩略图，只影响
//     插入到画布的对象（此前"40px 缩略图"是证据前的估记，按 90×90 修正）；
//   - 列表单选（MultiSelect=false）；原版未接任何列表事件 → 双击不插入；
//   - 「插入(&I)」发 insertRequested 不关窗（原版 btnInsert_Click → InsertObject）；
//     无选中项时不动作（原版该分支行为未取证）；「完成」accept()。
class MarkDialog final : public QDialog {
    Q_OBJECT
public:
    explicit MarkDialog(const QVector<MarkCategory> &categories, QWidget *parent = nullptr);

signals:
    // 插入当前选中符号（保持资源顺序的原 vector 引用），hollow=「空心填充」勾选。
    void insertRequested(const SymbolPath &symbol, bool hollow);

private:
    void selectCategory(int index);
    void scrollButtons(int direction);  // -1 = ◀，+1 = ▶（照 pcbLeft/pcbRight_Click）
    void updateArrows();

    QVector<MarkCategory> categories_;
    QListWidget *list_ = nullptr;
    QScrollArea *buttonStrip_ = nullptr;
    QVector<QPushButton *> categoryButtons_;
    QCheckBox *hollow_ = nullptr;
    QToolButton *leftArrow_ = nullptr;
    QToolButton *rightArrow_ = nullptr;
    int category_ = 0;  // 当前分类（第 0 类初始选中，InitNavButtons 初始白底实证）
};
