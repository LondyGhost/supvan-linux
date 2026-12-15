#include "serialdialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace {

// 10 项样式：文本与 userData=样式值。插入序=原版 InitStyles 的运行时字典序
//（IL 实证）；非中文分支的短标签原版不用，这里也不做。
struct StyleItem {
    int value;
    const char *text;
};
const StyleItem kStyles[] = {
    {1,  "数字(0 - 999)"},
    {5,  "数字(00 - 999)"},
    {2,  "数字(000 - 999)"},
    {3,  "大写字母(A - Z)"},
    {4,  "小写字母(a - Z)"},
    {6,  "8进制(000 - 077)"},
    {7,  "16进制(0x00 - 0xFF)"},
    {8,  "8进制(00 - 77)"},
    {9,  "16进制(00 - FF)"},
    {0,  "多行文字"},
};

// 原版 IntParse 的容错未取证；这里取「trim 后失败落 0」。
int tolerantInt(const QString &s)
{
    bool ok = false;
    const int v = s.trimmed().toInt(&ok);
    return ok ? v : 0;
}

// 对应 Convert.ToInt32(s, base)：空串/非法字符/溢出都抛异常 → 原版走 catch；
// 这里返回 false。首位允许正负号（原版语义按上轮定案），溢出按 int32 判。
bool strictBase(const QString &s, int base, int *out)
{
    const QString t = s.trimmed();
    if (t.isEmpty())
        return false;
    int i = 0;
    bool neg = false;
    if (t.at(0) == QLatin1Char('+') || t.at(0) == QLatin1Char('-')) {
        neg = t.at(0) == QLatin1Char('-');
        i = 1;
        if (t.size() == 1)
            return false;
    }
    qint64 v = 0;
    for (; i < t.size(); ++i) {
        const ushort c = t.at(i).unicode();
        int d;
        if (c >= '0' && c <= '9')
            d = c - '0';
        else if (c >= 'a' && c <= 'f')
            d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F')
            d = c - 'A' + 10;
        else
            return false;
        if (d >= base)
            return false;
        v = v * base + d;
        if (v > 0x7FFFFFFFLL + (neg ? 1 : 0))
            return false;
    }
    *out = int(neg ? -v : v);
    return true;
}

// 原版 ConvertoDBC：全角 ASCII（0xFF01-0xFF5E）→ 半角（-0xFEE0）；其余原样。
// 0x3000-0x303F 的 CJK 分支两路都原样追加（IL 实证的死代码），不复刻。
QString toDbc(const QString &s)
{
    QString out;
    out.reserve(s.size());
    for (const QChar ch : s) {
        const ushort c = ch.unicode();
        if (c >= 0xFF01 && c <= 0xFF5E)
            out.append(QChar(ushort(c - 0xFEE0)));
        else
            out.append(ch);
    }
    return out;
}

// 原版 IsValid 逐分支复刻（文案与怪癖全部 IL 实证，故意保留）：
//   - 样式 0 只查多行文字为空（不查起止）；
//   - 其余样式先查起止非空，再按样式查范围；
//   - 10/11（UI 选不到的遗留样式）首查不对称 start<0 || end>9999，报「起始值
//     不在范围内」（误用起始文案）；过不了 start>end；再查一遍同范围，仍报起始；
//   - 1/2/5 查 [0,999]，起止分开报，最后比数值大小；
//   - 6/8（8进制）在 try/catch 里：解析失败一律报「起始值不在范围内」（无范围
//     后缀，不分起止），范围 [0,63] 即 (00 - 77)；
//   - 7/9（16进制）先把 "0x" 全部 Replace 掉再 Replace "0X"，范围 [0,255] 即
//     (00 - FF)，catch 同上；
//   - 3/4 单字符样式：先查长度>1（起止分开报），再查字符范围——「结束值」越界
//     误报「起始值请输入一个（A-Z/a-z）字符」（IL 1390-1405/1696-1711 实证），
//     最后 string.Compare 收尾；字典序尾比较只在 3/4 里有，数字类没有。
bool validateSerial(const SerialValue &v, QString *message)
{
    auto fail = [message](const QString &text) {
        *message = text;
        return false;
    };

    if (v.style == 0) {
        if (v.values.isEmpty())
            return fail(QStringLiteral("内容不能为空"));
        return true;
    }

    if (v.start.isEmpty())
        return fail(QStringLiteral("起始值不能为空"));
    if (v.end.isEmpty())
        return fail(QStringLiteral("结束值不能为空"));

    switch (v.style) {
    case 10:
    case 11: {
        const int sv = tolerantInt(v.start);
        const int ev = tolerantInt(v.end);
        if (sv < 0 || ev > 9999)
            return fail(QStringLiteral("起始值不在范围内"));
        if (sv > ev)
            return fail(QStringLiteral("起始值不能大于结束值"));
        if (sv < 0 || sv > 9999 || ev < 0 || ev > 9999)
            return fail(QStringLiteral("起始值不在范围内"));
        return true;
    }
    case 1:
    case 2:
    case 5: {
        const int sv = tolerantInt(v.start);
        const int ev = tolerantInt(v.end);
        if (sv < 0 || sv > 999)
            return fail(QStringLiteral("起始值不在范围内(0 - 999)"));
        if (ev < 0 || ev > 999)
            return fail(QStringLiteral("结束值不在范围内(0 - 999)"));
        if (sv > ev)
            return fail(QStringLiteral("起始值不能大于结束值"));
        return true;
    }
    case 3:
    case 4: {
        const bool upper = v.style == 3;
        const QString chMsg = upper ? QStringLiteral("起始值请输入一个（A-Z）字符")
                                    : QStringLiteral("起始值请输入一个（a-z）字符");
        const QString chMsgEnd = upper ? QStringLiteral("结束值请输入一个（A-Z）字符")
                                       : QStringLiteral("结束值请输入一个（a-z）字符");
        const ushort lo = upper ? 65 : 97;
        const ushort hi = upper ? 90 : 122;
        if (v.start.size() > 1)
            return fail(chMsg);
        if (v.end.size() > 1)
            return fail(chMsgEnd);
        const QChar sc = v.start.at(0);
        const QChar ec = v.end.at(0);
        if (sc.unicode() < lo || sc.unicode() > hi)
            return fail(chMsg);
        if (ec.unicode() < lo || ec.unicode() > hi)
            return fail(chMsg);  // 原版 bug：结束值越界误用起始文案
        if (QString::compare(v.start, v.end) > 0)
            return fail(QStringLiteral("起始值不能大于结束值"));
        return true;
    }
    case 6:
    case 8: {
        int sv = 0;
        int ev = 0;
        if (!strictBase(v.start, 8, &sv) || !strictBase(v.end, 8, &ev))
            return fail(QStringLiteral("起始值不在范围内"));  // catch：一律起始文案
        if (sv < 0 || sv > 63)
            return fail(QStringLiteral("起始值不在范围内(00 - 77)"));
        if (ev < 0 || ev > 63)
            return fail(QStringLiteral("结束值不在范围内(00 - 77)"));
        if (sv > ev)
            return fail(QStringLiteral("起始值不能大于结束值"));
        return true;
    }
    case 7:
    case 9: {
        QString hs = v.start;
        QString he = v.end;
        hs.replace(QLatin1String("0x"), QString());
        hs.replace(QLatin1String("0X"), QString());
        he.replace(QLatin1String("0x"), QString());
        he.replace(QLatin1String("0X"), QString());
        int sv = 0;
        int ev = 0;
        if (!strictBase(hs, 16, &sv) || !strictBase(he, 16, &ev))
            return fail(QStringLiteral("起始值不在范围内"));  // catch：一律起始文案
        if (sv < 0 || sv > 255)
            return fail(QStringLiteral("起始值不在范围内(00 - FF)"));
        if (ev < 0 || ev > 255)
            return fail(QStringLiteral("结束值不在范围内(00 - FF)"));
        if (sv > ev)
            return fail(QStringLiteral("起始值不能大于结束值"));
        return true;
    }
    default:
        return true;
    }
}

} // namespace

SerialDialog::SerialDialog(const SerialValue &initial, QWidget *parent)
    : QDialog(parent)
    , value_(initial)
{
    setWindowTitle(QStringLiteral("序号"));
    // 原版 ClientSize=(468,495)（IL 实证），外框按 Win10 估算 → 484×534；
    // MinimumSize=(367,406) 因固定尺寸一并作废。
    setFixedSize(484, 534);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 10);
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(12);
    layout->addLayout(grid);

    // 行 0：样式 + 间隔（原版 cmbstyle 112 宽、nudInterval 89 宽 @ (278,30)）。
    grid->addWidget(new QLabel(QStringLiteral("样式:"), this), 0, 0);
    style_ = new QComboBox(this);
    style_->setFixedWidth(112);
    for (const StyleItem &item : kStyles)
        style_->addItem(QString::fromUtf8(item.text), item.value);
    grid->addWidget(style_, 0, 1);
    grid->addWidget(new QLabel(QStringLiteral("间隔:"), this), 0, 2, Qt::AlignRight | Qt::AlignVCenter);
    interval_ = new QSpinBox(this);
    interval_->setRange(1, 1000);  // 原版 Minimum=1 / Maximum=1000（decimal 字面量）
    interval_->setFixedWidth(89);
    grid->addWidget(interval_, 0, 3);
    grid->setColumnStretch(3, 1);

    // 行 1：起始值 + 结束值（MaxLength=4，原版 (85,67)/(278,67)）。
    grid->addWidget(new QLabel(QStringLiteral("起始值:"), this), 1, 0);
    start_ = new QLineEdit(this);
    start_->setMaxLength(4);
    start_->setFixedWidth(112);
    grid->addWidget(start_, 1, 1);
    grid->addWidget(new QLabel(QStringLiteral("结束值:"), this), 1, 2, Qt::AlignRight | Qt::AlignVCenter);
    end_ = new QLineEdit(this);
    end_->setMaxLength(4);
    end_->setFixedWidth(89);
    grid->addWidget(end_, 1, 3);

    // 行 2/3：前缀、后缀纵向堆叠（原版 (85,106)/(83,141)，MaxLength=50）；
    // 此前摘要里的「并排」是误读，已按 IL 坐标修正。
    grid->addWidget(new QLabel(QStringLiteral("前缀:"), this), 2, 0);
    prefix_ = new QLineEdit(this);
    prefix_->setMaxLength(50);
    grid->addWidget(prefix_, 2, 1, 1, 3);
    grid->addWidget(new QLabel(QStringLiteral("后缀:"), this), 3, 0);
    suffix_ = new QLineEdit(this);
    suffix_->setMaxLength(50);
    grid->addWidget(suffix_, 3, 1, 1, 3);

    // 行 4/5：多行文字（原版 label5 (13,189)、txtvalues (86,207) 281×189；
    // 仅样式 0 启用——原版 SelectedIndexChanged 只启停这一个控件）。
    grid->addWidget(new QLabel(QStringLiteral("多行文字:"), this), 4, 0);
    valuesEdit_ = new QPlainTextEdit(this);
    grid->addWidget(valuesEdit_, 5, 1, 1, 3);
    grid->setRowStretch(5, 1);

    // 右下 确定/取消（原版按钮 (388,462)/(309,462)，文案走语言系统 → Qt 标准）。
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         Qt::Horizontal, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &SerialDialog::onAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    // 启停联动先接上，再灌初值——setCurrentIndex 触发 syncEnabled
    //（等价原版 InitView 尾部显式调 SelectedIndexChanged）。
    connect(style_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &SerialDialog::syncEnabled);

    // InitViewByDrawObject 的灌值序：间隔 → 样式反查（找不到落第 0 项）→
    // 结束 → 起始 → 后缀 → 前缀 → 多行文字。
    interval_->setValue(qBound(1, int(qRound(initial.interval)), 1000));
    int index = 0;
    for (int i = 0; i < style_->count(); ++i) {
        if (style_->itemData(i).toInt() == initial.style) {
            index = i;
            break;
        }
    }
    style_->setCurrentIndex(index);
    end_->setText(initial.end);
    start_->setText(initial.start);
    suffix_->setText(initial.suffix);
    prefix_->setText(initial.prefix);
    valuesEdit_->setPlainText(initial.values.join(QLatin1Char('\n')));
}

SerialValue SerialDialog::values() const
{
    return value_;
}

void SerialDialog::syncEnabled()
{
    // 原版：txtvalues.Enabled = 选中项的样式值 == 0（其余控件一律不动）。
    valuesEdit_->setEnabled(style_->currentData().toInt() == 0);
}

void SerialDialog::onAccept()
{
    // 原版 FormClosing：先整组写回对象再校验——前缀/后缀原样，起始/结束过
    // ConvertoDBC，间隔写回，多行文字去 '\r' 后按 '\n' 切、去空白行
    //（谓词原文未取证，按去空白行实现）。「已存在数据库对象」的拦截不适用
    //（本工程无数据库）。原版 TextBox MaxLength=1000 在 Qt 无对应 API，
    // 这里按原版上限在确定时截断。
    SerialValue v = value_;
    v.style = style_->currentData().toInt();
    v.interval = interval_->value();
    v.prefix = prefix_->text();
    v.suffix = suffix_->text();
    v.start = toDbc(start_->text());
    v.end = toDbc(end_->text());

    QString text = valuesEdit_->toPlainText();
    if (text.size() > 1000)
        text = text.left(1000);
    QStringList lines = text.split(QLatin1Char('\n'));
    QStringList values;
    values.reserve(lines.size());
    for (QString line : lines) {
        line.remove(QLatin1Char('\r'));
        if (!line.trimmed().isEmpty())
            values.append(line);
    }
    v.values = values;

    QString message;
    if (!validateSerial(v, &message)) {
        QMessageBox::warning(this, QStringLiteral("错误"), message);
        return;  // 原版 e.Cancel = true：不关窗
    }

    // 规范化（原版 switch）：1/10 → 整数重写；2/5/11 → 补零到 3/2/4 位；
    // 3/4/6/7/8/9 原样。读写都在起止两个字段上（与原版一致）。
    switch (v.style) {
    case 1:
    case 10:
        v.start = QString::number(tolerantInt(v.start));
        v.end = QString::number(tolerantInt(v.end));
        break;
    case 2:
        v.start = QString::number(tolerantInt(v.start)).rightJustified(3, QLatin1Char('0'));
        v.end = QString::number(tolerantInt(v.end)).rightJustified(3, QLatin1Char('0'));
        break;
    case 5:
        v.start = QString::number(tolerantInt(v.start)).rightJustified(2, QLatin1Char('0'));
        v.end = QString::number(tolerantInt(v.end)).rightJustified(2, QLatin1Char('0'));
        break;
    case 11:
        v.start = QString::number(tolerantInt(v.start)).rightJustified(4, QLatin1Char('0'));
        v.end = QString::number(tolerantInt(v.end)).rightJustified(4, QLatin1Char('0'));
        break;
    default:
        break;
    }

    value_ = v;
    accept();
}
