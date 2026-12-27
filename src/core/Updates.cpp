// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Updates.h"
#include "NvrHttp.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QVersionNumber>

#ifndef REOSTATION_CHANNEL
#define REOSTATION_CHANNEL "source"
#endif

namespace updates {

static QString tr(const char *s) { return QCoreApplication::translate("Updates", s); }

static QVersionNumber number(QString v)
{
    v = v.trimmed();
    if (v.startsWith(u'v', Qt::CaseInsensitive))
        v.remove(0, 1);
    qsizetype rest = 0;
    const auto n = QVersionNumber::fromString(v, &rest);
    return rest == v.size() && n.segmentCount() >= 2 ? n.normalized() : QVersionNumber(); // nothing like "1.2-beta"
}

bool newer(const QString &version, const QString &than)
{
    const auto a = number(version), b = number(than);
    return !a.isNull() && !b.isNull() && a > b;
}

Release read(const QByteArray &answer)
{
    const QJsonObject o = QJsonDocument::fromJson(answer).object();
    const QString tag = o["tag_name"].toString();
    if (number(tag).isNull())
        throw bc::Error(tr("GitHub's answer couldn't be read. Try again later."));
    Release r;
    r.version = tag.startsWith(u'v', Qt::CaseInsensitive) ? tag.mid(1) : tag;
    // Only ever a page of this project, whatever the answer says.
    const QString page = o["html_url"].toString();
    r.page = QUrl(page.startsWith(home + u'/') ? page : home);
    return r;
}

Release latest()
{
    QNetworkAccessManager net;
    QNetworkRequest q(address);
    q.setTransferTimeout(10000);
    q.setRawHeader("Accept", "application/vnd.github+json");
    q.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("ReoStation")); // GitHub wants one; it says nothing else
    q.setRawHeader("Accept-Language", "en"); // not the user's own
    q.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = net.get(q);
    QEventLoop loop;
    QTimer watch;
    QObject::connect(&watch, &QTimer::timeout, reply, [reply] {
        if (NvrHttp::closing)
            reply->abort();
    });
    watch.start(200);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 404)
        return {};
    if (status == 403 || status == 429)
        throw bc::Error(tr("GitHub is getting too many requests from your network. Try again in an hour."));
    if (reply->error() != QNetworkReply::NoError)
        throw bc::Error(tr("Couldn't reach GitHub. Check your internet connection. %1").arg(reply->errorString()));
    return read(reply->read(1 << 20));
}

Channel channelOf(const QString &built, bool flatpak)
{
    if (built == u"file") // a Flatpak or a package from the releases page
        return Channel::File;
    if (flatpak)
        return Channel::Flatpak;
    return built == u"dnf" ? Channel::Dnf : built == u"apt" ? Channel::Apt : built == u"source" || built.isEmpty() ? Channel::Source : Channel::Package;
}

Channel channel() { return channelOf(QStringLiteral(REOSTATION_CHANNEL), QFile::exists(QStringLiteral("/.flatpak-info"))); }

QString command(Channel c)
{
    switch (c) {
    case Channel::Flatpak: return QStringLiteral("flatpak update io.github.homelabineer.ReoStation");
    case Channel::Dnf: return QStringLiteral("sudo dnf upgrade reostation");
    case Channel::Apt: return QStringLiteral("sudo apt update && sudo apt install --only-upgrade reostation");
    default: return {};
    }
}

}
