// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NvrHttp.h"
#include "Devices.h"
#include "Recordings.h"
#include "Report.h"

#include <QSet>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QTimer>
#include <QTimeZone>
#include <QUrlQuery>
#include <memory>
#include <utility>

using bc::Error;

// Walks nested objects; anything missing reads as undefined.
static QJsonValue get(QJsonValue v, std::initializer_list<const char *> path)
{
    for (const char *k : path)
        v = v.toObject().value(QLatin1StringView(k));
    return v;
}

// The recorder has few places for sign-ins and keeps an abandoned one for up to an hour, so the
// whole program shares one, and signOut() gives it back.
struct SignIn {
    bc::Endpoint ep;
    QByteArray cert;
    QString token;
};
static QMutex signInMutex; // for the lists, never held while a device is asked
static QHash<QString, SignIn> signIns;
static QHash<QString, std::shared_ptr<QMutex>> turns; // one signs in at a time, but at each device: one that is silent doesn't hold up the others

NvrHttp::NvrHttp(const bc::Endpoint &ep, const QByteArray &pinned) : m_ep(ep), m_cert(pinned) {}

QString NvrHttp::key() const { return QStringLiteral("%1@%2:%3").arg(m_ep.user, m_ep.host).arg(m_ep.webPort); }

void NvrHttp::signOut()
{
    QMutexLocker lock(&signInMutex);
    const auto before = turns;
    lock.unlock();
    for (const auto &turn : before) // whoever is still signing in leaves something to sign out of
        QMutexLocker over(turn.get());
    lock.relock();
    const auto all = std::exchange(signIns, {});
    lock.unlock();
    closing = false; // the goodbye still has to get through
    for (const SignIn &s : all) {
        NvrHttp http(s.ep, s.cert);
        http.m_token = s.token;
        try {
            http.post(QStringLiteral("Logout"), {}, 0, 3000);
        } catch (const Error &) {
        }
    }
}

QJsonObject NvrHttp::post(const QString &command, const QJsonObject &param, int action, int timeoutMs)
{
    if (standIn)
        return standIn(command, param);
    QUrl url;
    url.setScheme(QStringLiteral("https"));
    url.setHost(m_ep.host);
    if (m_ep.webPort != 443)
        url.setPort(m_ep.webPort);
    url.setPath(QStringLiteral("/cgi-bin/api.cgi"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("cmd"), command);
    if (!m_token.isEmpty())
        q.addQueryItem(QStringLiteral("token"), m_token);
    url.setQuery(q);
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(timeoutMs);

    QNetworkAccessManager net;
    net.setProxy(QNetworkProxy::NoProxy); // the device is on this network, and its password is for nobody in between
    const QByteArray body = QJsonDocument(QJsonArray{QJsonObject{{"cmd", command}, {"action", action}, {"param", param}}}).toJson(QJsonDocument::Compact);
    QNetworkReply *reply = net.post(req, body);
    bool changed = false;
    // These devices sign their own certificate, so remember the first one and insist on it afterwards.
    // Also on one the system would trust: only this one belongs to the device.
    const auto known = [&] {
        const QByteArray seen = reply->sslConfiguration().peerCertificate().digest(QCryptographicHash::Sha256).toHex();
        if (m_cert.isEmpty())
            m_cert = seen;
        changed |= seen != m_cert;
        return seen == m_cert;
    };
    QObject::connect(reply, &QNetworkReply::sslErrors, reply, [&](const QList<QSslError> &) {
        if (known())
            reply->ignoreSslErrors();
    });
    // Nothing has been sent yet at this point, no password either.
    QObject::connect(reply, &QNetworkReply::encrypted, reply, [&] {
        if (!known())
            reply->abort();
    });
    // Real answers are a few kB. One without end must not fill the memory.
    bool flood = false;
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [&] {
        if (reply->bytesAvailable() > 32'000'000) {
            flood = true;
            reply->abort();
        }
    });
    QEventLoop loop;
    QTimer watch;
    QObject::connect(&watch, &QTimer::timeout, reply, [reply] {
        if (closing)
            reply->abort();
    });
    watch.start(200);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    if (changed)
        throw CertificateChanged(QStringLiteral("The security certificate of %1 has changed. If you didn't reset or replace the device, something else may be answering in its place.").arg(m_ep.host));
    if (flood)
        throw Error(QStringLiteral("Couldn't read the response from %1. Try again").arg(m_ep.host));
    if (reply->error() == QNetworkReply::SslHandshakeFailedError || reply->error() == QNetworkReply::UnknownNetworkError) {
        // Firmware from years ago uses keys or versions that today's systems turn down, and for good reason.
        const QString why = reply->errorString();
        for (const char *sign : {"too small", "unsupported protocol", "protocol version", "no protocols available", "legacy sigalg", "wrong signature type", "no shared cipher", "handshake failure"})
            if (why.contains(QLatin1StringView(sign), Qt::CaseInsensitive))
                throw bc::Outdated(bc::outdated(m_ep.host));
    }
    if (reply->error() != QNetworkReply::NoError)
        throw Error(QStringLiteral("Couldn't connect to %1. Check the address. %2").arg(m_ep.host, reply->errorString().remove(m_token.isEmpty() ? QStringLiteral("\x01") : m_token)));
    const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).array().at(0).toObject();
    if (o.isEmpty())
        throw Error(QStringLiteral("Couldn't read the response from %1. Try again").arg(m_ep.host));
    return o;
}

// Signs in unless another part of the program already has, or has done so again since `expired`.
void NvrHttp::login(const QString &expired)
{
    QMutexLocker lock(&signInMutex);
    auto &mine = turns[key()];
    if (!mine)
        mine = std::make_shared<QMutex>();
    const auto turn = mine;
    lock.unlock();
    const QMutexLocker waited(turn.get());
    lock.relock();
    const SignIn known = signIns.value(key());
    lock.unlock();
    // A new password has to prove itself.
    if (!known.token.isEmpty() && known.token != expired && known.ep.password == m_ep.password) {
        if (m_cert.isEmpty())
            m_cert = known.cert;
        m_token = known.token;
        return;
    }
    if (bc::rejected(m_ep))
        throw bc::rejection(m_ep);
    m_token.clear();
    const QJsonObject r = post(QStringLiteral("Login"),
                               {{"User", QJsonObject{{"Version", "0"}, {"userName", m_ep.user}, {"password", m_ep.password}}}}, 0);
    if (get(r, {"code"}).toInt(-1) != 0) {
        const QString why = get(r, {"error", "detail"}).toString();
        if (why.contains(QStringLiteral("max session")))
            throw Error(QStringLiteral("%1 has too many people or programs signed in. Close one, or wait up to an hour for old ones to expire.").arg(m_ep.host));
        if (const QString w = why.toLower(); get(r, {"error", "rspCode"}).toInt() == -7 || w.contains(u"password") || w.contains(u"login") || w.contains(u"user") || w.contains(u"lock")) {
            bc::setRejected(m_ep, true);
            throw bc::rejection(m_ep);
        }
        throw Error(QStringLiteral("Couldn't sign in to %1. %2").arg(m_ep.host, why));
    }
    m_token = get(r, {"value", "Token", "name"}).toString();
    lock.relock();
    signIns[key()] = {m_ep, m_cert, m_token};
}

QJsonObject NvrHttp::call(const QString &command, const QJsonObject &param, int action)
{
    return get(ask(command, param, action), {"value"}).toObject();
}

NvrHttp::Setting NvrHttp::read(const QString &command, const QJsonObject &param)
{
    const QJsonObject r = ask(command, param, 1);
    return {get(r, {"value"}).toObject(), get(r, {"range"}).toObject()};
}

void NvrHttp::write(const QString &command, const QJsonObject &param)
{
    if (readOnly)
        throw Error(QStringLiteral("Changing settings is turned off"));
    ask(command, param, 0);
}

QJsonObject NvrHttp::abilities(int channel)
{
    return allAbilities().at(devices::wire(channel)).toObject();
}

QJsonArray NvrHttp::allAbilities()
{
    return get(call(QStringLiteral("GetAbility"), {{"User", QJsonObject{{"userName", m_ep.user}}}}), {"Ability", "abilityChn"}).toArray();
}

QHash<int, int> NvrHttp::recognises()
{
    const auto a = call(QStringLiteral("GetAbility"), {{"User", QJsonObject{{"userName", m_ep.user}}}});
    const QJsonArray all = get(a, {"Ability", "abilityChn"}).toArray();
    QHash<int, int> out;
    for (int ch = 0; ch < all.size(); ++ch) {
        const QJsonObject c = all.at(ch).toObject();
        const auto can = [&](const char *name) { return c[QLatin1StringView(name)].toObject()["permit"].toInt() > 0; };
        if (c.isEmpty())
            continue;
        out[ch] = (can("supportAiPeople") ? int(Detection::Person) : 0) | (can("supportAiVehicle") ? int(Detection::Vehicle) : 0)
            | (can("supportAiDogCat") || can("supportAiAnimal") ? int(Detection::Animal) : 0);
    }
    return out;
}

// The camera numbers in it as this recorder counts them.
static QJsonObject wired(QJsonObject o)
{
    for (auto i = o.begin(); i != o.end(); ++i)
        if (i.key() == u"channel" && i->isDouble())
            *i = devices::wire(i->toInt());
        else if (i->isObject())
            *i = wired(i->toObject());
    return o;
}

QJsonObject NvrHttp::ask(const QString &command, const QJsonObject &given, int action)
{
    const QJsonObject param = wired(given);
    if (closing)
        throw bc::Cancelled();
    try {
        return answer(command, param, action);
    } catch (const bc::Cancelled &) {
        throw;
    } catch (const Error &e) {
        const QString t = QString::fromUtf8(e.what());
        logbook::add(QStringLiteral("web"), t.startsWith(command) ? t : QStringLiteral("%1: %2").arg(command, t));
        throw;
    }
}

QJsonObject NvrHttp::answer(const QString &command, const QJsonObject &param, int action)
{
    if (m_token.isEmpty())
        login();
    QJsonObject r = post(command, param, action);
    if (get(r, {"code"}).toInt() != 0 && get(r, {"error", "rspCode"}).toInt() == -6) { // the sign-in expired
        login(m_token);
        r = post(command, param, action);
    }
    if (get(r, {"code"}).toInt(-1) != 0)
        throw Refused(QStringLiteral("%1: %2").arg(command, get(r, {"error", "detail"}).toString()));
    return r;
}

NvrHttp::About NvrHttp::about()
{
    const auto d = get(call(QStringLiteral("GetDevInfo"), {}), {"DevInfo"});
    About a{get(d, {"model"}).toString(), get(d, {"name"}).toString(), true, qMax(1, get(d, {"channelNum"}).toInt())};
    for (const char *k : {"type", "exactType"})
        if (const QString t = get(d, {k}).toString(); t.contains(u"NVR") || t.contains(u"HUB"))
            a.single = false;
    return a;
}

void NvrHttp::openWeb(const bc::Endpoint &ep)
{
    if (readOnly)
        throw Error(QStringLiteral("Changing settings is turned off"));
    bc::Session s(ep);
    s.login();
    s.request(36, -1, "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<body>\n<HttpsPort version=\"1.1\">\n<enable>1</enable>\n</HttpsPort>\n</body>");
}

qint64 secondsAhead(const QDate &date, const QTime &time, const QDateTime &asked, const QDateTime &answered)
{
    // All read as if there were no time zones, or an hour that this one skips would move.
    const auto shown = [](const QDateTime &t) { return QDateTime(t.date(), t.time(), QTimeZone::UTC); };
    const QDateTime there(date, time, QTimeZone::UTC);
    if (!there.isValid())
        return 0;
    const qint64 a = shown(asked).secsTo(there), b = shown(answered).secsTo(there);
    return a < 0 && b < 0 ? qMax(a, b) : a > 0 && b > 0 ? qMin(a, b) : 0;
}

qint64 NvrHttp::ahead()
{
    if (m_token.isEmpty())
        login(); // so that its time doesn't count
    const QDateTime asked = QDateTime::currentDateTime();
    const auto t = get(call(QStringLiteral("GetTime"), {}), {"Time"});
    return secondsAhead(QDate(get(t, {"year"}).toInt(), get(t, {"mon"}).toInt(), get(t, {"day"}).toInt()),
                        QTime(get(t, {"hour"}).toInt(), get(t, {"min"}).toInt(), get(t, {"sec"}).toInt()), asked, QDateTime::currentDateTime());
}

RecorderInfo NvrHttp::recorder()
{
    RecorderInfo r;
    const auto d = get(call(QStringLiteral("GetDevInfo"), {}), {"DevInfo"});
    r.model = get(d, {"model"}).toString();
    r.firmware = get(d, {"firmVer"}).toString();
    r.hardware = get(d, {"hardVer"}).toString();
    r.ahead = ahead();
    QJsonArray disks;
    try {
        disks = get(call(QStringLiteral("GetHddInfo"), {}), {"HddInfo"}).toArray();
    } catch (const Refused &) { // no place for a memory card
    }
    QSet<int> numbers;
    for (const auto &v : std::as_const(disks)) { // sizes come in MiB
        // Without a number of its own it can be shown, but not erased: the wrong one would be.
        const QJsonValue n = get(v, {"number"});
        const bool sure = n.isDouble() && n.toInt(-1) >= 0 && n.toInt() < 64 && !numbers.contains(n.toInt());
        if (sure)
            numbers << n.toInt();
        r.disks << Disk{sure ? n.toInt() + 1 : 0, get(v, {"capacity"}).toDouble() * 1.048576e-3, get(v, {"size"}).toDouble() * 1.048576e-3,
                        get(v, {"mount"}).toInt() == 1 && get(v, {"format"}).toInt() == 1};
    }
    return r;
}

CameraInfo NvrHttp::camera(int channel)
{
    CameraInfo c;
    c.channel = channel;
    const QJsonObject which{{"channel", channel}};
    try {
        const auto type = call(QStringLiteral("GetChnTypeInfo"), which);
        c.model = get(type, {"typeInfo"}).toString();
        c.firmware = get(type, {"firmVer"}).toString();
    } catch (const Refused &) { // a camera on its own has nobody to tell apart
        const auto d = get(call(QStringLiteral("GetDevInfo"), {}), {"DevInfo"});
        c.model = get(d, {"model"}).toString();
        c.firmware = get(d, {"firmVer"}).toString();
    }
    const auto e = get(call(QStringLiteral("GetEnc"), which), {"Enc", "mainStream"});
    c.codec = get(e, {"vType"}).toString().toUpper();
    c.size = QSize(get(e, {"width"}).toInt(), get(e, {"height"}).toInt());
    c.fps = get(e, {"frameRate"}).toInt();
    c.kbps = get(e, {"bitRate"}).toInt();
    return c;
}

QList<Camera> firstLenses(const QList<Camera> &all)
{
    QList<Camera> out;
    for (const Camera &c : all)
        if (!devices::secondLens(c.channel))
            out << c;
    return out;
}

QList<Camera> NvrHttp::cameras()
{
    QList<Camera> out;
    QJsonArray can;
    const auto first = bodies();
    try {
        can = get(call(QStringLiteral("GetAbility"), {{"User", QJsonObject{{"userName", m_ep.user}}}}), {"Ability", "abilityChn"}).toArray();
    } catch (const Refused &) {
    }
    for (const Camera &c : first) {
        out << c;
        out.last().battery = get(can.at(c.channel), {"battery", "ver"}).toInt() > 0 || get(can.at(c.channel), {"supportBattery", "ver"}).toInt() > 0;
        if (c.online && get(can.at(c.channel), {"supportAutoTrackStream", "ver"}).toInt() > 0)
            out << Camera{c.channel + devices::Lens, QStringLiteral("%1 zoom").arg(c.name), c.uid, true, out.last().battery};
    }
    return out;
}

QHash<int, bool> NvrHttp::online()
{
    QHash<int, bool> out;
    try {
        for (const auto &v : get(call(QStringLiteral("GetChannelstatus"), {}), {"status"}).toArray())
            if (const int n = get(v, {"channel"}).toInt(-1); n >= 0 && n < devices::Lens)
                out[n] = get(v, {"online"}).toInt() == 1;
    } catch (const Refused &) { // a camera on its own: it has just answered
    }
    return out;
}

QList<Camera> NvrHttp::bodies()
{
    QList<Camera> out;
    if (const About a = about(); a.single) {
        // It has no list to ask for: it is the camera.
        QString uid;
        try {
            uid = get(call(QStringLiteral("GetP2p"), {}), {"P2p", "uid"}).toString();
        } catch (const Refused &) {
        }
        for (int i = 0; i < a.channels; ++i)
            out << Camera{i, a.name.isEmpty() ? a.model : a.channels > 1 ? QStringLiteral("%1 %2").arg(a.name).arg(i + 1) : a.name, uid, true};
        return out;
    }
    const auto list = get(call(QStringLiteral("GetChannelstatus"), {}), {"status"}).toArray();
    QSet<int> channels;
    for (const auto &v : list) {
        const QJsonValue n = get(v, {"channel"});
        // A number that makes no sense would point at another camera, even on another recorder.
        if (!n.isDouble() || n.toInt(-1) < 0 || n.toInt() >= devices::Lens || channels.contains(n.toInt()))
            continue;
        channels << n.toInt();
        Camera c{n.toInt(), get(v, {"name"}).toString(), get(v, {"uid"}).toString(), get(v, {"online"}).toInt() == 1};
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
        Span s{fromApi(get(f, {"StartTime"})), fromApi(get(f, {"EndTime"}))};
        // In autumn an hour comes twice, and the end can seem to lie before the start.
        if (s.start.isValid() && s.end.isValid() && s.end <= s.start && s.start.date().startOfDay().secsTo(s.start.date().addDays(1).startOfDay()) > 86400)
            s.end = s.end.addSecs(3600);
        if (!s.start.isValid() || !s.end.isValid() || s.end <= s.start)
            continue;
        if (!out.isEmpty() && out.last().end.secsTo(s.start) <= 2)
            out.last().end = qMax(out.last().end, s.end);
        else
            out << s;
    }
    return out;
}
