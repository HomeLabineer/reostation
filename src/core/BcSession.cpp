// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "BcSession.h"
#include "Devices.h"
#include "BcCodec.h"

#include <memory>
#include <utility>
#include <QScopeGuard>
#include <QMutex>
#include <QHash>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QNetworkProxy>
#include <QTimer>

namespace bc {

static QByteArray tag(const QByteArray &xml, const char *name)
{
    const QByteArray open = QByteArray("<") + name + '>', close = QByteArray("</") + name + '>';
    const auto a = xml.indexOf(open);
    if (a < 0)
        return {};
    const auto b = xml.indexOf(close, a);
    return b < 0 ? QByteArray() : xml.mid(a + open.size(), b - a - open.size());
}

QString outdated(const QString &host)
{
    return QStringLiteral("%1 only supports outdated encryption, so ReoStation won't send it your password. Its firmware is probably years old. Update it in the Reolink app or from reolink.com, then try again.").arg(host);
}

bool answers(const QString &host, quint16 port, int timeoutMs)
{
    QTcpSocket s;
    s.setProxy(QNetworkProxy::NoProxy);
    s.connectToHost(host, port);
    if (!s.waitForConnected(timeoutMs))
        return false;
    s.write(legacyHello(1u << 8 | 250));
    QByteArray in;
    Header h;
    for (QDeadlineTimer deadline(2000); !deadline.hasExpired() && s.state() == QAbstractSocket::ConnectedState;) {
        s.waitForReadyRead(200);
        in += s.readAll();
        const Parse p = parseHeader(in, h);
        if (p == Parse::Invalid || in.size() > 4096)
            return false;
        if (p == Parse::Ok)
            return h.command == 1;
    }
    return false;
}

Session::Session(const Endpoint &ep) : m_ep(ep) { m_socket.setProxy(QNetworkProxy::NoProxy); }

Session::~Session() { m_socket.abort(); }

quint32 Session::nextId(int channel)
{
    m_counter = (m_counter + 1) & 0xffffff;
    return (m_counter << 8) | quint32(channel < 0 ? 250 : devices::wire(channel) + 1);
}

void Session::write(const QByteArray &data, int timeoutMs)
{
    m_socket.write(data);
    while (m_socket.bytesToWrite() > 0) {
        if (m_cancelled && !m_holdOn)
            throw Cancelled();
        if (!m_socket.waitForBytesWritten(timeoutMs))
            throw Error(QStringLiteral("Couldn't send to %1: %2").arg(m_ep.host, m_socket.errorString()));
    }
}

void Session::send(quint32 command, quint32 id, int channel, const QByteArray &body, bool aes, int timeoutMs)
{
    QByteArray ext;
    if (channel >= 0)
        ext = "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<Extension version=\"1.1\">\n<channelId>"
            + QByteArray::number(devices::wire(channel)) + "</channelId>\n</Extension>\n";
    const auto enc = [&](const QByteArray &d) { return aes ? aesCrypt(d, m_aesKey, true) : xorCrypt(d, quint8(id & 0xff)); };
    write(frame(command, id, enc(ext), enc(body)), timeoutMs);
}

QByteArray Session::decrypt(const QByteArray &data, quint8 offset, quint16 type, int headerSize) const
{
    if (data.isEmpty() || data.startsWith("<?xml"))
        return data;
    const bool xorFirst = m_aesKey.isEmpty() || (headerSize == 20 && (type == 0xdd01 || type == 0xdd12));
    for (int i = 0; i < 2; ++i) {
        const bool useXor = (i == 0) == xorFirst;
        const QByteArray out = useXor ? xorCrypt(data, offset) : aesCrypt(data, m_aesKey, false);
        if (out.startsWith("<?xml"))
            return out;
    }
    return {};
}

bool Session::arrived(int timeoutMs)
{
    const QDeadlineTimer deadline(timeoutMs);
    for (;;) {
        Header h;
        const Parse p = parseHeader(m_buffer, h);
        if (p == Parse::Invalid)
            throw Error(QStringLiteral("Couldn't read the response from %1. Try again").arg(m_ep.host));
        if (p == Parse::Ok && m_buffer.size() >= qsizetype(h.size) + h.bodyLength)
            return true;
        if (m_cancelled && !m_holdOn)
            throw Cancelled();
        if (deadline.hasExpired())
            return false;
        if (m_socket.bytesAvailable() == 0 && !m_socket.waitForReadyRead(int(qBound(qint64(1), deadline.remainingTime(), qint64(200))))
            && m_socket.state() != QAbstractSocket::ConnectedState)
            throw Busy(QStringLiteral("%1 disconnected. Try again in a moment").arg(m_ep.host));
        m_buffer += m_socket.read(1 << 20);
    }
}

Session::Message Session::receive(int timeoutMs)
{
    if (!arrived(timeoutMs))
        throw Timeout(QStringLiteral("%1 took too long to respond. Check the connection and try again").arg(m_ep.host));
    Header h;
    parseHeader(m_buffer, h);
    const QByteArray body = m_buffer.mid(h.size, h.bodyLength);
    m_buffer.remove(0, h.size + h.bodyLength);

    Message m;
    m.command = h.command;
    m.id = h.messageId;
    m.status = h.size == 24 ? h.status : 200;
    m.offered = h.size == 20 ? h.status : 0;
    const quint8 offset = quint8(h.messageId & 0xff);
    const auto stream = m_streams.find(h.messageId);
    const bool answered = stream != m_streams.end() && std::exchange(*stream, true);
    if (h.payloadOffset == 0) {
        if (answered) {
            m.payload = body; // media continuing without an extension
            m.rawBody = true;
        } else {
            m.xml = decrypt(body, offset, h.status, h.size);
        }
        return m;
    }
    const QByteArray ext = decrypt(body.left(h.payloadOffset), offset, h.status, h.size);
    m.payload = body.mid(h.payloadOffset);
    if (tag(ext, "binaryData") == "1") {
        QByteArray len = tag(ext, "encryptLen");
        if (len.isEmpty())
            len = tag(ext, "encryptlen");
        const qsizetype n = qBound<qsizetype>(0, len.toLongLong(), m.payload.size());
        if (n > 0)
            m.payload = aesCrypt(m.payload.left(n), m_aesKey, false) + m.payload.mid(n);
    } else {
        m.xml = decrypt(m.payload, offset, h.status, h.size);
        if (!m.xml.isEmpty())
            m.payload.clear();
    }
    return m;
}

// Rejected passwords, by device and user; only their hashes.
static QMutex rejectedMutex;
static QHash<QString, QByteArray> rejectedOnes;
static QString doorOf(const Endpoint &ep) { return ep.host.toLower() + QLatin1Char('\n') + ep.user; }
static QByteArray sealOf(const Endpoint &ep) { return QCryptographicHash::hash(ep.password.toUtf8(), QCryptographicHash::Sha256); }

bool rejected(const Endpoint &ep)
{
    QMutexLocker lock(&rejectedMutex);
    return rejectedOnes.value(doorOf(ep)) == sealOf(ep);
}

void setRejected(const Endpoint &ep, bool on)
{
    QMutexLocker lock(&rejectedMutex);
    on ? void(rejectedOnes[doorOf(ep)] = sealOf(ep)) : void(rejectedOnes.remove(doorOf(ep)));
}

Rejected rejection(const Endpoint &ep) { return Rejected(QStringLiteral("%1 rejected the username or password").arg(ep.host)); }

// One at a time tries its luck with a device: of ten connections that come back at once with an old
// password, only the first may find out.
static std::shared_ptr<QMutex> doorstep(const Endpoint &ep)
{
    static QHash<QString, std::shared_ptr<QMutex>> all;
    QMutexLocker lock(&rejectedMutex);
    auto &one = all[doorOf(ep) + QLatin1Char('\n') + QString::number(ep.port)];
    if (!one)
        one = std::make_shared<QMutex>();
    return one;
}

// waitForConnected() can't be cancelled: Qt drops the attempt when a wait runs out, so it has to be one long one.
void Session::connect()
{
    QEventLoop loop;
    QTimer watch;
    const QDeadlineTimer deadline(5000);
    QObject::connect(&watch, &QTimer::timeout, &loop, [&] {
        if (m_cancelled || deadline.hasExpired())
            loop.quit();
    });
    QObject::connect(&m_socket, &QTcpSocket::connected, &loop, &QEventLoop::quit);
    QObject::connect(&m_socket, &QTcpSocket::errorOccurred, &loop, &QEventLoop::quit);
    m_socket.connectToHost(m_ep.host, m_ep.port);
    if (m_socket.state() != QAbstractSocket::ConnectedState && m_socket.state() != QAbstractSocket::UnconnectedState) {
        watch.start(50);
        loop.exec();
    }
    if (m_cancelled)
        throw Cancelled();
    if (m_socket.state() == QAbstractSocket::ConnectedState)
        return;
    const QString why = m_socket.state() == QAbstractSocket::UnconnectedState ? m_socket.errorString() : QStringLiteral("Connection timed out");
    m_socket.abort();
    throw Unreachable(QStringLiteral("Couldn't connect to %1 on port %2. Check the address. %3").arg(m_ep.host).arg(m_ep.port).arg(why));
}

void Session::login()
{
    if (rejected(m_ep))
        throw rejection(m_ep);
    connect();
    write(legacyHello(nextId(-1)));
    Message hello;
    do
        hello = receive(8000);
    while (hello.command != 1);
    if (hello.offered == 0xdd00 || hello.offered == 0xdd01) // none, or a scrambling with a well-known key
        throw Outdated(outdated(m_ep.host));
    const QString nonce = QString::fromUtf8(tag(hello.xml, "nonce"));
    if (nonce.isEmpty())
        throw Error(QStringLiteral("ReoStation doesn't support the sign-in method %1 uses. Check for updates to ReoStation and the device's firmware").arg(m_ep.host));

    const QByteArray body = "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<body>\n<LoginUser version=\"1.1\">\n<userName>"
        + hashString(m_ep.user + nonce).toLatin1() + "</userName>\n<password>"
        + hashString(m_ep.password + nonce).toLatin1()
        + "</password>\n<userVer>1</userVer>\n</LoginUser>\n<LoginNet version=\"1.1\">\n<type>LAN</type>\n"
          "<udpPort>0</udpPort>\n</LoginNet>\n</body>\n";
    const auto door = doorstep(m_ep);
    while (!door->tryLock(100))
        if (m_cancelled)
            throw Cancelled();
    const auto unlock = qScopeGuard([&] { door->unlock(); });
    if (rejected(m_ep))
        throw rejection(m_ep);
    const QByteArray key = hashString(nonce + QLatin1Char('-') + m_ep.password).left(16).toLatin1();
    const quint32 id = nextId(-1);
    send(1, id, -1, body, false);
    m_aesKey = key;
    Message r;
    do
        r = receive(10000);
    while (r.command != 1 || r.id != id);
    if (r.status == 401) {
        setRejected(m_ep, true);
        throw rejection(m_ep);
    }
    if (r.status != 200)
        throw Error(QStringLiteral("Couldn't sign in to %1 (error %2)").arg(m_ep.host).arg(r.status));
}

QByteArray Session::request(quint32 command, int channel, const QByteArray &body, int timeoutMs)
{
    const quint32 id = nextId(channel);
    send(command, id, channel, body, true);
    QDeadlineTimer deadline(timeoutMs);
    for (;;) {
        const Message m = receive(int(qMax<qint64>(1, deadline.remainingTime())));
        if (m.command != command || m.id != id)
            continue; // the device also pushes its own status messages
        if (m.status != 200 && m.status != 201 && m.status != 300)
            throw Refused(QStringLiteral("%1 refused command %2 (%3)").arg(m_ep.host).arg(command).arg(m.status));
        return m.xml;
    }
}

QByteArray Session::requestAnyway(quint32 command, int channel, const QByteArray &body, int timeoutMs)
{
    const quint32 id = nextId(channel);
    send(command, id, channel, body, true);
    m_holdOn = true;
    const auto back = qScopeGuard([this] { m_holdOn = false; });
    QDeadlineTimer deadline(timeoutMs);
    bool hurry = false;
    for (;;) {
        if (m_cancelled && !hurry) {
            hurry = true;
            deadline.setRemainingTime(qMin<qint64>(deadline.remainingTime(), 3000));
        }
        try {
            const Message m = receive(int(qBound(qint64(1), deadline.remainingTime(), qint64(250))));
            if (m.command != command || m.id != id)
                continue;
            if (m.status != 200 && m.status != 201 && m.status != 300)
                throw Refused(QStringLiteral("%1 refused command %2 (%3)").arg(m_ep.host).arg(command).arg(m.status));
            return m.xml;
        } catch (const Timeout &) {
            if (deadline.hasExpired()) {
                if (m_cancelled)
                    throw Cancelled();
                throw;
            }
        }
    }
}

void Session::goodbye(quint32 command, int channel, const QByteArray &body)
{
    m_holdOn = true;
    try {
        request(command, channel, body, 2000);
    } catch (const std::exception &) {
    }
    m_holdOn = false;
}

void Session::sendBinary(quint32 command, int channel, const QByteArray &data)
{
    const QByteArray ext = "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<Extension version=\"1.1\">\n<binaryData>1</binaryData>\n<channelId>"
        + QByteArray::number(devices::wire(channel)) + "</channelId>\n</Extension>\n";
    write(frame(command, nextId(channel), aesCrypt(ext, m_aesKey, true), data));
    // Take in the answers that are here already, without waiting for more.
    m_socket.waitForReadyRead(0);
    m_buffer += m_socket.readAll();
    if (m_socket.state() != QAbstractSocket::ConnectedState)
        throw Busy(QStringLiteral("%1 disconnected. Try again in a moment").arg(m_ep.host));
    for (Header h; parseHeader(m_buffer, h) == Parse::Ok && m_buffer.size() >= qsizetype(h.size) + h.bodyLength;)
        if (const Message m = receive(1000); m.command == command && m.status != 200)
            throw Refused(QStringLiteral("%1 refused command %2 (%3)").arg(m_ep.host).arg(command).arg(m.status));
}

void Session::listen(const std::function<void(const QByteArray &)> &sink)
{
    send(31, (nextId(-1) & ~0xffu) | 251, -1, {}, true);
    for (int quiet = 0;;) {
        try {
            const Message m = receive(20000);
            quiet = 0;
            if (m.command == 31 && m.status != 200)
                throw Refused(QStringLiteral("%1 refused command %2 (%3)").arg(m_ep.host).arg(31).arg(m.status));
            if (!m.xml.isEmpty())
                sink(m.xml);
        } catch (const Timeout &) {
            if (++quiet > 2)
                throw;
            send(93, nextId(-1), -1, {}, true); // still there?
        }
    }
}

quint32 Session::ask(quint32 command, int channel, const QByteArray &body)
{
    const quint32 id = nextId(channel);
    send(command, id, channel, body, true);
    return id;
}

quint32 Session::open(quint32 command, int channel, const QByteArray &body)
{
    const quint32 id = ask(command, channel, body);
    m_streams[id] = false;
    return id;
}

bool Session::next(Piece &out, int timeoutMs)
{
    if (!arrived(timeoutMs))
        return false;
    Message m = receive(0);
    out = {m.command, m.id, m.status, std::move(m.payload)};
    return true;
}

void Session::hangUp()
{
    m_socket.disconnectFromHost();
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        m_socket.waitForDisconnected(500);
}

void Session::stream(quint32 command, quint32 stopCommand, int channel, const QByteArray &body,
                     const std::function<bool(const QByteArray &)> &sink)
{
    const quint32 id = nextId(channel);
    m_streams[id] = false;
    // However this ends early, the device must hear of it and get to act on it. It has few places
    // for playback, and one whose connection merely vanished can stay taken: in the end it then
    // refuses all playback, for everyone.
    struct Stop {
        std::function<void()> run;
        ~Stop() { if (run) run(); }
    } stop{[=, this] {
        m_cancelled = false; // the caller has cancelled the stream, not this goodbye
        try {
            const quint32 bye = nextId(channel);
            send(stopCommand, bye, channel, {}, true, 1000);
            // Take in what is still on its way, up to the answer.
            for (QDeadlineTimer deadline(2000); !deadline.hasExpired();)
                if (const Message m = receive(int(qMax<qint64>(1, deadline.remainingTime()))); m.command == stopCommand && m.id == bye)
                    break;
            hangUp();
        } catch (const std::exception &) {
        }
    }};
    send(command, id, channel, body, true);
    bool first = true;
    for (;;) {
        const Message m = receive(15000);
        if (m.command != command || m.id != id)
            continue;
        // 331 announces that the video starts in a new recording file; it isn't a refusal.
        if (m.status != 200 && m.status != 201 && m.status != 300 && m.status != 331)
            throw Busy(QStringLiteral("%1 refused the recording (%2)").arg(m_ep.host).arg(m.status));
        if (first) {
            first = false;
            if (m.payload.isEmpty())
                continue;
        }
        if (m.payload.isEmpty()) {
            stop.run = {};
            return;
        }
        if (!sink(m.payload))
            return;
    }
}

} // namespace bc
