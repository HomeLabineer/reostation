// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Find.h"
#include "BcSession.h"

#include <QHostAddress>
#include <QMutex>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QSet>
#include <QThreadPool>
#include <atomic>

namespace find {

static bool isPrivate(quint32 v4)
{
    return v4 >> 24 == 10 || v4 >> 20 == 0xac1 || v4 >> 16 == 0xc0a8 || v4 >> 24 == 127;
}

QString network(const QString &typed)
{
    static const QRegularExpression form(QStringLiteral("^(\\d{1,3}\\.\\d{1,3}\\.\\d{1,3})(\\.\\d{0,3})?$"));
    const auto m = form.match(typed.trimmed());
    if (!m.hasMatch())
        return {};
    const QHostAddress a(m.captured(1) + QStringLiteral(".1"));
    return !a.isNull() && isPrivate(a.toIPv4Address()) ? m.captured(1) : QString();
}

QStringList networks(const QStringList &known)
{
    QStringList out;
    for (const auto &i : QNetworkInterface::allInterfaces()) {
        // Networks that programs on this computer made for themselves have no cameras on them.
        static const QRegularExpression own(QStringLiteral("^(docker|br-|virbr|veth|vboxnet|vmnet|podman|cni|lxc|lxd|waydroid|tun|wg|tailscale)"));
        if (!i.flags().testFlag(QNetworkInterface::IsUp) || i.flags().testFlag(QNetworkInterface::IsLoopBack) || i.name().contains(own))
            continue;
        for (const auto &e : i.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol)
                out << network(e.ip().toString());
    }
    for (const QString &k : known)
        out << network(k);
    out.removeAll(QString());
    out.removeDuplicates();
    return out;
}

QStringList devices(const QStringList &networks, const std::function<bool(double)> &progress)
{
    QThreadPool pool;
    pool.setMaxThreadCount(64); // they only wait
    QMutex mutex;
    QStringList found;
    std::atomic<bool> stopped{false};
    int done = 0;
    const int all = int(networks.size()) * last;
    for (const QString &n : networks)
        for (int i = 1; i <= last; ++i)
            pool.start([&, address = QStringLiteral("%1.%2").arg(n).arg(i)] {
                const bool yes = !stopped && bc::answers(address, port, 700);
                QMutexLocker lock(&mutex);
                if (yes)
                    found << address;
                if (!progress(double(++done) / all))
                    stopped = true;
            });
    pool.waitForDone();
    std::sort(found.begin(), found.end(), [](const QString &a, const QString &b) { return QHostAddress(a).toIPv4Address() < QHostAddress(b).toIPv4Address(); });
    return found;
}

}
