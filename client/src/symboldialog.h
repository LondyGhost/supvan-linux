#pragma once

#include "symbolcatalog.h"

#include <QDialog>
#include <QPixmap>
#include <QStringList>
#include <QVector>

class QLabel;
class QListWidget;

// 「插入符号」选择器：左边分类、右边缩略图网格。
// 缩略图不是预存位图，而是用符号自己的「点 + 类型」现画（和画布/PDF 同一份数据）。
// 原版这个对话框没有截图，所以这里只按本程序的视觉语言做，不假装还原原版外观。
class SymbolDialog final : public QDialog {
    Q_OBJECT
public:
    explicit SymbolDialog(const QVector<SymbolPath> &symbols, QWidget *parent = nullptr,
                          bool framesOnly = false);

    // 选中的符号在传入数组里的下标；没选返回 -1。
    int selectedIndex() const { return selected_; }
    // 把符号按 px 大小画成缩略图（白底上的黑符号）。
    static QPixmap thumbnail(const SymbolPath &symbol, int px);

protected:
    // 没选符号时不关窗，只在提示行里说一声。
    void accept() override;

private:
    void fillCategories();
    void fillGrid(int categoryRow);

    QVector<SymbolPath> symbols_;
    QStringList categories_;      // categories_ 与 categoryRows_ 一一对应
    QVector<int> categoryRows_;   // 分类名 → 该分类第一个符号的下标（符号按分类排好）
    QVector<int> categoryEnds_;
    QListWidget *categoryList_ = nullptr;
    QListWidget *grid_ = nullptr;
    QLabel *hint_ = nullptr;
    int selected_ = -1;
};
