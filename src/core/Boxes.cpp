// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Boxes.h"
#include "Movie.h"

#include <QtEndian>

namespace boxes {

static constexpr qsizetype kMaxUnpacked = 256 * 1024;

static quint32 le(QByteArrayView d, qsizetype at, int bytes)
{
    quint32 v = 0;
    for (int i = 0; i < bytes; ++i)
        v |= quint32(quint8(d[at + i])) << (8 * i);
    return v;
}

static bool unpackBlock(QByteArrayView in, QByteArray &out)
{
    qsizetype at = 0;
    const auto length = [&](qsizetype &n) { // 15 means more bytes follow
        if (n != 15)
            return true;
        quint8 b = 255;
        while (b == 255) {
            if (at >= in.size() || n > kMaxUnpacked)
                return false;
            b = quint8(in[at++]);
            n += b;
        }
        return true;
    };
    while (at < in.size()) {
        const quint8 token = quint8(in[at++]);
        qsizetype literals = token >> 4, match = token & 15;
        if (!length(literals) || literals > in.size() - at || out.size() + literals > kMaxUnpacked)
            return false;
        out.append(in.sliced(at, literals));
        at += literals;
        if (at == in.size())
            return true; // the last sequence has no match
        if (in.size() - at < 2)
            return false;
        const qsizetype back = le(in, at, 2);
        at += 2;
        if (!length(match) || !back || back > out.size() || out.size() + match + 4 > kMaxUnpacked)
            return false;
        for (qsizetype i = 0; i < match + 4; ++i) // may overlap what it is writing
            out.append(out.at(out.size() - back));
    }
    return true;
}

QByteArray unpackLz4(QByteArrayView f)
{
    if (f.size() < 11 || le(f, 0, 4) != 0x184D2204)
        return {};
    const quint8 flags = quint8(f[4]);
    qsizetype at = 7 + (flags & 0x08 ? 8 : 0) + (flags & 0x01 ? 4 : 0);
    QByteArray out;
    while (f.size() - at >= 4) {
        const quint32 head = le(f, at, 4);
        const qsizetype size = head & 0x7fffffff;
        at += 4;
        if (!size)
            return out;
        if (size > f.size() - at)
            return {};
        if (head >> 31) {
            if (out.size() + size > kMaxUnpacked)
                return {};
            out.append(f.sliced(at, size));
        } else if (!unpackBlock(f.sliced(at, size), out)) {
            return {};
        }
        at += size + (flags & 0x10 ? 4 : 0);
    }
    return {};
}

// Calls visit(tag, value) for each record; stops at the first one that doesn't fit.
template <typename F>
static void records(QByteArrayView d, F visit)
{
    qsizetype at = 0;
    while (d.size() - at >= 3) {
        const qsizetype n = le(d, at + 1, 2);
        if (n > d.size() - at - 3)
            return;
        visit(quint8(d[at]), d.sliced(at + 3, n));
        at += 3 + n;
    }
}

FrameBoxes parse(QByteArrayView extra, bool keyFrame)
{
    FrameBoxes out;
    const qsizetype start = keyFrame ? 8 : 0; // key frames begin with the clock
    if (extra.size() < start + 3 || quint8(extra[start]) != 0xff)
        return out;
    QByteArray plain;
    quint32 frameTime = 0;
    records(extra.sliced(start), [&](quint8 tag, QByteArrayView all) {
        if (tag != 0xff)
            return;
        records(all, [&](quint8 t, QByteArrayView v) {
            if (t == 1)
                records(v, [&](quint8 tt, QByteArrayView vv) {
                    if (tt == 1 && vv.size() >= 4)
                        frameTime = le(vv, 0, 4);
                });
            else if (t == 2)
                records(v, [&](quint8 tt, QByteArrayView vv) {
                    if (tt == 2)
                        plain = unpackLz4(vv);
                });
        });
    });
    records(plain, [&](quint8 list, QByteArrayView groups) {
        if (list != 1) // the other lists repeat the boxes with tracking numbers
            return;
        records(groups, [&](quint8 kind, QByteArrayView group) {
            double w = 0, h = 0;
            records(group, [&](quint8 t, QByteArrayView v) {
                if (t == 1 && v.size() >= 4) {
                    const qint32 lag = qint32(frameTime - le(v, 0, 4));
                    if (lag > 0 && lag < 2'000'000)
                        out.lagUs = lag;
                } else if (t == 3 && v.size() >= 4) {
                    w = le(v, 0, 2);
                    h = le(v, 2, 2);
                    out.known = true;
                } else if (t == 4 && v.size() >= 10 && w > 0 && h > 0) {
                    QRectF r(QPointF(le(v, 0, 2) / w, le(v, 2, 2) / h), QPointF(le(v, 4, 2) / w, le(v, 6, 2) / h));
                    if (arrivesSideways(int(w), int(h))) // the picture gets turned, see Upright
                        r = QRectF(r.top(), 1 - r.right(), r.height(), r.width());
                    const int k = kind == 1 ? Detection::Person : kind == 2 ? Detection::Vehicle : kind == 3 ? Detection::Animal : 0;
                    const QRectF inside = r.intersected(QRectF(0, 0, 1, 1));
                    if (k && inside.width() > 0 && inside.height() > 0)
                        out.boxes << Box{k, inside, qMin(100, int(le(v, 8, 2)))};
                }
            });
        });
    });
    return out;
}

} // namespace boxes
