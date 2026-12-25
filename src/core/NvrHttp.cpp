#include "NvrHttp.h"

#include <QCryptographicHash>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QUrlQuery>

using bc::Error;

// Walks nested objects; anything missing reads as undefined.
static QJsonValue get(QJsonValue v, std::initializer_list<const char *> path)
{
    for (const char *k : path)
        v = v.toObject().value(QLatin1StringView(k));
    return v;
}

NvrHttp::NvrHttp(const bc::Endpoint &ep, const QByteArray &pinned) : m_ep(ep), m_cert(pinned) {}

NvrHttp::~NvrHttp()
{
    if (m_token.isEmpty())
        return;
    try {
        post(QStringLiteral("Logout"), {}, 0);
    } catch (const Error &) {
    }
}

QJsonObject NvrHttp::post(const QString &command, const QJsonObject &param, int action)
{
    QUrl url;
    url.setScheme(QStringLiteral("https"));
    url.setHost(m_ep.host);
    url.setPath(QStringLiteral("/cgi-bin/api.cgi"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("cmd"), command);
    if (!m_token.isEmpty())
        q.addQueryItem(QStringLiteral("token"), m_token);
    url.setQuery(q);
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(20000);

    QNetworkAccessManager net;
    const QByteArray body = QJsonDocument(QJsonArray{QJsonObject{{"cmd", command}, {"action", action}, {"param", param}}}).toJson(QJsonDocument::Compact);
    QNetworkReply *reply = net.post(req, body);
    bool changed = false;
    // These devices sign their own certificate, so remember the first one and insist on it afterwards.
    QObject::connect(reply, &QNetworkReply::sslErrors, reply, [&](const QList<QSslError> &) {
        const QByteArray seen = reply->sslConfiguration().peerCertificate().digest(QCryptographicHash::Sha256).toHex();
        if (m_cert.isEmpty())
            m_cert = seen;
        if (seen == m_cert)
            reply->ignoreSslErrors();
        else
            changed = true;
    });
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    if (changed)
        throw Error(QStringLiteral("The security certificate of %1 has changed. If you didn't reset or replace the device, something else may be answering in its place.").arg(m_ep.host));
    if (reply->error() != QNetworkReply::NoError)
        throw Error(QStringLiteral("Could not reach %1: %2").arg(m_ep.host, reply->errorString().remove(m_token.isEmpty() ? QStringLiteral("\x01") : m_token)));
    const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).array().at(0).toObject();
    if (o.isEmpty())
        throw Error(QStringLiteral("%1 gave an answer that could not be read").arg(m_ep.host));
    return o;
}

void NvrHttp::login()
{
    const QJsonObject r = post(QStringLiteral("Login"),
                               {{"User", QJsonObject{{"Version", "0"}, {"userName", m_ep.user}, {"password", m_ep.password}}}}, 0);
    if (get(r, {"code"}).toInt(-1) != 0)
        throw Error(QStringLiteral("%1 refused the sign-in: %2").arg(m_ep.host, get(r, {"error", "detail"}).toString()));
    m_token = get(r, {"value", "Token", "name"}).toString();
}

QJsonObject NvrHttp::call(const QString &command, const QJsonObject &param, int action)
{
    if (m_token.isEmpty())
        login();
    QJsonObject r = post(command, param, action);
    if (get(r, {"code"}).toInt() != 0 && get(r, {"error", "rspCode"}).toInt() == -6) { // the sign-in expired
        m_token.clear();
        login();
        r = post(command, param, action);
    }
    if (get(r, {"code"}).toInt(-1) != 0)
        throw Error(QStringLiteral("%1: %2").arg(command, get(r, {"error", "detail"}).toString()));
    return get(r, {"value"}).toObject();
}

QString NvrHttp::model() { return get(call(QStringLiteral("GetDevInfo"), {}), {"DevInfo", "model"}).toString(); }

QList<Camera> NvrHttp::cameras()
{
    QList<Camera> out;
    const auto list = get(call(QStringLiteral("GetChannelstatus"), {}), {"status"}).toArray();
    for (const auto &v : list) {
        Camera c{get(v, {"channel"}).toInt(), get(v, {"name"}).toString(), get(v, {"uid"}).toString(), get(v, {"online"}).toInt() == 1};
        if (c.online || !c.uid.isEmpty()) {
            if (c.name.isEmpty())
                c.name = QStringLiteral("Camera %1").arg(c.channel + 1);
            out << c;
        }
    }
    return out;
}

static QJsonObject apiTime(const QDateTime &t)
{
    return {{"year", t.date().year()}, {"mon", t.date().month()}, {"day", t.date().day()},
            {"hour", t.time().hour()}, {"min", t.time().minute()}, {"sec", t.time().second()}};
}

static QDateTime fromApi(const QJsonValue &o)
{
    return QDateTime(QDate(get(o, {"year"}).toInt(), get(o, {"mon"}).toInt(), get(o, {"day"}).toInt()),
                     QTime(get(o, {"hour"}).toInt(), get(o, {"min"}).toInt(), get(o, {"sec"}).toInt()));
}

QList<int> NvrHttp::daysWithFootage(int channel, int year, int month)
{
    const QDate first(year, month, 1);
    const auto r = call(QStringLiteral("Search"),
                        {{"Search", QJsonObject{{"channel", channel}, {"onlyStatus", 1}, {"streamType", "main"},
                                                {"StartTime", apiTime(first.startOfDay())},
                                                {"EndTime", apiTime(QDateTime(first.addMonths(1).addDays(-1), QTime(23, 59, 59)))}}}});
    QList<int> out;
    const auto months = get(r, {"SearchResult", "Status"}).toArray();
    for (const auto &m : months) {
        if (get(m, {"mon"}).toInt() != month || get(m, {"year"}).toInt() != year)
            continue;
        const QString table = get(m, {"table"}).toString();
        for (int i = 0; i < table.size(); ++i)
            if (table[i] == QLatin1Char('1'))
                out << i + 1;
    }
    return out;
}

QList<Span> NvrHttp::footage(int channel, const QDate &day)
{
    const auto r = call(QStringLiteral("Search"),
                        {{"Search", QJsonObject{{"channel", channel}, {"onlyStatus", 0}, {"streamType", "main"},
                                                {"StartTime", apiTime(QDateTime(day, QTime(0, 0)))},
                                                {"EndTime", apiTime(QDateTime(day, QTime(23, 59, 59)))}}}});
    QList<Span> out;
    const auto files = get(r, {"SearchResult", "File"}).toArray();
    for (const auto &f : files) {
        const Span s{fromApi(get(f, {"StartTime"})), fromApi(get(f, {"EndTime"}))};
        if (!s.start.isValid() || !s.end.isValid() || s.end <= s.start)
            continue;
        if (!out.isEmpty() && out.last().end.secsTo(s.start) <= 2)
            out.last().end = qMax(out.last().end, s.end);
        else
            out << s;
    }
    return out;
}
