#include "Care.h"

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
        return tr("Give the user a name.");
    if (!fine.match(name).hasMatch())
        return tr("Use up to 31 letters, digits, dots, dashes or underscores.");
    for (const User &u : there)
        if (!u.name.compare(name, Qt::CaseInsensitive))
            return tr("There already is a user with this name.");
    return {};
}

QString passwordProblem(const QString &p)
{
    return p.size() < 6 ? tr("The password needs at least 6 characters.") : p.size() > 31 ? tr("The password can have 31 characters at most.") : QString();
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
        throw bc::Error(tr("The device doesn't say which disk that is."));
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

} // namespace care
