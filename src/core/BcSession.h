// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// One blocking connection to a device over its native protocol.
// Use a session from the thread that created it; cancel() may be called from any thread.
#pragma once
#include <QByteArray>
#include <QHash>
#include <QString>
#include <QTcpSocket>
#include <atomic>
#include <functional>
#include <stdexcept>

namespace bc {

struct Error : std::runtime_error {
    explicit Error(const QString &m) : std::runtime_error(m.toStdString()) {}
};
// May well work a moment later: the device said no to a stream, or hung up. Never a wrong password.
struct Busy : Error {
    using Error::Error;
};
struct Timeout : Error {
    using Error::Error;
};
// There isn't even a connection.
struct Unreachable : Error {
    using Error::Error;
};
struct Refused : Error {
    using Error::Error;
};
// The user name or password is wrong. Devices lock an address out after a few of those, so it is
// tried once and then not again until someone types another; see rejected().
struct Rejected : Error {
    using Error::Error;
};
// It only knows encryption that is too weak to send a password over.
struct Outdated : Error {
    using Error::Error;
};
QString outdated(const QString &host); // what to say then
struct Cancelled : Error {
    Cancelled() : Error(QStringLiteral("Cancelled")) {}
};

struct Endpoint {
    QString host;
    quint16 port = 9000;
    QString user = QStringLiteral("admin");
    QString password;
    quint16 webPort = 443, rtspPort = 554;
};

// Whether this device has said no to exactly this user and password, over either protocol. Any thread.
bool rejected(const Endpoint &ep);
void setRejected(const Endpoint &ep, bool on); // off: someone typed it again on purpose
Rejected rejection(const Endpoint &ep);        // to throw

// Whether a Reolink device answers there. Sends no name and no password.
bool answers(const QString &host, quint16 port, int timeoutMs);

class Session
{
public:
    explicit Session(const Endpoint &ep);
    ~Session();

    void login();
    // Sends a command and returns the XML of the answer. channel < 0 addresses the device itself.
    QByteArray request(quint32 command, int channel, const QByteArray &body, int timeoutMs = 15000);
    // The same, but once sent it waits for the answer for a few seconds even if cancelled, because the
    // device has opened something that must be closed again. Look at cancelled() afterwards.
    QByteArray requestAnyway(quint32 command, int channel, const QByteArray &body, int timeoutMs);
    // Closes something, cancelled or not. Never throws.
    void goodbye(quint32 command, int channel, const QByteArray &body);
    bool cancelled() const { return m_cancelled; }
    // Sends a command whose answer is followed by binary data, delivered to sink until
    // the device ends it. sink returns false to stop early.
    void stream(quint32 command, quint32 stopCommand, int channel, const QByteArray &body,
                const std::function<bool(const QByteArray &)> &sink);
    // Several streams at once, for whoever does the waiting: open() only asks for one, and next() hands over the next
    // message of any of them, and answers to ask(). False if there was none in time.
    struct Piece {
        quint32 command = 0, id = 0;
        quint16 status = 0;
        QByteArray data; // of a stream
    };
    quint32 open(quint32 command, int channel, const QByteArray &body);
    quint32 ask(quint32 command, int channel, const QByteArray &body);
    bool next(Piece &out, int timeoutMs);
    void hangUp(); // once nothing is open any more. Never throws.
    // Sends binary data without waiting for an answer. Throws once the device has said no to an earlier piece.
    void sendBinary(quint32 command, int channel, const QByteArray &data);
    // Asks for the device's own messages and hands them to sink until cancelled.
    void listen(const std::function<void(const QByteArray &xml)> &sink);
    void cancel() { m_cancelled = true; }

private:
    struct Message {
        quint32 command = 0, id = 0;
        quint16 status = 0;
        quint16 offered = 0; // in the first answer: the encryption it wants to use
        QByteArray xml;
        QByteArray payload;
        bool rawBody = false;
    };
    void connect();
    quint32 nextId(int channel);
    void send(quint32 command, quint32 id, int channel, const QByteArray &body, bool aes, int timeoutMs = 5000);
    void write(const QByteArray &data, int timeoutMs = 5000);
    bool arrived(int timeoutMs); // a whole message
    Message receive(int timeoutMs);
    QByteArray decrypt(const QByteArray &data, quint8 offset, quint16 type, int headerSize) const;

    Endpoint m_ep;
    QTcpSocket m_socket;
    QByteArray m_buffer;
    QByteArray m_aesKey;
    quint32 m_counter = 0;
    QHash<quint32, bool> m_streams; // asked for, and answered: from then on their media may come without an extension
    std::atomic<bool> m_cancelled{false};
    bool m_holdOn = false; // cancelled or not
};

} // namespace bc
