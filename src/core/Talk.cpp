// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Talk.h"
#include "Devices.h"
#include "BcSession.h"

#include <QRegularExpression>
#include <QtEndian>
#include <algorithm>

namespace talk {

static QByteArray value(const QByteArray &xml, const char *name)
{
    const QByteArray open = QByteArray("<") + name + '>';
    const auto a = xml.indexOf(open);
    const auto b = a < 0 ? -1 : xml.indexOf('<', a + open.size());
    return b < 0 ? QByteArray() : xml.mid(a + open.size(), b - a - open.size()).trimmed();
}

Ability readAbility(const QByteArray &xml)
{
    Ability a;
    a.rate = value(xml, "sampleRate").toInt();
    a.samples = value(xml, "lengthPerEncoder").toInt();
    a.precision = value(xml, "samplePrecision");
    a.track = value(xml, "soundTrack");
    a.priority = value(xml, "priority");
    a.duplex = xml.contains("<duplex>FDX<") ? QByteArray("FDX") : value(xml, "duplex");
    a.mode = xml.contains("<audioStreamMode>mixAudioStream<") ? QByteArray("mixAudioStream") : value(xml, "audioStreamMode");
    if (value(xml, "audioType") != "adpcm" || a.precision != "16" || a.track != "mono" || a.rate < 8000 || a.rate > 48000
        || a.samples < 64 || a.samples > 8192 || a.samples % 2)
        throw bc::Error(QStringLiteral("This camera doesn't support two-way audio"));
    return a;
}

QByteArray startMessage(int channel, const Ability &a)
{
    const auto tag = [](const char *n, const QByteArray &v) { return v.isEmpty() ? QByteArray() : QByteArray("<") + n + '>' + v + "</" + n + ">\n"; };
    return "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<body>\n<TalkConfig version=\"1.1\">\n" + tag("channelId", QByteArray::number(devices::wire(channel)))
        + tag("duplex", a.duplex) + tag("audioStreamMode", a.mode) + "<audioConfig>\n" + tag("priority", a.priority) + tag("audioType", "adpcm")
        + tag("sampleRate", QByteArray::number(a.rate)) + tag("samplePrecision", a.precision) + tag("lengthPerEncoder", QByteArray::number(a.samples))
        + tag("soundTrack", a.track) + "</audioConfig>\n</TalkConfig>\n</body>\n";
}

template <typename T> static void put(QByteArray &out, T v)
{
    char b[sizeof(T)];
    qToLittleEndian<T>(v, b);
    out.append(b, sizeof(T));
}

QByteArray packet(const QByteArray &block)
{
    QByteArray out = "01wb";
    put<quint16>(out, quint16(block.size() + 4));
    put<quint16>(out, quint16(block.size() + 4));
    put<quint16>(out, 0x0100);
    put<quint16>(out, quint16((block.size() - 4) / 2));
    out += block;
    while ((out.size() - 12) % 8)
        out += '\0';
    return out;
}

QList<QByteArray> Encoder::feed(const QByteArray &pcm)
{
    static constexpr int steps[89] = {7,    8,    9,    10,   11,   12,   13,   14,    16,    17,    19,    21,    23,    25,    28,    31,    34,   37,
                                      41,   45,   50,   55,   60,   66,   73,   80,    88,    97,    107,   118,   130,   143,   157,   173,   190,  209,
                                      230,  253,  279,  307,  337,  371,  408,  449,   494,   544,   598,   658,   724,   796,   876,   963,   1060, 1166,
                                      1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894, 6484,
                                      7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
    static constexpr int moves[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
    m_waiting += pcm;
    QList<QByteArray> out;
    qsizetype at = 0;
    for (; m_waiting.size() - at >= m_samples * 2; at += m_samples * 2) {
        QByteArray block;
        put<qint16>(block, qint16(m_last));
        block += char(m_step);
        block += '\0';
        quint8 half = 0;
        for (int i = 0; i < m_samples; ++i) {
            const int step = steps[m_step];
            int diff = qFromLittleEndian<qint16>(m_waiting.constData() + at + i * 2) - m_last;
            const bool down = diff < 0;
            diff = qAbs(diff);
            int code = 0, moved = step >> 3;
            for (int bit = 4, part = step; bit; bit >>= 1, part >>= 1)
                if (diff >= part) {
                    code |= bit;
                    diff -= part;
                    moved += part;
                }
            m_last = std::clamp(m_last + (down ? -moved : moved), -32768, 32767);
            m_step = std::clamp(m_step + moves[code], 0, 88);
            const quint8 nibble = quint8(code | (down ? 8 : 0));
            if (i % 2)
                block += char(half | nibble << 4);
            else
                half = nibble;
        }
        out << block;
    }
    m_waiting.remove(0, at);
    return out;
}

QList<int> ringing(const QByteArray &xml)
{
    static const QRegularExpression event(QStringLiteral("<AlarmEvent\\b[^>]*>(.*?)</AlarmEvent>"), QRegularExpression::DotMatchesEverythingOption);
    QList<int> out;
    for (auto it = event.globalMatch(QString::fromUtf8(xml)); it.hasNext();) {
        const QByteArray one = it.next().captured(1).toUtf8();
        bool ok = false;
        const int channel = value(one, "channelId").toInt(&ok);
        if (ok && value(one, "status").split(',').contains("visitor"))
            out << channel;
    }
    return out;
}

}
