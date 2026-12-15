#pragma once

#include "labelcanvas.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

// SupvanEditor 工程文件 `.sef` 的导入。
//
// 格式：UTF-8（带 BOM）JSON
//   { "Pages":[ { "PageLength":210, "PageWidth":0, "Items":[
//        { "ClassName":"Supvan.LibCore.DrawObjects.DrawText",
//          "Json":"{\"$type\":\"...\",\"Text\":\"...\",\"bounds\":{...},\"FontFormat\":{...}}" } ] } ],
//     "OpenedPageIndex":0, "DPI":11.8, "PrinterSerie":..., "PageModel":{...} }
// 关键点：**bounds 是像素，顶层 `DPI` 就是「每毫米多少像素」**（11.8 ≈ 300 dpi、8.0 = 我们画布的
// 8 px/mm），所以 mm = px / DPI。对象按 `{ClassName, Json}` 存，Json 是 Newtonsoft 的类型化序列化。
//
// 原版安装目录 `templates/**` 里有 1248 个现成模板，正好当导入的回归样本。
struct SefImport {
    bool ok = false;
    QString error;
    QString pageName;        // 原版的页面名（「布局页1」等）
    double widthMm = 0.0;    // 页面尺寸（mm）；PageWidth 为 0 时调用方用自己的介质宽度
    double heightMm = 0.0;
    double pxPerMm = 8.0;    // 文件里的 DPI 字段（= px/mm）
    QVector<CanvasItem> items;
    int imported = 0;        // 成功导入的对象数
    QStringList skipped;     // 跳过的对象（类型 × 个数，去重后）
    QJsonObject root;        // 根 JSON 原文（保存时整份照抄，§10.35 规则②）
};

// 读一个 .sef。失败时 ok=false 并写 error。
SefImport importSef(const QString &path);

// ── 保存（§10.35）：.sef 往返的另一半 ─────────────────────────────────
// 页面像素空间 = 「标签长横跨 X × 带宽竖向 Y」，保存是恒等映射：
// sef_px_X = 画布毫米 x × 8、sef_px_Y = 画布毫米 y × 8（DPI=8），不做转置；
// 画布 (W,H) 必须等于骨架空间（38×25 / 50×30），对不上时由调用方先提示切方向。
struct SefSaveResult {
    bool ok = false;
    QString error;
    QStringList warnings;    // 跳过的对象（符号等），不影响保存成功
};

// 写一个 .sef（UTF-8 BOM + 单行紧凑 JSON，原版 SupvanEditor 可打开）。
// rootTemplate：骨架根 JSON —— 导入过的工程传 importSef 带回的 root（整份保真），
// 新建的传 pickSefSkeleton 按页尺寸选出的内置骨架。带 rawJson 的对象整份拷贝
// 再改数值；不带的原样嵌入 SefEmbed 模板（§10.31 规则③）。
SefSaveResult saveSef(const QString &path, const QJsonObject &rootTemplate,
                      const QVector<CanvasItem> &items, double pageWidthMm, double pageHeightMm);

// 按画布尺寸选内置骨架：38×25 → Cup cake（02F）、50×30 → MP-2，容差 0.25 mm。
struct SefSkeletonPick {
    bool ok = false;
    bool transposed = false; // 宽高对调能对上：应提示先按「纸张横向/纵向」切换
    QJsonObject root;
    QString name;            // 「Cup cake」/「MP-2」
    QString error;
};
SefSkeletonPick pickSefSkeleton(double pageWidthMm, double pageHeightMm);

// 自检：合成多类对象 → 保存 → 导入 → 逐项比对；再把 Cup cake 骨架原样走一遍
// 「导入 → 保存 → 导入」。outPath 是第一个 .sef 的落点（其余同名加后缀）。
bool sefSaveSelfTest(const QString &outPath, QString *error);
