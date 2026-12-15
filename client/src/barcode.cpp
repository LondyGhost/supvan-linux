#include "barcode.h"

#include <QStringList>
#include <QVector>

#ifdef SUPVAN_HAVE_ZINT
#include <zint.h>

namespace {

// ZXing 的 BarcodeFormat（.sef 对象里存的值）→ Zint 的 symbology。
// 依据：原版根本不是 ZXing 编码，而是 libzint —— 反编译
// Supvan.LibCore.Utils/ZintBarcodeGenerator.cs 把 BarcodeFormatEx（= Zint 枚举）
// 直接塞进 zint_symbol.symbology，再由 ZBarcode_Encode 出图。所以这里按同一套
// Zint 枚举映射，模块图案（含 Code 39 的 2:1 宽窄比、Code 128 的自动子集）与原版同源。
int zintSymbologyFor(int zxingFormat)
{
    switch (zxingFormat) {
    case 4: return 8;      // CODE39  → BARCODE_CODE39
    case 8: return 25;     // CODE93  → BARCODE_CODE93
    case 16: return 20;    // CODE128 → BARCODE_CODE128（自动选 A/B/C）
    case 2: return 18;     // Codabar → BARCODE_CODABAR
    case 256: return 3;    // ITF     → BARCODE_C25INTER（交错 2/5）
    case 16384: return 34; // UPC-A   → BARCODE_UPCA
    case 32768: return 37; // UPC-E   → BARCODE_UPCE
    case 64: return 10;    // EAN-8   → BARCODE_EAN8
    case 128: return 13;   // EAN-13  → BARCODE_EAN13
    default: return 0;     // 2D（QR/Data Matrix/Aztec/PDF417）按用户决定不做
    }
}

// 用 libzint 编一张线性码，再把位图按「1 像素 = 1 模块」读回模块串。
//   scale = 0.5   → zint 出图正好 1 px/module（scale=1 是 2 px/module）；
//   output_options 保持默认 → EAN-8/EAN-13/UPC-A/UPC-E 带标准静区
//                   （EAN-8 7+7、UPC-E 8+8、EAN-13/UPC-A 9+9 个模块），
//                   与原版一致：原版把整张 zint 位图（含静区）拉伸到框宽，
//                   所以条码在框内左右留白、条本身窄一圈；
//   show_hrt = 0  → 人眼可读行由画布单独画，不要 zint 烘进位图。
QString zintModules(const QString &data, int zxingFormat, bool *ok)
{
    const int symbology = zintSymbologyFor(zxingFormat);
    if (symbology == 0)
        return QString();
    struct zint_symbol *symbol = ZBarcode_Create();
    if (!symbol)
        return QString();
    symbol->symbology = symbology;
    symbol->scale = 0.5f;
    symbol->show_hrt = 0;
    symbol->input_mode = 0;                // DATA_MODE：按 UTF-8/Latin-1 数据编码
    const QByteArray bytes = data.toUtf8();
    int rc = ZBarcode_Encode(symbol, reinterpret_cast<const unsigned char *>(bytes.constData()),
                             bytes.size());
    if (rc == 0)
        rc = ZBarcode_Buffer(symbol, 0);
    QString modules;
    if (rc == 0 && symbol->bitmap && symbol->bitmap_width > 0 && symbol->width > 0) {
        // px/module 由位图宽 ÷ 模块数得出（scale=0.5 时是 1，留一点容错）。
        const int ppm = qMax(1, symbol->bitmap_width / symbol->width);
        // 位图比 width 宽的那部分是静区（EAN/UPC 才有），一并算进模块串：
        // 画布按「框宽 ÷ 模块数」铺，静区就自然变成框内左右留白。
        const int total = qMax(symbol->width, symbol->bitmap_width / ppm);
        modules.reserve(total);
        for (int i = 0; i < total; ++i) {
            const int x = qMin(symbol->bitmap_width - 1, i * ppm + ppm / 2);
            const unsigned char *p = symbol->bitmap + size_t(x) * 3; // 3 字节/像素
            const bool black = int(p[0]) + int(p[1]) + int(p[2]) < 384;
            modules += black ? QLatin1Char('1') : QLatin1Char('0');
        }
    }
    ZBarcode_Delete(symbol);
    if (modules.isEmpty())
        return QString();
    if (ok)
        *ok = true;
    return modules;
}

} // namespace
#endif

namespace {

// 标准 Code 128 码表：107 个符号，每个 11 个模块（STOP 为 13 个模块）。
const char *const kBars[107] = {
    "11011001100", "11001101100", "11001100110", "10010011000", "10010001100",
    "10001001100", "10011001000", "10011000100", "10001100100", "11001001000",
    "11001000100", "11000100100", "10110011100", "10011011100", "10011001110",
    "10111001100", "10011101100", "10011100110", "11001110010", "11001011100",
    "11001001110", "11011100100", "11001110100", "11101101110", "11101001100",
    "11100101100", "11100100110", "11101100100", "11100110100", "11100110010",
    "11011011000", "11011000110", "11000110110", "10100011000", "10001011000",
    "10001000110", "10110001000", "10001101000", "10001100010", "11010001000",
    "11000101000", "11000100010", "10110111000", "10110001110", "10001101110",
    "10111011000", "10111000110", "10001110110", "11101110110", "11010001110",
    "11000101110", "11011101000", "11011100010", "11011101110", "11101011000",
    "11101000110", "11100010110", "11101101000", "11101100010", "11100011010",
    "11101111010", "11001000010", "11110001010", "10100110000", "10100001100",
    "10010110000", "10010000110", "10000101100", "10000100110", "10110010000",
    "10110000100", "10011010000", "10011000010", "10000110100", "10000110010",
    "11000010010", "11001010000", "11110111010", "11000010100", "10001111010",
    "10100111100", "10010111100", "10010011110", "10111100100", "10011110100",
    "10011110010", "11110100100", "11110010100", "11110010010", "11011011110",
    "11011110110", "11110110110", "10101111000", "10100011110", "10001011110",
    "10111101000", "10111100010", "11110101000", "11110100010", "10111011110",
    "10111101110", "11101011110", "11110101110", "11010000100", "11010010000",
    "11010011100", "1100011101011",
};

constexpr int kStartB = 104;
constexpr int kStop = 106;

// 标准 Code 39 码表（ANSI/AIM BC1 / Wikipedia「Code 39」Specification 一致）：
// 每字符 9 个元素，条空交替（下标偶数=条、奇数=空），n=1 模块、w=3 模块，
// 9 元素恰有 3 个 w → 每字符恒 15 模块。'*' 只作起止符（码型也在表里）。
struct Code39Pattern {
    QChar ch;
    const char *pattern; // 9 个字符，'n'/'w'
};
const Code39Pattern kCode39[] = {
    {'0', "nnnwwnwnn"}, {'1', "wnnwnnnnw"}, {'2', "nnwwnnnnw"}, {'3', "wnwwnnnnn"},
    {'4', "nnnwwnnnw"}, {'5', "wnnwwnnnn"}, {'6', "nnwwwnnnn"}, {'7', "nnnwnnwnw"},
    {'8', "wnnwnnwnn"}, {'9', "nnwwnnwnn"}, {'A', "wnnnnwnnw"}, {'B', "nnwnnwnnw"},
    {'C', "wnwnnwnnn"}, {'D', "nnnnwwnnw"}, {'E', "wnnnwwnnn"}, {'F', "nnwnwwnnn"},
    {'G', "nnnnnwwnw"}, {'H', "wnnnnwwnn"}, {'I', "nnwnnwwnn"}, {'J', "nnnnwwwnn"},
    {'K', "wnnnnnnww"}, {'L', "nnwnnnnww"}, {'M', "wnwnnnnwn"}, {'N', "nnnnwnnww"},
    {'O', "wnnnwnnwn"}, {'P', "nnwnwnnwn"}, {'Q', "nnnnnnwww"}, {'R', "wnnnnnwwn"},
    {'S', "nnwnnnwwn"}, {'T', "nnnnwnwwn"}, {'U', "wwnnnnnnw"}, {'V', "nwwnnnnnw"},
    {'W', "wwwnnnnnn"}, {'X', "nwnnwnnnw"}, {'Y', "wwnnwnnnn"}, {'Z', "nwwnwnnnn"},
    {'-', "nwnnnnwnw"}, {'.', "wwnnnnwnn"}, {' ', "nwwnnnwnn"}, {'$', "nwnwnwnnn"},
    {'/', "nwnwnnnwn"}, {'+', "nwnnnwnwn"}, {'%', "nnnwnwnwn"}, {'*', "nwnnwnwnn"},
};

QString code39PatternModules(const char *pattern)
{
    QString modules;
    modules.reserve(15);
    for (int i = 0; i < 9; ++i) {
        const QChar module = (i % 2 == 0) ? QLatin1Char('1') : QLatin1Char('0'); // 起条，条空交替
        const int width = pattern[i] == 'w' ? 3 : 1;
        modules += QString(width, module);
    }
    return modules;
}

// 查字符的 n/w 码型（起止符 '*' 也从表里查）；没有返回 nullptr。
const char *code39FindPattern(QChar ch)
{
    for (const Code39Pattern &p : kCode39) {
        if (p.ch == ch)
            return p.pattern;
    }
    return nullptr;
}

} // namespace

QString code39Modules(const QString &data, bool *ok)
{
    if (ok)
        *ok = false;
    if (data.isEmpty())
        return QString();

    // 起止符 '*' 的码型必须从表里查（自检抓出的越界读：把字符 '*' 当码型传给
    // code39PatternModules，它会越过 1 字节字面量继续读内存，得出 9 模块的全窄
    // 「星」"101010101"，整条比标准短 12 模块，起止符形状也是错的）。
    const char *starPattern = code39FindPattern(QLatin1Char('*'));
    if (!starPattern)
        return QString();
    const QString star = code39PatternModules(starPattern);

    // 编码区：起止符夹正文，字符间补 1 个窄空隙（标准交错间隔）。
    QString modules;
    modules.reserve(data.size() * 16 + 31);
    modules += star;
    for (int i = 0; i < data.size(); ++i) {
        const char *pattern = code39FindPattern(data.at(i).toUpper());
        if (!pattern)
            return QString(); // 超出 CODE39 字符集
        modules += QLatin1Char('0'); // 字符间窄空隙
        modules += code39PatternModules(pattern);
    }
    modules += QLatin1Char('0');
    modules += star;

    if (ok)
        *ok = true;
    return modules;
}

const QVector<BarcodeTypeInfo> &barcodeTypeCatalog()
{
    // 与原版编辑器一致的一维码/二维码类型表：13 项，顺序、显示名和枚举值
    // 按互操作结果对齐。2026-11-18 订正：补第 2 项 CODE93(8) 与第 12 项
    // AztecCode(4096)；此前错记的 CODE-11(2097152)、UPC-2-digit(65536) 删除；
    // "QR Code" 原词是 "QR CODE"。
    static const QVector<BarcodeTypeInfo> catalog = {
        { 4,     "CODE39" },
        { 8,     "CODE93" },
        { 16,    "CODE128" },
        { 2,     "Codabar" },
        { 256,   "ITF" },
        { 16384, "UPC-A" },
        { 32768, "UPC-E" },
        { 64,    "EAN-8" },
        { 128,   "EAN-13" },
        { 2048,  "QR CODE" },
        { 32,    "Data Matrix" },
        { 4096,  "AztecCode" },
        { 1024,  "PDF417" },
    };
    return catalog;
}

QString barcodeModules(const QString &data, int zxingFormat, bool *ok)
{
    if (ok)
        *ok = false;
    QString why;
    if (!barcodeDataValid(data, zxingFormat, &why))
        return QString();
    // 这些码制的字符集与大小写无关（Code 39/93、Codabar 都是大写字母集），
    // 统一转大写再编，避免「abc」被 zint 当成扩展码。
    const QString normalized =
        (zxingFormat == 4 || zxingFormat == 8 || zxingFormat == 2) ? data.toUpper() : data;
#ifdef SUPVAN_HAVE_ZINT
    {
        const QString modules = zintModules(normalized, zxingFormat, ok);
        if (!modules.isEmpty())
            return modules;
    }
#endif
    // 没有 libzint 时退回内置实现（只有 CODE39/CODE128 两条），保证仍能出墨。
    if (zxingFormat == 16)
        return code128bModules(data, ok);
    if (zxingFormat == 4)
        return code39Modules(normalized, ok);
    return QString();
}

bool barcodeTypeSupported(int zxingFormat)
{
#ifdef SUPVAN_HAVE_ZINT
    return zintSymbologyFor(zxingFormat) != 0;
#else
    return zxingFormat == 16 || zxingFormat == 4;
#endif
}

bool barcodeDataValid(const QString &data, int zxingFormat, QString *why)
{
    const auto fail = [why](const QString &message) {
        if (why)
            *why = message;
        return false;
    };
    if (data.isEmpty())
        return fail(QStringLiteral("内容为空。"));
    const QString up = data.toUpper();
    // zint 对位数很宽容（EAN-13 只给 5 位也会「编」出个东西），所以在进 zint
    // 之前先按标准卡一道；原版对话框的「检查位数」也是这个口径。
    const auto allDigits = [](const QString &s) {
        for (const QChar ch : s)
            if (ch < QLatin1Char('0') || ch > QLatin1Char('9'))
                return false;
        return true;
    };
    switch (zxingFormat) {
    case 4: // CODE39
    case 8: { // CODE93
        static const QString allowed =
            QStringLiteral("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-. $/+%");
        for (const QChar ch : up)
            if (!allowed.contains(ch))
                return fail(zxingFormat == 4
                                ? QStringLiteral("CODE39 只能编码 A–Z、0–9、空格与"
                                                 "- . $ / + %（小写会自动转大写）。")
                                : QStringLiteral("CODE93 只能编码 A–Z、0–9、空格与"
                                                 "- . $ / + %（小写会自动转大写）。"));
        return true;
    }
    case 16: // CODE128：ASCII 32..126（与原版一样按字节编码，中文不进这码制）
        for (const QChar ch : data)
            if (ch.unicode() < 32 || ch.unicode() > 126)
                return fail(QStringLiteral("Code 128 只能编码 ASCII 32–126"
                                           "（中文条形码用别的码制，原版做法未取证）。"));
        return true;
    case 2: { // Codabar：A/B/C/D 起止，中间是数字与 - $ : / . +
        static const QString body = QStringLiteral("0123456789-$:/.+");
        if (up.size() < 3 || !QStringLiteral("ABCD").contains(up.front())
            || !QStringLiteral("ABCD").contains(up.back()))
            return fail(QStringLiteral("Codabar 必须以 A/B/C/D 起止，例如 A1234B。"));
        for (int i = 1; i < up.size() - 1; ++i)
            if (!body.contains(up.at(i)))
                return fail(QStringLiteral("Codabar 正文只能是数字与 - $ : / . +。"));
        return true;
    }
    case 256: // ITF：偶数位数字
        if (!allDigits(up))
            return fail(QStringLiteral("ITF 只能编码数字。"));
        if (up.size() < 2 || up.size() % 2 != 0)
            return fail(QStringLiteral("ITF 需要偶数位数字，当前 %1 位。").arg(up.size()));
        return true;
    case 16384: // UPC-A
        if (!allDigits(up) || (up.size() != 11 && up.size() != 12))
            return fail(QStringLiteral("UPC-A 需要 11 或 12 位数字，当前 %1 位。")
                            .arg(up.size()));
        return true;
    case 32768: // UPC-E
        if (!allDigits(up) || up.size() < 6 || up.size() > 8)
            return fail(QStringLiteral("UPC-E 需要 6–8 位数字，当前 %1 位。").arg(up.size()));
        return true;
    case 64: // EAN-8
        if (!allDigits(up) || (up.size() != 7 && up.size() != 8))
            return fail(QStringLiteral("EAN-8 需要 7 或 8 位数字，当前 %1 位。").arg(up.size()));
        return true;
    case 128: // EAN-13
        if (!allDigits(up) || (up.size() != 12 && up.size() != 13))
            return fail(QStringLiteral("EAN-13 需要 12 或 13 位数字，当前 %1 位。")
                            .arg(up.size()));
        return true;
    default:
        return fail(QStringLiteral("该码制未实现（QR / Data Matrix / PDF417 等 2D 码按"
                                   "已定口径不做）。"));
    }
}

QString code128bModules(const QString &data, bool *ok)
{
    if (ok)
        *ok = false;
    if (data.isEmpty())
        return QString();

    QVector<int> codes;
    codes.reserve(data.size() + 3);
    codes.append(kStartB);

    for (const QChar ch : data) {
        const ushort u = ch.unicode();
        if (u < 32 || u > 126)
            return QString(); // Code 128B 只覆盖 ASCII 32..126
        codes.append(u - 32);
    }

    // 校验位：起始符 + Σ(数据码 × 位置)，位置从 1 开始，对 103 取模。
    int sum = kStartB;
    for (int i = 1; i < codes.size(); ++i)
        sum += codes.at(i) * i;
    codes.append(sum % 103);
    codes.append(kStop);

    QString modules;
    modules.reserve(codes.size() * 11);
    for (const int code : codes)
        modules += QLatin1String(kBars[code]);

    if (ok)
        *ok = true;
    return modules;
}
