#pragma once

#include "xlsxreader.h"

#include <QDialog>

class QCheckBox;
class QLabel;
class QListWidget;
class QTableWidget;

// 「Excel 数据绑定」：选一列，把当前选中的对象绑上去。
// 左边列名（表头）、右边预览前几行；原版是把对象绑到列（DataColumn/DataColumnName），
// 打印时按行替换。原版这个对话框没有截图，所以只按本程序的视觉语言做。
class ExcelBindDialog final : public QDialog {
    Q_OBJECT
public:
    explicit ExcelBindDialog(const ExcelTable &table, const QString &currentColumn,
                             QWidget *parent = nullptr);

    QString selectedColumn() const;
    int selectedColumnIndex() const { return column_; }
    // 「按画布对象从上到下分配」：02F 这类一上一下的模板，两列正好对上两边。
    bool autoAssign() const;

protected:
    void accept() override;

private:
    ExcelTable table_;
    QListWidget *columns_ = nullptr;
    QTableWidget *preview_ = nullptr;
    QLabel *hint_ = nullptr;
    QCheckBox *autoAssign_ = nullptr;
    int column_ = -1;
};
