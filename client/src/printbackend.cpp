#include "printbackend.h"

#include <QProcess>
#include <QTcpSocket>
#include <QStringList>

bool printRawTcp(const QString &host, quint16 port, const QByteArray &payload,
                 QString *error, int timeoutMs) {
    QTcpSocket socket;
    socket.connectToHost(host, port);
    if (!socket.waitForConnected(timeoutMs)) {
        if (error) *error = QStringLiteral("连接 %1:%2 失败：%3").arg(host).arg(port).arg(socket.errorString());
        return false;
    }
    if (socket.write(payload) != payload.size()) {
        if (error) *error = QStringLiteral("发送数据不完整");
        socket.abort();
        return false;
    }
    if (!socket.waitForBytesWritten(timeoutMs)) {
        if (error) *error = QStringLiteral("写超时：%1").arg(socket.errorString());
        socket.abort();
        return false;
    }
    socket.disconnectFromHost();
    if (socket.state() != QAbstractSocket::UnconnectedState)
        socket.waitForDisconnected(timeoutMs);
    return true;
}

bool printRawCups(const QString &queue, const QByteArray &payload, QString *error) {
    QProcess lp;
    lp.start(QStringLiteral("lp"),
             {QStringLiteral("-d"), queue, QStringLiteral("-o"), QStringLiteral("raw"), QStringLiteral("-")});
    if (!lp.waitForStarted(5000)) {
        if (error) *error = QStringLiteral("无法启动 lp：%1").arg(lp.errorString());
        return false;
    }
    lp.write(payload);
    lp.closeWriteChannel();
    if (!lp.waitForFinished(30000)) {
        if (error) *error = QStringLiteral("lp 超时");
        lp.kill();
        return false;
    }
    if (lp.exitCode() != 0) {
        if (error) *error = QStringLiteral("lp 失败：%1")
                                .arg(QString::fromLocal8Bit(lp.readAllStandardError()).trimmed());
        return false;
    }
    return true;
}
