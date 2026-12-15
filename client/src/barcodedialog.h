#pragma once

#include <QDialog>
#include <QPointF>
#include <QSizeF>
#include <QString>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QListWidget;
class QRadioButton;
class QSpinBox;
class QTabWidget;

// 「条码」对话框（§10.36/§10.37；窗体 = 原版 DrawObjectPropertyForms.BarCodeFormEx，
// 双击条码弹出的属性窗体，原文按 REA #US 取证定案）：
//   输入页 = 内容输入框 + 码制列表（左）+ 预览（右）+「序号：」自旋框（全角冒号）；
//   设置页 = 供人识读字符（条码）/左上位置/尺寸/旋转/符号体系特殊选项 五组
//   （字段语义 = 反编译 DrawBarCode.cs；候选项原文 = REA cbbPlace/cbbAlign/cbbSize，
//   标签一律无冒号、旋转项带尾空格，见记档 §10.37）。
// 预览行为按截图取证：内容为空时显示样例数字 0123456789；
// 选中的码制未实现（只做了 CODE39/CODE128）时预览写明「该码制暂未实现」。
// 「序号」的语义没有取证（原版对象 JSON 里有 Count/Index 但对不上），控件先摆上、不起作用。
class BarcodeDialog final : public QDialog {
    Q_OBJECT
public:
    explicit BarcodeDialog(QWidget *parent = nullptr);

    QString content() const;
    int zxingFormat() const;   // 原版对象 JSON 的 BarcodeFormat（ZXing 枚举值）
    int serial() const;

    // ── 设置页（§10.37；默认值 = 反编译 DrawBarCode.cs 属性初始值 + 截图）──
    // 字符显示「显示」→ false（原版 PureBarcode=true 不画人识读行；「隐藏」→ true）。
    bool pureBarcode() const;
    // 垂直偏移（mm；原版 Excursion 以 96dpi 像素参与渲染，保存 .sef 时换算回写）。
    double excursionMm() const;
    // 对齐方式：原版 Align（int）= 0 左齐 / 1 居中 / 2 右齐 / >2 逐字符分散
    // （DrawBarCode.cs:1104-1116：>2 走逐字符均分，否则 (StringAlignment)Align）。
    int align() const;
    double charSize() const;        // 字符大小倍数（原版 float CharSize，默认 1）
    QPointF positionMm() const;     // 左上位置（水平/垂直）
    QSizeF sizeMm() const;          // 尺寸（宽/高）
    bool keepRatio() const;         // 保持横纵比例(&M)
    int rotationDeg() const;        // 0/90/180/270（原版 RotationAngle 枚举就是度数）
    bool showStartEndChars() const; // 显示起始/终止字符（原版仅 CODE39 生效，包 *）

    // 打开已有条码时预填（当前画布双击编辑还没接，留作下一步）。
    void setContent(const QString &text);
    void setZxingFormat(int format);
    void setSerial(int serial);
    void setPureBarcode(bool pure);
    void setExcursionMm(double mm);
    void setAlign(int align);
    void setCharSize(double size);
    void setPositionMm(const QPointF &pos);
    void setSizeMm(const QSizeF &size);
    void setKeepRatio(bool keep);
    void setRotationDeg(int deg);
    void setShowStartEndChars(bool show);

    // 切页签（0 输入 / 1 设置；无头截图对表用，§10.37）。
    void setCurrentTab(int index);

private:
    QWidget *buildSettingsPage();
    void updatePreview();

    QLineEdit *contentEdit_ = nullptr;
    QListWidget *typeList_ = nullptr;
    class BarcodePreview *preview_ = nullptr;
    QSpinBox *serialSpin_ = nullptr;
    QTabWidget *tabs_ = nullptr;
    // 设置页控件（与上面字段一一对应）。
    QComboBox *charShow_ = nullptr;      // 字符显示
    QDoubleSpinBox *excursion_ = nullptr; // 垂直偏移
    QComboBox *alignBox_ = nullptr;      // 对齐方式
    QComboBox *charSize_ = nullptr;      // 字符大小
    QDoubleSpinBox *posX_ = nullptr;     // 左上位置·水平
    QDoubleSpinBox *posY_ = nullptr;     // 左上位置·垂直
    QDoubleSpinBox *sizeW_ = nullptr;    // 尺寸·宽度
    QDoubleSpinBox *sizeH_ = nullptr;    // 尺寸·高度
    QCheckBox *keepRatio_ = nullptr;     // 保持横纵比例(&M)
    QRadioButton *rot_[4] = {nullptr, nullptr, nullptr, nullptr}; // 0/90/180/270°
    QCheckBox *showStartEnd_ = nullptr;  // 显示起始/终止字符
};
