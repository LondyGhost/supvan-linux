#include "commandlang.h"

#include "barcode.h"
#include "texteffects.h"

#include <QStringList>
#include <QTextStream>
#include <QtMath>

namespace {

// 画布上「字高 = 框高 × 0.7」，逐行槽高 = 字高 ÷ 0.7。
// LabelText::lineHeightMm 有值（从画布来的）就用它；命令行直出时按这个比例反推。
constexpr double kFontToSlot = 1.0 / 0.7;

int mmToDots(double mm, int dpi) {
    return qRound(mm / 25.4 * dpi);
}

QString escapeZplField(QString s) {
    // ZPL 中 ^ ~ \ 为控制字符，用下划线转义形式规避注入。
    s.replace(QLatin1Char('^'), QStringLiteral("^_"));
    s.replace(QLatin1Char('~'), QStringLiteral("~_"));
    s.replace(QLatin1Char('\\'), QStringLiteral("\\_"));
    return s;
}

QString escapeTsplField(QString s) {
    s.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return s;
}

// 条码 1 个模块有多少点：画布上 1 个模块 = 框宽 / 模块数（T51021 是 101 个模块），
// 打印命令必须按同一个宽度算，否则同一个对象在纸上会窄一圈。
// ZPL 的 ^BY 只收 1–10 的整数点宽，超出范围夹住；残差写进文档，不假装精确。
int barcodeModuleDots(const LabelText &item, int dpi) {
    bool ok = false;
    const QString modules = barcodeModules(item.text, item.barcodeFormat, &ok);
    if (!ok || modules.isEmpty() || item.modulesMm <= 0.0)
        return 2; // 拿不到模块串时退回 ZPL 默认值
    const double mmPerModule = item.modulesMm / modules.size();
    return qBound(1, qRound(mmPerModule / 25.4 * dpi), 10);
}

// A4 图片 → ZPL ^GFA：把图片缩到框的打印点阵尺寸，灰度阈值 128（<128 黑）、
// MSB-first、大写 hex。^GFA 参数 = 总字节,总字节,每行字节,数据。
// 返回 false = 图为空或框为 0（调用方跳过，不出墨）。
bool zplGraphicField(QTextStream &ts, const LabelText &item, int dpi, int x, int y) {
    if (item.image.isNull() || item.widthMm <= 0.0 || item.heightMm <= 0.0)
        return false;
    const int wDots = qMax(1, mmToDots(item.widthMm, dpi));
    const int hDots = qMax(1, mmToDots(item.heightMm, dpi));
    const QImage scaled = item.image.convertToFormat(QImage::Format_Grayscale8)
                              .scaled(wDots, hDots, Qt::IgnoreAspectRatio,
                                      Qt::SmoothTransformation);
    if (scaled.isNull())
        return false;
    const int rowBytes = (wDots + 7) / 8;
    const qint64 total = qint64(rowBytes) * scaled.height();
    QString hex;
    hex.reserve(int(total) * 2);
    for (int row = 0; row < scaled.height(); ++row) {
        const uchar *line = scaled.constScanLine(row);
        for (int b = 0; b < rowBytes; ++b) {
            quint8 byte = 0;
            for (int bit = 0; bit < 8; ++bit) {
                const int px = b * 8 + bit;
                if (px < wDots && line[px] < 128)
                    byte |= quint8(0x80 >> bit);
            }
            hex += QString::number(byte, 16).rightJustified(2, QLatin1Char('0')).toUpper();
        }
    }
    ts << "^FO" << x << "," << y << "\n";
    ts << "^GFA," << total << "," << total << "," << rowBytes << "," << hex << "\n";
    return true;
}

} // namespace

// 逐行/逐列表格的行/列边界（声明见 commandlang.h）：fracs 空 = 均分，
// 否则按和归一后累计——四出口（画布/PDF/ZPL/TSPL）共用，逐格对齐。
QVector<double> tableAxisBoundsMm(const QVector<double> &fracs, int n,
                                  double originMm, double totalMm)
{
    QVector<double> bounds;
    bounds.reserve(n + 1);
    bounds.push_back(originMm);
    double sum = 0.0;
    for (double f : fracs)
        sum += f;
    double acc = 0.0;
    for (int i = 0; i < n; ++i) {
        acc += fracs.isEmpty() ? 1.0 / n : fracs.at(i) / (sum > 0.0 ? sum : 1.0);
        bounds.push_back(originMm + totalMm * acc);
    }
    return bounds;
}

// 形状 5 种的中文名（ZPL/TSPL 注释行用）。
static QString shapeNameZh(LabelKind kind)
{
    switch (kind) {
    case LabelKind::RoundRect: return QStringLiteral("圆角矩形");
    case LabelKind::Ellipse: return QStringLiteral("椭圆");
    case LabelKind::FillPie: return QStringLiteral("圆形");
    case LabelKind::Triangle: return QStringLiteral("三角形");
    case LabelKind::Arrow: return QStringLiteral("直角箭头");
    case LabelKind::ArrangeText: return QStringLiteral("排列文本");
    default: break;
    }
    return QString();
}

QString buildZpl(const PaperPreset &paper, const QVector<LabelText> &items, int dpi, int copies) {
    QString out;
    QTextStream ts(&out);
    ts << "^XA\n";
    ts << "^CI28\n"; // UTF-8 输入
    ts << "^PW" << mmToDots(paper.tapeWidthMm, dpi) << "\n";
    ts << "^LL" << mmToDots(paper.tapeLengthMm, dpi) << "\n";
    ts << "^LH0,0\n";
    for (const LabelText &item : items) {
        const int x = mmToDots(item.xMm, dpi);
        // 装饰框：ZPL/TSPL 没有矢量路径，如实写一行注释。
        if (item.kind == LabelKind::Frame) {
            ts << "^FX装饰框「" << escapeZplField(item.frame.name)
               << "」不进 ZPL 命令流（矢量花边只有画布/PDF/直出光栅支持）\n";
            continue;
        }
        // 符号：ZPL/TSPL 没有矢量路径，如实写一行注释（画布、PDF、直出光栅都正常）。
        if (item.kind == LabelKind::Symbol) {
            ts << "^FX符号「" << escapeZplField(item.symbol.name)
               << "」不进 ZPL 命令流（矢量路径只有画布/PDF/直出光栅支持）\n";
            continue;
        }
        // 形状 5 种（2026-12-04）：ZPL 没有这些矢量对象，如实写一行注释
        //（同 Frame/Symbol 先例；画布、PDF、直出光栅都正常）。
        if (item.kind == LabelKind::RoundRect || item.kind == LabelKind::Ellipse ||
            item.kind == LabelKind::FillPie || item.kind == LabelKind::Triangle ||
            item.kind == LabelKind::Arrow) {
            ts << "^FX形状「" << shapeNameZh(item.kind)
               << "」不进 ZPL 命令流（矢量轮廓只有画布/PDF/直出光栅支持）\n";
            continue;
        }
        // 排列文本（2026-12-04）：字形轮廓矢量不进 ZPL，写一行注释（同形状）。
        if (item.kind == LabelKind::ArrangeText) {
            ts << "^FX排列文本「" << escapeZplField(item.arrangeText)
               << "」不进 ZPL 命令流（字形轮廓只有画布/PDF/直出光栅支持）\n";
            continue;
        }
        // A4 图片：出 ^GFA 光栅（灰度阈值 128、MSB-first、大写 hex）。
        // 图为空或框为 0 时不出墨，与画布/PDF 口径一致。
        if (item.kind == LabelKind::Image) {
            zplGraphicField(ts, item, dpi, x, mmToDots(item.yMm, dpi));
            continue;
        }
        // 线条 / 矩形 / 表格：^GD 画线、^GB 画框与内部线。
        // 注：ZPL 没有镜像字段（^FR 是反色不是镜像），镜像/翻转这两项不进命令流。
        if (item.kind == LabelKind::Line) {
            const int wDots = qMax(1, mmToDots(qMax(0.0, item.widthMm), dpi));
            const int hDots = qMax(1, mmToDots(qMax(0.0, item.heightMm), dpi));
            const int thickness = qMax(1, mmToDots(qMax(0.2, item.strokeMm), dpi));
            const int yDots = item.antiDiagonal ? mmToDots(item.yMm + item.heightMm, dpi)
                                                : mmToDots(item.yMm, dpi);
            ts << "^FO" << x << "," << yDots << "\n";
            // ^GD 的 orientation：N 从左上到右下，R 从左下到右上（和画布 antiDiagonal 对应）。
            ts << "^GD" << wDots << "," << hDots << "," << thickness << ",B,"
               << (item.antiDiagonal ? "R" : "N") << "\n";
            continue;
        }
        if (item.kind == LabelKind::Rect || item.kind == LabelKind::Table) {
            const int wDots = qMax(1, mmToDots(item.widthMm, dpi));
            const int hDots = qMax(1, mmToDots(item.heightMm, dpi));
            const int thickness = qMax(1, mmToDots(qMax(0.2, item.strokeMm), dpi));
            const int yDots = mmToDots(item.yMm, dpi);
            ts << "^FO" << x << "," << yDots << "\n";
            ts << "^GB" << wDots << "," << hDots << "," << thickness << ",B\n";
            if (item.kind == LabelKind::Table) {
                const int rows = qMax(1, item.rows);
                const int cols = qMax(1, item.cols);
                // 逐行/逐列行高列宽：分数空 = 均分（与画布/PDF 同一套边界）。
                const QVector<double> xs = tableAxisBoundsMm(item.colFracs, cols,
                                                             item.xMm, item.widthMm);
                const QVector<double> ys = tableAxisBoundsMm(item.rowFracs, rows,
                                                             item.yMm, item.heightMm);
                for (int c = 1; c < cols; ++c) {
                    ts << "^FO" << mmToDots(xs.at(c), dpi) << "," << yDots << "\n";
                    ts << "^GB1," << hDots << ",1,B\n";
                }
                for (int r = 1; r < rows; ++r) {
                    ts << "^FO" << x << "," << mmToDots(ys.at(r), dpi) << "\n";
                    ts << "^GB" << wDots << ",1,1,B\n";
                }
                // 单元文本：ZPL 没有表格对象，逐格出 ^A0N 字段（字高 ≈ 行高 ÷ 2，逐行）。
                for (int r = 0; r < rows; ++r) {
                    const int rowDots = qMax(1, mmToDots(ys.at(r + 1) - ys.at(r), dpi));
                    const int cellDots = qMax(1, rowDots / 2);
                    for (int c = 0; c < cols; ++c) {
                        const QString text = item.cellText(r, c);
                        if (text.isEmpty())
                            continue;
                        ts << "^FO" << mmToDots(xs.at(c), dpi) << "," << mmToDots(ys.at(r), dpi) << "\n";
                        ts << "^A0N," << cellDots << "," << qMax(1, qRound(cellDots * 0.6)) << "\n";
                        ts << "^FD" << escapeZplField(text) << "^FS\n";
                    }
                }
            }
            continue;
        }
        if (item.kind == LabelKind::Barcode) {
            // 未实现的码制（QR / Data Matrix / PDF417 …）不出墨：与画布/PDF 一致，
            // 宁可少打也不把 CODE39 当 CODE128 打出去。
            if (!barcodeTypeSupported(item.barcodeFormat))
                continue;
            // 模块宽写进 ^BY：不写就是打印机默认 2 点（203 dpi 下 0.25 mm），
            // 而画布 28 mm / 101 模块 = 0.277 mm，整条会窄约 10%。
            const int mod = barcodeModuleDots(item, dpi);
            const int barDots = qMax(1, mmToDots(item.barcodeHeightMm, dpi));
            ts << "^BY" << mod << ",2," << barDots << "\n";
            ts << "^FO" << x << "," << mmToDots(item.yMm, dpi) << "\n";
            // 第 3 个参数 N = 不自带人眼可读行：那行由下面单独的 ^A0N 画，
            // 位置按画布算好，否则打印机会把它加到条码高度之外、压出框外。
            // 码制 → ZPL 指令（标准 ^B 系）：39/93/128/Codabar/ITF/UPC-A/UPC-E/EAN-8/EAN-13。
            // 全部未在真 ZPL 打印机上验证（用户没有 ZPL/TSPL 机器）。
            const char *zplCommand = nullptr;
            switch (item.barcodeFormat) {
            case 4: zplCommand = "^B3"; break;    // Code 39
            case 8: zplCommand = "^BA"; break;    // Code 93
            case 16: zplCommand = "^BC"; break;   // Code 128
            case 2: zplCommand = "^BK"; break;    // ANSI Codabar
            case 256: zplCommand = "^B2"; break;  // Interleaved 2 of 5
            case 16384: zplCommand = "^BU"; break; // UPC-A
            case 32768: zplCommand = "^B9"; break; // UPC-E
            case 64: zplCommand = "^B8"; break;   // EAN-8
            case 128: zplCommand = "^BE"; break;  // EAN-13
            default: break;
            }
            if (!zplCommand)
                continue;
            if (item.barcodeFormat == 4)
                ts << zplCommand << "N," << barDots << ",N,N,N\n";
            else if (item.barcodeFormat == 16)
                ts << zplCommand << "N," << barDots << ",N,N,N,A\n";
            else
                ts << zplCommand << "N," << barDots << ",N,N\n";
            ts << "^FD" << escapeZplField(item.text) << "^FS\n";
            if (item.barcodeHrtMm > 0.0) {
                const int hrtDots = qMax(1, mmToDots(item.barcodeHrtMm, dpi));
                ts << "^FO" << x + mmToDots(item.barcodeHrtXMm, dpi) << ","
                   << mmToDots(item.yMm + item.barcodeHeightMm, dpi) << "\n";
                ts << "^A0N," << hrtDots << "," << qMax(1, qRound(hrtDots * 0.6)) << "\n";
                ts << "^FD" << escapeZplField(item.text) << "^FS\n";
            }
            continue;
        }
        const int height = qMax(1, qRound(item.pointSize / 72.0 * dpi));
        const int width = qMax(1, qRound(height * 0.6));
        // 文字方向：^A0 的朝向码 N=0°、R=90°、I=180°、B=270°（ZPL 只有这四档）。
        const char orientation = item.rotationDeg == 90 ? 'R'
                               : item.rotationDeg == 180 ? 'I'
                               : item.rotationDeg == 270 ? 'B' : 'N';
        if (item.mirrorH || item.mirrorV)
            ts << "^FX镜像/翻转不进 ZPL 命令流（只有画布与 PDF 支持）\n";
        // 字效同镜像：ZPL 没有对应指令，留注释行说明（画布、PDF、直出光栅都正常）。
        if (item.textEffect)
            ts << "^FX字效「" << textEffectName(item.textEffect)
               << "」不进 ZPL 命令流（只有画布与 PDF 支持）\n";
        // 上下标/字间距（§10.46）同字效：ZPL 没有对应指令，留注释行说明。
        if (item.textScript)
            ts << "^FX" << (item.textScript == 1 ? "上标" : "下标")
               << "不进 ZPL 命令流（只有画布与 PDF 支持）\n";
        if (item.letterSpacingMm != 0.0)
            ts << "^FX字间距 " << item.letterSpacingMm
               << " mm 不进 ZPL 命令流（只有画布与 PDF 支持）\n";
        double y = item.yMm;
        const QStringList lines = item.text.split(QLatin1Char('\n'));
        for (const QString &line : lines) {
            ts << "^FO" << x << "," << mmToDots(y, dpi) << "\n";
            ts << "^A0" << orientation << "," << height << "," << width << "\n";
            ts << "^FD" << escapeZplField(line) << "^FS\n";
            // 行距与画布同源：lineHeightMm = 画布文本框高 ÷ 行数；
            // 命令行直出、没有画布信息时按画布比例反推（字高 ÷ 0.7）。
            y += item.lineHeightMm > 0.0 ? item.lineHeightMm
                                         : item.pointSize / 72.0 * 25.4 * kFontToSlot;
        }
    }
    // A3 打印份数：copies > 1 才写 ^PQ（份数,暂停,重复,切刀），= 1 时输出与
    // 老版本逐字节一致；份数上限 9999 与打印设置对话框一致。
    if (copies > 1)
        ts << "^PQ" << qBound(2, copies, 9999) << ",0,0,N\n";
    ts << "^XZ\n";
    return out;
}

QString buildTspl(const PaperPreset &paper, const QVector<LabelText> &items, int dpi, int copies) {
    QString out;
    QTextStream ts(&out);
    ts << "SIZE " << paper.tapeWidthMm << " mm," << paper.tapeLengthMm << " mm\n";
    // A5（TSPL 2.0 手册复核）：GAP 的 x 值 = 间隙垂直距离；坐标系原点固定在
    // 标签左上角（不含 GAP 区域），页首偏移由 GAP 的 y 值（这里恒 0）控制。
    // 因此下面的对象坐标不再需要 REFERENCE 平移——0,0 是对的（真机复核归 C1）。
    const double gap = paper.hasDieCutGap ? paper.dieCutGap : 3.0;
    ts << "GAP " << gap << " mm,0 mm\n";
    ts << "DIRECTION 1\n";
    ts << "REFERENCE 0,0\n";
    ts << "CLS\n";
    for (const LabelText &item : items) {
        const int x = mmToDots(item.xMm, dpi);
        if (item.kind == LabelKind::Frame) {
            ts << "; 装饰框「" << escapeTsplField(item.frame.name)
               << "」不进 TSPL 命令流（矢量花边只有画布/PDF/直出光栅支持）\n";
            continue;
        }
        if (item.kind == LabelKind::Symbol) {
            ts << "; 符号「" << escapeTsplField(item.symbol.name)
               << "」不进 TSPL 命令流（矢量路径只有画布/PDF/直出光栅支持）\n";
            continue;
        }
        // 形状 5 种（2026-12-04）：TSPL 没有这些矢量对象，如实写一行注释
        //（同 Frame/Symbol 先例；画布、PDF、直出光栅都正常）。
        if (item.kind == LabelKind::RoundRect || item.kind == LabelKind::Ellipse ||
            item.kind == LabelKind::FillPie || item.kind == LabelKind::Triangle ||
            item.kind == LabelKind::Arrow) {
            ts << "; 形状「" << shapeNameZh(item.kind)
               << "」不进 TSPL 命令流（矢量轮廓只有画布/PDF/直出光栅支持）\n";
            continue;
        }
        // 排列文本（2026-12-04）：字形轮廓矢量不进 TSPL，写一行注释（同形状）。
        if (item.kind == LabelKind::ArrangeText) {
            ts << "; 排列文本「" << escapeTsplField(item.arrangeText)
               << "」不进 TSPL 命令流（字形轮廓只有画布/PDF/直出光栅支持）\n";
            continue;
        }
        // A4 图片：TSPL 的 BITMAP 是二进制指令（mode/宽点数/高/逐行二进制数据），
        // 文本命令流放不下二进制载荷，如实写一行注释；PDF 与直出光栅都带图。
        if (item.kind == LabelKind::Image) {
            if (!item.image.isNull())
                ts << "; 图片 " << item.image.width() << "x" << item.image.height()
                   << " px 不进 TSPL 文本命令流（BITMAP 是二进制指令；PDF/直出光栅带图）\n";
            continue;
        }
        // 线条 / 矩形 / 表格：BAR / DIAGONAL / BOX。TSPL 也没有镜像参数。
        if (item.kind == LabelKind::Line) {
            const int wDots = qMax(1, mmToDots(item.widthMm, dpi));
            const int hDots = qMax(1, mmToDots(item.heightMm, dpi));
            const int thickness = qMax(1, mmToDots(qMax(0.2, item.strokeMm), dpi));
            const int yDots = mmToDots(item.yMm, dpi);
            if (hDots <= thickness) {
                ts << "BAR " << x << "," << yDots << "," << wDots << "," << thickness << "\n";
            } else if (wDots <= thickness) {
                ts << "BAR " << x << "," << yDots << "," << thickness << "," << hDots << "\n";
            } else if (!item.antiDiagonal) {
                ts << "DIAGONAL " << x << "," << yDots << "," << wDots << "," << hDots << ","
                   << thickness << "\n";
            } else {
                // TSPL 的 DIAGONAL 只画左上→右下，反向斜线打不出来，如实写一行注释。
                ts << "; 反向斜线 TSPL 无对应指令（画布/PDF 正常）\n";
            }
            continue;
        }
        if (item.kind == LabelKind::Rect || item.kind == LabelKind::Table) {
            const int wDots = qMax(1, mmToDots(item.widthMm, dpi));
            const int hDots = qMax(1, mmToDots(item.heightMm, dpi));
            const int thickness = qMax(1, mmToDots(qMax(0.2, item.strokeMm), dpi));
            const int yDots = mmToDots(item.yMm, dpi);
            ts << "BOX " << x << "," << yDots << "," << x + wDots << "," << yDots + hDots << ","
               << thickness << "\n";
            if (item.kind == LabelKind::Table) {
                const int rows = qMax(1, item.rows);
                const int cols = qMax(1, item.cols);
                // 逐行/逐列行高列宽：分数空 = 均分（与画布/PDF 同一套边界）。
                const QVector<double> xs = tableAxisBoundsMm(item.colFracs, cols,
                                                             item.xMm, item.widthMm);
                const QVector<double> ys = tableAxisBoundsMm(item.rowFracs, rows,
                                                             item.yMm, item.heightMm);
                for (int c = 1; c < cols; ++c)
                    ts << "BAR " << mmToDots(xs.at(c), dpi) << "," << yDots << ",1," << hDots << "\n";
                for (int r = 1; r < rows; ++r)
                    ts << "BAR " << x << "," << mmToDots(ys.at(r), dpi) << "," << wDots << ",1\n";
                for (int r = 0; r < rows; ++r) {
                    // 字号按所在行行高走（TSPL 字号 = 高 ÷ 24，夹 1–9，同老口径）。
                    const int rowDots = qMax(1, mmToDots(ys.at(r + 1) - ys.at(r), dpi));
                    const int cellScale = qBound(1, rowDots / 24, 9);
                    for (int c = 0; c < cols; ++c) {
                        const QString text = item.cellText(r, c);
                        if (text.isEmpty())
                            continue;
                        ts << "TEXT " << mmToDots(xs.at(c), dpi) << "," << mmToDots(ys.at(r), dpi)
                           << ",\"1\",0,1," << cellScale << ",\"" << escapeTsplField(text) << "\"\n";
                    }
                }
            }
            continue;
        }
        if (item.kind == LabelKind::Barcode) {
            // 未实现的码制不出墨（同 ZPL，§10.36）。
            if (!barcodeTypeSupported(item.barcodeFormat))
                continue;
            // BARCODE x,y,"码制",高,人眼可读,旋转,窄条,宽条,"数据"
            // TSPL 的码制名：39/93/128/CODABAR/ITF14/UPCA/UPCE/EAN8/EAN13。
            // 通用 ITF（任意偶数位）TSPL 没有对应类型，只有 14 位的 ITF14。
            const int mod = barcodeModuleDots(item, dpi);
            const int barDots = qMax(1, mmToDots(item.barcodeHeightMm, dpi));
            const char *tsplType = nullptr;
            switch (item.barcodeFormat) {
            case 4: tsplType = "39"; break;
            case 8: tsplType = "93"; break;
            case 16: tsplType = "128"; break;
            case 2: tsplType = "CODABAR"; break;
            case 256:
                if (item.text.size() == 14)
                    tsplType = "ITF14";
                break;
            case 16384: tsplType = "UPCA"; break;
            case 32768: tsplType = "UPCE"; break;
            case 64: tsplType = "EAN8"; break;
            case 128: tsplType = "EAN13"; break;
            default: break;
            }
            if (!tsplType) {
                ts << "; 码制 " << item.barcodeFormat << " 在 TSPL 命令流没有对应类型，跳过\n";
                continue;
            }
            // 宽条：Code 128 最宽元素 4 个模块；其余（39/93/ITF/Codabar）按 2:1
            // （与原版 libzint 的 CODE39 默认宽窄比一致）。全部未在真机验证。
            const int wide = qMin(40, mod * (item.barcodeFormat == 16 ? 4 : 2));
            ts << "BARCODE " << x << "," << mmToDots(item.yMm, dpi)
               << ",\"" << tsplType << "\"," << barDots
               << ",0,0," << mod << "," << wide
               << ",\"" << escapeTsplField(item.text) << "\"\n";
            // 人眼可读行也单独出 TEXT（内置 1 号点阵字 8×12，1 倍高 12 点）：
            // TSPL 自带 HRT 的位置不可控，这里按画布算好的偏移画。
            if (item.barcodeHrtMm > 0.0) {
                const int hrtDots = qMax(1, mmToDots(item.barcodeHrtMm, dpi));
                const int scale = qBound(1, qRound(hrtDots / 12.0), 9);
                ts << "TEXT " << x + mmToDots(item.barcodeHrtXMm, dpi) << ","
                   << mmToDots(item.yMm + item.barcodeHeightMm, dpi)
                   << ",\"1\",0,1," << scale << ",\"" << escapeTsplField(item.text) << "\"\n";
            }
            continue;
        }
        // TSS24.BF2 是 24 点高的点阵字，没有任意字号：用整数倍率逼近。
        // 原先倍率写死 1，画布上 6 mm 的字打印出来只有约 3 mm。
        const int textDots = qRound(item.pointSize / 72.0 * dpi);
        const int scale = qBound(1, qRound(textDots / 24.0), 10);
        if (item.mirrorH || item.mirrorV)
            ts << "; 镜像/翻转不进 TSPL 命令流（只有画布与 PDF 支持）\n";
        // 字效同镜像：TSPL 没有对应指令，留注释行说明（画布、PDF、直出光栅都正常）。
        if (item.textEffect)
            ts << "; 字效「" << textEffectName(item.textEffect)
               << "」不进 TSPL 命令流（只有画布与 PDF 支持）\n";
        // 上下标/字间距（§10.46）同字效：TSPL 没有对应指令，留注释行说明。
        if (item.textScript)
            ts << "; " << (item.textScript == 1 ? "上标" : "下标")
               << "不进 TSPL 命令流（只有画布与 PDF 支持）\n";
        if (item.letterSpacingMm != 0.0)
            ts << "; 字间距 " << item.letterSpacingMm
               << " mm 不进 TSPL 命令流（只有画布与 PDF 支持）\n";
        double y = item.yMm;
        const QStringList lines = item.text.split(QLatin1Char('\n'));
        for (const QString &line : lines) {
            // TEXT x,y,"字模",旋转,横倍,纵倍,"内容"：旋转直接给 0/90/180/270。
            ts << "TEXT " << x << "," << mmToDots(y, dpi)
               << ",\"TSS24.BF2\"," << item.rotationDeg << "," << scale << "," << scale
               << ",\"" << escapeTsplField(line) << "\"\n";
            y += item.lineHeightMm > 0.0 ? item.lineHeightMm
                                         : item.pointSize / 72.0 * 25.4 * kFontToSlot;
        }
    }
    // A3 打印份数：TSPL 的 PRINT 恒写份数（= 1 时与老输出一致）；上限同打印设置。
    ts << "PRINT " << qBound(1, copies, 9999) << ",1\n";
    return out;
}
