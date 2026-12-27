// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "BcCodec.h"

#include <QCryptographicHash>
#include <QtEndian>
#include <openssl/evp.h>

namespace bc {

static quint32 u32(const QByteArray &d, int at) { return qFromLittleEndian<quint32>(d.constData() + at); }
static quint16 u16(const QByteArray &d, int at) { return qFromLittleEndian<quint16>(d.constData() + at); }

template <typename T> static void put(QByteArray &out, T v)
{
    char b[sizeof(T)];
    qToLittleEndian<T>(v, b);
    out.append(b, sizeof(T));
}

Parse parseHeader(const QByteArray &d, Header &h)
{
    if (d.size() < 20)
        return Parse::NeedMore;
    if (u32(d, 0) != kMagic)
        return Parse::Invalid;
    h.command = u32(d, 4);
    h.bodyLength = u32(d, 8);
    h.messageId = u32(d, 12);
    h.status = u16(d, 16);
    h.messageClass = u16(d, 18);
    h.payloadOffset = 0;
    switch (h.messageClass) {
    case 0x6614:
    case 0x6514:
        h.size = 20;
        break;
    case 0x6414:
    case 0x0000:
        h.size = 24;
        if (d.size() < 24)
            return Parse::NeedMore;
        h.payloadOffset = u32(d, 20);
        break;
    default:
        return Parse::Invalid;
    }
    if (h.bodyLength > kMaxBody || h.payloadOffset > h.bodyLength)
        return Parse::Invalid;
    return Parse::Ok;
}

QByteArray legacyHello(quint32 messageId)
{
    QByteArray out;
    put<quint32>(out, kMagic);
    put<quint32>(out, 1);
    put<quint32>(out, 0);
    put<quint32>(out, messageId);
    put<quint16>(out, 0xdc12);
    put<quint16>(out, 0x6514);
    return out;
}

QByteArray frame(quint32 command, quint32 messageId, const QByteArray &ext, const QByteArray &body)
{
    QByteArray out;
    put<quint32>(out, kMagic);
    put<quint32>(out, command);
    put<quint32>(out, quint32(ext.size() + body.size()));
    put<quint32>(out, messageId);
    put<quint16>(out, 0);
    put<quint16>(out, 0x6414);
    put<quint32>(out, quint32(ext.size()));
    return out + ext + body;
}

QByteArray xorCrypt(const QByteArray &data, quint8 offset)
{
    static constexpr quint8 key[8] = {0x1f, 0x2d, 0x3c, 0x4b, 0x5a, 0x69, 0x78, 0xff};
    QByteArray out = data;
    for (qsizetype i = 0; i < out.size(); ++i)
        out[i] = char(quint8(out[i]) ^ key[(offset + i) % 8] ^ offset);
    return out;
}

QByteArray aesCrypt(const QByteArray &data, const QByteArray &key, bool encrypt)
{
    static const unsigned char iv[] = "0123456789abcdef";
    if (data.isEmpty() || key.size() != 16)
        return {};
    QByteArray out(data.size() + 16, Qt::Uninitialized);
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int n = 0, tail = 0;
    const bool ok = ctx
        && EVP_CipherInit_ex(ctx, EVP_aes_128_cfb128(), nullptr,
                             reinterpret_cast<const unsigned char *>(key.constData()), iv, encrypt ? 1 : 0)
        && EVP_CipherUpdate(ctx, reinterpret_cast<unsigned char *>(out.data()), &n,
                            reinterpret_cast<const unsigned char *>(data.constData()), int(data.size()))
        && EVP_CipherFinal_ex(ctx, reinterpret_cast<unsigned char *>(out.data()) + n, &tail);
    EVP_CIPHER_CTX_free(ctx);
    if (!ok)
        return {};
    out.resize(n + tail);
    return out;
}

QString hashString(const QString &s)
{
    return QString::fromLatin1(QCryptographicHash::hash(s.toUtf8(), QCryptographicHash::Md5).toHex().left(31).toUpper());
}

} // namespace bc
