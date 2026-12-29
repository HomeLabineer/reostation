// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "OnlyOne.h"

#include <QCryptographicHash>
#include <QLocalSocket>
#include <QStandardPaths>

QString OnlyOne::name()
{
    const QByteArray settings = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation).toUtf8();
    const QString own = QStringLiteral("reostation-") + QString::fromLatin1(QCryptographicHash::hash(settings, QCryptographicHash::Sha256).toHex().left(10));
#ifdef Q_OS_WIN // a name for a pipe, not a file
    return own;
#else
    // In a Flatpak only this folder is the same for every start.
    const QString id = qEnvironmentVariable("FLATPAK_ID");
    return QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + (id.isEmpty() ? QString() : QStringLiteral("/app/") + id) + u'/' + own;
#endif
}

bool OnlyOne::wake(const QString &name, const QByteArray &token)
{
    QLocalSocket s;
    s.connectToServer(name);
    if (!s.waitForConnected(500))
        return false;
    s.write("show " + token + '\n');
    s.waitForBytesWritten(1000);
    return s.waitForReadyRead(2000); // no answer: it hangs, so open a window after all
}

bool OnlyOne::claim(const QString &name, const std::function<void(const QByteArray &)> &woken)
{
    setSocketOptions(UserAccessOption);
    connect(this, &QLocalServer::newConnection, this, [this, woken] {
        while (QLocalSocket *s = nextPendingConnection()) {
            connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            const auto read = [s, woken] {
                if (!s->canReadLine())
                    return;
                const QByteArray line = s->readLine(4096).trimmed();
                s->write("ok\n");
                s->flush();
                if (line.startsWith("show"))
                    woken(line.mid(5));
            };
            connect(s, &QLocalSocket::readyRead, s, read);
            read();
        }
    });
    removeServer(name); // left behind by a crash; a living one would have answered
    return listen(name);
}

void OnlyOne::release()
{
    disconnect(this, &QLocalServer::newConnection, this, nullptr);
    close();
    const auto waiting = findChildren<QLocalSocket *>();
    for (QLocalSocket *s : waiting) { // unanswered, so the other one opens a window itself
        s->disconnect();
        s->abort();
        s->deleteLater();
    }
}
