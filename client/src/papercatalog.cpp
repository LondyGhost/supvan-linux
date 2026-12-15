#include "papercatalog.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>

QString PaperPreset::label() const {
    return QStringLiteral("PaperType %1 / %2 mm x %3 mm")
        .arg(paperType)
        .arg(tapeWidthMm)
        .arg(tapeLengthMm);
}

namespace {

double num(const QJsonObject &o, const char *key, double fallback = 0) {
    const QJsonValue v = o.value(QLatin1String(key));
    return v.isDouble() ? v.toDouble() : fallback;
}

} // namespace

QVector<PaperPreset> loadPaperCatalog(const QString &path, QString *error) {
    QVector<PaperPreset> presets;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("无法打开介质目录：%1").arg(path);
        return presets;
    }
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) *error = QStringLiteral("介质目录 JSON 无效：%1").arg(parseError.errorString());
        return presets;
    }
    const QJsonArray items = doc.object().value(QStringLiteral("presets")).toArray();
    presets.reserve(items.size());
    for (const QJsonValue &item : items) {
        const QJsonObject o = item.toObject();
        PaperPreset p;
        p.paperType = static_cast<int>(num(o, "paperType"));
        p.tapeWidthMm = num(o, "tapeWidthMm");
        p.tapeLengthMm = num(o, "tapeLengthMm");
        const QJsonObject pad = o.value(QStringLiteral("padding")).toObject();
        p.padding.top = num(pad, "top");
        p.padding.bottom = num(pad, "bottom");
        p.padding.left = num(pad, "left");
        p.padding.right = num(pad, "right");
        p.backgroundImg = o.value(QStringLiteral("backgroundImg")).toString();
        if (o.value(QStringLiteral("dieCutGap")).isDouble()) {
            p.hasDieCutGap = true;
            p.dieCutGap = num(o, "dieCutGap");
        }
        p.paperDirection = static_cast<int>(num(o, "paperDirection"));
        // 尾巴长度（T51021 那种「38mm 标签 + 40mm 尾巴」的旗形线材标）：原版
        // PageModel.ModelJson.TapeTailLength，用来判断要不要每张都做耗材复位。
        p.tapeTailLength = num(o, "tapeTailLength");
        p.orientation = static_cast<int>(num(o, "orientation"));
        p.matColor = o.value(QStringLiteral("matColor")).toString();
        // 拼接四值（设置对话框写回 GeneralModel 的那组；papers.json 无键 = 默认）。
        p.vCount = qMax(1, static_cast<int>(num(o, "vCount")));
        p.vSpaceMm = num(o, "vSpace");
        p.hCount = qMax(1, static_cast<int>(num(o, "hCount")));
        p.hSpaceMm = num(o, "hSpace");
        if (p.tapeWidthMm > 0) presets.append(p);
    }
    if (presets.isEmpty() && error) *error = QStringLiteral("介质目录为空");
    return presets;
}
