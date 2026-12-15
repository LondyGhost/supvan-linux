#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QSize>
#include <QString>

// 界面配色取自用户提供的 SupvanEditor 截图像素取样。
// 这些值只还原"看起来像"，不代表读到了原程序的任何主题定义。
namespace Theme {

inline QColor accent() { return QColor(0x1a, 0x7c, 0xc6); }      // 选中/高亮蓝
inline QColor accentDark() { return QColor(0x12, 0x5e, 0x99); }
inline QColor paneBackground() { return QColor(0xf5, 0xf6, 0xf8); }
inline QColor paneBorder() { return QColor(0xc8, 0xcd, 0xd3); }
inline QColor canvasBackdrop() { return QColor(0xaf, 0xaf, 0xaf); } // IL: Color::FromArgb(175,175,175)
inline QColor labelPaper() { return QColor(0xff, 0xff, 0xff); }
inline QColor rulerBack() { return QColor(0xee, 0xef, 0xf1); }
inline QColor ribbonBack() { return QColor(0xea, 0xf1, 0xf8); }
inline QColor ribbonBand() { return QColor(0xf7, 0xfa, 0xfd); }
inline QColor bannerFrom() { return QColor(0x3f, 0xb2, 0xe6); }
inline QColor bannerTo() { return QColor(0xc9, 0xe9, 0xf7); }
inline QColor warningRed() { return QColor(0xd0, 0x2a, 0x1e); }
inline QColor textColor() { return QColor(0x1f, 0x23, 0x28); }
inline QColor iconStroke() { return QColor(0x3d, 0x45, 0x4f); }

// 原版图标是位图资源；这里用矢量绘制贴近其轮廓，尺寸与线宽按 16px 栅格对齐。
QIcon objectIcon(const QString &id, const QColor &stroke = QColor(), int size = 22);
QPixmap renderObjectIcon(const QString &id, const QColor &stroke, int size);

} // namespace Theme
