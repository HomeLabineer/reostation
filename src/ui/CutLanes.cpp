// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "CutLanes.h"
#include "Theme.h"

#include <QDateTime>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

static constexpr int kHead = 168, kRuler = 24, kAll = 26, kLane = 52, kGap = 4, kFold = 18, kEnd = 10;

CutLanes::CutLanes(QWidget *parent) : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize CutLanes::sizeHint() const
{
    const int n = std::max(1, int(m_lanes.size()));
    return {900, kRuler + (n > 1 ? kAll + kGap : 0) + n * (kLane + kGap)};
}

void CutLanes::setEdit(const Edit *e)
{
    m_edit = e;
    layOut();
}

void CutLanes::setLanes(const QList<Lane> &l)
{
    const bool resized = l.size() != m_lanes.size();
    m_lanes = l;
    if (resized)
        updateGeometry();
    update();
}

void CutLanes::setPlayhead(qint64 t)
{
    if (t == m_playhead)
        return;
    m_playhead = t;
    if (m_zoom > 1 && m_action == Nothing) { // keep it in view
        const double x = xOf(t), room = width() - kHead - kEnd;
        if (x < kHead || x > kHead + room) {
            m_scroll += x - kHead - room * 0.2;
            layOut();
        }
    }
    update();
}

void CutLanes::layOut()
{
    m_parts.clear();
    if (!m_edit || m_edit->pieces().isEmpty()) {
        update();
        return;
    }
    const auto &pieces = m_edit->pieces();
    const auto footage = m_edit->footage();
    const auto add = [&](qint64 a, qint64 b, int piece, bool folded) {
        if (b > a)
            m_parts.append({a, b, 0, 0, piece, folded});
    };
    add(footage.from, pieces.first().from, -1, false);
    for (int i = 0; i < pieces.size(); ++i)
        add(pieces[i].from, pieces[i].to, i, pieces[i].removed);
    add(pieces.last().to, footage.to, -1, false);
    double ms = 0;
    int folds = 0;
    for (const Part &p : m_parts)
        p.folded ? void(++folds) : void(ms += double(p.to - p.from));
    const double room = std::max(50.0, double(width() - kHead - kEnd));
    if (m_action != Edge) // while an edge moves, the rest keeps its size
        m_msPerPx = ms / std::max(20.0, room - folds * kFold) / m_zoom;
    m_total = 0;
    for (Part &p : m_parts) {
        p.width = p.folded ? kFold : double(p.to - p.from) / m_msPerPx;
        m_total += p.width;
    }
    if (m_action != Edge)
        m_scroll = std::clamp(m_scroll, 0.0, std::max(0.0, m_total - room));
    double x = kHead - m_scroll;
    for (Part &p : m_parts) {
        p.x = x;
        x += p.width;
    }
    update();
}

double CutLanes::xOf(qint64 t) const
{
    for (const Part &p : m_parts)
        if (t < p.to)
            return p.x + p.width * std::clamp(double(t - p.from) / double(p.to - p.from), 0.0, 1.0);
    return m_parts.isEmpty() ? kHead : m_parts.last().x + m_parts.last().width;
}

qint64 CutLanes::timeAt(double x) const
{
    if (m_parts.isEmpty())
        return 0;
    for (const Part &p : m_parts)
        if (x < p.x + p.width)
            return p.from + qint64(std::clamp((x - p.x) / p.width, 0.0, 1.0) * double(p.to - p.from));
    return m_parts.last().to;
}

QRectF CutLanes::laneRect(int row) const
{
    const double top = kRuler, w = width() - kHead - kEnd;
    if (m_lanes.size() < 2)
        return {double(kHead), top, w, double(kLane)};
    if (row < 0)
        return {double(kHead), top, w, double(kAll)};
    return {double(kHead), top + kAll + kGap + row * (kLane + kGap), w, double(kLane)};
}

int CutLanes::rowOf(int channel) const
{
    for (int i = 0; i < m_lanes.size(); ++i)
        if (m_lanes[i].channel == channel)
            return i;
    return -2;
}

int CutLanes::rowAt(double y) const
{
    for (int i = m_lanes.size() > 1 ? -1 : 0; i < m_lanes.size(); ++i)
        if (const QRectF r = laneRect(i); y >= r.top() - kGap / 2.0 && y < r.bottom() + kGap / 2.0)
            return i;
    return -2;
}

int CutLanes::edgeAt(const QPointF &p) const
{
    if (!m_edit || p.x() < kHead - 4 || p.y() < kRuler)
        return -1;
    int best = -1;
    double nearest = 7;
    const auto &pieces = m_edit->pieces();
    for (int i = 0; i <= pieces.size(); ++i) {
        const double x = i < pieces.size() ? xOf(pieces[i].from) : [&] {
            for (const Part &q : m_parts)
                if (q.piece == pieces.size() - 1)
                    return q.x + q.width;
            return 0.0;
        }();
        // The first and last edge are meant for dragging; those inside a fold leave room to click it.
        const double d = std::abs(p.x() - x);
        if (d < nearest) {
            nearest = d;
            best = i;
        }
    }
    return best;
}

void CutLanes::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const auto &c = theme::now();
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    small.setFeature("tnum", 1);
    const QRectF axis(kHead, 0, width() - kHead - kEnd, height());

    // Names, sound and progress
    const auto name = [&](const QRectF &lane, const QString &text, const QString &below) {
        const double room = kHead - 44;
        p.setPen(c.text);
        const QRectF r(4, lane.top(), room, lane.height());
        if (below.isEmpty()) {
            p.drawText(r, Qt::AlignVCenter, fontMetrics().elidedText(text, Qt::ElideRight, int(room)));
            return;
        }
        p.drawText(r.adjusted(0, 4, 0, -lane.height() / 2 + 2), Qt::AlignVCenter, fontMetrics().elidedText(text, Qt::ElideRight, int(room)));
        p.setFont(small);
        p.setPen(c.muted);
        p.drawText(r.adjusted(0, lane.height() / 2 - 2, 0, -4), Qt::AlignVCenter, QFontMetrics(small).elidedText(below, Qt::ElideRight, int(room)));
        p.setFont(font());
    };
    if (m_lanes.size() > 1)
        name(laneRect(-1), tr("Side by side"), {});
    for (int i = 0; i < m_lanes.size(); ++i) {
        const Lane &l = m_lanes[i];
        const QRectF r = laneRect(i);
        name(r, l.name, l.progress >= 0 ? tr("Loading %1%").arg(int(l.progress * 100)) : l.usable && !l.sound ? tr("No sound") : QString());
        if (l.sound && m_edit) {
            const bool off = m_edit->isMuted(l.channel);
            theme::icon(off ? QStringLiteral("muted") : QStringLiteral("sound"), off ? c.muted : c.text).paint(&p, QRect(kHead - 34, int(r.center().y()) - 10, 20, 20));
        }
    }
    if (m_parts.isEmpty())
        return;

    p.save();
    p.setClipRect(axis);
    // Ruler
    p.setFont(small);
    const double wide = QFontMetrics(small).horizontalAdvance(QStringLiteral("00:00:00")) + 26;
    qint64 step = 3'600'000;
    for (qint64 s : {500, 1000, 2000, 5000, 10000, 15000, 30000, 60000, 120000, 300000, 600000, 1800000})
        if (double(s) / m_msPerPx >= wide) {
            step = s;
            break;
        }
    double after = -1e9;
    for (const Part &q : m_parts) {
        if (q.folded)
            continue;
        const qint64 zone = QDateTime::fromMSecsSinceEpoch(q.from).offsetFromUtc() * 1000LL;
        for (qint64 t = ((q.from + zone + step - 1) / step) * step - zone; t < q.to; t += step) {
            const double x = xOf(t);
            if (x < kHead - 80 || x > width())
                continue;
            p.setPen(c.border);
            p.drawLine(QPointF(x, kRuler - 7), QPointF(x, kRuler - 2));
            if (x < after)
                continue;
            p.setPen(c.muted);
            p.drawText(QRectF(x + 4, 0, wide, kRuler - 4), Qt::AlignVCenter, QDateTime::fromMSecsSinceEpoch(t).toString(step < 1000 ? QStringLiteral("HH:mm:ss.z") : QStringLiteral("HH:mm:ss")));
            after = x + wide - 8;
        }
    }

    const auto &pieces = m_edit->pieces();
    for (int row = m_lanes.size() > 1 ? -1 : 0; row < m_lanes.size(); ++row) {
        const QRectF lane = laneRect(row);
        const Lane *l = row < 0 ? nullptr : &m_lanes[row];
        for (const Part &q : m_parts) {
            const QRectF r(q.x, lane.top(), q.width, lane.height());
            if (q.folded || r.right() < kHead || r.left() > width())
                continue;
            const bool all = q.piece >= 0 && pieces[q.piece].channel == Edit::All;
            const bool on = q.piece >= 0 && (!l || l->note.isEmpty()) && (l ? all || pieces[q.piece].channel == l->channel : all);
            const QRectF box = r.adjusted(1, 0, -1, 0);
            QPainterPath shape;
            shape.addRoundedRect(box, 6, 6);
            p.save();
            p.setClipPath(shape, Qt::IntersectClip);
            p.fillRect(box, l ? c.raised : on ? c.accent : c.raised);
            if (l && !l->strip.isEmpty()) {
                const QImage &first = l->strip.first().second;
                const double w = lane.height() * first.width() / std::max(1, first.height());
                // Pictures sit on a grid of the whole lane, so they stay put when a piece is split.
                for (double x = r.left() + std::floor((std::max(r.left(), double(kHead)) - r.left()) / w) * w; x < std::min(r.right(), double(width())); x += w) {
                    const qint64 t = timeAt(std::min(x + w / 2, r.right() - 1));
                    auto it = std::lower_bound(l->strip.begin(), l->strip.end(), t, [](const auto &a, qint64 v) { return a.first < v; });
                    if (it == l->strip.end() || (it != l->strip.begin() && t - (it - 1)->first < it->first - t))
                        --it;
                    p.drawImage(QRectF(x, r.top(), w, r.height()), it->second);
                }
            }
            if (!on && l) {
                QColor veil = c.surface;
                veil.setAlphaF(q.piece < 0 ? 0.8f : 0.62f);
                p.fillRect(box, veil);
            }
            p.restore();
            if (!l && q.piece >= 0) {
                p.setPen(on ? c.onAccent : c.muted);
                p.drawText(box.adjusted(8, 0, -4, 0), Qt::AlignVCenter, QFontMetrics(small).elidedText(on ? tr("All cameras") : QString(), Qt::ElideRight, int(box.width()) - 12));
            }
            if (on && l) {
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(c.accent, 2));
                p.drawRoundedRect(box.adjusted(1, 1, -1, -1), 6, 6);
                if (const double zoom = pieces[q.piece].zoom(); zoom > 1) {
                    const QString t = QStringLiteral("%1×").arg(zoom, 0, 'f', 1);
                    const QRectF tag(box.left() + 5, box.bottom() - 21, QFontMetrics(small).horizontalAdvance(t) + 12, 17);
                    if (tag.right() < box.right()) {
                        p.setPen(Qt::NoPen);
                        p.setBrush(c.accent);
                        p.drawRoundedRect(tag, 4, 4);
                        p.setPen(c.onAccent);
                        p.drawText(tag, Qt::AlignCenter, t);
                    }
                }
            }
        }
        if (l && !l->note.isEmpty()) {
            p.setPen(c.muted);
            p.drawText(lane.adjusted(12, 0, 0, 0), Qt::AlignVCenter, l->note);
        }
    }

    const double top = kRuler, bottom = height() - kGap;
    for (const Part &q : m_parts) {
        if (q.piece >= 0 && q.piece == m_selected && !q.folded && pieces.size() > 1) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(c.text, 2));
            p.drawRoundedRect(QRectF(q.x + 1, top - 1, q.width - 2, bottom - top + 1), 7, 7);
        }
        if (q.folded) { // scissors where something is missing
            const QRectF r(q.x + 2, top, q.width - 4, bottom - top);
            p.setPen(Qt::NoPen);
            p.setBrush(c.hover);
            p.drawRoundedRect(r, 5, 5);
            theme::icon(QStringLiteral("cut"), c.muted).paint(&p, QRect(int(r.center().x()) - 6, int(r.center().y()) - 6, 13, 13));
        }
    }
    // Handles at both ends of the cut
    double a = 0, b = 0;
    for (const Part &q : m_parts) {
        if (q.piece == 0)
            a = q.x;
        if (q.piece == pieces.size() - 1)
            b = q.x + q.width;
    }
    for (int end = 0; end < 2; ++end) {
        const double x = end ? b : a;
        const QRectF h(end ? x - 1 : x - 9, top, 10, bottom - top);
        p.setPen(Qt::NoPen);
        p.setBrush(c.accent);
        p.drawRoundedRect(h, 4, 4);
        p.setPen(QPen(c.onAccent, 1.6));
        p.drawLine(QPointF(h.center().x(), h.center().y() - 7), QPointF(h.center().x(), h.center().y() + 7));
    }
    const double x = xOf(m_playhead);
    p.setPen(QPen(c.surface, 4));
    p.drawLine(QPointF(x, 6), QPointF(x, bottom));
    p.setPen(QPen(c.text, 2));
    p.drawLine(QPointF(x, 6), QPointF(x, bottom));
    p.setPen(Qt::NoPen);
    p.setBrush(c.text);
    p.drawEllipse(QPointF(x, 6), 5, 5);
    p.restore();
}

void CutLanes::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !m_edit || m_parts.isEmpty())
        return;
    m_pressed = e->position();
    const int row = rowAt(m_pressed.y());
    if (m_pressed.x() < kHead - 9) {
        if (row >= 0 && m_lanes[row].sound && m_pressed.x() > kHead - 44)
            emit soundToggled(m_lanes[row].channel);
        return;
    }
    // A fold is narrow: its middle opens it, its sides are edges.
    for (const Part &q : m_parts)
        if (q.folded && m_pressed.y() >= kRuler && std::abs(m_pressed.x() - q.x - q.width / 2) < 5) {
            emit unfold(q.piece);
            return;
        }
    m_edge = edgeAt(m_pressed);
    if (m_edge >= 0) {
        m_action = Edge;
        m_edgeFrom = m_edge < m_edit->pieces().size() ? m_edit->pieces()[m_edge].from : m_edit->pieces().last().to;
    } else if (m_pressed.y() < kRuler || row < -1) {
        m_action = Scrub;
        emit scrubbed(timeAt(m_pressed.x()));
    } else {
        m_action = Click;
    }
}

void CutLanes::mouseMoveEvent(QMouseEvent *e)
{
    const QPointF at = e->position();
    if (m_action == Edge) {
        emit edgeMoved(m_edge, m_edgeFrom + qint64((at.x() - m_pressed.x()) * m_msPerPx), false);
    } else if (m_action == Scrub || (m_action == Click && std::abs(at.x() - m_pressed.x()) > 5)) {
        m_action = Scrub;
        emit scrubbed(timeAt(std::max(at.x(), double(kHead))));
    } else if (m_action == Nothing) {
        bool fold = false;
        for (const Part &q : m_parts)
            fold = fold || (q.folded && at.y() >= kRuler && std::abs(at.x() - q.x - q.width / 2) < 5);
        const bool sound = at.x() < kHead - 9 && at.x() > kHead - 44 && rowAt(at.y()) >= 0 && m_lanes[rowAt(at.y())].sound;
        setCursor(fold || sound ? Qt::PointingHandCursor : edgeAt(at) >= 0 ? Qt::SizeHorCursor : Qt::ArrowCursor);
        setToolTip(fold ? tr("Restore this part") : sound ? tr("Mute or unmute this camera") : QString());
    }
}

void CutLanes::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !m_edit)
        return;
    const auto was = m_action;
    m_action = Nothing;
    if (was == Edge) {
        const double dx = e->position().x() - m_pressed.x();
        emit edgeMoved(m_edge, m_edgeFrom + qint64(dx * m_msPerPx), true);
        layOut();
    } else if (was == Click) {
        const int row = rowAt(m_pressed.y());
        const qint64 t = timeAt(m_pressed.x());
        if (row >= 0 && !m_lanes[row].usable)
            emit scrubbed(t);
        else
            emit clicked(m_edit->pieceAt(t), row < 0 ? int(Edit::All) : m_lanes[row].channel, t);
    }
}

void CutLanes::zoom(double factor, double x)
{
    const qint64 t = timeAt(x);
    m_zoom = std::clamp(m_zoom * factor, 1.0, 60.0);
    layOut();
    m_scroll += xOf(t) - x;
    layOut();
}

void CutLanes::wheelEvent(QWheelEvent *e)
{
    if (m_action != Nothing || m_parts.isEmpty())
        return;
    const QPoint d = e->angleDelta();
    if (d.y() && !(e->modifiers() & Qt::ShiftModifier)) {
        zoom(std::pow(1.25, d.y() / 120.0), std::max(e->position().x(), double(kHead)));
    } else {
        m_scroll -= d.x() ? d.x() : d.y();
        layOut();
    }
    e->accept();
}
