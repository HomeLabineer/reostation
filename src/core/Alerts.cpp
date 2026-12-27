// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Alerts.h"

#include <QXmlStreamReader>

namespace alerts {

QList<Seen> parse(const QByteArray &events)
{
    QList<Seen> out;
    QXmlStreamReader x(events);
    while (!x.atEnd()) {
        if (x.readNext() != QXmlStreamReader::StartElement || x.name() != u"AlarmEvent")
            continue;
        int channel = -1;
        QByteArray what;
        while (x.readNextStartElement()) {
            if (x.name() == u"channelId")
                channel = x.readElementText().toInt();
            else if (x.name() == u"status" || x.name() == u"AItype") // either can say something while the other says none
                what += x.readElementText(QXmlStreamReader::SkipChildElements).toLower().toUtf8() + ',';
            else if (x.name() == u"smartAiTypeList") // what lines and zones have seen; an index of 0 is over
                while (x.readNextStartElement()) {
                    QByteArray type;
                    int index = 1;
                    while (x.readNextStartElement()) {
                        const auto part = x.name().toString();
                        const QString t = x.readElementText(QXmlStreamReader::SkipChildElements);
                        if (part == u"type")
                            type = t.toLower().toUtf8();
                        else if (part == u"index")
                            index = t.toInt();
                    }
                    if (index)
                        what += type + ',';
                }
            else
                x.skipCurrentElement();
        }
        const int kinds = recordings::kindsFromText(what);
        if (channel >= 0 && !x.hasError())
            out << Seen{channel, kinds & Detection::Other ? 0 : kinds};
    }
    return out;
}

bool Rules::isQuiet(const QTime &t) const
{
    if (!quiet || from == to)
        return false;
    return from < to ? t >= from && t < to : t >= from || t < to; // over midnight
}

QString Rules::kindsText() const
{
    QStringList out;
    for (auto it = kinds.begin(); it != kinds.end(); ++it)
        out << QStringLiteral("%1:%2").arg(it.key()).arg(it.value());
    out.sort();
    return out.join(u' ');
}

QHash<int, int> Rules::readKinds(const QString &text)
{
    QHash<int, int> out;
    for (const QString &one : text.split(u' ', Qt::SkipEmptyParts)) {
        bool a = false, b = false;
        const int channel = one.section(u':', 0, 0).toInt(&a), kinds = one.section(u':', 1).toInt(&b);
        if (a && b)
            out[channel] = kinds;
    }
    return out;
}

int Judge::due(const Seen &s, const Rules &r, const QDateTime &now)
{
    Camera &c = m_cameras[s.channel];
    const int fresh = s.kinds & ~c.kinds;
    c.kinds = s.kinds;
    if (!r.on || r.isQuiet(now.time()))
        return 0;
    int tell = 0;
    for (int kind : {Detection::Person, Detection::Vehicle, Detection::Animal, Detection::Package, Detection::Zone, Detection::Motion}) {
        if (!(fresh & kind & r.all(s.channel)))
            continue;
        const QDateTime before = c.told.value(kind);
        if (before.isValid() && before <= now && before.secsTo(now) < r.gap)
            continue;
        tell |= kind;
        c.told[kind] = now;
    }
    return tell;
}

} // namespace alerts
