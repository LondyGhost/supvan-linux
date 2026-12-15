#include "xlsxreader.h"

#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QXmlStreamReader>
#include <QtEndian>

#include <cmath>
#include <cstring>

#include <zlib.h>

namespace {

// ---------------------------------------------------------------- 最小 ZIP 读取
// .xlsx 就是个 ZIP：找 EOCD → 中央目录 → 本地头 → 数据（deflate 用 zlib 解）。
quint32 readLE32(const QByteArray &data, int offset)
{
    if (offset < 0 || offset + 4 > data.size())
        return 0;
    return qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(data.constData() + offset));
}
quint16 readLE16(const QByteArray &data, int offset)
{
    if (offset < 0 || offset + 2 > data.size())
        return 0;
    return qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(data.constData() + offset));
}

QByteArray inflateRaw(const QByteArray &input, int expectedSize, bool *ok)
{
    if (ok)
        *ok = false;
    if (input.isEmpty() && expectedSize <= 0) {
        if (ok)
            *ok = true;
        return QByteArray();
    }
    QByteArray out(qMax(64, expectedSize), Qt::Uninitialized);
    z_stream stream{};
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.constData()));
    stream.avail_in = uInt(input.size());
    stream.next_out = reinterpret_cast<Bytef *>(out.data());
    stream.avail_out = uInt(out.size());
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK)
        return QByteArray();
    int rc = inflate(&stream, Z_FINISH);
    const int produced = int(stream.total_out);
    inflateEnd(&stream);
    if (rc != Z_STREAM_END && rc != Z_OK && rc != Z_BUF_ERROR)
        return QByteArray();
    if (ok)
        *ok = true;
    out.resize(produced);
    return out;
}

QByteArray zipEntryImpl(const QByteArray &zip, const QString &name)
{
    // EOCD 在文件末尾（注释最多 64K）
    int eocd = -1;
    for (int i = zip.size() - 22; i >= 0 && i > zip.size() - 22 - 65536; --i) {
        if (readLE32(zip, i) == 0x06054b50) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0)
        return QByteArray();
    const int count = readLE16(zip, eocd + 10);
    int offset = int(readLE32(zip, eocd + 16));
    const QByteArray wanted = name.toUtf8();
    for (int i = 0; i < count && offset + 46 <= zip.size(); ++i) {
        if (readLE32(zip, offset) != 0x02014b50)
            break;
        const quint16 method = readLE16(zip, offset + 10);
        const int compressed = int(readLE32(zip, offset + 20));
        const int uncompressed = int(readLE32(zip, offset + 24));
        const int nameLen = readLE16(zip, offset + 28);
        const int extraLen = readLE16(zip, offset + 30);
        const int commentLen = readLE16(zip, offset + 32);
        const int localOffset = int(readLE32(zip, offset + 42));
        const QByteArray entryName = zip.mid(offset + 46, nameLen);
        if (entryName == wanted) {
            const int localNameLen = readLE16(zip, localOffset + 26);
            const int localExtraLen = readLE16(zip, localOffset + 28);
            const int dataStart = localOffset + 30 + localNameLen + localExtraLen;
            const QByteArray raw = zip.mid(dataStart, compressed);
            if (method == 0)
                return raw;
            bool ok = false;
            const QByteArray out = inflateRaw(raw, uncompressed, &ok);
            return ok ? out : QByteArray();
        }
        offset += 46 + nameLen + extraLen + commentLen;
    }
    return QByteArray();
}
} // namespace

QByteArray zipEntry(const QByteArray &zip, const QString &name)
{
    return zipEntryImpl(zip, name);
}

namespace {

// "A1" / "BC12" → 列号（0 基）
int columnFromRef(const QString &ref)
{
    int col = 0;
    for (const QChar &c : ref) {
        if (c.isLetter())
            col = col * 26 + (c.toUpper().unicode() - 'A' + 1);
        else
            break;
    }
    return qMax(0, col - 1);
}

QStringList sharedStrings(const QByteArray &xml)
{
    QStringList out;
    QXmlStreamReader reader(xml);
    QString current;
    bool inItem = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement()) {
            if (reader.name() == QLatin1String("si")) {
                inItem = true;
                current.clear();
            } else if (inItem && reader.name() == QLatin1String("t")) {
                current += reader.readElementText();
            }
        } else if (reader.isEndElement() && reader.name() == QLatin1String("si")) {
            out << current;
            inItem = false;
        }
    }
    return out;
}

} // namespace

int ExcelTable::columnIndex(const QString &header) const
{
    for (int i = 0; i < headers.size(); ++i) {
        if (headers.at(i).compare(header, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

ExcelTable readXlsx(const QString &path)
{
    ExcelTable table;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        table.error = QStringLiteral("打不开 %1").arg(path);
        return table;
    }
    const QByteArray zip = file.readAll();
    file.close();

    // 共享串表（存在时才读）
    const QStringList shared = sharedStrings(zipEntry(zip, QStringLiteral("xl/sharedStrings.xml")));

    // 第一张工作表：workbook.xml 里带 r:id，由 rels 映射到实际路径。
    QString sheetPath = QStringLiteral("xl/worksheets/sheet1.xml");
    {
        const QByteArray workbook = zipEntry(zip, QStringLiteral("xl/workbook.xml"));
        const QByteArray rels = zipEntry(zip, QStringLiteral("xl/_rels/workbook.xml.rels"));
        QHash<QString, QString> relTargets;
        QXmlStreamReader relReader(rels);
        while (!relReader.atEnd()) {
            relReader.readNext();
            if (relReader.isStartElement() && relReader.name() == QLatin1String("Relationship")) {
                const QString id = relReader.attributes().value(QStringLiteral("Id")).toString();
                const QString target = relReader.attributes().value(QStringLiteral("Target")).toString();
                if (!id.isEmpty())
                    relTargets.insert(id, target);
            }
        }
        QXmlStreamReader reader(workbook);
        while (!reader.atEnd()) {
            reader.readNext();
            if (reader.isStartElement() && reader.name() == QLatin1String("sheet")) {
                const QString name = reader.attributes().value(QStringLiteral("name")).toString();
                const QString id = reader.attributes()
                                       .value(QStringLiteral("http://schemas.openxmlformats.org/"
                                                             "officeDocument/2006/relationships"),
                                              QStringLiteral("id"))
                                       .toString();
                if (!name.isEmpty())
                    table.sheetName = name;
                if (relTargets.contains(id)) {
                    QString target = relTargets.value(id);
                    if (target.startsWith(QLatin1String("/")))
                        target = target.mid(1);
                    else if (!target.startsWith(QLatin1String("xl/")))
                        target = QStringLiteral("xl/") + target;
                    sheetPath = target;
                }
                break;
            }
        }
    }

    const QByteArray sheet = zipEntry(zip, sheetPath);
    if (sheet.isEmpty()) {
        table.error = QStringLiteral("压缩包里没有工作表 %1").arg(sheetPath);
        return table;
    }
    QVector<QStringList> grid;
    {
        QXmlStreamReader reader(sheet);
        QString cellType;
        int cellCol = -1;
        int rowIndex = -1;
        QString value;
        QString inlineText;
        bool inCell = false;
        while (!reader.atEnd()) {
            reader.readNext();
            if (reader.isStartElement()) {
                const auto name = reader.name();
                if (name == QLatin1String("row")) {
                    rowIndex = reader.attributes().value(QStringLiteral("r")).toInt() - 1;
                    if (rowIndex < 0)
                        rowIndex = grid.size();
                    while (grid.size() <= rowIndex)
                        grid.push_back(QStringList());
                } else if (name == QLatin1String("c")) {
                    inCell = true;
                    cellType = reader.attributes().value(QStringLiteral("t")).toString();
                    cellCol = columnFromRef(reader.attributes().value(QStringLiteral("r")).toString());
                    value.clear();
                    inlineText.clear();
                } else if (inCell && (name == QLatin1String("v") || name == QLatin1String("t"))) {
                    const QString text = reader.readElementText();
                    if (name == QLatin1String("v"))
                        value += text;
                    else
                        inlineText += text;
                }
            } else if (reader.isEndElement() && reader.name() == QLatin1String("c")) {
                if (inCell && rowIndex >= 0 && cellCol >= 0) {
                    QString cell;
                    if (cellType == QLatin1String("s")) {
                        const int index = value.toInt();
                        cell = (index >= 0 && index < shared.size()) ? shared.at(index) : QString();
                    } else if (cellType == QLatin1String("inlineStr")) {
                        cell = inlineText;
                    } else {
                        cell = value;
                    }
                    QStringList &row = grid[rowIndex];
                    while (row.size() <= cellCol)
                        row.push_back(QString());
                    row[cellCol] = cell;
                }
                inCell = false;
            }
        }
    }
    // 第一行当表头；其余为数据行，按表头列数补齐。
    int width = 0;
    for (const QStringList &row : grid)
        width = qMax(width, row.size());
    if (width == 0) {
        table.error = QStringLiteral("工作表是空的");
        return table;
    }
    table.headers = grid.isEmpty() ? QStringList() : grid.first();
    while (table.headers.size() < width)
        table.headers << QString();
    for (int i = 1; i < grid.size(); ++i) {
        QStringList row = grid.at(i);
        while (row.size() < width)
            row << QString();
        table.rows.push_back(row);
    }
    table.ok = true;
    return table;
}

ExcelTable readCsv(const QString &path)
{
    ExcelTable table;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        table.error = QStringLiteral("打不开 %1").arg(path);
        return table;
    }
    const QString text = QString::fromUtf8(file.readAll());
    file.close();
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty())
            continue;
        QChar sep = QLatin1Char(',');
        if (trimmed.count(QLatin1Char(';')) > trimmed.count(QLatin1Char(',')))
            sep = QLatin1Char(';');
        else if (trimmed.count(QLatin1Char('\t')) > trimmed.count(QLatin1Char(',')))
            sep = QLatin1Char('\t');
        QStringList cells;
        for (const QString &cell : trimmed.split(sep))
            cells << cell.trimmed().remove(QLatin1Char('"'));
        if (table.headers.isEmpty())
            table.headers = cells;
        else
            table.rows.push_back(cells);
    }
    table.ok = !table.headers.isEmpty();
    if (!table.ok)
        table.error = QStringLiteral("表是空的");
    return table;
}

// ---------------------------------------------------------------- .xls（BIFF8）
// .xls 不是 ZIP，是 OLE2（Compound File Binary）复合文档：外层容器里有一个叫
// "Workbook" 的流，流里是 BIFF8 记录序列。这里自解外层容器 + 记录流，不引第三方库，
// 与上面 .xlsx 那半同一思路。
//
// 只读「第一张工作表的单元格」这一条：BOUNDSHEET 拿表名、SST 拿共享串，
// LABELSST/LABEL/NUMBER/RK/MULRK/FORMULA+STRING 拿单元格，其余记录（样式、合并、
// 图表、批注……）一律跳过。数值按整数/浮点格式化，与 .xlsx 路径的输出对齐。
namespace {

quint64 readLE64(const QByteArray &data, int offset)
{
    if (offset < 0 || offset + 8 > data.size())
        return 0;
    return qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(data.constData()) + offset);
}

constexpr quint32 kOleEnd = 0xFFFFFFFA; // >= 该值都表示「链到此结束」

struct OleEntry {
    QString name;
    int type = 0; // 1=storage, 2=stream, 5=root
    quint32 start = 0;
    quint32 size = 0;
};

struct OleFile {
    QByteArray data;
    int sectorSize = 512;
    int miniSectorSize = 64;
    quint32 miniCutoff = 4096;
    QVector<quint32> fat;
    QVector<quint32> miniFat;
    QByteArray miniStream;
    QVector<OleEntry> entries;
    bool ok = false;
    QString error;

    int sectorOffset(quint32 sid) const
    {
        // 头部固定 512 字节；扇区按扇区大小对齐（512 字节扇区时第一扇区在 512）。
        return int(quint64(sid + 1) * quint64(sectorSize));
    }
    QByteArray readSector(quint32 sid) const
    {
        const int off = sectorOffset(sid);
        if (off < 0 || off + sectorSize > data.size())
            return QByteArray();
        return data.mid(off, sectorSize);
    }
    QVector<quint32> chain(quint32 start) const
    {
        QVector<quint32> out;
        quint32 sid = start;
        QSet<quint32> seen;
        while (sid < kOleEnd) {
            if (seen.contains(sid) || sid >= quint32(fat.size()))
                break;
            seen.insert(sid);
            out.push_back(sid);
            sid = fat.at(int(sid));
        }
        return out;
    }
    QByteArray readMini(quint32 start, quint32 size) const
    {
        QByteArray out;
        quint32 sid = start;
        QSet<quint32> seen;
        while (sid < kOleEnd && out.size() < int(size)) {
            if (seen.contains(sid))
                break;
            seen.insert(sid);
            const qint64 off = qint64(sid) * miniSectorSize;
            if (off < 0 || off >= miniStream.size())
                break;
            out.append(miniStream.mid(int(off), miniSectorSize));
            sid = (sid < quint32(miniFat.size())) ? miniFat.at(int(sid)) : kOleEnd;
        }
        return out.left(int(size));
    }
    QByteArray stream(const QString &name) const
    {
        for (const OleEntry &e : entries) {
            if (e.type != 2 || e.name.compare(name, Qt::CaseInsensitive) != 0)
                continue;
            if (e.size < miniCutoff)
                return readMini(e.start, e.size);
            QByteArray out;
            for (const quint32 sid : chain(e.start)) {
                out.append(readSector(sid));
                if (out.size() >= int(e.size))
                    break;
            }
            return out.left(int(e.size));
        }
        return QByteArray();
    }
};

bool parseOle(const QByteArray &data, OleFile *out)
{
    OleFile &f = *out;
    f.data = data;
    if (data.size() < 512
        || data.mid(0, 8) != QByteArray("\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", 8)) {
        f.error = QStringLiteral("不是 OLE2 复合文档（.xls 文件头不对）");
        return false;
    }
    const int sszExp = readLE16(data, 0x1E);
    const int msszExp = readLE16(data, 0x20);
    if (sszExp < 7 || sszExp > 12) {
        f.error = QStringLiteral("OLE2 扇区大小异常（2^%1）").arg(sszExp);
        return false;
    }
    f.sectorSize = 1 << sszExp;
    f.miniSectorSize = 1 << qBound(6, msszExp, 12);
    const quint32 numFat = readLE32(data, 0x2C);
    const quint32 dirStart = readLE32(data, 0x30);
    f.miniCutoff = readLE32(data, 0x38);
    const quint32 miniFatStart = readLE32(data, 0x3C);
    const quint32 difatStart = readLE32(data, 0x44);
    const quint32 numDifat = readLE32(data, 0x48);

    // DIFAT：头里 109 个 FAT 扇区号，不够再沿 DIFAT 扇区链取。
    QVector<quint32> fatSectors;
    for (int i = 0; i < 109; ++i) {
        const quint32 sid = readLE32(data, 0x4C + i * 4);
        if (sid < kOleEnd)
            fatSectors.push_back(sid);
    }
    {
        quint32 difatSid = difatStart;
        QSet<quint32> seen;
        for (quint32 k = 0; k < numDifat && difatSid < kOleEnd; ++k) {
            if (seen.contains(difatSid))
                break;
            seen.insert(difatSid);
            const QByteArray sec = f.readSector(difatSid);
            const int per = f.sectorSize / 4 - 1; // 最后一个 4 字节指向下一张 DIFAT
            for (int i = 0; i < per; ++i) {
                const quint32 sid = readLE32(sec, i * 4);
                if (sid < kOleEnd)
                    fatSectors.push_back(sid);
            }
            difatSid = readLE32(sec, per * 4);
        }
    }
    if (fatSectors.size() > int(numFat))
        fatSectors.resize(int(numFat));
    for (const quint32 sid : fatSectors) {
        const QByteArray sec = f.readSector(sid);
        for (int o = 0; o + 4 <= sec.size(); o += 4)
            f.fat.push_back(readLE32(sec, o));
    }

    // 目录区：每个目录项 128 字节。
    QByteArray dirData;
    for (const quint32 sid : f.chain(dirStart))
        dirData.append(f.readSector(sid));
    for (int o = 0; o + 128 <= dirData.size(); o += 128) {
        const QByteArray e = dirData.mid(o, 128);
        OleEntry entry;
        const int nameLen = readLE16(e, 0x40);
        if (nameLen >= 2)
            entry.name = QString::fromUtf16(
                reinterpret_cast<const char16_t *>(e.constData()), (nameLen - 2) / 2);
        entry.type = int(uchar(e.at(0x42)));
        entry.start = readLE32(e, 0x74);
        entry.size = readLE32(e, 0x78);
        f.entries.push_back(entry);
    }

    // 根目录项的流就是 mini stream 的容器，mini FAT 也从这里读。
    const OleEntry *root = nullptr;
    for (const OleEntry &e : f.entries) {
        if (e.type == 5) {
            root = &e;
            break;
        }
    }
    if (!root) {
        f.error = QStringLiteral("OLE2 里没有根目录项");
        return false;
    }
    QByteArray mini;
    for (const quint32 sid : f.chain(root->start)) {
        mini.append(f.readSector(sid));
        if (mini.size() >= int(root->size))
            break;
    }
    f.miniStream = mini.left(int(root->size));
    if (miniFatStart < kOleEnd) {
        QByteArray mf;
        for (const quint32 sid : f.chain(miniFatStart))
            mf.append(f.readSector(sid));
        for (int o = 0; o + 4 <= mf.size(); o += 4)
            f.miniFat.push_back(readLE32(mf, o));
    }
    f.ok = true;
    return true;
}

double decodeRk(quint32 rk)
{
    double d;
    if (rk & 0x02) { // 整数：把低 2 位去掉，再算术右移 2
        d = double(qint32(rk) >> 2);
    } else {         // 浮点：低 2 位清零后是高 32 位，低 32 位补 0
        const quint64 bits = quint64(rk & 0xFFFFFFFCu) << 32;
        std::memcpy(&d, &bits, 8);
    }
    if (rk & 0x01)   // 最低位 = 结果再除以 100
        d /= 100.0;
    return d;
}

QString formatNumber(double d)
{
    if (std::isfinite(d) && d == std::floor(d) && std::fabs(d) < 1e15)
        return QString::number(qint64(d));
    return QString::number(d, 'g', 15);
}

// SST：共享串表。字符串可能跨 CONTINUE 记录，跨接处首字节是一个 fHighByte 标志
// （0=8 位压缩字符，1=16 位 Unicode），本函数按这个规则续读。
QStringList parseSst(const QVector<QByteArray> &chunks)
{
    QStringList out;
    if (chunks.isEmpty())
        return out;

    int ci = 0;
    int p = 0;
    const auto eof = [&]() { return ci >= chunks.size(); };
    const auto atEnd = [&]() { return eof() || p >= chunks[ci].size(); };
    const auto nextChunk = [&]() {
        if (!eof()) {
            ++ci;
            p = 0;
        }
    };
    const auto u8 = [&]() -> quint8 {
        if (atEnd())
            nextChunk();
        if (eof())
            return 0;
        return uchar(chunks[ci].at(p++));
    };
    const auto u16 = [&]() -> quint16 {
        const quint16 lo = u8();
        const quint16 hi = u8();
        return quint16(lo | (hi << 8));
    };
    const auto u32 = [&]() -> quint32 {
        const quint32 lo = u16();
        const quint32 hi = u16();
        return lo | (hi << 16);
    };

    const quint32 total = u32();
    const quint32 unique = u32();
    Q_UNUSED(total);
    for (quint32 k = 0; k < unique; ++k) {
        if (eof())
            break;
        if (atEnd())
            nextChunk();
        if (eof())
            break;
        const int cch = int(u16());
        const int flags = int(u8());
        int cRun = 0;
        int cbExt = 0;
        if (flags & 0x08)
            cRun = int(u16());
        if (flags & 0x04)
            cbExt = int(u32());
        bool highByte = (flags & 0x01) != 0;
        QString s;
        s.reserve(cch);
        int remaining = cch;
        while (remaining > 0) {
            if (atEnd()) {
                nextChunk();
                if (eof())
                    break;
                highByte = (u8() & 0x01) != 0; // CONTINUE 首字节 = 续读宽度标志
            }
            const int per = highByte ? 2 : 1;
            const int can = qMin(remaining, (chunks[ci].size() - p) / per);
            if (can <= 0) {
                nextChunk();
                if (eof())
                    break;
                highByte = (u8() & 0x01) != 0;
                continue;
            }
            for (int i = 0; i < can; ++i)
                s.append(QChar(highByte ? u16() : quint16(u8())));
            remaining -= can;
        }
        int skip = cRun * 4 + cbExt; // 富文本格式串 + 拼音串（只跳过，不读）
        while (skip > 0 && !eof()) {
            if (atEnd())
                nextChunk();
            if (eof())
                break;
            const int take = qMin(skip, chunks[ci].size() - p);
            p += take;
            skip -= take;
        }
        out << s;
    }
    return out;
}

} // namespace

ExcelTable readXls(const QString &path)
{
    ExcelTable table;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        table.error = QStringLiteral("打不开 %1").arg(path);
        return table;
    }
    const QByteArray data = file.readAll();
    file.close();

    OleFile ole;
    if (!parseOle(data, &ole)) {
        table.error = ole.error;
        return table;
    }
    const QByteArray wb = ole.stream(QStringLiteral("Workbook"));
    if (wb.isEmpty()) {
        table.error = QStringLiteral(".xls 里没有 Workbook 流（可能是旧版 Book 或加密工作簿）");
        return table;
    }

    QStringList sst;
    QString firstSheetName;
    QVector<QStringList> grid;
    int pendingRow = -1;
    int pendingCol = -1;
    const auto ensure = [&](int r, int c) {
        while (grid.size() <= r)
            grid.push_back(QStringList());
        QStringList &rowList = grid[r];
        while (rowList.size() <= c)
            rowList.push_back(QString());
    };
    const auto setCell = [&](int r, int c, const QString &value) {
        ensure(r, c);
        grid[r][c] = value;
    };

    bool inGlobals = false;
    bool inWorksheet = false;
    int pos = 0;
    while (pos + 4 <= wb.size()) {
        const int id = readLE16(wb, pos);
        const int len = readLE16(wb, pos + 2);
        if (len < 0 || pos + 4 + len > wb.size())
            break;
        const QByteArray payload = wb.mid(pos + 4, len);
        pos += 4 + len;

        if (id == 0x0809) { // BOF
            const int type = int(readLE16(payload, 2));
            inGlobals = (type == 0x0005);
            inWorksheet = (type == 0x0010);
            continue;
        }
        if (id == 0x000A) { // EOF
            if (inWorksheet)
                break; // 第一张工作表读完就停
            inGlobals = false;
            continue;
        }
        if (!inGlobals && !inWorksheet)
            continue;

        if (id == 0x0085) { // BOUNDSHEET：lbPlyPos(4), grbit(2,高字节 dt), cch(1), flags(1), name
            if (payload.size() >= 8 && int(uchar(payload.at(5))) == 0x00
                && firstSheetName.isEmpty()) {
                const int cch = int(uchar(payload.at(6)));
                const int flags = int(uchar(payload.at(7)));
                int off = 8;
                QString name;
                for (int i = 0; i < cch; ++i) {
                    if (flags & 0x01) {
                        if (off + 2 > payload.size())
                            break;
                        name.append(QChar(readLE16(payload, off)));
                        off += 2;
                    } else {
                        if (off + 1 > payload.size())
                            break;
                        name.append(QChar(uchar(payload.at(off))));
                        off += 1;
                    }
                }
                firstSheetName = name;
            }
            continue;
        }
        if (id == 0x00FC) { // SST + 后续 CONTINUE
            QVector<QByteArray> chunks;
            chunks << payload;
            while (pos + 4 <= wb.size() && readLE16(wb, pos) == 0x003C) {
                const int clen = readLE16(wb, pos + 2);
                if (pos + 4 + clen > wb.size())
                    break;
                chunks << wb.mid(pos + 4, clen);
                pos += 4 + clen;
            }
            sst = parseSst(chunks);
            continue;
        }
        if (id == 0x00FD) { // LABELSST：row(2), col(2), xf(2), sstIndex(4)
            const int r = int(readLE16(payload, 0));
            const int c = int(readLE16(payload, 2));
            const quint32 index = readLE32(payload, 6);
            setCell(r, c, int(index) < sst.size() ? sst.at(int(index)) : QString());
            continue;
        }
        if (id == 0x0204) { // LABEL：row(2), col(2), xf(2), cch(2), flags(1), chars
            const int r = int(readLE16(payload, 0));
            const int c = int(readLE16(payload, 2));
            if (payload.size() >= 9) {
                const int cch = int(readLE16(payload, 6));
                const int flags = int(uchar(payload.at(8)));
                int off = 9;
                QString s;
                for (int i = 0; i < cch; ++i) {
                    if (flags & 0x01) {
                        if (off + 2 > payload.size())
                            break;
                        s.append(QChar(readLE16(payload, off)));
                        off += 2;
                    } else {
                        if (off + 1 > payload.size())
                            break;
                        s.append(QChar(uchar(payload.at(off))));
                        off += 1;
                    }
                }
                setCell(r, c, s);
            }
            continue;
        }
        if (id == 0x0203) { // NUMBER：row(2), col(2), xf(2), IEEE double(8)
            const int r = int(readLE16(payload, 0));
            const int c = int(readLE16(payload, 2));
            if (payload.size() >= 14) {
                const quint64 bits = readLE64(payload, 6);
                double d;
                std::memcpy(&d, &bits, 8);
                setCell(r, c, formatNumber(d));
            }
            continue;
        }
        if (id == 0x027E) { // RK：row, col, xf, rk(4)
            const int r = int(readLE16(payload, 0));
            const int c = int(readLE16(payload, 2));
            if (payload.size() >= 10)
                setCell(r, c, formatNumber(decodeRk(readLE32(payload, 6))));
            continue;
        }
        if (id == 0x00BD) { // MULRK：row(2), firstCol(2), n×(xf(2), rk(4)), lastCol(2)
            const int r = int(readLE16(payload, 0));
            const int firstCol = int(readLE16(payload, 2));
            const int n = qMax(0, (payload.size() - 6) / 6);
            for (int i = 0; i < n; ++i)
                setCell(r, firstCol + i,
                        formatNumber(decodeRk(readLE32(payload, 4 + i * 6 + 2))));
            continue;
        }
        if (id == 0x0006) { // FORMULA：结果在 offset 6；末 2 字节 = FFFF 时为特殊值
            const int r = int(readLE16(payload, 0));
            const int c = int(readLE16(payload, 2));
            if (payload.size() >= 14) {
                if (readLE16(payload, 12) == 0xFFFF) {
                    const int kind = int(uchar(payload.at(6)));
                    if (kind == 0) {
                        pendingRow = r; // 字符串结果在随后的 STRING 记录里
                        pendingCol = c;
                    } else if (kind == 1) {
                        setCell(r, c, uchar(payload.at(8)) ? QStringLiteral("TRUE")
                                                           : QStringLiteral("FALSE"));
                    } else {
                        setCell(r, c, QString()); // 错误 / 空
                    }
                } else {
                    const quint64 bits = readLE64(payload, 6);
                    double d;
                    std::memcpy(&d, &bits, 8);
                    setCell(r, c, formatNumber(d));
                }
            }
            continue;
        }
        if (id == 0x0207) { // STRING：跟在 FORMULA 后，cch(2), flags(1), chars
            if (pendingRow >= 0 && payload.size() >= 3) {
                const int cch = int(readLE16(payload, 0));
                const int flags = int(uchar(payload.at(2)));
                int off = 3;
                QString s;
                for (int i = 0; i < cch; ++i) {
                    if (flags & 0x01) {
                        if (off + 2 > payload.size())
                            break;
                        s.append(QChar(readLE16(payload, off)));
                        off += 2;
                    } else {
                        if (off + 1 > payload.size())
                            break;
                        s.append(QChar(uchar(payload.at(off))));
                        off += 1;
                    }
                }
                setCell(pendingRow, pendingCol, s);
                pendingRow = pendingCol = -1;
            }
            continue;
        }
        // ROW / BLANK / MULBLANK / MERGEDCELLS / 样式等：跳过。
    }

    if (grid.isEmpty()) {
        table.error = QStringLiteral("工作表是空的");
        return table;
    }
    int width = 0;
    for (const QStringList &row : grid)
        width = qMax(width, row.size());
    if (width == 0) {
        table.error = QStringLiteral("工作表是空的");
        return table;
    }
    table.sheetName = firstSheetName;
    table.headers = grid.first();
    while (table.headers.size() < width)
        table.headers << QString();
    for (int i = 1; i < grid.size(); ++i) {
        QStringList row = grid.at(i);
        while (row.size() < width)
            row << QString();
        table.rows.push_back(row);
    }
    table.ok = true;
    return table;
}

ExcelTable readExcelTable(const QString &path)
{
    if (QFileInfo(path).suffix().compare(QLatin1String("xlsx"), Qt::CaseInsensitive) == 0)
        return readXlsx(path);
    if (QFileInfo(path).suffix().compare(QLatin1String("xls"), Qt::CaseInsensitive) == 0)
        return readXls(path);
    return readCsv(path);
}

bool parseExcelPrintRange(const QString &text, int rowCount, QVector<int> *rows, QString *error)
{
    const auto fail = [error](const QString &message) {
        if (error) *error = message;
        return false;
    };
    if (rows)
        rows->clear();
    const QString spec = text.trimmed();
    // 空范围 = 全部数据行（原版不填就是整本表）。
    if (spec.isEmpty()) {
        for (int i = 0; i < rowCount; ++i) {
            if (rows)
                rows->push_back(i);
        }
        return true;
    }
    if (rowCount <= 0)
        return fail(QStringLiteral("表里没有数据行"));

    // 逗号/分号/空格/中文逗号都能当分隔符，省得用户为了一个空格卡住。
    QString normalized = spec;
    normalized.replace(QLatin1Char(';'), QLatin1Char(','));
    normalized.replace(QStringLiteral("，"), QStringLiteral(","));
    normalized.replace(QLatin1Char(' '), QLatin1Char(','));
    normalized.replace(QStringLiteral("－"), QStringLiteral("-"));

    QVector<int> picked;
    for (const QString &raw : normalized.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString token = raw.trimmed();
        if (token.isEmpty())
            continue;
        const int dash = token.indexOf(QLatin1Char('-'), 1);
        bool ok = false;
        if (dash > 0) {
            const int from = token.left(dash).trimmed().toInt(&ok);
            if (!ok)
                return fail(QStringLiteral("「%1」不是行号").arg(token));
            bool ok2 = false;
            const int to = token.mid(dash + 1).trimmed().toInt(&ok2);
            if (!ok2)
                return fail(QStringLiteral("「%1」不是行号").arg(token));
            if (from > to)
                return fail(QStringLiteral("范围「%1」前大后小").arg(token));
            if (from < 1 || to > rowCount)
                return fail(QStringLiteral("范围「%1」超出 1–%2 行").arg(token).arg(rowCount));
            for (int n = from; n <= to; ++n)
                picked.push_back(n - 1);
        } else {
            const int n = token.toInt(&ok);
            if (!ok)
                return fail(QStringLiteral("「%1」不是行号").arg(token));
            if (n < 1 || n > rowCount)
                return fail(QStringLiteral("第 %1 行超出 1–%2").arg(n).arg(rowCount));
            picked.push_back(n - 1);
        }
    }
    if (picked.isEmpty())
        return fail(QStringLiteral("打印范围是空的"));

    // 去重但保留输入顺序：用户写 "3,1" 就按 3 再 1 打。
    QVector<int> unique;
    for (int row : picked) {
        if (!unique.contains(row))
            unique.push_back(row);
    }
    if (rows)
        *rows = unique;
    return true;
}

int excelRowCopies(const ExcelTable &table, int rowIndex, int fallback)
{
    static const QStringList kCopyHeaders = {
        QStringLiteral("份数"), QStringLiteral("打印份数"), QStringLiteral("数量"),
        QStringLiteral("张数"), QStringLiteral("copies"), QStringLiteral("qty"),
    };
    if (rowIndex < 0 || rowIndex >= table.rows.size())
        return fallback;
    const QStringList &row = table.rows.at(rowIndex);
    for (const QString &name : kCopyHeaders) {
        const int column = table.columnIndex(name);
        if (column < 0 || column >= row.size())
            continue;
        bool ok = false;
        const int value = row.at(column).trimmed().toInt(&ok);
        if (ok && value > 0)
            return qBound(1, value, 9999);
    }
    return fallback;
}
