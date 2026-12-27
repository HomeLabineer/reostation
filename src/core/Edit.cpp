// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Edit.h"

#include <QJsonArray>
#include <algorithm>
#include <utility>

Edit::Edit(Range footage, Range cut, int channel) : m_footage(footage)
{
    cut.from = std::clamp(cut.from, footage.from, std::max(footage.from, footage.to - Shortest));
    cut.to = std::clamp(cut.to, cut.from + Shortest, std::max(cut.from + Shortest, footage.to));
    m_now.pieces = {{cut.from, cut.to, channel, false}};
}

int Edit::pieceAt(qint64 t) const
{
    for (int i = 0; i < m_now.pieces.size(); ++i)
        if (t >= m_now.pieces[i].from && t < m_now.pieces[i].to)
            return i;
    return -1;
}

qint64 Edit::length() const
{
    qint64 sum = 0;
    for (const Piece &p : m_now.pieces)
        sum += p.removed ? 0 : p.to - p.from;
    return sum;
}

QList<Edit::Range> Edit::kept() const
{
    QList<Range> out;
    for (const Piece &p : m_now.pieces) {
        if (p.removed)
            continue;
        if (!out.isEmpty() && out.last().to == p.from)
            out.last().to = p.to;
        else
            out.append({p.from, p.to});
    }
    return out;
}

std::optional<qint64> Edit::nextKept(qint64 t) const
{
    for (const Piece &p : m_now.pieces)
        if (!p.removed && t < p.to)
            return std::max(t, p.from);
    return {};
}

bool Edit::become(const State &s)
{
    if (s == m_now)
        return false;
    m_before.append(m_now);
    if (m_before.size() > 500)
        m_before.removeFirst();
    m_after.clear();
    m_now = s;
    return true;
}

void Edit::settle()
{
    if (!m_viewing || !m_dragFrom)
        return;
    const State now = std::exchange(m_now, *std::exchange(m_dragFrom, std::nullopt));
    m_viewing = false;
    become(now);
}

bool Edit::setView(int piece, const QRectF &view, bool last)
{
    if (piece < 0 || piece >= m_now.pieces.size() || m_now.pieces[piece].channel == All || (m_dragFrom && !m_viewing))
        return false;
    const double w = std::clamp(view.width(), 1 / MostZoom, 1.0);
    const QRectF r = w > 0.985 ? QRectF(0, 0, 1, 1) : QRectF(std::clamp(view.x(), 0.0, 1 - w), std::clamp(view.y(), 0.0, 1 - w), w, w);
    const bool moved = r != m_now.pieces[piece].view;
    if (moved && !m_dragFrom) {
        m_dragFrom = m_now;
        m_viewing = true;
    }
    m_now.pieces[piece].view = r;
    if (last)
        settle();
    return moved;
}

bool Edit::split(qint64 t)
{
    settle();
    const int i = pieceAt(t);
    if (i < 0 || t - m_now.pieces[i].from < Shortest || m_now.pieces[i].to - t < Shortest)
        return false;
    State s = m_now;
    Piece second = s.pieces[i];
    second.from = s.pieces[i].to = t;
    s.pieces.insert(i + 1, second);
    return become(s);
}

bool Edit::setRemoved(int piece, bool on)
{
    settle();
    if (piece < 0 || piece >= m_now.pieces.size())
        return false;
    State s = m_now;
    s.pieces[piece].removed = on;
    if (std::all_of(s.pieces.begin(), s.pieces.end(), [](const Piece &p) { return p.removed; }))
        return false;
    return become(s);
}

bool Edit::show(int piece, int channel)
{
    settle();
    if (piece < 0 || piece >= m_now.pieces.size())
        return false;
    State s = m_now;
    if (s.pieces[piece].channel != channel)
        s.pieces[piece].view = {0, 0, 1, 1}; // another camera sees something else there
    s.pieces[piece].channel = channel;
    s.pieces[piece].removed = false;
    return become(s);
}

bool Edit::setMuted(int channel, bool on)
{
    settle();
    State s = m_now;
    s.muted.removeAll(channel);
    if (on)
        s.muted.append(channel);
    return become(s);
}

bool Edit::moveEdge(int edge, qint64 t, bool last)
{
    const int n = int(m_now.pieces.size());
    if (edge < 0 || edge > n || !n)
        return false;
    settle();
    const State before = m_dragFrom.value_or(m_now);
    if (!m_dragFrom)
        m_dragFrom = m_now;
    const qint64 low = edge == 0 ? m_footage.from : m_now.pieces[edge - 1].from + Shortest;
    const qint64 high = edge == n ? m_footage.to : m_now.pieces[edge].to - Shortest;
    t = std::clamp(t, low, std::max(low, high));
    State s = m_now;
    if (edge > 0)
        s.pieces[edge - 1].to = t;
    if (edge < n)
        s.pieces[edge].from = t;
    const bool moved = s != m_now;
    if (last) {
        m_dragFrom.reset();
        m_now = before;
        become(s);
    } else {
        m_now = s;
    }
    return moved;
}

bool Edit::begin(qint64 t)
{
    settle();
    const int i = pieceAt(t);
    if (i < 0)
        return t < m_now.pieces.value(0).from && moveEdge(0, t);
    State s = m_now;
    s.pieces.remove(0, i);
    Piece &p = s.pieces.first();
    p.from = std::min(t, p.to - Shortest);
    p.removed = false; // it begins here because someone wants to see this
    return become(s);
}

bool Edit::end(qint64 t)
{
    settle();
    const int i = pieceAt(t - 1);
    if (i < 0)
        return !m_now.pieces.isEmpty() && t > m_now.pieces.last().to && moveEdge(int(m_now.pieces.size()), t);
    State s = m_now;
    s.pieces.resize(i + 1);
    Piece &p = s.pieces.last();
    p.to = std::max(t, p.from + Shortest);
    p.removed = false;
    return become(s);
}

void Edit::undo()
{
    settle();
    if (m_dragFrom || m_before.isEmpty())
        return;
    m_after.append(m_now);
    m_now = m_before.takeLast();
}

void Edit::redo()
{
    settle();
    if (m_dragFrom || m_after.isEmpty())
        return;
    m_before.append(m_now);
    m_now = m_after.takeLast();
}

QJsonObject Edit::toJson() const
{
    QJsonArray pieces, muted;
    for (const Piece &p : m_now.pieces) {
        QJsonObject o{{"from", p.from}, {"to", p.to}, {"channel", p.channel}, {"removed", p.removed}};
        if (p.view.width() < 1)
            o["view"] = QJsonArray{p.view.x(), p.view.y(), p.view.width()};
        pieces.append(o);
    }
    for (int ch : m_now.muted)
        muted.append(ch);
    return {{"from", m_footage.from}, {"to", m_footage.to}, {"pieces", pieces}, {"muted", muted}};
}

std::optional<Edit> Edit::fromJson(const QJsonObject &o)
{
    Edit e;
    e.m_footage = {o["from"].toInteger(), o["to"].toInteger()};
    qint64 at = e.m_footage.from;
    bool any = false;
    const auto pieces = o["pieces"].toArray();
    for (const auto &v : pieces) {
        const QJsonObject q = v.toObject();
        Piece p{q["from"].toInteger(), q["to"].toInteger(), q["channel"].toInt(All), q["removed"].toBool()};
        if (const QJsonArray r = q["view"].toArray(); r.size() == 3)
            if (const double x = r[0].toDouble(-1), y = r[1].toDouble(-1), w = r[2].toDouble(); x >= 0 && y >= 0 && w >= 0.999 / MostZoom && x + w < 1.0001 && y + w < 1.0001)
                p.view = {x, y, w, w};
        // In order, without holes, inside the footage: everything else relies on it.
        if (p.to <= p.from || (e.m_now.pieces.isEmpty() ? p.from < at : p.from != at) || p.to > e.m_footage.to)
            return {};
        at = p.to;
        any = any || !p.removed;
        e.m_now.pieces.append(p);
    }
    if (!any)
        return {};
    const auto muted = o["muted"].toArray();
    for (const auto &v : muted)
        e.m_now.muted.append(v.toInt());
    return e;
}
