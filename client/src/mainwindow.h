#pragma once

#include "commandlang.h"
#include "labelcanvas.h"
#include "papercatalog.h"
#include "pdfexport.h"
#include "printsettingsdialog.h"
#include "framecatalog.h"
#include "seffile.h"
#include "xlsxreader.h"
#include "symbolcatalog.h"
#include "markcatalog.h"

#include <QMainWindow>
#include <QString>
#include <QStringList>
#include <QVector>

class QComboBox;
class QDialog;
class QLabel;
class QLineEdit;
class QMenu;
class QPrinter;
class QSlider;
class QTabBar;
class QTreeWidget;
class QToolBar;
class QToolButton;
class MarkDialog;
class Ribbon;
class SerialDialog;
struct DataSourceValues;  // datasourcedialog.h（§10.41，const& 传参只需前置声明）

// 画布对象 → 打印/命令用的 LabelText（文本与条码；图片跳过）。
// 命令行导出与「导出 PDF / 导出命令」共用这一份换算，避免位置或字高走两套。
// serialRowOffset：序号对象的行偏移（§10.40）——画布/单张 = 0，Excel 逐行
// 打印/导出预览第 n 行传 n（渲染文本 = SNText(SNIndex + n)）。
QVector<LabelText> textsFromCanvas(const QVector<CanvasItem> &items, int serialRowOffset = 0);

// 文本字节 → 字符串（「导入TXT」）：BOM 优先（UTF-16 自动、UTF-8 剥掉），
// 否则 UTF-8 严格解码、失败退 GB18030（原版 Windows 简中 ANSI 文本即 GB 家族；
// Qt6 QStringConverter，按名字找 GB18030 需要带 ICU 的 Qt）。原型自定口径。
QString decodeTextBytes(const QByteArray &bytes);

// 主窗口：菜单栏 + 功能区 + 左侧对象面板 + 中央命令条与画布 + 右侧页面面板 + 状态栏。
class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(QVector<PaperPreset> presets, const QString &papersPath, QWidget *parent = nullptr);

    // 从「选择耗材」窗口进入时，按所选尺寸建立画布。
    // paperColor 是耗材纸面色（纯黄那项就是 #FFF000）；hasBackgroundImage 为真表示
    // 原版用整幅位图给出外形，界面里按截图近似成圆角。
    // cornerRadiusMm >= 0 时按耗材自己的外形画（02F/03F：1 mm 圆角、不描边），
    // foldAtMm >= 0 时在该高度画旗形折线。
    void openWithPaper(const QString &sizeText, double widthMm, double heightMm,
                       const QColor &paperColor = QColor(255, 255, 255),
                       bool hasBackgroundImage = false,
                       double foldAtMm = -1.0,
                       double cornerRadiusMm = -1.0,
                       bool drawBorder = true,
                       double outlineBodyMm = -1.0);

    // 取证/自检用：按介质目录下标切换预设（界面截图核对）。
    void selectPaperPreset(int index);

    // 取证/截图用：在画布中央放一个默认文本框（等同双击页面后输入）。
    void addDemoText(const QString &text);
    // 取证/截图用：等同在页面中央双击空白——空文本框 + 编辑态（灰字提示不算内容）。
    void addDemoEmptyText();
    // 取证/截图用：给刚插入的文本框套上格式（b/i/u）。
    void applyDemoFormat(const QString &style);
    // 取证/截图用：给刚插入的文本框套字效（0-7，§10.45）。
    void applyDemoEffect(int effect);
    // 取证/截图用（§10.46）：--text-script/--text-spacing/--text-lspacing/
    // --text-wrap 逐项套到刚插入的文本框上。
    void applyDemoTextScript(int script);
    void applyDemoLetterSpacing(double mm);
    void applyDemoLineSpacing(double ratio);
    void applyDemoWrapText(bool on);
    // C1/A7 真机取证：铺 50×30 五格测试标（字距/行距/折行/上下标/竖排）。
    void applyA7PrintTest();
    // 插入符号：打开「插入符号」选择器（framesOnly = 只列框类，给「装饰框」用），
    // 选中的符号放进页面中央。符号库（symbols.json，11 MB）按需加载并缓存。
    void insertSymbol(bool framesOnly);
    // 日期时间对象（B3）：弹「日期和时间」对话框。editIndex >= 0 = 双击编辑既有对象
    //（画布 dateTimeEditRequested 信号带索引进来）；-1 = 插入菜单/ribbon 新建
    //（默认框居中可打印区）。确定后建/改对象并同步对象树。
    void insertDateTimeObject(int editIndex = -1);
    // 序号对象（§10.40）：-1 = 对象面板「序号」新建，直接建默认对象不弹窗
    //（= 原版 CreateNewSerialNumber，IL 实证无任何 SN* 赋值，初值 = .ctor 默认
    // = SerialValue{}）；editIndex >= 0 = 双击编辑（画布 serialEditRequested 带索引，
    // 弹「序号」对话框带出原值 = InitViewByDrawObject，确定 = updateSerial 写回）。
    void insertSerialObject(int editIndex = -1);
    // 排列文本（2026-12-04）：双击编辑（画布 arrangeTextEditRequested 带索引，
    // 弹对话框带出当前参数，确定 = updateArrangeText 重排）。原版双击无编辑，
    // 原型扩展口径；插入入口直接走菜单 lambda（addArrangeText）。
    void editArrangeTextObject(int editIndex);
    // 无头直插（自检用）：默认参数铺满可打印区，不经对话框。
    void insertArrangeTextDirect();
    // 线缆标签（2026-12-06）：插入 = -1（弹「线缆标签」对话框，New 分支）；
    // editIndex >= 0 = 双击编辑（画布 cableEditRequested 带索引，Edit 分支 =
    // 原版 InitViewByDrawObject → ReplaceDrawObject）。
    void insertCableObject(int editIndex = -1);
    // 标识对象（§10.40）：弹「标识」对话框，每次「插入(&I)」落一个对象、对话框
    // 不关（= 原版 btnInsert_Click → InsertObject 语义），「完成」才关。
    // 落点照原版 IdentInsert 公式（见 .cpp）。
    void insertMarkObject();
    // 符号库：首次用到时读 symbols.json 并缓存。路径由 main 里的 --symbols 给定。
    const QVector<SymbolPath> &symbolCatalog();
    void setSymbolsPath(const QString &path) { symbolsPath_ = path; }
    // 标识库（§10.40）：16 类，与符号库共用同一份 symbols.json（按 c 字段分组，
    // 分类标题 = 反编译 TagMarkForm .cctor 的 tagMarkTitles 原文）。首次用到时算一次缓存。
    const QVector<MarkCategory> &markCatalog();
    // 装饰框：内置样式（frames.json）+「用符号做花边」两条来源。
    const QVector<FrameMotif> &frameCatalog();
    void setFramesPath(const QString &path) { framesPath_ = path; }
    void insertFrame();
    // 打开原版工程（.sef）：整份替换画布对象与页尺寸，状态栏报「导入 N 个 / 跳过哪些」。
    bool openSefFile(const QString &path, QString *report = nullptr);
    // 保存 / 另存为（.sef，§10.35）：导入过的工程整份照抄原根 JSON 再改对象；
    // 新建的按页尺寸选内置骨架（38×25 → Cup cake、50×30 → MP-2）。
    void saveLabel();
    void saveLabelAs();
    // Excel 数据绑定：选表格 → 选列 → 绑到画布上选中的对象（对象面板「Excel」按钮）。
    void bindExcelData();
    // 按行填充：把当前画布上所有绑了列的对象换成第 rowIndex 行的值（打印逐行走它）。
    int applyExcelRow(const ExcelTable &table, int rowIndex);
    // CLI 用：把画布上第 index 个对象绑到某列（脚本化验证 Excel 绑定用）。
    bool bindCanvasItem(int index, const QString &column, const QString &value);
    // CLI 用：按「对象从上到下 / 表头从左到右」自动分配，并填这一行。
    int autoBindExcel(const ExcelTable &table, int rowIndex);
    // 连续打印：把刚导入的表记下来（打印设置里「Excel打印范围」按这份表走）。
    void setExcelTable(const ExcelTable &table, const QString &path = QString());
    const ExcelTable &excelTable() const { return excelTable_; }
    // 取证：按「Excel打印范围」逐行生成打印光栅（每行一张 PNG）和一个多页 PDF，
    // 不碰打印机。返回值是每行的摘要（行号 / 墨点比例 / 文件）。
    QString dumpExcelPrintPreview(const QString &range, const QString &outDir);
    // CLI 用：按范围真的逐行送打印机（与「打印设置 → 确定」同一条 HID 链路）。
    // 用 SUPVAN_HID 指向替身脚本就能在无打印机时验证逐行循环与参数。
    bool printExcelRange(const QString &range, int copies, QString *error);
    // CLI 用：把当前画布打一张（单张，与「打印设置 → 确定」同链路）。
    // 对位/试打这类只有模板没有表格的场合用它（`--print-once`）。
    bool printOnce(QString *error = nullptr);
    // CLI 用：设置「打印设置」里的份数（A3）。`--copies` 同时作用于
    // --print-once（光栅直打）与 --export-zpl/--export-tspl（命令流）。
    void setPrintCopies(int copies);
    // 耗材复位（supvan-hid 的 MAT_RST：退回 + 找间隙）策略：
    //   -1 = 自动（默认）：介质带尾巴（tapeTailLength > 0，如 T51021 的 38mm+40mm）时
    //        只在整批第一张复位 —— 尾巴那 40mm 只有中间一条窄纸，每张都去找间隙会触发设备报警
    //        （原版 T50Pro 那条打印路径根本没有复位命令，靠设备自己把纸送到下一张）；
    //   0 = 每张都复位（50×30 白标一直这么打，真机验证过）；1 = 只第一张；2 = 从不。
    void setRehomeMode(int mode) { rehomeMode_ = mode; }
    int rehomeMode() const { return rehomeMode_; }
    // 真正生效的策略（把「自动」按介质算成 0/1）。
    int effectiveRehomeMode() const;
    // 耗材类型声明（原版 DoPrint 的 SET_MAT(26)，supvan-hid 的 --set-mat）：
    //   0 = 不发（默认，保持以前的行为）；-1 = 自动（按当前介质的 PaperType 算，
    //   连续→1 / 间隙→2 / 卡贴→3）；1..3 = 指定。原版两次都送这个码
    //   （SET_MAT 和 START_PRINT 的参数），间隙/尾巴的毫米数从不上线。
    void setSetMatCode(int code) { setMatCode_ = code; }
    int setMatCode() const { return setMatCode_; }
    // PaperType → 耗材类型码（GetSPMaterialTypeCode 的映射）。
    static int materialCodeForPaperType(int paperType);
    // 当前介质的 PaperType（main.cpp 打印 SET_MAT 提示用）。
    int currentPaperType() const { return currentPaper().paperType; }
    // 取证/截图用：插入条码 / 图片。
    void addDemoBarcode(const QString &data);
    void addDemoImage(const QString &path);
    // 取证用的一套互不遮挡的版面：左上文本、右上图片、下半条码。
    // GUI 截图与无头 PDF 都用这三个毫米框，便于逐项对照位置。
    void applyDemoLayout(const QString &imagePath);
    // 取证/截图用：新建文本 → 复制 → 粘贴（偏移 2 mm）→ 右对齐，画面即这些操作的结果。
    void applyDemoEditOps();
    // 取证用：一张页上同时放文本 / 矩形 / 线条 / 表格（含单元文字）/ 转 90° 文本 / 镜像文本，
    // 即命令条那批对象与文字方向、镜像的效果图。
    void applyShapeDemo();
    // 取证用（2026-12-04）：页上并排摆形状 5 种（圆角矩形/椭圆/三角形/圆形/直角箭头）。
    void applyShapesDemo();
    // 取证用：页面上摆几个原版符号库里的符号（不同分类各一个）。
    void applySymbolDemo();
    // 取证用：把一条装饰框铺满可打印区（原版插入装饰框的样子）。
    void applyFrameDemo(const QString &spec);
    // 取证：把符号库里指定的那条（分类|名称）渲染成 PNG，用于和 GDI+ 参考图对表。
    QString dumpSymbolShot(const QString &spec, const QString &shotPath);
    // 取证：打开「插入符号」窗口并截图。
    QString dumpSymbolDialogShot(const QString &shotPath);
    // 取证：打开「条码」对话框并截图（§10.36，与原版截图对表）。
    QString dumpBarcodeDialogShot(const QString &shotPath);
    // 取证：建一个 3×4 表格并选中，打开「表格属性」对话框并截图（TableForm 对表）。
    QString dumpTablePropertyShot(const QString &shotPath);
    // 取证：打开「日期和时间」对话框并截图（B3，与用户 2026-11-19 截图对表 470×541）。
    QString dumpDateTimeDialogShot(const QString &shotPath);
    // 取证：打开「序号」/「标识」对话框并截图（§10.40，与原版截图对表）。
    QString dumpSerialDialogShot(const QString &shotPath);
    QString dumpMarkDialogShot(const QString &shotPath);
    // §10.41：开「数据源」对话框截图（常量档 + 变量档各一张）后退出。
    QString dumpDataSourceDialogShot(const QString &shotPath);
    QString dumpDataSourceDialogShotWith(const DataSourceValues &initial, const QString &shotPath);

    // 取证/截图用：把当前选中对象按可打印区（画布那圈虚线框）对齐。
    //    left / center / right / top / bottom / vcenter
    // 与功能区「对齐」组走同一个 LabelCanvas::alignSelected，截图才能当证据。
    void applyDemoAlign(const QString &align);

    // 纸张方向切换（原版 tsbVertical/tsbHorizontal → GeneralShape::set_Orientation
    // → RefreshPageBackground，IL 取证 2026-11-17：不动任何对象坐标）。
    // 这里只互换页宽高；输出路径全走 outputPaper()，光栅/PDF/命令流自动跟随。
    // 公开：`--demo-orient landscape|portrait` 取证钩子也走这一条路。
    void setPaperOrientation(bool landscape);

    // 头部用例（`--canvas-pdf`、自检）用：把当前画布按「画布页尺寸」导出 PDF。
    // 不弹文件对话框；失败时写 error。
    // rotationDeg = 0 出横向页（与画布同向）；90/270 出 25×78 竖页（宽 25 mm 的标签机）。
    // 多页（2026-12-04）：页数 > 1 时走 exportPdfPagesFromPaper 全页导出（一页一张）。
    bool exportPdfTo(const QString &path, QString *error = nullptr, int rotationDeg = 0);

    // —— 多页模型（2026-12-04，原版布局菜单 8 项 + 编辑「复制到」2 项）——
    // 原版 IL 证据：_pagevo_il / _page_il1-4 / _multipagedlg_il。
    // 页名 = "布局页" + counter（无空格，PageVO::.ctor IL@51）；初始页「布局页1」。
    // 原型是单画布：当前页内容就在画布上，切页 = 存快照 → setItems → clearHistory
    //（原版每页各自 DrawArea/各自 undo 历史，原型口径见 继续分析状态.md）。
    struct PageSnapshot {
        QVector<CanvasItem> items;
        QString name;
    };
    int pageCount() const { return pages_.size(); }
    int openedPageIndex() const { return openedPageIndex_; }
    QString pageName(int index) const;
    // 新建页·单页（= CreateNewSubPage → AddNewPageVO）：counter+1、插当前页后、选中。
    void createNewSubPage();
    // 新建页·多页：「新建多页」对话框（rea 实测 260×99 绝对布点）OK 后循环 N×单页。
    void createNewMultiPage();
    // 删除页·当前页 / 后续页（= DeleteCurrentSubPage / DeleteAfterSubPages）：
    // 确认框「删除标签页无法恢复，确定要删除吗」/「警告」YesNo；删空自动新建页；
    // 后续页 = 删当前 + 之后（IL 0x06000136）。
    void deleteCurrentSubPage();
    void deleteAfterSubPages();
    // 复制到·其他页 / 后续页（tsmCopyToOtherPages / tsmCopyToFllowPages）：
    // 选区对象追加到目标页 Items（其他页 = 除当前全部，后续页 = index > 当前）。
    void copySelectionToOtherPages();
    void copySelectionToFollowPages();
    // 应用到·其他页 / 后续页（tsbApplyOther / tsbApplyBack）：按索引逐对象配对，
    // kind 相同才同步（Text 同步文字，其余同步 boxMm）；当前页空直接返回。
    void applyToOtherPages();
    void applyToFollowPages();
    // 当前画布页尺寸（mm）。输出（PDF / 打印 / 命令流）必须与它一致。
    double pageWidthMm() const { return pageWidthMm_; }
    double pageHeightMm() const { return pageHeightMm_; }

    // 取证用（`--font-menu-shot`）：展开功能区「字体」下拉，量出顶层行数/字族项数/下拉高度，
    // 需要时把它本身存成 PNG（目标机没有 xdotool，点不开菜单，只能由程序自己弹）。
    QString dumpFontMenu(const QString &shotPath);
    // 取证：把「打印设置」窗口原样截一张后退出（目标机没有 xdotool）。
    QString dumpPrintSettings(const QString &shotPath);
    // 取证：把「打印设置 → 确定」真正会送给打印机的 8 px/mm 单色光栅存成 PNG。
    QString dumpPrintRaster(const QString &shotPath);
    // 取证：把画布控件本身存成 PNG（内容原点 = 标尺外的 (32,30)，页面左上角就在那儿）。
    QString dumpCanvasShot(const QString &shotPath, bool cleanSelection = false);
    // 取证：「Excel 数据绑定」对话框截图。
    QString dumpExcelDialogShot(const QString &xlsxPath, const QString &shotPath);
    // 取证：整个主窗口截图（不需要窗口管理器配合，spectacle 抓不到窗口时用）。
    QString dumpWindowShot(const QString &shotPath);
    // 取证：命令条每个按钮的「图标有没有墨迹、有没有文字、有没有变体菜单」。
    QString dumpUiMetrics();
    // 取证：把命令条那一排单独存成 PNG（和原版截图逐图标比对用）。
    QString dumpCommandBarShot(const QString &shotPath);
    // CLI 用：把当前画布导出成打印命令流（后缀 .tspl 走 TSPL，其余走 ZPL）。
    // 与 GUI「导出打印命令」同一条 canvasTexts() 路径——图片在这里会变成 ZPL ^GFA /
    // TSPL 注释行；份数取 printSettings_（`--copies` 可设）。
    QString exportCommandsTo(const QString &path, QString *error);

private:
    void buildMenus();
    void buildRibbon();
    QWidget *buildCommandBar();
    QWidget *buildObjectPanel();
    QWidget *buildPagePanel();
    QWidget *buildPaperTab();
    QWidget *buildPreviewTab();
    QWidget *buildObjectTab();
    void buildStatusBar();

    // 画布上的文本对象（毫米坐标）：导出 PDF 与 ZPL/TSPL 都用它，保证位置一致。
    QVector<LabelText> canvasTexts() const;
    // 把画布对象拆成导出用的三份：文本、条码、图片。
    // 「导出 PDF」与「系统打印」共用这一份收集，避免打印走另一套坐标。
    void labelParts(QVector<LabelText> *texts, QVector<LabelText> *barcodes,
                    QVector<PdfImage> *images) const;

    void handleRibbonCommand(const QString &id);
    // 命令条「指针 / 线条 / 矩形」三个工具按钮的按下态跟着画布的当前工具走。
    void syncCommandBarTools();
    // 「对象」页签的树按画布当前对象重建（原来是一棵写死的假树）。
    void syncObjectTree();
    // 共享变量（§10.41）：对象树右键「数据源…」弹「数据源」对话框写回
    // varElement/IsSharedVariable/SharedVariableType（仅文本/条码条目给入口）。
    void editDataSource(int index);
    // 把画布当前选中文本框的格式同步到功能区按钮的按下态。
    void syncTextFormatButtons();
    // B1（§10.43）：文本组的字族/字号下拉与上下箭头（原版 PaintToolbarGroupText
    // 的 comboBoxFontFamilies / comboBoxFontSize / tsbIncrease / tsbDiscrease）。
    void buildTextFontControls();
    // 字效（§10.45）：文本组「字效」A▾ 钮挂 8 项菜单（项名原版实证），菜单项
    // 图标用 drawTextWithEffect 画 A 预览；点选应用到选中文本框。
    void buildTextEffectMenu();
    // A7 其余项（§10.46）：文本组「上下标」「字间距」「行间距」▾ 菜单 +
    // 「自动换行」checkable 钮（布点未取证，文档注明）。
    void buildTextA7Menus();
    // 应用字族到选中文本（空串 = 默认字体栈）；失败时状态栏提示先选文本框。
    void applyFontFamily(const QString &family);
    // 应用字号（mm，.sef FontFormat 口径）：框高 = 值×1.5333×行数；
    // 成功后同步下拉显示，框宽挤压时状态栏报实际值。
    void applyFontSizeMm(double mm);
    // ▲▼（tsbIncrease/tsbDiscrease）：在 69 档字号表里前移/后移一档。
    void stepFontSize(int delta);
    // 字号/字族下拉的显示同步：读画布反向换算的 mm 快照到就近档位；
    // 没选文本（或选中的不是文本）时禁用全部四个控件。
    void syncFontSizeDisplay();
    // 「9」「9mm」「9 mm」（后缀忽略大小写）→ mm。原版 TryParseDisplayFontSize
    // 同款：2 字符后缀 + OrdinalIgnoreCase；非数/非正/NaN 不通过。
    static bool parseFontSizeText(QString text, double *mm);
    // 69 档字号表里离 mm 最近的下标（同步显示的快照口径）。
    static int nearestFontSizeIndex(double mm);
    void applyPaperIndex(int index);
    // 方向两枚按钮的按下态：纵向 ⟺ 页==(带宽,标签长)、横向 ⟺ 页==(标签长,带宽)，
    // 都不匹配（如「不浪费版 78×25」这类目录里没有的页）就两枚都不亮。
    // 打开 .sef / 换纸 / 新建后都要同步。
    void syncOrientationButtons();
    void setZoom(int percent);
    void newLabel();
    void exportPdf();
    void exportCommands();
    void printSystem();
    // 打印预览（原型自定挂接：原版菜单项有「打印预览(&P)...」，反编译侧证据
    // 是 WPF PrintDialog；这里用 Qt 的 QPrintPreviewDialog 接 printSystem 同一套
    // 绘制体，预览即所得）。
    void printPreview();
    // 打印/预览共用：按 outputPaper 起一个 QPainter 画到 QPrinter（printSystem
    // 从这里拆出，画的内容与旋转口径完全一致）。
    void paintLabelToPrinter(QPrinter &printer);
    // A 组导入三项（原型自定挂接，原版菜单文案取证原文）。
    void importLocalFile();   // 导入本机文件（图片，复用功能区「图片·来自文件」）
    void importTxtFile();     // 导入TXT（整文件一个文本对象；UTF-8 失败退 GB18030）
    void importExcelFile();   // 导入Excel（整表进表格对象，首行=表头）
    // 导入 Word/PDF（2026-12-09，原版 ImportWord_Click/ImportPDF_Click 同构还原）：
    // 每页一张整版图 → 逐页建子页插图 → 回第一页。Word = .docx 内容导入
    //（口径降级见 importdoc.h）；PDF = Qt6::Pdf 渲染（未链接时状态栏提示）。
    void importWordFile();
    void importPdfFile();
    // 存储模板到打印机 / 编辑脚本 / 多色打印（2026-12-09，三窗还原）：
    // 对话框布点与参数照反编译原文；确定动作的设备下发环节无真机——
    // 脚本/模板按 packageScript 落盘（.zpl 占位）、多色打印只做分色统计。
    void storeTemplateToPrinter();
    void editPrintScript();
    void printChromatic();
    // 「属性」入口（ShowDrawObjectProperty 按类型分发还原）：对选中对象弹
    // 对应对话框（Text=数据源、Barcode/Table/DateTime/Serial/ArrangeText/
    // Cable=各自专属窗，同原版分支表；形状/图片等无窗的提示）。
    void showObjectProperty(int index);
    // 编辑/管理菜单「锁定/解锁」（PaintDocument.Lock/Unlock 还原）。
    void lockSelectedObjects();
    void unlockSelectedObjects();
    // 查找/替换（非模态对话框；Ctrl+F / Ctrl+H）。
    void openFind(bool withReplace);
    // 表格属性（tsbpropery_Click → ShowDrawTableProperty）：无选中提示；取
    // 第一个选中对象，是表格才弹窗（多选时首对象是表格也会弹——同原版口径）。
    void openTableProperty();
    // 「设置(&M)...」（tsmPageSettings_Click → PageSettingsForm，2026-12-05）：
    // 材料选项对话框；确定后写回介质预设（padding/方向/拼接）、页长与「自动」。
    void openPageSettings();
    // 连续纸名单（openPageSettings 用；数值 = 反编译 PaperType 枚举）。
    static bool paperTypeIsContinuousForSettings(int paperType);
    // 视图·工具栏面板显隐（ppTsm* 4 个可切换面板）启动时按 QSettings 应用。
    void applyToolbarPanelSettings();
    void findNext();
    void replaceOne();
    void replaceAll();
    // 最近的文件（QSettings 持久化，最多 8 条；打开/另存为时记录，缺文件提示移除）。
    QStringList recentFiles() const;
    void pushRecentFile(const QString &path);
    void rebuildRecentMenu();
    // 打印设置「确定」：画布 → 8 px/mm 光栅 → supvan-hid（HID 直出）。
    // 失败时返回 false 并写 error；成功返回 true（状态栏由调用方更新）。
    bool printToDevice(const PrintSettings &settings, QString *error);
    // 逐行连续打印：按 printSettings_.excelRangeText 的行号循环「填行 → 光栅 → 送出」。
    bool printExcelRows(const PrintSettings &settings, QString *error);
    // 一份光栅按份数送给 supvan-hid（printToDevice / printExcelRows 共用）。
    // rehome：这次调用做不做耗材复位（MAT_RST）。
    bool printRaster(const QImage &raster, const PrintSettings &settings, int copies,
                     const QString &what, bool rehome, QString *error);
    void openPrintSettings();
    void seedPrintSettings();
    void printNetwork();
    void printCups();
    void showAbout();
    // 帮助菜单族（2026-12-03 实装，原版 handler/对话框 IL 证据见 _help_handlers_il.txt、
    // _help_dlg_il.txt、_netdlg_il.txt；设备命令路径原版即「无设备不动作」，原型无
    // 设备层，取舍见 继续分析状态.md 2026-12-03 小节）。
    void openHelp();          // 使用帮助：联网开在线帮助；离线退本地 help/index.html
    void checkUpdate();       // 检查更新：GetPCVersion 比对版本号
    void firmwareUpgrade();   // 固件升级：原版三路需设备层，原型无设备层 → 提示
    void updateLog();         // 更新日志：联网开飞书文档，否则无动作
    void networkPort();       // 网口：frmNetWorkPrintDialog 复刻，NetWorkIP 持久化
    void deviceSettings();    // 打印机设置：原型无设备层，恒走原版 USB 警告分支
    void lengthCheck();       // 段长校准：LengthCheck 复刻，DefaultDPI 写 QSettings
    void cuttorSet();         // 半切深度调整：CuttorSet2 → CuttorSet 两窗复刻
    bool syncReachable(const QString &url, int timeoutMs); // 原型自定：同步联网探测
    const PaperPreset &currentPaper() const;
    // 输出用的纸面：宽度/长度取「画布页」，其余字段（切缝、纸型）仍按当前耗材。
    // 画布页才是用户眼前这张标签的实际尺寸；下拉框里的预设可能完全不是它
    // （不浪费版 78×25 在 papers.json 里根本没有对应预设）。
    PaperPreset outputPaper() const;
    // 走纸轴是不是画布页的「宽」（T51021/02F 这种带宽 < 标签长的介质）。
    // 是的话打印光栅要转 90° 再送 supvan-hid。判断依据与理由见 .cpp 里的注释。
    bool feedAlongPageWidth() const;
    void status(const QString &text, int timeoutMs = 0);

    // 多页内部（2026-12-04）：resetPages 由 openWithPaper 调（新建/换纸 = 新工程，
    // 回到单页「布局页1」）；.sef 导入只替换当前页内容、页签不动（口径注明）。
    void resetPages();
    void storeCurrentPage();          // 画布 items 写回当前页快照
    void rebuildPageTabs();           // 按 pages_ 重建页签条（blockSignals + 选中当前）
    void switchToPage(int index);     // 存当前 → setItems → clearHistory
    void afterPagesRemoved();         // 删除收尾：删空自动新建 / 选中夹取 / 重挂画布
    void copySelectionToPages(bool followOnly);
    void applyCurrentPageToPages(bool followOnly);
    bool confirmPageDelete();
    // 页签右键菜单（pagesMenu，IL 0x0600012c + PaintDocument.resources 实证）：
    // 可见项 = 添加新页(&A) / 分隔线 / 删除页(&D) / 删除后续页(&F)；
    // 复制到新页/从文件导入页/重命名/页顺序 资源 Visible=False 不渲染。
    // 删除两项 Enabled = Pages.Count > 1；菜单向上弹出（Offset(0, -Height)）。
    QMenu *buildPagesMenu();
    void showPagesMenu(const QPoint &pos); // 右键先选中页签，再向上弹菜单
public:
    // 自检用：确认框等模态框在无头环境下自动按「确定」。
    void setSelfTestMode(bool on) { selfTestMode_ = on; }
    // 自检用：页签条（点它切页 = 走真实的 currentChanged 路径；无头也能用）。
    QTabBar *subPageTabBar() const { return pageTabBar_; }
    // 自检用：构建页签右键菜单（不弹出；调用方负责 delete）。
    QMenu *buildPagesMenuForTest() { return buildPagesMenu(); }
    // 自检用：排列文本（2026-12-04）无头核对字形几何与四出口。
    LabelCanvas *canvasForTest() const { return canvas_; }
    PaperPreset outputPaperForTest() const { return outputPaper(); }
    // 自检用：设置对话框（2026-12-05）改完的预设副本；无头跑不出弹窗，
    // 由 main.cpp 直接构造 PageSettingsDialog 验证，这里只暴露目录写入入口。
    const QVector<PaperPreset> &presetsForTest() const { return presets_; }
    void insertArrangeTextForTest()
    {
        if (!canvas_)
            return;
        const QRectF area = canvas_->printableRectMm();
        canvas_->addArrangeText(area, ArrangeTextValue{});
        syncTextFormatButtons();
    }
    // 自检/截图用：线缆标签（2026-12-06）无头直插（不走对话框）。
    void insertCableForTest(const CableValue &value)
    {
        if (!canvas_)
            return;
        const QRectF area = canvas_->printableRectMm();
        const double h = qMin(12.0, area.height());
        const double w = value.style == 0 ? qMin(30.0, area.width())
                                          : qMin(50.0, area.width());
        canvas_->addCable(QRectF(area.left() + (area.width() - w) / 2.0,
                                 area.top() + (area.height() - h) / 2.0, w, h),
                          value);
        syncTextFormatButtons();
    }
private:

    QVector<PaperPreset> presets_;
    // 符号库：首次用到时才读 symbols.json，之后缓存住。
    QVector<SymbolPath> symbols_;
    bool symbolsLoaded_ = false;
    QString symbolsPath_;
    QVector<FrameMotif> frames_;
    bool framesLoaded_ = false;
    QString framesPath_;
    // 标识库：符号库按 c 字段分出的 16 类（§10.40），首次用到时算一次并缓存。
    QVector<MarkCategory> markCatalog_;
    bool markCatalogLoaded_ = false;
    QString papersPath_;
    int paperIndex_ = 0;
    PaperPreset fallback_;
    // 当前画布的页尺寸（mm）。画布 = 输出 = 一律用这一份，避免「画布 78×25、
    // 打印出来却是下拉框里那个 40 mm 预设」这种错位。
    double pageWidthMm_ = 0.0;
    double pageHeightMm_ = 0.0;

    LabelCanvas *canvas_ = nullptr;
    // 多页模型（2026-12-04）：页快照 + 当前页下标 + 页名计数器 + 页签条。
    // 页签条布点为原型自定（原版 tabSubPages 无布局参数，钉在画布下方）。
    QVector<PageSnapshot> pages_;
    int openedPageIndex_ = 0;
    int pageOrderCounter_ = 1;
    QTabBar *pageTabBar_ = nullptr;
    // 自检模式（无头）：删除页确认框直接按「确定」，不弹模态框。
    bool selfTestMode_ = false;
    Ribbon *ribbon_ = nullptr;
    QComboBox *paperCombo_ = nullptr;
    QComboBox *zoomCombo_ = nullptr;
    QSlider *zoomSlider_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QLabel *sizeLabel_ = nullptr;
    QTreeWidget *objectTree_ = nullptr;
    // 命令条上的三个工具按钮（指针 / 线条 / 矩形），用于同步按下态。
    QToolButton *cbPointer_ = nullptr;
    QToolButton *cbLine_ = nullptr;
    QToolButton *cbRect_ = nullptr;
    // 文本组（功能区）的字族/字号下拉与上下箭头（B1，§10.43）。
    QComboBox *fontFamilyCombo_ = nullptr;   // 原版 comboBoxFontFamilies
    QComboBox *fontSizeCombo_ = nullptr;     // 原版 comboBoxFontSize（可输入）
    QToolButton *fontIncrease_ = nullptr;    // 原版 tsbIncrease（增大一档）
    QToolButton *fontDecrease_ = nullptr;    // 原版 tsbDiscrease（缩小一档）
    QMenu *textEffectMenu_ = nullptr;        // 字效 8 项菜单（§10.45）
    QMenu *textScriptMenu_ = nullptr;        // 上下标 3 项菜单（§10.46）
    QMenu *textSpacingMenu_ = nullptr;       // 字间距预设档菜单（§10.46）
    QMenu *textLineSpacingMenu_ = nullptr;   // 行间距倍率预设档菜单（§10.46）

    //「打印设置」窗口的上一份选择；首次打开时按当前耗材初始化纸张类型。
    PrintSettings printSettings_;
    bool printSettingsReady_ = false;

    // 最近一次导入的表（Excel 连续打印用）。空表 = 还没导入过。
    ExcelTable excelTable_;
    QString excelPath_;
    // 耗材复位策略，-1 = 自动（看介质有没有尾巴），见 setRehomeMode 的注释。
    int rehomeMode_ = -1;
    // 耗材类型声明（SET_MAT），0 = 不发，-1 = 按介质 PaperType 自动，见 setSetMatCode。
    int setMatCode_ = 0;
    // .sef 保存状态（§10.35）：当前工程路径（空 = 未存过）与导入时的根 JSON
    // （空 = 本机新建，保存时按页尺寸挑内置骨架）。
    QString currentSefPath_;
    QJsonObject sefRootJson_;
    // 查找/替换的非模态对话框（懒建；字段与查找游标随窗口生命周期）。
    QDialog *findDialog_ = nullptr;
    QLineEdit *findEdit_ = nullptr;
    QLineEdit *replaceEdit_ = nullptr;
    LabelCanvas::FindHit findCursor_;
    QMenu *recentMenu_ = nullptr;
    // Excel 连打/多份打印的取消请求：进度对话框按了「取消」就置位，
    // 打印循环在每张开头检查，打完当前张后停（不打断正在出纸的那张）。
    bool printCancelRequested_ = false;
};
