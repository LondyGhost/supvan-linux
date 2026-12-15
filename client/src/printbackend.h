#pragma once

#include <QByteArray>
#include <QString>

// 原始数据打印后端。两条路径都未经真机验证：
//  - TCP：常见标签打印机监听 9100，直接发送 ZPL/TSPL 字节。
//  - CUPS：以 raw 队列提交，由队列后端原样转发。
bool printRawTcp(const QString &host, quint16 port, const QByteArray &payload,
                 QString *error, int timeoutMs = 5000);

bool printRawCups(const QString &queue, const QByteArray &payload, QString *error);
