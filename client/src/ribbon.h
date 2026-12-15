#pragma once

#include <QHash>
#include <QString>
#include <QVector>
#include <QWidget>

class QBoxLayout;
class QToolButton;

// 顶部功能区：材料 / 文本 / 布局 / 表格 / 对齐 / 剪切框 + 右侧 SUPVAN 品牌色块。
class Ribbon final : public QWidget {
    Q_OBJECT
public:
    explicit Ribbon(QWidget *parent = nullptr);

    QSize sizeHint() const override;

    // 按 id 取按钮：主窗口给「加粗/倾斜/下划线」显示按下态、给方向两钮同步。
    QToolButton *button(const QString &id) const;

    // 组标题 → 按钮行布局。主窗口把字族/字号下拉与上下箭头塞进「文本」组
    //（B1 取证：原版 PaintToolbarGroupText 的 comboBoxFontFamilies /
    // comboBoxFontSize / tsbIncrease / tsbDiscrease 是真控件，不是菜单按钮）。
    // 返回 QBoxLayout*：主窗口要 insertWidget 到行首（原版顺序，控件在前）。
    QBoxLayout *groupRow(const QString &title) const { return groupRows_.value(title); }

    // 组标题 → 组容器。视图·工具栏（原版 ppTsm* 切换 PaintToolbarGroup* 面板
    // 显隐）用它显隐对应组：材料↔Page 位、文本↔Text、布局↔Layout、表格↔Table。
    // 原型无「剪切框」组（未实装），材料项挂 ppTsmPage_Click 同一位（对照表实证）。
    QWidget *groupWidget(const QString &title) const { return groups_.value(title); }

    // 命令源自菜单/状态同步时使用（不触发 commandTriggered）。
    void setChecked(const QString &id, bool checked);

signals:
    void commandTriggered(const QString &id);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    struct Item {
        QString id;
        QString label;
        QString iconId;
    };
    QWidget *buildGroup(const QString &title, const QVector<Item> &items);
    QWidget *buildBrand();

    QHash<QString, QToolButton *> buttons_;
    QHash<QString, QBoxLayout *> groupRows_;
    QHash<QString, QWidget *> groups_;
};
