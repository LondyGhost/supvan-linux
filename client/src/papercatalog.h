#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>

// 介质预设：字段名来自 SupvanEditor 静态证据中的 JSON 字面量。
// 单位（毫米）与枚举含义是基于数值范围的推断，未经样例或设备确认。
struct PaperPadding {
    double top = 0;
    double bottom = 0;
    double left = 0;
    double right = 0;
};

struct PaperPreset {
    int paperType = 0;
    double tapeWidthMm = 0;
    double tapeLengthMm = 0;
    PaperPadding padding;
    QString backgroundImg;
    double dieCutGap = 0;
    bool hasDieCutGap = false;
    int paperDirection = 0;
    int orientation = 0;
    // 尾巴长度（mm，0 = 没有尾巴）：T51021「38mm 标签 + 40mm 尾巴」这类旗形线材标。
    double tapeTailLength = 0;
    QString matColor;
    // 拼接（设置对话框「布局」页，反编译 PageSettingsForm 写回 GeneralModel 那组）：
    // 垂直/水平数量 1..8 与间距 mm。papers.json 无该键 → 默认 1 个 / 0 间距
    //（= 真模板 ModelJson 的 VCount=1/HCount=1/VSpace=0/HSpace=0）。
    // 画布多联绘制与打印分切本轮不接，只落字段随 .sef ModelJson 往返（文档已注明）。
    int vCount = 1;
    double vSpaceMm = 0;
    int hCount = 1;
    double hSpaceMm = 0;
    QString label() const;
};

// 读取 papers.json（{presets:[...]}）。失败时返回空并写 error。
QVector<PaperPreset> loadPaperCatalog(const QString &path, QString *error);
