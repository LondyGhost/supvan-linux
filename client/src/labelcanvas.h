#pragma once

#include "framecatalog.h"
#include "papercatalog.h"
#include "symbolcatalog.h"

#include <QColor>
#include <QDate>
#include <QDateTime>
#include <QFont>
#include <QImage>
#include <QJsonObject>
#include <QRectF>
#include <QString>
#include <QTime>
#include <QVector>
#include <QWidget>

class QTextEdit;
class QMouseEvent;
class QKeyEvent;
class QTimer;

// 画布对象的种类：文本、条码、图片、线条、矩形、表格。六者共用同一个毫米矩形，
// 因此选中、拖动、拖角改大小、打印定位是一套代码。
// Serial = 序号（DrawSerialNumber，插入不弹窗、双击弹「序号」编辑）；
// Mark = 标识（DrawTagMark，符号库路径，插入选定后不弹窗）；
// Raw = 三类原版专有对象的统一落点（§10.42）：DrawShearBox 剪切框、
// DrawPowerIdentification 电力电信标识（PathData/PathDataB 双路径）、
// DrawSymbol 字符符号（Kata Symbol.ttf 不随分发 → 占位框 + rawJson 保真）。
enum class CanvasKind { Text, Barcode, Image, Line, Rect, Table, Symbol, Frame,
                        DateTime, Serial, Mark, Raw,
                        // 形状 5 种（2026-12-04，原版「插入→形状」菜单）：类名
                        // 反编译实证 DrawRoundRectangle / DrawEllipse / DrawFillPie /
                        // DrawTriangle / DrawArrow（_shape_il）。原型单色只描轮廓。
                        RoundRect, Ellipse, FillPie, Triangle, Arrow,
                        // 排列文本（2026-12-04，原版「插入→排列文本」）：类名
                        // DrawArrangeText 已完整反编译（_arrange_libcore.cs）。
                        // 字形并集路径铺满对象框（原版 Zoom 拉到 Bounds）。
                        ArrangeText,
                        // 线缆标签（2026-12-06，原版「插入→线缆标签」CableForm）：
                        // 类名反编译实证 DrawCableFolded / DrawCableWrap /
                        // DrawCableFacePlate / DrawCablePanel（均 : DrawCable）。
                        Cable };

// 排列文本对话框（2026-12-04）↔ 画布的传值结构：字段 = 反编译 ArrangeTextForm /
// DrawArrangeText 的路径组。pathStyle 1..6 = 6 个路径钮（1 直线 / 2 折线 /
// 3 曲线 / 4 矩形 / 5 弧 / 6 圆）；startDeg/endDeg 只在 5/6 生效（角度 0..360）；
// showBaseline = 「显示基准线(&G)」（只进预览，落画布恒 false = 原版 FormClosing）。
struct ArrangeTextValue {
    int pathStyle = 1;
    int startDeg = 0;
    int endDeg = 180;
    bool showBaseline = true;
    QString text = QStringLiteral("ABCD1234");
};

// 线缆标签对话框（2026-12-06）↔ 画布的传值结构：字段 = 反编译 CableForm 四个
// Build* 方法写回 DrawCable* 的那组。style = CableStyle 枚举（0 对折 Folded /
// 1 缠绕 Wrap / 2 面板 FacePlate / 3 端口 Panel）；unit = CableUnit
//（0 周长 Perimeter / 1 直径 Diameter，btnPerimeter_CheckedChanged 的换算
// 直径↔周长 ×/÷π 由对话框接手，落对象的是当前口径下的数值）；layout =
// CableLayout（0 AAAA / 1 AAAAV / 2 AABB / 3 AABBV，原版枚举顺序）；
// splitStyle = SplitStyle（0 无 / 1 点线 / 2 划线 / 3 实线，原版枚举顺序）。
// orientation 只对面板/端口生效（Horizontal=0/Vertical=1）；repeatText/sytleFull
// 只对缠绕生效；blockCount/blockWidth 只对面板/端口生效（模块长度 mm）。
// 文本：对折 = AB 两段、缠绕 = 重复单元文本、面板/端口 = 每块一段（序号 1..N）。
struct CableValue {
    int style = 0;       // CableStyle.Folded
    int unit = 1;        // CableUnit.Diameter（原版 Folded/Wrap 初始值）
    double cableSizeMm = 4.0; // Folded .ctor 4f / Wrap .ctor 2f（对话框范围 2..200）
    int layout = 0;      // CableLayout.AAAA
    bool repeatText = true;  // Wrap .ctor true
    bool styleFull = true;   // Wrap .ctor SytleFull=true（样式一）
    int orientation = 0; // Orientation.Horizontal（FacePlate .ctor）
    int splitStyle = 1;  // SplitStyle.Dot（Folded/FacePlate .ctor）
    int blockCount = 3;  // FacePlate .ctor 3
    double blockWidthMm = 15.0; // FacePlate .ctor 15f
    QString textA = QStringLiteral("AA");
    QString textB = QStringLiteral("BB");
};

// 画布上的一个对象。坐标是相对页面左上角的毫米值：
// 双击页面新建文本、拖动移动、拖四角改大小；文本字号由框高按
// kTextHeightRatio 换算，所以拉高拉矮文字会跟着变，宽度不够时再按比例缩小。
// bold/italic/underline 由功能区「文本」组切换（原版这三项是开关，不需要弹窗）。
// kind == Barcode 时 text 是 Code 128B 编码内容；kind == Image 时用 image 位图。
struct CanvasItem {
    QRectF boxMm;
    QString text;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    // 字族：空 = 默认字体栈（Noto Sans CJK SC → Source Han → WenQuanYi → YaHei → DejaVu）。
    // 只存族名，字高仍由框高决定，与「字号」按钮是两回事。
    QString family;
    // 字效（§10.45）：原版「字效」A▾ 下拉 8 项（0=无效果，TextEffect 枚举值）。
    // 只作用于 Text 对象（序号/日期时间不套）；ZPL/TSPL 命令流不携带（同镜像）、
    // .sef 无对应字段不持久化，文档已注明。
    int textEffect = 0;
    // A7 其余项（§10.46，2026-11-26）：上下标 / 字间距 / 行间距 / 自动换行。
    // 原版 REA 葡语字符串表有对应串（Sobrescrito/Subscrito、Espaçamento de
    // caracteres、Quebra automática de linha），但控件布点与默认值无截图 →
    // UI 布点是合理重构，文档已注明未取证。只作用于 Text 对象；.sef 无对应
    // 字段不持久化（同 textEffect）。
    int textScript = 0;           // 0 = 无 / 1 = 上标 / 2 = 下标（渲染级变换）
    double letterSpacingMm = 0.0; // 字间距：字符间附加间距（mm）
    double lineSpacing = 1.0;     // 行间距倍率：行槽 y = i × 槽高 × lineSpacing
    bool wrapText = true;         // 自动换行：false = 只按显式 '\n'，整行缩字装框宽
    CanvasKind kind = CanvasKind::Text;
    QImage image;
    // 文字方向（0/90/180/270，绕框中心转）与镜像 / 翻转。画布与 PDF 都按它画；
    // ZPL/TSPL 只有旋转参数，镜像不在命令流里（文档已注明）。
    int rotationDeg = 0;
    bool mirrorH = false;
    bool mirrorV = false;
    // 区域反色（编辑·区域反色，tsmReverseColor / CommandReverseColor）：true =
    // 该对象所在区域反相显示。原版对象属性 = DrawObject.ReverseColor + 8 个
    // LayerConfig.ReverseColor（打印侧按层消费）；屏显反相方案为原型自定
    //（白底 offscreen 绘制后整体 RGB 反相，见 paintItemReversed），打印链
    // 本轮不接（无真机，未验证）。
    bool reverseColor = false;
    // 线条 / 矩形 / 表格的线宽（mm）。
    double strokeMm = 0.3;
    // 线条方向：false = 从框的左上到右下，true = 从左下到右上（由拖动方向决定）。
    bool antiDiagonal = false;
    // 表格属性（TableForm）三件：线型 = 原版 LibCore LineStyle 枚举
    //（None/Solid/Dash/Dot/DashDot/DashDotDot = 0..5，与 Qt::PenStyle 数值
    // 恰好一致；默认 Solid=1 为原型自定——原版默认值未取证）；是否打印 =
    // IsPrinted（cbPrint，打印/导出漏斗在 textsFromCanvas 过滤，.sef 保存
    // 不受影响）；保持尺寸 = IsKeepTableBounds（cbKeepSize，写回口径自定，
    // 见 tablepropertydialog.cpp）。原版仅表格有这三样；原型挂在通用对象上，
    // 只有表格属性对话框写回。
    int lineStyle = 1;
    bool printed = true;
    bool keepBounds = false;
    // 表格的行列数与单元文本（行优先，大小 = rows × cols）。
    int rows = 3;
    int cols = 4;
    QVector<QString> cells;
    // 逐行/逐列行高列宽（分数，和 ≈ 1，按行/列下标对应；空 = 均分）。
    // 原型自定口径（原版 .sef 只存绝对几何，不存分数）：分数随 box 缩放等比
    // 走，行高列宽编辑、插删行列、.sef 往返（TableLines* 线位 ↔ 分数）共用。
    QVector<double> rowFracs;
    QVector<double> colFracs;
    // 符号对象：原版符号库里的「点 + 类型」路径（画布、PDF、缩略图共用一份数据）。
    SymbolPath symbol;
    // 装饰框对象：沿标签四边铺花边（原版 DrawDecorativeFrame 那套 8 部件模型）。
    FrameMotif frame;
    // Excel 数据绑定（原版对象的 DataColumn/DataColumnName）：列的中文名与内部字段名。
    // 打印时按行替换（打印设置里的 Excel打印范围 / Excel打印份数）。
    QString dataColumn;
    QString dataColumnName;
    // 共享变量（§10.41，全 IL 实证）：varElement 非空（'1'..'9'）= 数据源选了
    // 「变量」，原版打印预览把它写进层配置 {Var=内容, IsVar=true}，ZPL 驱动对
    // 变量层发 ^FN<内容>（配合 ^DF/^XF 协议模板），TSPL 驱动读了不用照发内容
    //（T510 打印结果不受影响）。isSharedVariable = 「源自其他变量」复选框、
    // sharedVariableType = 共享变量类型（枚举 RFID_TID=0/RFID_EPC=1/PrintName=3，
    // 原版下拉只有 Rfid TID 一项）；原版无条件保存，实际只有 RFID 层消费。
    QString varElement;
    bool isSharedVariable = false;
    int sharedVariableType = 0;
    // 条码码制（kind == Barcode）：原版对象 JSON 的 BarcodeFormat（ZXing 枚举值）。
    // 默认 4 = CODE39（反编译 DrawBarCode.cs 属性初始值）、16 = CODE128（原样本值）；
    // 未实现的码制画布/打印都不出墨（§10.36）。
    int barcodeFormat = 4;
    // 条码「设置」页字段（§10.37，语义按反编译 DrawBarCode.cs）：
    bool barcodePureBarcode = false;       // 字符显示=隐藏 → true，不画人识读行
    double barcodeExcursionMm = 0.0;       // 垂直偏移（mm；原版 Excursion 是 96dpi px，保存换算）
    int barcodeAlign = 1;                  // 0 左齐 / 1 居中 / 2 右齐 / >2 逐字符分散
    double barcodeCharSize = 1.0;          // 字符大小倍数（原版 float CharSize = 1f）
    bool barcodeShowStartEndChars = false; // 显示起始/终止字符（原版仅 CODE39 包 *）

    // 日期时间对象（kind == DateTime，B3；原版「日期和时间」对话框，用户
    // 2026-11-19 截图）。渲染文本 = 格式串对时刻的输出；live = 打印/显示按
    // 当前时刻（画布每秒刷一次），非 live 用 fixedDate/fixedTime 那一刻。
    // offsetMinutes 是「时间偏移」（单位分，可负）：显示时刻 = 基准 + 偏移。
    bool dateTimeLive = true;
    QString dateFormat = QStringLiteral("yyyy年MM月dd日");
    QString timeFormat = QStringLiteral("HH:mm:ss");
    QDate fixedDate;        // 非实时时的固定日期（插入时默认今天）
    QTime fixedTime;        // 非实时时的固定时间（插入时默认现在）
    int offsetMinutes = 0;  // 时间偏移（分）

    // 序号对象（kind == Serial，§10.40；语义照反编译 DrawSerialNumber.cs）：
    // SNStyle 见 serialNumberText 的样式表；渲染文本 = serialNumberText(*this, SNIndex)。
    // 打印 Excel 逐行时用 SNIndex + 行偏移（原版 labelSNIndex 递增那套）。
    int snStyle = 1;                 // 原版 .ctor 默认 1 = 数字(0 - 999)
    double snInterval = 1.0;         // 原版 .ctor 默认 1
    int snIndex = 0;                 // 当前序号偏移（打印时 + 行号）
    QString snPrefix;
    QString snSuffix;
    QString snStart;                 // 起始值（原版默认混淆串不可读 → 本工程用 "0"）
    QString snEnd;                   // 结束值（同上 → 本工程用 "999"）
    QVector<QString> snValues;       // 多行文字（style 0）的候选行

    // 标识对象（kind == Mark，§10.40；原版 DrawTagMark）：符号库路径 + 空心填充。
    // 原版 FillMode==0 → FillPath 实心黑，≠0 → Path 描边（空心）。
    SymbolPath markPath;
    bool markHollow = false;

    // 排列文本对象（kind == ArrangeText，2026-12-04）：对话框字段组 + 落好的
    // 字形轮廓路径（原版坐标系 ≈ 可打印区 px@8dpi，画布按 boxMm 拉伸）。
    // 文本存 text（对象树显示用；.sef 无实样模板 → 保存时警告跳过）。
    ArrangeTextValue arrange;
    SymbolPath arrangeGlyph; // 并集后的字形轮廓（types = GDI+ 口径，画布/PDF 共用）

    // 线缆标签对象（kind == Cable，2026-12-06）：对话框字段组。渲染时按
    // BuildCableLayouts 公式把框切成子文本格（对折 2 格 / 缠绕 N 格 /
    // 面板·端口 blockCount 格），格几何与 .sef 无实样模板 → 保存警告跳过。
    CableValue cable;

    // Raw 对象（kind == Raw，§10.42）：三类原版专有对象共用一套「A/B 双路径 +
    // 两色」模型——DrawShearBox：A=PathData（框线）、B 无，ColorFormat.LineColor/
    // FillColor；DrawPowerIdentification：A=PathData、B=PathDataB（可为 null），
    // ColorA/ColorB；DrawSymbol：两路径全空 → 只剩 rawJson（Title/CharStr）。
    // 渲染与 PDF：路径∪bbox → boxMm 独立轴拉伸（原版就是拉伸非等比，实证见
    // 11019-1-1 同路径不同 bounds）；先 B 后 A（ColorB 恒黑、A 红时不能被盖）。
    // Mark 的路径存 markPath、恒黑不吃这两个颜色字段。
    SymbolPath markPathB;
    QColor markColorA = QColor(Qt::black);
    QColor markColorB = QColor(Qt::black);
    // 表格合并区（原版 MergedCells）：span = 锚(左上)格出发的列跨/行跨，文本住锚格；
    // 覆盖格保留残文 + 原版 MergedCellUuid 存 uuid。导入解析、合并/拆分、保存共用。
    struct TableMerge {
        QRect span;     // x=锚列 y=锚行 width=列跨 height=行跨（均 ≥1）
        QString uuid;   // 原版区 UUID（保存时回写 MergedCell.Uuid）
    };
    QVector<TableMerge> merges;

    // .sef 往返（§10.35）：导入时把原版对象 JSON 整份带上，保存时拷贝它再改
    // 几何与内容（保真，不手写字段集）；rawJson 为空 = 本机新建的对象，
    // 保存时从 SefEmbed 模板起步。
    QJsonObject rawJson;
    QString rawClassName;
    // 组合（§10.47，B5）：groupId ≠ 0 的对象属于同一组。组只是「选择集自动
    // 扩选」的标记，不是容器对象——items_ 始终扁平，渲染/导出/.sef 保存零改动
    // （保存时组展开成子项，原版 DrawGroup 在导入时同样展开并打上同一组号）。
    // 组合/取消组合走 groupSelection/ungroupSelection，撤销随结构快照。
    int groupId = 0;
    // 锁定（2026-12-09，原版编辑/管理菜单「锁定/解锁」）：DrawObject.Locked 的
    // 原型同位字段。PaintDocument.Lock/Unlock IL 实证 = 选中集逐个 set_Locked +
    // Invalidate；DrawArea 消费端：命中测试（Contains && !Locked）、删除/移动/
    // 缩放等命令全部 !Locked 过滤——锁定 = 可选中（点一下高亮）但拖不动改不了、
    // 删不掉。.sef 对象级 "Locked" 字段实证（DrawText.json 顶层，样例值 false），
    // 导入读取 / 保存写回（原型口径：所有对象类统一写，原版只对锁定对象序列化
    // 该键，false 省略——Qt JSON 写 false 与原版读回语义一致，文档已注明）。
    bool locked = false;
    // 新建剪切框（2026-12-09，原版 PaintToolbarGroupShearBox 五钮）：0 矩形 /
    // 1 圆角矩形 / 2 椭圆 / 3 三角 / 4 圆形（原版 FillPie=圆）；-1 = 非新建
    //（导入/转换/边饰来的，路径/JSON 已在）。本机新建的 DrawShearBox 走虚线
    // 占位框（路径数据未取证，同 DrawSymbol 口径），rawJson 空 → .sef 保存跳过。
    int shearBoxKind = -1;

    QString cellText(int row, int col) const
    {
        const int i = row * cols + col;
        return (i >= 0 && i < cells.size()) ? cells.at(i) : QString();
    }
};

// 条码「设置」页样式（§10.37，字段语义按反编译 DrawBarCode.cs）：
// 插入时一次性带上；默认值 = 原版属性初始值（Align=1 居中、CharSize=1f、
// Excursion=0f、ShowStartEndChars=false、RotationAngle=Angle_0）。
// 日期时间对话框（B3）↔ 画布的传值结构：字段与 CanvasItem 的日期时间组一一对应。
struct DateTimeValue {
    bool live = true;       // 实时时间：打印/显示按当前时刻
    QString dateFormat = QStringLiteral("yyyy年MM月dd日");
    QString timeFormat = QStringLiteral("HH:mm:ss");
    QDate date;             // 非实时时的固定日期
    QTime time;             // 非实时时的固定时间
    int offsetMinutes = 0;  // 时间偏移（分，可负）
};

// 「序号」对话框（§10.40）↔ 画布的传值结构：字段与 CanvasItem 的序号组一一对应。
// 默认值 = 反编译 DrawSerialNumber .ctor 实证（SNStyle=1、Interval=1、SNIndex=0）；
// StartValue/EndValue 的原版默认是混淆串（值不可读），本工程取 "0"/"999"（未取证）。
struct SerialValue {
    int style = 1;
    double interval = 1.0;
    int index = 0;
    QString prefix;
    QString suffix;
    QString start = QStringLiteral("0");
    QString end = QStringLiteral("999");
    QVector<QString> values;
};

struct BarcodeStyle {
    int rotationDeg = 0;          // 0/90/180/270
    bool pureBarcode = false;     // 字符显示=隐藏 → true
    double excursionMm = 0.0;     // 垂直偏移（mm）
    int align = 1;                // 0 左齐 / 1 居中 / 2 右齐 / >2 逐字符分散
    double charSize = 1.0;        // 字符大小倍数
    bool showStartEndChars = false; // 显示起始/终止字符（仅 CODE39 生效）
};

// 中央画布：灰色底 + 标签页 + 上左标尺 + 尺寸标注 + 选中虚线框 + 文本对象。
// 100% = 8 px/mm（按原版截图实测），页面左上角贴画布内容原点、不随窗口居中；
// 标尺 0 点即页面左上角。纸面颜色跟随耗材的 MatColor，默认白色。
class LabelCanvas final : public QWidget {
    Q_OBJECT
public:
    explicit LabelCanvas(QWidget *parent = nullptr);

    void setPaper(const QString &name, double widthMm, double heightMm);
    // 只换页尺寸（纸张横向/纵向切换用）：不清对象、不改页名、不动纸面样式。
    // 原版方向切换（PaintToolbarGroupPage tsbVertical/Horizontal → set_Orientation
    // → RefreshPageBackground → Invalidate）从头到尾不碰对象坐标，setPaper 那套
    // 「换介质 = 清空重摆」的语义在这里是错的。
    void setPaperSize(double widthMm, double heightMm);
    // 纸面样式：底色来自介质预设的 matColor；带 backgroundImg 的耗材由位图决定外形，
    // 原版会画成圆角（半径按截图像素测得，非逆向常量）。无图时是直角纯色纸面。
    void setPaperStyle(const QColor &color, bool hasBackgroundImage);
    // 逐耗材的纸面外形：圆角半径（mm，0 = 直角）与是否描 #686868 硬边。
    // 02F/03F 线缆标签实测是约 1 mm 圆角、无描边，与 50×30 的 1.375 mm + 描边不同。
    void setPaperShape(const QColor &color, double cornerRadiusMm, bool drawBorder);
    // 旗形耗材的折线位置（mm，自页面上边算起）；<0 表示不画。
    void setFoldLine(double atMm);
    // 页边距覆盖值（mm，「设置」对话框写回，2026-12-05）：可打印区虚线框按它
    // 四边内缩（原版 BuildPageBackground 的 Padding 语义 = 页面四边内缩）。
    // 负值 = 无覆盖，回到 kPrintableInsetMm。对象夹取/新建/对齐同享这份矩形。
    void setPaperPaddingOverride(const PaperPadding &padding);
    const PaperPadding &paperPaddingOverride() const { return paddingOverride_; }

    // 纸面外形：普通圆角矩形，或不浪费版线缆标签那种「主体 + 右上缺角 + 尾巴带」。
    // 轮廓只影响画布（PDF / 打印仍按整页纸张，不做模切裁切）。
    // 不浪费版几何来自用户 2026-11-03 原版截图实测（8 px/mm）：
    //   78×25 页：主体 0–38 mm 高 25 mm；右上 38–78 mm × 0–3 mm 无纸；
    //   3–9 mm 是一条 40×6 mm 的尾巴带，带下沿有一条 1 px 横线。
    // 参数 <0 表示按页高比例取（25 mm 页实测 3 mm / 6 mm，比例 0.12 / 0.24）。
    enum class PaperOutline { Plain, NoWasteCable };
    void setPaperOutline(PaperOutline outline, double bodyMm = -1.0,
                         double notchMm = -1.0, double bandMm = -1.0);
    void setZoomPercent(int percent);
    int zoomPercent() const { return zoom_; }
    void setPlaceholderText(const QString &text);

    // 可打印区（mm）：画布上那圈灰色虚线框，纸面四边内缩 kPrintableInsetMm（1 mm）。
    // 虚线外是打印不到的地方——对齐、粘贴、拖动/拖角夹取、新建文本框都以它为准，
    // 免得对象被摆到虚线上、打出来少一块。虚线框本身也按这个矩形画，两者不会走两套数。
    static constexpr double kPrintableInsetMm = 1.0;
    QRectF printableRectMm() const;

    // 对象：位置、文本、字号都以毫米记录，供 PDF/ZPL/TSPL 按同一坐标输出。
    const QVector<CanvasItem> &texts() const { return items_; }
    // 主选对象：单对象的属性（字号/字体/加粗…）读它。多选时是其中一个。
    int selectedText() const { return selected_; }
    // 多选：当前选中的全部对象（升序）。单选时只有一个元素，与 selectedText() 相同。
    const QVector<int> &selectedIndices() const { return selection_; }
    // 用 activeSelection() 兜底：自检/取证里可能直接写 selected_ 而没更新选择集。
    int selectionCount() const { return activeSelection().size(); }
    // 全选 / 清空选择。
    void selectAll();
    void clearSelection();
    // 分布：把 ≥3 个选中对象按外框等距排开（首尾不动）。horizontal=false 为纵向。
    bool distributeSelection(bool horizontal);
    // 组合 / 取消组合（§10.47，B5）：组合给选中对象（≥2）打同一个 groupId，
    // 此后选中其一即选中全组；取消组合清掉选中对象的组号。都入撤销栈。
    bool groupSelection();
    bool ungroupSelection();
    // 外部（右侧「对象」页签的树）点条目时选中第 index 个对象。
    void selectItem(int index);

signals:
    // 选中对象变化：功能区据此同步加粗/倾斜/下划线的按下态。
    void selectionChanged();
    // 工具模式变化：命令条据此同步「指针/线条/矩形」等的按下态。
    void toolChanged();
    // 双击了日期时间对象（B3）：主窗口弹「日期和时间」对话框回填编辑。
    void dateTimeEditRequested(int index);
    // 双击了序号对象（§10.40）：主窗口弹「序号」对话框回填编辑（照原版
    // SerialDialog = InitViewByDrawObject，确定 = FormClosing 写回）。
    void serialEditRequested(int index);
    // 锁定对象上的无效操作（删除/拖动等被拦截时）：主窗口状态栏提示。
    void statusMessage(const QString &text);
    // 双击了排列文本对象（2026-12-04，原型扩展——原版双击无编辑）：主窗口
    // 弹「排列文本」对话框，按当前对象参数重排字形（原型扩展口径）。
    void arrangeTextEditRequested(int index);
    // 双击了线缆标签对象（2026-12-06，同上原型扩展）：弹「线缆标签」对话框，
    // 按当前对象参数重排格几何（原版双击进 CableForm 编辑模式，口径相同）。
    void cableEditRequested(int index);
    // 缩放被用户交互改变（Ctrl+滚轮）：主窗口接它去同步状态栏的百分比
    // 下拉与滑轨。菜单/滑轨发起的缩放走 MainWindow::setZoom，不经过这里。
    void zoomChanged(int percent);
    // 双击了非文本类对象（2026-12-09，「属性」入口 tsmDrawObjectProperty /
    // tsbmanagerPropery → ShowDrawObjectProperty 的按类型分发还原）：主窗口
    // 据对象类型弹对应对话框（Text=数据源、Barcode/Table/DateTime/Serial/
    // ArrangeText/Cable=各自专属窗，同 ShowDrawObjectProperty 分支表）。
    void objectPropertyRequested(int index);

public:
    // 行数：'\n' 分出来的行数（空文本算 1 行）。画布、导出、ZPL/TSPL 用同一个口径。
    static int lineCount(const QString &text);
    // 取某个文本对象单行的字号高度（mm）：文本框高度 × 0.7 ÷ 行数。
    // 多行时框按行数变高，字号（每行高度）保持不变；框高仍是「字号」这个控制量。
    static double textHeightMmFor(const QRectF &boxMm, const QString &text = QString());
    // 实际字高（mm）：上面那个比例，再按「文字是否超出框宽」等比缩小。
    // 画布与导出共用，保证打印出来的字号与屏幕上一致。
    // family 为空表示用默认字体栈；选了字族后量宽度要按同一个字体算，否则导出会偏。
    // letterSpacingMm（§10.46）：量宽的字体带上字间距（同一把 200px 参考尺换算）；
    // wrap = false 时关折行：只按显式 '\n'，整行缩字装进框宽（= 旧「缩字」口径）。
    static double fittedTextHeightMm(const QRectF &boxMm, const QString &text,
                                     bool bold = false, bool italic = false,
                                     bool underline = false, const QString &family = QString(),
                                     double letterSpacingMm = 0.0, bool wrap = true);
    // A2 折行：按 fittedTextHeightMm 的最终字高把文本折成「显示行」——先按显式
    // '\n' 拆行，超宽的行再按词边界折（一个词都放不下退化成按字符折）；
    // wrap = false 时不再折，只保留显式行（宽度靠 fitted 缩字装下）。
    // 画布绘制、墨迹矩形与 textsFromCanvas（PDF/ZPL/TSPL）共用，保证折法一致。
    static QStringList displayLinesFor(const QRectF &boxMm, const QString &text,
                                       bool bold = false, bool italic = false,
                                       bool underline = false,
                                       const QString &family = QString(),
                                       double letterSpacingMm = 0.0, bool wrap = true);

    // 条码几何（mm）：条条高度、人眼可读行字高与横向偏移。
    // 画布绘制、PDF、ZPL/TSPL 三处都调这几个函数，条码不会各算一套。
    // 旧三参公式（框高×0.18 兜底 0.6）保留给 ZPL/TSPL——本轮不接设置页字段，
    // 输出字节保持不变（§10.37）。
    static double barcodeHrtHeightMm(double boxHeightMm);
    static double barcodeBarHeightMm(double boxHeightMm);
    static double barcodeHrtOffsetXMm(const QString &text, double boxHeightMm,
                                      double boxWidthMm);
    // 原版 DrawBarCode 渲染公式（§10.37 反编译）：字基准高 = 12px96 × CharSize
    // → mm；HRT 区高 = 基准高 + Excursion(mm)；框高 ≤ 基准高或 PureBarcode 时
    // 不出人识读行（条占满框）。画布与 PDF 新链路走这对 Ex 函数。
    static double barcodeHrtHeightMmEx(double boxHeightMm, double charSize,
                                       double excursionMm, bool pureBarcode);
    static double barcodeBarHeightMmEx(double boxHeightMm, double charSize,
                                       double excursionMm, bool pureBarcode);

    // 取证用：不经过鼠标事件直接放对象（打印/PDF 对齐核对）。
    void addText(const QRectF &boxMm, const QString &text);
    // 条码对象：data 为条码内容（码制见第三参，默认 CODE39=4 与原版类默认一致）；
    // 框高决定条码高度，框宽决定横向比例。style = 「设置」页字段（§10.37）。
    void addBarcode(const QRectF &boxMm, const QString &data, int barcodeFormat = 4,
                    const BarcodeStyle &style = BarcodeStyle{});
    // 图片对象：按位图比例把 boxMm 撑成合适大小（保持宽高比）。
    void addImage(const QRectF &boxMm, const QImage &image);
    // 线条 / 矩形 / 表格对象（命令条「线条/矩形/表格」与拖动绘制共用）。
    void addLine(const QRectF &boxMm, bool antiDiagonal = false);
    void addRect(const QRectF &boxMm, bool filled = false);
    void addTable(const QRectF &boxMm, int rows = 3, int cols = 4);
    // 形状 5 种（原版「插入→形状」菜单）：REA 公式见各 paint 函数；都是描边
    // 轮廓（原型单色无填充，FillPie 的填充路径视觉无效，文档已注明）。
    void addRoundRect(const QRectF &boxMm);
    void addEllipse(const QRectF &boxMm);
    void addFillPie(const QRectF &boxMm);
    void addTriangle(const QRectF &boxMm);
    void addArrow(const QRectF &boxMm);
    // 剪切框对象（2026-12-09，原版 PaintToolbarGroupShearBox 五工具钮）：
    // shearBoxKind 0 矩形/1 圆角矩形/2 椭圆/3 三角/4 圆形。本机新建 = 虚线
    // 占位框（原版路径数据未取证），.sef 保存警告跳过（文档已注明）。
    void addShearBox(const QRectF &boxMm, int shearBoxKind);
    // 排列文本对象（2026-12-04）：字形轮廓 = 反编译 DrawArrangeText 那套
    //（6 路径 → 逐字步长摆字 → 旋转单字 GraphicsPath 并集），再 Zoom 拉到
    // boxMm（原版 Bounds = 可打印区全域）。字体：原型单色无字体栈，用
    // kArrangeFontFamily 近似原版宋体（文档已注明）。角度起点/步长不落对象、
    // 双击重排按当前对象参数重算（原版双击无编辑，原型扩展）。
    void addArrangeText(const QRectF &boxMm, const ArrangeTextValue &value);
    bool updateArrangeText(int index, const ArrangeTextValue &value);
    // 排列文本几何（addArrangeText/updateArrangeText 与自检共用）：按 value
    // 与 boxMm 生成字形轮廓（SymbolPath 坐标系 = mm×8 的原版坐标）。
    static SymbolPath arrangeTextGlyphs(const ArrangeTextValue &value,
                                        const QRectF &boxMm);
    // 预览用基准线点列（原版 _pathData 的定义点，350×350 工作区坐标）。
    static QVector<QPointF> arrangePreviewPath(const ArrangeTextValue &value);

    // 线缆标签对象（2026-12-06）：插入/双击重排（对话框写回 cable 字段组）。
    void addCable(const QRectF &boxMm, const CableValue &value);
    bool updateCable(int index, const CableValue &value);
    // 线缆标签格几何（add/update/paint 与对话框预览共用）：按 BuildCableLayouts
    // 公式把 boxMm 切成子文本格。返回 {格框(mm, 页面系), 文本, 旋转(0/90/180/270)}，
    // 另带分割线段（mm, 页面系）与对折中缝/两侧边线（DrawAssistLines 公式）。
    struct CableCell {
        QRectF boxMm;
        QString text;
        int rotationDeg = 0;
    };
    struct CableLayoutGeom {
        QVector<CableCell> cells;
        // 分割线（面板·端口块间线；None = 空）。
        struct LineSeg { QPointF from; QPointF to; int splitStyle = 1; };
        QVector<LineSeg> splitLines;
        // 对折：中间电缆圆轴的边线（None = 只画中点虚线，原版 None 分支）。
        QVector<LineSeg> axisLines;
        bool axisMidlineOnly = false; // SplitStyle.None 时的 LightGray 点划中缝线
        QPointF axisMidFrom;
        QPointF axisMidTo;
    };
    static CableLayoutGeom cableLayoutGeom(const CableValue &value,
                                           const QRectF &boxMm);
    // 符号对象：把符号库里的路径放进毫米框。
    // keepAspect=true（普通符号）按路径比例收一下框；false（装饰框）就按给的框拉满——
    // 原版的装饰框是「贴满标签四周的花边」，拉满才对（用户 2026-11-07 反馈）。
    void addSymbol(const QRectF &boxMm, const SymbolPath &symbol, bool keepAspect = true);
    // 装饰框对象：铺满给定框（原版就是贴满标签四周）。
    void addFrame(const QRectF &boxMm, const FrameMotif &motif);
    // 日期时间对象（B3）：插入返回索引；对话框写回走 updateDateTime（入撤销栈）。
    int addDateTime(const QRectF &boxMm, const DateTimeValue &value);
    bool updateDateTime(int index, const DateTimeValue &value);
    // 渲染文本：格式串 + 基准时刻（live 用 at，非 live 用对象里的固定值）+ 偏移。
    // 画布、textsFromCanvas（PDF/ZPL/TSPL）、.sef 保存降级、对象树共用。
    static QString formatDateTimeText(const CanvasItem &item, const QDateTime &at);
    QString currentDateTimeText(int index) const;

    // 序号对象（§10.40）：插入直接建对象不弹窗（= 原版 CreateNewSerialNumber），
    // 返回索引；编辑写回走 updateSerial（= 原版 FormClosing 全字段写回）。
    int addSerial(const QRectF &boxMm, const SerialValue &value);
    bool updateSerial(int index, const SerialValue &value);
    // 标识对象（§10.40）：原版 InsertObject 不做可打印区夹取（首个放可打印区左上、
    // 后续接右缘，位置由主窗口算好传入），这里只落框入栈。
    int addMark(const QRectF &boxMm, const SymbolPath &path, bool hollow);

    // 序号计数与渲染文本（照反编译 get_SNCount / get_SNText，§10.40）。
    // count：style 0 → Values.Count（空 → 1）；1/2/5/10/11 → 数值、3/4 → 字符、
    // 6/8 → 八进制、7/9 → 十六进制，公式 = |End-Start| / Interval + 1（整除）。
    // text：style 0 命中 Values[i] 时原样返回（不拼前后缀、不追加提示行）；
    // 其余按样式表格式化 Prefix + 值 + Suffix，Length==1 时末尾追加白条提示行。
    static int serialNumberCount(const SerialValue &v);
    static int serialNumberCount(const CanvasItem &item);
    static QString serialNumberText(const SerialValue &v, int index);
    static QString serialNumberText(const CanvasItem &item, int index);
    // 导入工程：整份替换对象（模板里对象多，逐个 add 会被可打印区夹取、也会刷屏）。
    void setItems(const QVector<CanvasItem> &items);
    // 清空撤销/重做两栈（多页切页用，2026-12-04）：原型单画布切页，旧快照里混着
    // 上一页的对象，回退会「串页」，所以切页后清掉。原版每页各自 DrawArea、
    // 各自历史——原型口径已在 继续分析状态.md 注明。
    void clearHistory();
    // 属性写回（表格属性等对话框用）：替换单个对象，选择集与辅助线不动，入撤销栈。
    void patchItem(int index, const CanvasItem &item);
    // 区域反色（tsmReverseColor，CommandReverseColor 71 IL）：遍历选中对象逐个
    // 翻转 ReverseColor。无选中返回 false——原版无选中也会进一条空命令
    //（AddCommandToHistory），原型不进撤销栈只由调用方提示（自定，注明）。
    bool reverseSelection();
    // 视图开关（原型挂视图菜单，QSettings 在 MainWindow 侧持久化）：
    // 标签尺寸标注 = tsmShowLabelSize（paintDimension 门控；原版默认开）；
    // 网格线 = 原版开关是画布工具栏按钮 tsbgridline（仅机型 2 显示，菜单无此项，
    // PaintDocument ctor 未设 Checked → 原版默认隐藏），原型默认关、自定入口；
    // 网格宽度 = 原版 GridLinesWidth（px @ DPI 8，ctor 默认 59），间距 mm = 值/8。
    bool showLabelSize() const { return showLabelSize_; }
    void setShowLabelSize(bool on) { showLabelSize_ = on; update(); }
    bool showGrid() const { return showGrid_; }
    void setShowGrid(bool on) { showGrid_ = on; update(); }
    int gridLinesWidth() const { return gridWidth_; }
    void setGridLinesWidth(int px) { gridWidth_ = qBound(1, px, 1000); if (showGrid_) update(); }
    // Excel 绑定：把第 index 个对象绑到某一列（同时把它的文本设成该列当前行的值）。
    bool bindItemToColumn(int index, const QString &column, const QString &columnName,
                          const QString &value);
    // 共享变量（§10.41，对象树右键「数据源…」写回）：varElement 空 = 常量数据源。
    bool updateSharedVariable(int index, const QString &varElement,
                              bool isSharedVariable, int sharedVariableType);
    // 序号逐行偏移（§10.40，照原版 labelSNIndex 递增）：画布恒显示 SNText(snIndex)，
    // 打印/导出第 n 行显示 SNText(snIndex + n)。打印循环前置 n、后复位 0。
    void setSerialRowOffset(int offset) { serialRowOffset_ = offset; }
    int serialRowOffset() const { return serialRowOffset_; }
    // 按行填充：把每个「绑了列」的对象的文本换成这一行对应列的值，返回填了几个。
    int applyExcelRow(const QStringList &headers, const QStringList &row);
    // 自动分配：把对象按「从上到下、同高再从左到右」排序，依次绑到表头从左到右的列，
    // 并填上这一行的值。02F 这种一上一下两格的模板正好两列对上两边。
    int autoBindExcelColumns(const QStringList &headers, const QStringList &row);
    // 对象树上显示用：这个对象绑了哪一列（没绑返回空）。
    QString itemDataColumn(int index) const;
    // 表格单元文本：越界返回空串 / 返回 false。
    QString tableCellText(int itemIndex, int row, int col) const;
    bool setTableCellText(int itemIndex, int row, int col, const QString &text);
    // 表格行 / 列编辑（作用于选中的表格对象）：above/left 为 true 时插在该行/列之前。
    bool tableInsertRow(bool above = true);
    bool tableInsertColumn(bool left = true);
    bool tableDeleteRow();
    bool tableDeleteColumn();
    // 逐行/逐列行高列宽（菜单「表格」组；原型自定口径，原版无对应菜单项）。
    // 目标行/列 = 单元选区覆盖的行/列（cellSelTable_/cellSelection_），无单元
    // 选区 → 整表。指定：其余行/列保毫米高（宽）不变，盒高（宽）= 各行（列）
    // 毫米值之和；最合适：按带文档的参考字号公式估算（见实现注释）。
    bool tableSetRowHeightMm(double mm);
    bool tableSetColumnWidthMm(double mm);
    bool tableAutoFitRowHeights();
    bool tableAutoFitColumnWidths();
    // 查找/替换（原型自定口径：文本对象按对象、表格按单元行优先，大小写不敏感，
    // 子串匹配；只搜 Text 对象与表格单元，序号/日期时间等渲染文本不参与）。
    struct FindHit {
        int index = -1; // 对象下标；-1 = 无
        int row = -1;   // 表格单元行/列；-1 = 文本对象命中
        int col = -1;
        int pos = 0;    // 命中串在对象/单元文本里的字符位置
    };
    // 从游标 from 起找第一个 ≥ from 的命中（含 from 本身）。找到写 *hit 返回 true。
    bool findFrom(const QString &needle, const FindHit &from, FindHit *hit) const;
    // 替换一个命中（hit 须来自 findFrom；needle 用于确定命中长度）。
    bool replaceHit(const FindHit &hit, const QString &needle, const QString &after);
    // 全部替换：一次 pushUndo，返回替换次数（0 = 无改动、不进撤销栈）。
    int replaceAllText(const QString &before, const QString &after);
    // 供查找定位：设置某表格的单元选区（非法下标/非表格 → 清空选区）。
    void setCellSelection(int tableIndex, const QRect &cells);
    // 层次：上移/下移一层（多选整块一起动，块内相对次序不变；已到顶/底返回 false）。
    bool raiseSelectionOneLevel();
    bool lowerSelectionOneLevel();
    // 表格合并 / 拆分（§10.42，作用在单元选区上）：合并 = 移除相交区后新建
    //（单格选区压在已有区上 = 拆掉不重建）；拆分 = 移除与单元选区相交的合并区
    //（覆盖格残文保留，拆分后复原）。菜单/功能区「表格」组接真动作。
    bool tableMergeSelection();
    bool tableSplitSelection();
    bool tableMergeAvailable(int index) const;
    bool tableSplitAvailable(int index) const;
    void clearTexts();

    // 工具模式：指针（选择/移动/拖角）、线条、矩形，加形状 5 种（2026-12-04，
    // 原版「插入→形状」菜单）。
    // 文本/表格由命令条直接放一个（和功能区一致）；线条/矩形/形状是按下拖动来画
    //（拖完即回指针工具，与原版「用完即回」一致）。
    enum class Tool { Select, Line, Rect, RoundRect, Ellipse, FillPie, Triangle, Arrow,
                      // 剪切框 5 工具（2026-12-09，原版 PaintToolbarGroupShearBox
                      // tsbRectangle/RoundRectangle/Ellipse/Triangle/FillPie →
                      // ToolRectangleShear 等五 ActiveTool）：按下拖动松手成
                      // DrawShearBox（本机新建 = 虚线占位框，同导入 DrawSymbol 口径）。
                      ShearRect, ShearRoundRect, ShearEllipse, ShearTriangle, ShearFillPie };
    void setTool(Tool tool);
    Tool tool() const { return tool_; }

    // —— 锁定（2026-12-09，原版 PaintDocument.Lock/Unlock 还原）——
    // 选中集逐个置 locked 并重画；无选中返回 false（调用方提示）。
    // 原版 IL：Lock 逐个 set_Locked(true)+set_Selected(true)、Unlock 只 set_Locked(false)。
    bool lockSelection();
    bool unlockSelection();
    // 第 index 个对象是否锁定（菜单勾选态/自检用）。
    bool itemLocked(int index) const;

    // 线宽（mm）：既作为「下一条新画的线/矩形/表格」的预设，也立刻应用到选中的形状上。
    void setStrokeMm(double mm);
    double strokeMm() const { return strokePresetMm_; }

    // 辅助线（原版「插入→线条→辅助线」tsmInsertGuideLine）：定位用的运行态
    // 参考线，不进对象模型、不入撤销栈、不存 .sef。addGuide() 点击一次加一条，
    // 竖/横交替、落在可打印区中心；拖动移动、双击删除。原版只实证了菜单入口
    //（tsmInsertGuideLine_Click），画布上的交互细节未取证——拖动/双击是本工程
    // 自定交互，文档已注明。
    struct Guide {
        bool vertical = false; // true = 竖线（posMm 是相对页面左缘的 x）
        double posMm = 0.0;    // 相对页面左上角的毫米坐标（同 CanvasItem 口径）
    };
    void addGuide();
    void clearGuides() { guides_.clear(); guideDragIndex_ = -1; }
    const QVector<Guide> &guides() const { return guides_; }

    // 文字方向（0/90/180/270，绕框中心）与镜像 / 翻转，作用于选中对象。
    bool setSelectedRotationDeg(int deg);
    int selectedRotationDeg() const;
    bool toggleSelectedMirror(bool horizontal);
    bool selectedMirrorH() const;
    bool selectedMirrorV() const;

    // 取证/截图用：在页面中央放一个默认尺寸的文本框（等同双击空白后输入）。
    void addTextCentered(const QString &text);
    // 取证/截图用：等同在页面中央双击空白——建一个空框并进入编辑态，
    // 用来核对「灰字提示不算内容」。
    void beginNewTextAtCenter();

    // 文本格式：作用于当前选中的文本框（没有选中时无效果，返回 false）。
    bool setSelectedBold(bool on);
    bool setSelectedItalic(bool on);
    bool setSelectedUnderline(bool on);
    // 字族：只改族名，字高仍按框高换算。空串 = 回到默认字体栈。
    bool setSelectedFontFamily(const QString &family);
    // 字效（§10.45）：作用于当前选中的文本框；非法值或非文本对象返回 false。
    bool setSelectedTextEffect(int effect);
    int selectedTextEffect() const;
    // A7 其余项（§10.46）：作用于当前选中的文本框；非文本对象返回 false，
    // 非法值拒绝（script 0-2、字间距 0-10 mm、行间距 0.5-4.0）。
    bool setSelectedTextScript(int script);
    int selectedTextScript() const;
    bool setSelectedLetterSpacingMm(double spacingMm);
    double selectedLetterSpacingMm() const;
    bool setSelectedLineSpacing(double ratio);
    double selectedLineSpacing() const;
    bool setSelectedWrapText(bool on);
    bool selectedWrapText() const;
    // 字号：直接改文本框高度（保持框中心不动），字号仍按框高比例换算。
    bool setSelectedTextHeightMm(double heightMm);
    // 字号（B1 移植口径，§10.43）：功能区字号下拉里的 mm = .sef FontFormat.FontSize
    // 的毫米值 = 框高 ÷ 行数 ÷ 行距比（A4-2-1 实证：FontSize=307px @11.81px/mm
    // = 26 mm，框高 1 行 = 26 × 1.5333 = 39.86 mm）。行距比与 sefsave.cpp 的
    // kLinePitch 同源（GDI+ Arial 1.15 × 96/72，Cup cake 43→66 等样本一致）。
    static constexpr double kFontSizeLinePitch = 1.5333;
    // 应用：框高 = 值 × 1.5333 × 行数。内部换回「单行字高」走
    // setSelectedTextHeightMm，落框（中心不动、夹回可打印区、过窄放宽）与撤销共用。
    bool setSelectedTextFontSizeMm(double fontSizeMm);
    // 读数：框高 ÷ 行数 ÷ 1.5333。字号下拉的同步显示用它（.sef 往返口径一致）。
    double selectedTextFontSizeMm() const;
    // 框宽不够被挤压后实际打得出的字号（换回 .sef 口径）。无挤压时与
    // selectedTextFontSizeMm() 相等；状态栏「框宽不够，实际 X mm」用它。
    double selectedFittedTextFontSizeMm() const;
    bool selectedBold() const;
    bool selectedItalic() const;
    bool selectedUnderline() const;
    QString selectedFontFamily() const;
    double selectedTextHeightMm() const;
    // 实际字高（mm）：框宽不够时会被等比缩小，屏幕与导出都按这个值排字。
    // 功能区「字号」读数、状态栏提示用它的原因：标称值可能永远打不出来。
    double selectedFittedTextHeightMm() const;

    // 撤销/重做：对象模型很小，整份快照最省事，也不会漏掉某个属性。
    bool canUndo() const { return !undoStack_.isEmpty(); }
    bool canRedo() const { return !redoStack_.isEmpty(); }
    bool undo();
    bool redo();

    // 剪贴板：画布内部剪贴板（不外接系统剪贴板），粘贴时整体偏移 2 mm。
    bool hasSelection() const;
    bool copySelection();
    bool cutSelection();
    bool pasteClipboard();
    // 删除选中对象：Delete/Backspace 与菜单「删除」共用。
    bool removeSelection();

    // 文本框按内容收紧：宽度 = 最宽一行 + 两侧留白。
    // previousLineCount >= 0 且与现在行数不同时，先把框高按行数等比放大（每行字号不变）——
    // 取证路径往一个「单行框」里塞多行文本时传 1。
    // 打字时实时调它；原版的文本框跟着字长走，不会留建框时的 20 mm 空宽。
    bool fitSelectionToText(int previousLineCount = -1);

    // 对齐：按页面边界对齐选中对象。画布没有多选，所以不存在「相对选区」的含义。
    bool alignSelected(Qt::Alignment alignment);
    bool bringSelectionToFront();
    bool sendSelectionToBack();

    // 自检：用合成事件走一遍「双击新建 → 打字 → 拖角 → 拖动 → 删除」，
    // 只验证事件处理与对象模型，不代表真机输入栈已核验。
    static bool selfTest(QString *detail);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum DragMode { DragNone = 0, DragMove = 1, DragGuide = 2, DragCorner0 = 10 };

    QRectF pageRect() const;
    double scale() const;
    void paintRulers(QPainter &p, const QRectF &page, double scale);
    void paintPage(QPainter &p, const QRectF &page);
    // 可打印区虚线框（页面内缩 kPrintableInsetMm）。一直画，不随选中态开关。
    void paintPrintableFrame(QPainter &p, const QRectF &page);
    // 拖到页面中心时会出现的红色中心辅助线（原版截图里横竖各一条虚线）。
    void paintCenterGuides(QPainter &p, const QRectF &page);
    // 定位辅助线（tsmInsertGuideLine）：横贯纸面的蓝虚线；命中容差 4 px。
    void paintGuides(QPainter &p, const QRectF &page);
    int guideAt(const QPointF &pos) const;
    void paintDimension(QPainter &p, const QRectF &page, double scale);
    // 网格线（原版由 _paperBackground 画在纸底，该类不在语料 → 画法自定）：
    // 1 px 浅灰线铺满纸面、对象层之下，间距 = GridLinesWidth / 8 mm。
    void paintGrid(QPainter &p, const QRectF &page);
    // 区域反色对象：白底 offscreen 绘制后整体 RGB 反相（对象区域黑底、墨迹
    // 取反）——原版绘制细节未取证，方案自定（注明）。
    void paintItemReversed(QPainter &p, int index);
    void paintTextItem(QPainter &p, int index);
    void paintBarcode(QPainter &p, int index, const QRectF &r);
    // 线条 / 矩形 / 表格（画布与 PDF 用同一套几何，各自换算到自己的像素尺度）。
    void paintLine(QPainter &p, int index, const QRectF &r);
    void paintRectShape(QPainter &p, int index, const QRectF &r);
    // 形状 5 种（2026-12-04，REA 公式见各函数注释）。
    void paintRoundRectShape(QPainter &p, int index, const QRectF &r);
    void paintEllipseShape(QPainter &p, int index, const QRectF &r);
    void paintFillPieShape(QPainter &p, int index, const QRectF &r);
    void paintTriangleShape(QPainter &p, int index, const QRectF &r);
    void paintArrowShape(QPainter &p, int index, const QRectF &r);
    // 排列文本（2026-12-04）：字形轮廓按 boxMm 拉伸描边（原版 Fill+Draw 同色）。
    void paintArrangeText(QPainter &p, int index, const QRectF &r);
    // 线缆标签（2026-12-06）：格几何按 BuildCableLayouts 毫米版切格 + 轴/分割线。
    void paintCable(QPainter &p, int index, const QRectF &r);
    void paintTable(QPainter &p, int index, const QRectF &r);
    void paintSymbolItem(QPainter &p, int index, const QRectF &r);
    void paintFrameItem(QPainter &p, int index, const QRectF &r);
    // 标识对象（§10.40）：实心（原版 FillMode==0 → FillPath）或空心描边
    // （笔宽未取证 → 用本工程默认 0.3mm）。
    void paintMarkItem(QPainter &p, int index, const QRectF &r);
    // Raw 对象（§10.42）：A/B 双路径按「路径∪bbox → boxMm」独立轴拉伸，先 B 后 A；
    // 两路径全空（DrawSymbol）→ 虚线占位框 + Title + CharStr。
    void paintRawItem(QPainter &p, int index, const QRectF &r);
    // 表格第 row/col 个单元在页面毫米坐标里的框（行高、列宽均分）。
    QRectF tableCellRectMm(int index, int row, int col) const;
    // 表格合并区（§10.42）：点(mm) 所落的合并区（无则 -1）；区在页面 mm 坐标里的
    // 矩形；落点映射到锚格（覆盖格 → 区锚格，供双击编辑/单元选区用）。
    int tableRegionAt(int index, const QPointF &mm) const;
    QRectF tableRegionRectMm(int index, const QRect &span) const;
    void tableAnchorCellAt(int index, const QPointF &mm, int *row, int *col) const;
    // 表格单元字体：字高 = 行高 × 0.5，超宽按比例缩。
    QFont fontForTableCell(int index, int row, int col) const;
    // 合并区字体：字高 = 区高 × 0.5（区文本贴区矩形，不贴锚格）。
    QFont fontForTableCellBox(int index, const QRectF &boxMm, const QString &text) const;
    // 单元选区（§10.42，交互未取证）：单选表格上 Ctrl+按下拖动 = 选区、
    // Shift+点击 = 扩选；cellSelection_ = (r0,c0,r1,c1) 归一化闭区间。
    void paintCellSelection(QPainter &p, int index);
    bool tableCellSelection(int index) const;
    // 撤销栈：pushUndo() 记「改动前」的快照；pushUndoSnapshot() 用于
    // 拖动/编辑这类在开始时就抓好快照、结束时才决定要不要入栈的操作。
    void pushUndo();
    void pushUndoSnapshot(const QVector<CanvasItem> &snapshot);

    QRectF itemRectPx(int index) const;
    // 对象在纸面上的墨迹矩形（mm）：文本取字形包围盒，不含文本框里的空白；
    // 条码/图片取整框。居中对齐与红色中心辅助线都按它算「整个文本」的中心。
    QRectF itemInkRectMm(int index) const;
    QRectF handleRect(int index, int corner) const;
    QFont fontForItem(int index) const;
    int itemAt(const QPointF &pos) const;
    int cornerAt(const QPointF &pos) const;

    // 进入编辑：row/col >= 0 时编辑表格单元，否则编辑整个对象（文本框）。
    void beginEdit(int index, int row = -1, int col = -1);
    void commitEdit();
    // Esc：放弃本次输入，恢复原文；本次新建的空框直接删掉。
    void cancelEdit();
    // 选择集：indices 升序去重（越界项丢掉）；primary 必须在集合里，-1 = 取最后一个。
    void setSelection(const QVector<int> &indices, int primary = -1);
    void toggleInSelection(int index);
    bool inSelection(int index) const { return selection_.contains(index); }
    // 选中对象的外包框（毫米）：「相对选区对齐」用的就是它。
    QRectF selectionBoxMm() const;
    // 当前有效选择集：正常就是 selection_；自检/取证里直接写 selected_ 时兜底成单元素。
    QVector<int> activeSelection() const;
    // 把选择集裁剪到当前对象数以内（撤销/删除之后对象少了）。
    void pruneSelection();
    // 把 mm 矩形夹进可打印区（宽高超过它时缩到它的尺寸，再按左上角夹）。
    QRectF clampToPrintable(const QRectF &boxMm) const;
    // 把第 index 个文本对象的框宽收到「最宽一行 + 留白」；previousLineCount >= 0 且与
    // 现在行数不同时，先按行数把框高等比放大/缩小，保证每行字号不变。
    void fitTextWidth(int index, int previousLineCount = -1);
    // 双击空白 / 取证用：在画布坐标处建空文本框并进入编辑态。
    void createTextAt(const QPointF &pos);
    // B3 实时钟：每秒扫一次，画布上有「实时时间」的日期时间对象才整帧重绘。
    void tickClock();
    // 序号逐行偏移：画布 0，Excel 逐行打印/导出预览时 = 行号（§10.40）。
    int serialRowOffset_ = 0;

    QString paperName_;
    QString placeholder_ = QStringLiteral("双击输入");
    QColor paperColor_ = QColor(255, 255, 255);
    bool paperHasImage_ = false;
    // 页边距覆盖值（设置对话框写回）；全负 = 无覆盖（kPrintableInsetMm）。
    PaperPadding paddingOverride_ = PaperPadding{ -1, -1, -1, -1 };
    double cornerRadiusMm_ = -1.0; // <0 表示沿用 paperHasImage_ 的默认值
    bool drawBorder_ = true;
    double foldAtMm_ = -1.0;
    // 不浪费版纸面轮廓的几何（mm）；<0 表示按页高比例取。
    PaperOutline outline_ = PaperOutline::Plain;
    double outlineBodyMm_ = -1.0;
    double outlineNotchMm_ = -1.0;
    double outlineBandMm_ = -1.0;
    double widthMm_ = 40.0;
    double heightMm_ = 40.0;
    int zoom_ = 100;
    bool showSelection_ = true;
    // 视图开关（原版默认口径见公共区注释）：标签尺寸开、网格关、GridLinesWidth=59
    //（DrawArea ctor 默认值，DPI=8 → 间距 59/8 mm）。
    bool showLabelSize_ = true;
    bool showGrid_ = false;
    int gridWidth_ = 59;

    QVector<CanvasItem> items_;
    QTextEdit *editor_ = nullptr;
    QTimer *clockTimer_ = nullptr; // B3 实时钟（1 Hz，惰性：无实时对象不重绘）
    int selected_ = -1;
    // 多选：与 selected_ 同步维护的完整选择集（升序去重）。selected_ 是其中的「主选」。
    QVector<int> selection_;
    // 空白处按下拖框选（橡皮筋）。
    bool bandSelecting_ = false;
    QPointF bandFromPx_;
    QPointF bandToPx_;
    // 多选一起拖动时，各对象在按下时刻的框（用于整组平移）。
    QVector<QRectF> dragGroupBoxes_;
    // 表格单元选区（§10.42）：cellSelTable_ = 选区所属表格（-1 无）；
    // cellSelection_ = 归一化 (r0,c0,r1,c1)；cellSelAnchor_/cellSelecting_
    // = 拖动起点格与拖动进行中（Ctrl+按下拖动）。
    int cellSelTable_ = -1;
    QRect cellSelection_;
    QPoint cellSelAnchor_;
    bool cellSelecting_ = false;
    int editing_ = -1;
    // 正在编辑的表格单元（-1 = 编辑整个对象，即文本框）。
    int editingRow_ = -1;
    int editingCol_ = -1;
    Tool tool_ = Tool::Select;
    // 新画的线条/矩形/表格用多粗的线（命令条「线条 ▾ / 矩形 ▾」里的线宽）。
    double strokePresetMm_ = 0.3;
    // 拖动绘线/画矩形：按下点（mm）与当前拖到的点。
    bool drawingShape_ = false;
    QPointF drawFromMm_;
    QPointF drawToMm_;
    int dragMode_ = DragNone;
    QPointF dragStart_;
    QRectF dragBoxMm_;
    // 当前吸附在页面中心轴上：paintEvent 据此画红色辅助线（横/竖各一条）。
    // 中心吸附按文本框中心算（用户 2026-12-01 证据），不再需要墨迹偏移。
    bool guideX_ = false;
    bool guideY_ = false;

    // 定位辅助线（tsmInsertGuideLine，运行态）：guideDragIndex_ = 拖动中的线，
    // nextGuideVertical_ = 下一条加竖线还是横线（点击交替）。
    QVector<Guide> guides_;
    int guideDragIndex_ = -1;
    bool nextGuideVertical_ = true;

    // Ctrl+滚轮缩放：高分辨率触摸板的小步进累计器，凑满 ±120（一格）才走一步。
    int wheelRemainderY_ = 0;

    // 撤销栈：每次改动前存一份快照，最多 50 步。A6：条目带选中态——
    // 粘贴后自动选中（A6）等操作改了 selection_，撤销要连选中态一起还原。
    struct UndoEntry {
        QVector<CanvasItem> items;
        int selected = -1;
        QVector<int> selection;
    };
    static constexpr int kUndoLimit = 50;
    QVector<UndoEntry> undoStack_;
    QVector<UndoEntry> redoStack_;
    QVector<CanvasItem> clipboard_;
    // 进入编辑/拖动前抓的快照，结束时才知道这次操作到底改没改东西。
    QVector<CanvasItem> preEditSnapshot_;
    QVector<CanvasItem> preDragSnapshot_;
    QString editOriginalText_;
    bool editWasNew_ = false;
};
