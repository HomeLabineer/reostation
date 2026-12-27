// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Framing and encryption of Reolink's native ("Baichuan") protocol, TCP 9000.
#pragma once
#include <QByteArray>
#include <QString>
#include <optional>

namespace bc {

constexpr quint32 kMagic = 0x0abcdef0;
constexpr quint32 kMaxBody = 32u * 1024 * 1024;

struct Header {
    quint32 command = 0;
    quint32 bodyLength = 0;
    quint32 messageId = 0; // low byte: channel + 1, or 250 for the device itself
    quint16 status = 0;    // status, or the encryption type in 20-byte headers
    quint16 messageClass = 0;
    quint32 payloadOffset = 0;
    int size = 0;
};

enum class Parse { Ok, NeedMore, Invalid };

// Reads a header from the start of data without ever reading past its end.
Parse parseHeader(const QByteArray &data, Header &out);

QByteArray legacyHello(quint32 messageId);
QByteArray frame(quint32 command, quint32 messageId, const QByteArray &encryptedExtension,
                 const QByteArray &encryptedBody);

QByteArray xorCrypt(const QByteArray &data, quint8 offset);
QByteArray aesCrypt(const QByteArray &data, const QByteArray &key, bool encrypt);
QString hashString(const QString &s);

} // namespace bc
