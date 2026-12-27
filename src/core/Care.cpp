// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Care.h"
#include "Devices.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QRegularExpression>

namespace care {

static QString tr(const char *s) { return QCoreApplication::translate("Care", s); }

QList<User> users(NvrHttp &http, const QString &self)
{
    QList<User> out;
    for (const auto &v : http.read(QStringLiteral("GetUser"), {}).value.value(QStringLiteral("User")).toArray()) {
        const QJsonObject o = v.toObject();
        if (const QString n = o.value(QStringLiteral("userName")).toString(); !n.isEmpty())
            out << User{n, o.value(QStringLiteral("level")).toString() == u"admin", n == self};
    }
    return out;
}

QString nameProblem(const QString &name, const QList<User> &there)
{
    static const QRegularExpression fine(QStringLiteral("^[A-Za-z0-9._@-]{1,31}$"));
    if (name.isEmpty())
        return tr("Enter a username.");
    if (!fine.match(name).hasMatch())
        return tr("Use up to 31 characters: letters, numbers, periods, hyphens, underscores and @.");
    for (const User &u : there)
        if (!u.name.compare(name, Qt::CaseInsensitive))
            return tr("That username is already in use. Choose another.");
    return {};
}

QString passwordProblem(const QString &p)
{
    return p.size() < 6 ? tr("Use at least 6 characters.") : p.size() > 31 ? tr("Use no more than 31 characters.") : QString();
}

void addUser(NvrHttp &http, const QString &name, const QString &password, bool admin)
{
    http.write(QStringLiteral("AddUser"), {{"User", QJsonObject{{"userName", name}, {"password", password}, {"level", admin ? "admin" : "guest"}}}});
}

void removeUser(NvrHttp &http, const QString &name)
{
    http.write(QStringLiteral("DelUser"), {{"User", QJsonObject{{"userName", name}}}});
}

void eraseDisk(NvrHttp &http, int number)
{
    if (number < 1)
        throw bc::Error(tr("The device didn't say which disk this is, so nothing was erased."));
    http.write(QStringLiteral("Format"), {{"HddInfo", QJsonObject{{"id", QJsonArray{number - 1}}}}});
}

Update findUpdate(NvrHttp &http)
{
    // Older firmware says 0 or 1, newer may tell more.
    const QJsonValue v = http.read(QStringLiteral("CheckFirmware"), {}).value.value(QStringLiteral("newFirmware"));
    if (v.isString())
        return {!v.toString().isEmpty(), v.toString()};
    if (v.isObject()) {
        const QJsonObject o = v.toObject();
        for (const char *k : {"firmVer", "version", "newVersion"})
            if (const QString s = o.value(QLatin1StringView(k)).toString(); !s.isEmpty())
                return {true, s};
        return {!o.isEmpty(), {}};
    }
    return {v.toInt() != 0, {}};
}

void startUpdate(NvrHttp &http) { http.write(QStringLiteral("UpgradeOnline"), {}); }

int updateProgress(NvrHttp &http)
{
    try {
        const QJsonObject s = http.read(QStringLiteral("UpgradeStatus"), {}).value.value(QStringLiteral("Status")).toObject();
        return s.contains(QStringLiteral("Persent")) ? qBound(0, s.value(QStringLiteral("Persent")).toInt(), 100) : -1; // its spelling
    } catch (const NvrHttp::Refused &) {
        return -1;
    }
}

void restart(NvrHttp &http) { http.write(QStringLiteral("Reboot"), {}); }

static QString between(const QByteArray &xml, const char *name)
{
    const QByteArray open = QByteArray("<") + name + '>';
    const auto a = xml.indexOf(open), b = a < 0 ? -1 : xml.indexOf(QByteArray("</") + name + '>', a);
    return b < 0 ? QString() : QString::fromUtf8(xml.mid(a + open.size(), b - a - open.size())).trimmed();
}

static bool passesOn(bc::Session &s, int channel)
{
    const QByteArray all = s.request(199, -1, {});
    // One item for each camera; there are others in it that aren't about cameras.
    const auto at = all.indexOf("<chnID>" + QByteArray::number(devices::wire(channel)) + "</chnID>");
    if (channel < 0 || at < 0)
        return false;
    const auto next = all.indexOf("<chnID>", at + 7);
    return between(all.mid(at, next < 0 ? -1 : next - at), "reboot").toInt() > 0;
}

static void order(bc::Session &s, int channel)
{
    if (NvrHttp::readOnly)
        throw bc::Error(tr("Changing settings is turned off"));
    try {
        s.request(23, channel, {}, 8000);
    } catch (const bc::Busy &) { // gone before it could say yes
    }
}

bool passesRestartOn(const bc::Endpoint &recorder, int channel)
{
    bc::Session s(recorder);
    s.login();
    return passesOn(s, channel);
}

void restartCamera(const bc::Endpoint &recorder, int channel)
{
    bc::Session s(recorder);
    s.login();
    if (!passesOn(s, channel)) // without a camera's number it would restart itself
        throw bc::Error(tr("This recorder can't restart its cameras."));
    order(s, channel);
}

void restartDirectly(const bc::Endpoint &camera, const QString &uid)
{
    bc::Session s(camera);
    s.login();
    const auto ask = [&s](quint32 command, const char *name) {
        try {
            return between(s.request(command, -1, {}, 8000), name);
        } catch (const bc::Refused &) {
            return QString();
        }
    };
    const QString own = ask(114, "uid"), type = ask(80, "type");
    if (type.contains(u"NVR") || type.contains(u"RLN") || type.contains(u"HUB", Qt::CaseInsensitive))
        throw bc::Error(tr("%1 is a recorder. Nothing was restarted. Enter the camera's own address.").arg(camera.host));
    if (uid.isEmpty() || own.isEmpty())
        throw bc::Error(tr("ReoStation couldn't confirm that %1 is the right camera, so nothing was restarted. Check the address.").arg(camera.host));
    if (own.compare(uid, Qt::CaseInsensitive))
        throw bc::Error(tr("%1 is a different camera. Nothing was restarted. Check the address.").arg(camera.host));
    order(s, -1);
}

} // namespace care
