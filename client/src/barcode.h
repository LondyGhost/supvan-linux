#pragma once

#include <QString>
#include <QVector>

// Code 128B 编码：把 ASCII 32..126 的字符串编成模块串，'1' = 黑条、'0' = 空白。
// 码表是标准 Code 128 的 107 个符号（JsBarcode 的 src/barcodes/CODE128/constants.js
// BARS 表，与 ISO/IEC 15417 一致），不是按截图猜的近似图案。
// 含非 ASCII 字符时返回空串（Code 128B 编不了中文；原版对中文条码如何取样未验证）。
QString code128bModules(const QString &data, bool *ok = nullptr);

// Code 39 编码（§10.36）：标准 43 字符表，每字符 9 个元素（条空交替、起条），
// 宽窄比 1:3，字符间 1 个窄空隙，首尾各一个 '*'（起止符，人眼可读行不显示它）。
// 合法字符：A–Z、0–9、空格、- . $ / + %（小写自动转大写），其余编不了。
QString code39Modules(const QString &data, bool *ok = nullptr);

// 原版条码对象用的是 libzint 渲染（反编译 Supvan.LibCore.Utils/ZintBarcodeGenerator.cs：
// P/Invoke ZBarcode_Encode，symbology 直接取 BarcodeFormatEx = Zint 枚举）。.sef 对象
// 里的 BarcodeFormat 是 ZXing 的枚举值，所以下表两列都要留：zxing 是 .sef 里存的值，
// name 是原版对话框显示名。目录权威来源 = BarcodeFormatVO.GetList()（13 项，§10.36）。
struct BarcodeTypeInfo {
    int zxing;
    const char *name;   // 对话框列表里显示的名字（按截图）
};
const QVector<BarcodeTypeInfo> &barcodeTypeCatalog();

// 按码制生成模块串（'1'/'0'，与 code128bModules 同一种表示）。
// 编码器与原版同源：原版 ZintBarcodeGenerator.cs 直接用 libzint，本工程在装了
// libzint 时（CMake 找到 zint.h/-lzint）同样调 libzint，所以 CODE39 的 2:1 宽窄比、
// CODE128 的 A/B/C 自动子集、EAN/UPC 的校验位都与原版一致。没有 libzint 时退回
// 内置 CODE39/CODE128 两条（3:1 宽窄比、只 B 子集）。
// 支持：CODE39/CODE93/CODE128/Codabar/ITF/UPC-A/UPC-E/EAN-8/EAN-13；
// 2D（QR/Data Matrix/Aztec/PDF417）按用户决定不做，ok=false。
QString barcodeModules(const QString &data, int zxingFormat, bool *ok = nullptr);

// 输入是否满足该码制的字符集与位数（原版「检查位数」口径）。why 是给用户看的一句话。
// 这一道在进 zint 之前卡：zint 对位数很宽容，EAN-13 只给 5 位也会硬编出东西。
bool barcodeDataValid(const QString &data, int zxingFormat, QString *why = nullptr);

// 该码制是否已经实现渲染（对话框预览、ZPL/TSPL/光栅是否出墨都看它）。
bool barcodeTypeSupported(int zxingFormat);
