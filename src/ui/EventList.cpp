// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EventList.h"
#include "EventStore.h"
#include "Theme.h"
#include "Timeline.h"

#include <QApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QToolTip>

using Shot = eventpictures::Shot;

static constexpr int kPad = 10, kGap = 8, kArrow = 26, kText = 150, kCardPad = 6;

EventList::EventList(EventStore *store, QWidget *parent) : QAbstractScrollArea(parent), m_store(store)
{
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff); // with events it is always there, or the rows would change width as they open
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tr("Events"));
    setMinimumWidth(kPad * 2 + kArrow + kText + 3 * 90 + 40);
    viewport()->setMouseTracking(true);
    viewport()->setAutoFillBackground(false);
    verticalScrollBar()->setSingleStep(40);
    horizontalScrollBar()->setSingleStep(40);
}

QList<EventList::Item> EventList::visits(const QList<Item> &all, const alerts::Grouping &how)
{
    QList<Item> out;
    QHash<std::pair<int, int>, qsizetype> visit; // the last one of each camera and kind
    for (auto i = all.crbegin(); i != all.crend(); ++i) {
        const int kind = Timeline::mainKind(i->what.kinds);
        if (how.wants(i->channel, kind) && !(i->what.kinds & (Detection::Visitor | Detection::Special))) {
            if (const auto v = visit.constFind({i->channel, kind}); v != visit.constEnd() && out[*v].last.secsTo(i->what.start) <= how.pause * 60) {
                Item &one = out[*v];
                if (one.each.isEmpty())
                    one.each << one.what;
                one.each << i->what;
                one.last = qMax(one.last, i->what.end);
                continue;
            }
            visit[{i->channel, kind}] = out.size();
        }
        out << *i;
        out.last().last = i->what.end;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

QList<EventList::Item> EventList::inside(const Item &visit)
{
    QList<Item> out;
    for (auto d = visit.each.crbegin(); d != visit.each.crend(); ++d)
        out << Item{*d, visit.channel, visit.camera, d->end, {}, false, true};
    return out;
}

QList<EventList::Item> EventList::shots(const Item &visit) const
{
    const auto &e = visit.each;
    QList<Item> out;
    for (qsizetype at : e.size() > 2 ? QList<qsizetype>{0, e.size() / 2, e.size() - 1} : QList<qsizetype>{0, 1})
        out << Item{e[at], visit.channel, visit.camera};
    return out;
}

static QString keyOf(const EventList::Item &i) { return (i.each.isEmpty() ? QString() : QStringLiteral("visit ")) + EventStore::key(i.channel, i.what); }

int EventList::rowOf(const QString &key) const
{
    if (const auto at = m_keys.indexOf(key); at >= 0 || key.isEmpty())
        return int(at);
    for (int i = 0; i < m_items.size(); ++i)
        for (const Detection &d : m_items[i].each)
            if (EventStore::key(m_items[i].channel, d) == key)
                return i;
    return -1;
}

void EventList::setItems(const QList<Item> &items, const QList<Head> &heads)
{
    m_given = items;
    m_givenHeads = heads;
    build();
}

void EventList::reveal(int channel, const QDateTime &start)
{
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].channel == channel && std::ranges::any_of(m_items[i].each, [&](const Detection &d) { return d.start == start; })) {
            setOpen(i, true);
            return;
        }
}

void EventList::build()
{
    // Remember what is at the top of the view, unless that is the very beginning: then new ones may show.
    const int y = verticalScrollBar()->value();
    const int first = y > 0 && !m_items.isEmpty() ? rowAt(top()) : -1;
    const QString anchor = m_keys.value(first);
    const int into = first >= 0 ? y - m_tops[first] : 0;
    m_items.clear();
    m_heads = m_givenHeads;
    m_keys.clear();
    qsizetype head = 0, until = m_heads.isEmpty() ? m_given.size() : m_heads[0].rows; // of the given ones
    for (qsizetype n = 0; n < m_given.size(); ++n) {
        while (n >= until && head + 1 < m_heads.size())
            until += m_givenHeads[++head].rows;
        m_items << m_given[n];
        m_keys << keyOf(m_given[n]);
        if (m_given[n].each.isEmpty() || !m_open.contains(m_keys.last()))
            continue;
        m_items.last().open = true;
        for (const Item &i : inside(m_given[n])) {
            m_items << i;
            m_keys << keyOf(i);
        }
        if (n < until && head < m_heads.size())
            m_heads[head].rows += int(m_given[n].each.size());
    }
    // One that was still going on may be longer now, which gives it another key.
    const auto now = [this](const QString &key) {
        const QString same = key.left(key.lastIndexOf(u'-') + 1);
        for (const QString &k : std::as_const(m_keys))
            if (!same.isEmpty() && k.startsWith(same))
                return k;
        return key;
    };
    if (!m_selected.isEmpty() && !m_keys.contains(m_selected))
        m_selected = now(m_selected);
    if (const int at = rowOf(m_selected); at >= 0) // its visit may have been closed, or it has become one
        m_selected = m_keys[at];
    for (const QString &k : QSet<QString>(m_open))
        if (!m_keys.contains(k)) {
            m_open.remove(k);
            m_open << now(k);
        }
    m_hover = {};
    m_dated = !m_items.isEmpty() && std::ranges::any_of(m_items, [this](const Item &i) { return i.what.start.date() != m_items[0].what.start.date(); });
    if (!cameras().contains(m_pressed))
        m_pressed = m_drag = -1;
    setHorizontalScrollBarPolicy(cards() ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(m_items.isEmpty() && m_heads.isEmpty() ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAlwaysOn);
    measure();
    if (const int at = rowOf(anchor); first >= 0 && at >= 0)
        verticalScrollBar()->setValue(m_tops[at] + into);
    viewport()->update();
    emit viewChanged();
}

void EventList::setEmptyText(const QString &t)
{
    m_empty = t;
    viewport()->update();
}

void EventList::setTwo(bool on)
{
    if (std::exchange(m_two, on) == on)
        return;
    const int first = m_items.isEmpty() ? -1 : rowAt(top());
    measure();
    // What was picked stays in sight, or else what was at the top.
    if (const int at = selected(); at >= 0)
        select(at, false);
    else if (first >= 0 && verticalScrollBar()->value() > 0)
        verticalScrollBar()->setValue(m_tops[first] - over());
    viewport()->update();
    emit viewChanged();
}

void EventList::setStep(int seconds)
{
    m_step = qMax(1, seconds);
    measure();
    viewport()->update();
    emit viewChanged();
}

void EventList::setOpen(int index, bool on)
{
    if (index < 0 || index >= m_items.size() || isOpen(index) == on || (cards() && !isVisit(index)))
        return;
    on ? void(m_open.insert(m_keys[index])) : void(m_open.remove(m_keys[index]));
    int last = index;
    if (isVisit(index)) {
        build();
        last += on ? int(m_items[index].each.size()) : 0;
    } else
        measure();
    if (on && cards() && m_shape == Shape::Lines) {
        QScrollBar *b = horizontalScrollBar();
        if (const int beyond = m_lefts[last] + m_wide[last] - b->value() - viewport()->width(); beyond > 0)
            b->setValue(qMin(m_lefts[index], b->value() + beyond));
    } else if (on) { // as much of it in view as fits
        const int below = m_tops[last] + m_high[last] + kGap - verticalScrollBar()->value() - viewport()->height();
        if (below > 0)
            verticalScrollBar()->setValue(qMin(m_tops[index] - over(), verticalScrollBar()->value() + below));
    }
    viewport()->update();
    emit viewChanged();
}

void EventList::select(int index, bool play)
{
    if (index < 0 || index >= m_items.size())
        return;
    if (m_selected != m_keys[index])
        m_playing.reset();
    m_selected = m_keys[index];
    const int y = verticalScrollBar()->value(), closed = m_tops[index] + (cards() ? m_high[index] : mainSize().height() + 2 * kPad);
    if (m_tops[index] < top())
        verticalScrollBar()->setValue(m_tops[index] - over());
    else if (closed > y + viewport()->height())
        verticalScrollBar()->setValue(closed - viewport()->height());
    if (cards()) {
        QScrollBar *b = horizontalScrollBar();
        b->setValue(qBound(m_lefts[index] + m_wide[index] - viewport()->width(), b->value(), m_lefts[index]));
    }
    viewport()->update();
    if (play)
        emit picked(index, 0);
}

void EventList::setPlaying(std::optional<int> offset)
{
    if (offset == m_playing)
        return;
    m_playing = offset;
    viewport()->update();
}

// Measures

QSize EventList::mainSize() const
{
    const int w = qBound(90, (across() - 2 * kPad - kArrow - kText - 2 * kGap) / 3, 240);
    return {w, qMax(w * 9 / 16, 82)};
}

int EventList::across() const { return two() ? (viewport()->width() - kGap) / 2 : viewport()->width(); }
int EventList::left(int i) const { return m_right[i] ? across() + kGap : 0; }

int EventList::columns(int i) const { return qMax(1, (across() - inset(i) - 2 * kPad + kGap) / (132 + kGap)); }

QSize EventList::secondSize(int i) const
{
    const int c = columns(i), w = (across() - inset(i) - 2 * kPad - (c - 1) * kGap) / c;
    return {w, w * 9 / 16};
}

QList<int> EventList::shown(int index) const
{
    QList<int> out;
    int next = INT_MIN;
    for (int at : m_store->entry(m_keys.value(index)).seconds)
        if (at >= next) {
            out << at;
            next = at + m_step * 10 - 5; // they are not exactly a second apart
        }
    return out;
}

int EventList::secondCount(int index) const
{
    const int have = int(shown(index).size());
    if (index < 0 || index >= m_items.size() || m_store->entry(m_keys[index]).all)
        return have;
    const Detection &d = m_items[index].what;
    const int length = int(qMin<qint64>(d.start.secsTo(d.end), eventpictures::kLongest));
    return qMax(have, length / m_step + 1);
}

void EventList::measure()
{
    m_tops.clear();
    m_high.clear();
    m_right.clear();
    m_headTops.clear();
    m_lefts.clear();
    m_wide.clear();
    if (cards()) {
        const bool columns = m_shape == Shape::Columns;
        const int w = cardWidth();
        int high = columns ? kHead : 0, wide = 0;
        for (qsizetype k = 0; k < m_heads.size(); ++k) {
            int x = columns ? int(k) * (w + kGap) : 0, y = columns ? kHead : high + kHead;
            m_headTops << (columns ? 0 : high);
            for (const qsizetype until = qMin(m_tops.size() + m_heads[k].rows, m_items.size()); m_tops.size() < until;) {
                const int in = columns && m_items[m_tops.size()].inside ? 12 : 0;
                m_lefts << x + in;
                m_wide << w - in;
                m_tops << y;
                m_high << cardHeight(w - in);
                m_right << false;
                (columns ? y : x) += (columns ? m_high.last() : w) + kGap;
            }
            wide = qMax(wide, columns ? x + w : x - kGap);
            high = columns ? qMax(high, y - kGap) : y + cardHeight(w) + kGap;
        }
        verticalScrollBar()->setPageStep(viewport()->height() - kHead);
        horizontalScrollBar()->setPageStep(viewport()->width());
        horizontalScrollBar()->setRange(0, qMax(0, wide - viewport()->width()));
        verticalScrollBar()->setRange(0, qMax(0, high - viewport()->height()));
        return;
    }
    horizontalScrollBar()->setRange(0, 0);
    // Each column goes its own way, so what is open only moves what comes after it in the same one. A new day begins below both.
    int y = 0, ends[2] = {0, 0};
    const int closed = mainSize().height() + 2 * kPad;
    const auto rows = [&](qsizetype until) {
        ends[0] = ends[1] = y;
        bool right = true;
        while (m_tops.size() < until) {
            const int i = int(m_tops.size());
            if (!m_items[i].inside) // or else it goes with the one before
                right = two() && !right;
            const int c = columns(i);
            m_right << right;
            m_tops << ends[right];
            m_high << closed + (isOpen(i) && !isVisit(i) ? (secondCount(i) + c - 1) / c * (secondSize(i).height() + kGap) : 0);
            ends[right] += m_high.last() + kGap;
        }
        y = qMax(ends[0], ends[1]);
    };
    for (const Head &h : std::as_const(m_heads)) {
        m_headTops << y;
        y += kHead;
        rows(qMin(m_tops.size() + h.rows, m_items.size()));
    }
    rows(m_items.size());
    verticalScrollBar()->setPageStep(viewport()->height() - over());
    verticalScrollBar()->setRange(0, qMax(0, y - (m_heads.isEmpty() || m_heads.last().rows ? kGap : 0) - viewport()->height()));
}

int EventList::top() const { return verticalScrollBar()->value() + over(); }

int EventList::rowAt(int y) const
{
    int found = -1;
    const int n = int(qMin(m_items.size(), m_tops.size())); // asked in between by a scroll bar that comes or goes
    for (int i = 0; i < n; ++i)
        if (m_tops[i] + m_high[i] + kGap > y && (found < 0 || m_tops[i] < m_tops[found]))
            found = i;
    return found < 0 ? qMax(0, int(m_items.size()) - 1) : found;
}

QList<int> EventList::between(int from, int to, int ahead) const
{
    const int x = horizontalScrollBar()->value();
    QList<int> out;
    const int n = int(qMin(m_items.size(), m_tops.size()));
    for (int i = 0; i < n; ++i)
        if (m_tops[i] < to && m_tops[i] + m_high[i] > from && (!cards() || (m_lefts[i] < x + viewport()->width() + ahead && m_lefts[i] + m_wide[i] > x)))
            out << i;
    std::ranges::stable_sort(out, {}, [this](int i) { return m_tops[i]; });
    return out;
}

int EventList::cardWidth() const
{
    const int least = m_dated ? 230 : 200, n = int(m_heads.size());
    return m_shape == Shape::Columns ? qBound(least, (viewport()->width() - (n - 1) * kGap) / n, 420) : least;
}

int EventList::cardHeight(int w) const { return kCardPad * 2 + (w - 2 * kCardPad) * 9 / 16 + 4 + 2 * (QFontMetrics(font()).height() + 2); }

QRect EventList::rowRect(int i) const
{
    if (cards())
        return {m_lefts[i] - horizontalScrollBar()->value(), m_tops[i] - verticalScrollBar()->value(), m_wide[i], m_high[i]};
    return {left(i) + inset(i), m_tops[i] - verticalScrollBar()->value(), across() - inset(i), m_high[i]};
}

QRect EventList::headRect(int i) const
{
    if (cards() && m_shape == Shape::Columns)
        return {i * (cardWidth() + kGap) - horizontalScrollBar()->value(), 0, cardWidth(), kHead};
    const int own = m_headTops[i] - verticalScrollBar()->value();
    // It stays at the top until the next one pushes it out.
    const int most = i + 1 < m_headTops.size() ? m_headTops[i + 1] - verticalScrollBar()->value() - kHead : 0;
    return {0, own < 0 ? qMin(0, qMax(own, most)) : own, viewport()->width(), kHead};
}

QRect EventList::arrowRect(int i) const
{
    const QRect r = rowRect(i);
    if (cards()) { // only visits have one, with their number
        const int high = 2 * (QFontMetrics(font()).height() + 2);
        return {r.right() - kCardPad - 46, r.bottom() - kCardPad - high + 1, 47, high};
    }
    return {r.x() + 4, r.y() + kPad, kArrow + 2, mainSize().height()};
}

QRect EventList::pictureRect(int i, int which) const
{
    if (cards()) {
        const QRect r = rowRect(i);
        return {r.x() + kCardPad, r.y() + kCardPad, r.width() - 2 * kCardPad, (r.width() - 2 * kCardPad) * 9 / 16};
    }
    const QSize s = mainSize();
    return {QPoint(left(i) + kPad + kArrow + kText + which * (s.width() + kGap), rowRect(i).y() + kPad), s};
}

QRect EventList::secondRect(int i, int which) const
{
    const QSize s = secondSize(i);
    const int c = columns(i);
    return {QPoint(left(i) + inset(i) + kPad + which % c * (s.width() + kGap), rowRect(i).y() + kPad + mainSize().height() + kGap + which / c * (s.height() + kGap)), s};
}

EventList::Spot EventList::spotAt(const QPoint &p) const
{
    if (m_items.isEmpty() || p.y() < over())
        return {};
    const int y = p.y() + verticalScrollBar()->value();
    int i = -1;
    for (int k : between(y, y + 1))
        if (rowRect(k).contains(p))
            i = k;
    if (i < 0)
        return {};
    if (cards())
        return {i, isVisit(i) && arrowRect(i).contains(p) ? Spot::Arrow : Spot::Row, 0};
    if (arrowRect(i).contains(p))
        return {i, Spot::Arrow, 0};
    for (int k = 0; k < (m_items[i].each.size() == 2 ? 2 : 3); ++k)
        if (pictureRect(i, k).contains(p))
            return {i, Spot::Main, k};
    if (expanded(i))
        for (int k = 0, n = secondCount(i); k < n; ++k)
            if (secondRect(i, k).contains(p))
                return {i, Spot::Second, k};
    return {i, Spot::Row, 0};
}

std::optional<int> EventList::offsetAt(const Spot &s) const
{
    if (s.what == Spot::Row && cards())
        return 0;
    if (s.what == Spot::Main && isVisit(s.index)) {
        const Item one = shots(m_items[s.index])[s.which];
        const int into = m_store->entry(EventStore::key(one.channel, one.what)).main.value(Shot::Best);
        return int(m_items[s.index].what.start.msecsTo(one.what.start) / 100) + qMax(0, into);
    }
    if (s.what == Spot::Main) {
        const auto &main = m_store->entry(m_keys[s.index]).main;
        return main.contains(s.which) ? std::optional(main[s.which]) : std::nullopt;
    }
    if (s.what == Spot::Second) {
        const auto all = shown(s.index);
        return s.which < all.size() ? all[s.which] : s.which * m_step * 10; // that is where it is going to be
    }
    return {};
}

std::optional<EventList::Wanted> EventList::wanted() const
{
    if (m_items.isEmpty() || viewport()->height() <= 0)
        return {};
    const int bottom = verticalScrollBar()->value() + viewport()->height();
    // Someone opened a row to see it, so that comes before the rest.
    for (int i : between(top(), bottom))
        if (const auto &e = m_store->entry(m_keys[i]); expanded(i) && !e.all && !e.failed)
            return Wanted{m_items[i], true};
    const int more = cards() ? cardHeight(cardWidth()) + kGap : 3 * (mainSize().height() + 2 * kPad + kGap);
    for (int i : between(top(), bottom + more, cardWidth())) // and a few further on, for scrolling
        if (isVisit(i)) {
            for (const Item &one : cards() ? shots(m_items[i]).first(1) : shots(m_items[i]))
                if (const auto &e = m_store->entry(EventStore::key(one.channel, one.what)); !e.ready() && !e.failed)
                    return Wanted{one, false};
        } else if (const auto &e = m_store->entry(m_keys[i]); !e.ready() && !e.failed)
            return Wanted{m_items[i], false};
    return {};
}

// Painting

void EventList::paintPicture(QPainter &p, const QRect &r, const QPixmap &pic, const QString &label, bool lit, bool playing) const
{
    const auto &c = theme::now();
    QPainterPath shape;
    shape.addRoundedRect(r, 7, 7);
    p.save();
    p.setClipPath(shape);
    p.fillRect(r, pic.isNull() ? c.raised : QColor(c.stage));
    if (!pic.isNull()) {
        QSizeF s = pic.size();
        s.scale(r.size(), Qt::KeepAspectRatio);
        if (s.width() > r.width() * 0.94 || pic.height() > pic.width()) // spare a sliver at the edges; upright ones would be tiny
            s = QSizeF(pic.size()).scaled(r.size(), Qt::KeepAspectRatioByExpanding);
        p.drawPixmap(QRectF(QRectF(r).center() - QPointF(s.width() / 2, s.height() / 2), s), pic, pic.rect());
    }
    if (!label.isEmpty()) {
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        p.setFont(f);
        const QRect text = QFontMetrics(f).boundingRect(label).adjusted(-5, -2, 5, 2);
        const QRect box(QPoint(r.x() + 5, r.bottom() - text.height() - 4), text.size());
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 165));
        p.drawRoundedRect(box, 4, 4);
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, label);
    }
    p.restore();
    if (lit || playing) {
        p.setPen(QPen(playing ? c.accent : c.muted, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 7, 7);
    }
}

void EventList::paintRow(QPainter &p, int i) const
{
    const auto &c = theme::now();
    const Item &item = m_items[i];
    const auto &e = m_store->entry(m_keys[i]);
    const bool open = isOpen(i), chosen = m_keys[i] == m_selected;
    const QRect r = rowRect(i);
    if (item.inside) // a line along all of them, up to the row they belong to
        p.fillRect(QRect(left(i) + 9, r.y() - kGap, 3, r.height() + kGap), Timeline::colour(Timeline::mainKind(item.what.kinds)));
    p.setPen(chosen ? QPen(c.accent, 1.5) : QPen(c.border, 1));
    p.setBrush(c.surface);
    p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 10, 10);

    const QPointF a = QRectF(arrowRect(i)).center();
    p.setPen(QPen(m_hover == Spot{i, Spot::Arrow, 0} ? c.accentText : c.muted, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    if (open)
        p.drawPolyline(QPolygonF{a + QPointF(-5, -2.5), a + QPointF(0, 2.5), a + QPointF(5, -2.5)});
    else
        p.drawPolyline(QPolygonF{a + QPointF(-2.5, -5), a + QPointF(2.5, 0), a + QPointF(-2.5, 5)});

    const bool visit = isVisit(i);
    const int x = left(i) + inset(i) + kPad + kArrow, wide = kText - 12 - inset(i);
    QFont bold = font();
    bold.setWeight(QFont::DemiBold);
    bold.setFeature("tnum", 1);
    const QFontMetrics fm(font());
    const int line = fm.height() + 2;
    const bool rang = item.what.kinds & Detection::Visitor;
    int y = r.y() + kPad + qMax(0, (mainSize().height() - line * 4) / 2);
    const auto write = [&](const QString &t, const QColor &colour, int indent = 0) {
        p.setPen(colour);
        p.drawText(QRect(x + indent, y, wide - indent, line), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(t, Qt::ElideRight, wide - indent));
        y += line;
    };
    p.setFont(bold);
    write(visit ? item.what.start.toString(QStringLiteral("HH:mm")) + u'–' + item.last.toString(QStringLiteral("HH:mm")) : item.what.start.toString(QStringLiteral("HH:mm:ss")), c.text);
    p.setFont(font());
    p.setPen(Qt::NoPen);
    p.setBrush(Timeline::colour(Timeline::mainKind(item.what.kinds)));
    p.drawEllipse(QPointF(x + 5, y + line / 2.0), 4.5, 4.5);
    write(rang ? tr("Doorbell rang") : Timeline::names(item.what.kinds), c.text, 16);
    write(item.camera, c.muted);
    if (visit) {
        write(tr("%1 sightings").arg(item.each.size()), c.muted);
        const auto some = shots(item);
        for (int k = 0; k < some.size(); ++k) {
            const QString key = EventStore::key(some[k].channel, some[k].what);
            const auto &one = m_store->entry(key).main;
            paintPicture(p, pictureRect(i, k), one.contains(Shot::Best) ? m_store->picture(key, Shot::Best, one[Shot::Best]) : QPixmap(),
                         some[k].what.start.toString(QStringLiteral("HH:mm:ss")), m_hover == Spot{i, Spot::Main, k}, false);
        }
        return;
    }
    const int length = int(item.what.start.secsTo(item.what.end));
    write(e.failed && !e.ready() ? tr("No pictures") : length < 60 ? tr("%1 s").arg(length) : tr("%1 min %2 s").arg(length / 60).arg(length % 60), c.muted);

    // The picture playing now is the last one taken before it, looking at the open ones first.
    const auto playing = [&](const QList<int> &at) {
        int found = -1;
        for (int k = 0; chosen && m_playing && k < at.size(); ++k)
            if (at[k] <= *m_playing + 3)
                found = k;
        return found;
    };
    const QString names[] = {tr("Start"), tr("Best view"), tr("End")};
    for (int k = 0; k < 3; ++k)
        paintPicture(p, pictureRect(i, k), e.main.contains(k) ? m_store->picture(m_keys[i], Shot::Role(k), e.main[k]) : QPixmap(),
                     names[k], m_hover == Spot{i, Spot::Main, k}, false);
    if (!open)
        return;
    const auto all = shown(i);
    const int lit = playing(all);
    for (int k = 0, n = secondCount(i); k < n; ++k) {
        const QRect at = secondRect(i, k);
        if (at.bottom() < 0 || at.y() > viewport()->height())
            continue;
        const bool have = k < all.size();
        paintPicture(p, at, have ? m_store->picture(m_keys[i], Shot::Second, all[k]) : QPixmap(),
                     have ? tr("+%1 s").arg(qMax(0, (all[k] + 2) / 10)) : QString(), m_hover == Spot{i, Spot::Second, k}, k == lit);
    }
}

void EventList::paintCard(QPainter &p, int i) const
{
    const auto &c = theme::now();
    const Item &item = m_items[i];
    const bool visit = isVisit(i);
    const QString key = EventStore::key(item.channel, item.what); // of a visit, the first sighting
    const auto &e = m_store->entry(key);
    const QRect r = rowRect(i), pic = pictureRect(i, 0);
    if (item.inside) // a line along all of them, from the one they belong to
        p.fillRect(m_shape == Shape::Columns ? QRect(r.x() - 9, r.y() - kGap, 3, r.height() + kGap) : QRect(r.x() - kGap, r.bottom() + 3, r.width() + kGap, 3),
                   Timeline::colour(Timeline::mainKind(item.what.kinds)));
    p.setPen(m_keys[i] == m_selected ? QPen(c.accent, 1.5) : QPen(c.border, 1));
    p.setBrush(c.surface);
    p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 10, 10);
    paintPicture(p, pic, e.main.contains(Shot::Best) ? m_store->picture(key, Shot::Best, e.main[Shot::Best]) : QPixmap(),
                 e.failed && !e.ready() ? tr("No pictures") : QString(), m_hover == Spot{i, Spot::Row, 0}, false);
    QFont bold = font();
    bold.setWeight(QFont::DemiBold);
    bold.setFeature("tnum", 1);
    const int line = QFontMetrics(font()).height() + 2, wide = pic.width() - 4 - (visit ? 48 : 0);
    int y = pic.bottom() + 5;
    const QString day = m_dated ? item.what.start.toString(QStringLiteral("d MMM, ")) : QString();
    const auto write = [&](const QString &t, int indent) {
        p.setPen(c.text);
        p.drawText(QRect(pic.x() + 2 + indent, y, wide - indent, line), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(t, Qt::ElideRight, wide - indent));
        y += line;
    };
    p.setFont(bold);
    write(day + (visit ? item.what.start.toString(QStringLiteral("HH:mm")) + u'–' + item.last.toString(QStringLiteral("HH:mm")) : item.what.start.toString(QStringLiteral("HH:mm:ss"))), 0);
    p.setFont(font());
    p.setPen(Qt::NoPen);
    p.setBrush(Timeline::colour(Timeline::mainKind(item.what.kinds)));
    p.drawEllipse(QPointF(pic.x() + 7, y + line / 2.0), 4.5, 4.5);
    write(item.what.kinds & Detection::Visitor ? tr("Doorbell rang") : Timeline::names(item.what.kinds), 16);
    if (!visit)
        return;
    const QRect a = arrowRect(i);
    const bool lit = m_hover == Spot{i, Spot::Arrow, 0};
    p.setPen(Qt::NoPen);
    p.setBrush(lit ? c.hover : c.raised);
    p.drawRoundedRect(a.adjusted(0, 3, 0, -3), 7, 7);
    p.setPen(lit ? c.accentText : c.text);
    p.drawText(a.adjusted(4, 0, -18, 0), Qt::AlignCenter, QString::number(item.each.size()));
    p.setPen(QPen(lit ? c.accentText : c.muted, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    const QPointF at(a.right() - 11, a.center().y() + 1);
    if (isOpen(i) == (m_shape == Shape::Columns)) // towards where they come out, or back
        p.drawPolyline(isOpen(i) ? QPolygonF{at + QPointF(-4, 2), at + QPointF(0, -2), at + QPointF(4, 2)} : QPolygonF{at + QPointF(-2, -4), at + QPointF(2, 0), at + QPointF(-2, 4)});
    else
        p.drawPolyline(isOpen(i) ? QPolygonF{at + QPointF(2, -4), at + QPointF(-2, 0), at + QPointF(2, 4)} : QPolygonF{at + QPointF(-4, -2), at + QPointF(0, 2), at + QPointF(4, -2)});
}

void EventList::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    if (m_items.isEmpty() && m_heads.isEmpty()) {
        p.setPen(theme::now().muted);
        p.drawText(viewport()->rect().adjusted(30, 30, -30, -30), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, m_empty);
        return;
    }
    const int y = verticalScrollBar()->value();
    for (int i : between(y, y + viewport()->height()))
        cards() ? paintCard(p, i) : paintRow(p, i);
    paintHeads(p);
    if (m_drag >= 0)
        paintDrag(p);
}

void EventList::paintHeads(QPainter &p) const
{
    const auto &c = theme::now();
    QFont bold = font();
    bold.setWeight(QFont::DemiBold);
    for (int i = 0; i < m_heads.size(); ++i) {
        const QRect r = headRect(i);
        if (r.bottom() < 0 || r.y() > viewport()->height())
            continue;
        p.fillRect(r, c.window); // rows go by below it
        const bool grip = m_heads[i].channel >= 0 && cameras().size() > 1;
        if (grip) // six dots, to drag it by
            for (int d = 0; d < 6; ++d) {
                p.setPen(Qt::NoPen);
                p.setBrush(m_heads[i].channel == m_drag ? c.accent : c.muted);
                p.drawEllipse(QPointF(r.x() + 6 + d % 2 * 5, r.y() + (r.height() - 4) / 2.0 + (d / 2 - 1) * 5), 1.3, 1.3);
            }
        const QRect line = r.adjusted(grip ? 18 : 2, 0, -kPad, -4);
        p.setFont(bold);
        p.setPen(c.text);
        QRect used;
        p.drawText(line, Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(m_heads[i].text, Qt::ElideRight, line.width()), &used);
        p.setFont(font());
        p.setPen(c.muted);
        p.drawText(line.adjusted(used.width() + 10, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, m_heads[i].about);
    }
}

// Dragging a camera to another place

int EventList::headOf(int index) const
{
    int k = 0;
    for (int until = 0; k < m_heads.size(); ++k)
        if (index < (until += m_heads[k].rows))
            break;
    return k;
}

int EventList::beside(int index, int heads) const
{
    const auto &at = m_shape == Shape::Columns ? m_tops : m_lefts;
    int found = index;
    if (index >= 0)
        for (int i = 0, want = headOf(index) + heads; i < m_items.size(); ++i)
            if (headOf(i) == want && (found == index || qAbs(at[i] - at[index]) < qAbs(at[found] - at[index])))
                found = i;
    return found;
}

QList<int> EventList::cameras() const
{
    QList<int> out;
    for (const Head &h : m_heads)
        if (h.channel >= 0 && !out.contains(h.channel))
            out << h.channel;
    return out;
}

int EventList::headAt(const QPoint &p) const
{
    if (cameras().size() > 1)
        for (int i = int(m_heads.size()) - 1; i >= 0; --i) // the later one covers the one it pushes out
            if (m_heads[i].channel >= 0 && headRect(i).contains(p))
                return i;
    return -1;
}

static constexpr int kName = 30; // in the list of names while one is dragged

int EventList::dropAt() const
{
    const auto all = cameras();
    if (cards() && m_shape == Shape::Columns)
        return qBound(0, (m_to.x() + horizontalScrollBar()->value()) / (cardWidth() + kGap), int(all.size()) - 1);
    const double step = qMin<double>(kName, (viewport()->height() - 12.0) / double(all.size()));
    return qBound(0, int(all.indexOf(m_drag)) + qRound((m_to.y() - m_from.y()) / step), int(all.size()) - 1);
}

void EventList::drop(int channel, int place)
{
    const auto all = cameras();
    const int from = int(all.indexOf(channel));
    if (from >= 0 && place >= 0 && place < all.size() && place != from)
        emit moved(channel, all[place], place > from);
}

void EventList::paintDrag(QPainter &p) const
{
    const auto &c = theme::now();
    auto all = cameras();
    const int from = int(all.indexOf(m_drag)), to = dropAt();
    if (cards() && m_shape == Shape::Columns) {
        const int w = cardWidth() + kGap, x = to * w - horizontalScrollBar()->value();
        QColor over = c.accent;
        over.setAlpha(40);
        p.fillRect(QRect(from * w - horizontalScrollBar()->value(), 0, w - kGap, viewport()->height()), over);
        if (to != from)
            p.fillRect(QRect(qBound(0, to > from ? x + w - kGap / 2 - 2 : x - kGap / 2 - 2, viewport()->width() - 4), 0, 4, viewport()->height()), c.accent);
        return;
    }
    // Cameras with many events are far apart, so all their names come together, already in the new order.
    all.move(from, to);
    const double step = qMin<double>(kName, (viewport()->height() - 12.0) / double(all.size()));
    const int high = int(step * double(all.size())) + 12;
    const QRect box(0, qBound(0, m_from.y() - int((from + 0.5) * step) - 6, viewport()->height() - high), qMin(320, viewport()->width()), high);
    p.setPen(QPen(c.accent, 1.5));
    p.setBrush(c.surface);
    p.drawRoundedRect(QRectF(box).adjusted(1, 1, -1, -1), 10, 10);
    for (int i = 0; i < all.size(); ++i) {
        const QRectF line(box.x() + 6, box.y() + 6 + i * step, box.width() - 12, step);
        const auto head = std::ranges::find(m_heads, all[i], &Head::channel);
        p.setPen(Qt::NoPen);
        p.setBrush(all[i] == m_drag ? c.accent : QColor(Qt::transparent));
        p.drawRoundedRect(line, 7, 7);
        p.setPen(all[i] == m_drag ? c.onAccent : c.text);
        p.drawText(line.adjusted(12, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(head->text, Qt::ElideRight, int(line.width()) - 20));
    }
}

void EventList::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const int channel = std::exchange(m_drag, -1);
    m_pressed = -1;
    if (channel < 0)
        return;
    m_drag = channel; // where it goes is asked with it
    const int place = dropAt();
    m_drag = -1;
    viewport()->setCursor(Qt::ArrowCursor);
    viewport()->update();
    drop(channel, place);
}

void EventList::wheelEvent(QWheelEvent *e)
{
    // Sideways with Shift, or if there is no other way to go.
    if (const int by = e->pixelDelta().isNull() ? e->angleDelta().y() * 2 / 3 : e->pixelDelta().y(); cards() && by && (e->modifiers() & Qt::ShiftModifier || !verticalScrollBar()->maximum())) {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - by);
        e->accept();
        return;
    }
    QAbstractScrollArea::wheelEvent(e);
}

// Mouse and keyboard

void EventList::resizeEvent(QResizeEvent *e)
{
    QAbstractScrollArea::resizeEvent(e);
    const int first = rowAt(top());
    measure();
    if (e->oldSize().width() != e->size().width() && verticalScrollBar()->value() > 0 && !m_items.isEmpty())
        verticalScrollBar()->setValue(m_tops[first] - over());
    emit viewChanged();
}

void EventList::scrollContentsBy(int, int)
{
    viewport()->update();
    emit viewChanged();
}

void EventList::mousePressEvent(QMouseEvent *e)
{
    const Spot s = spotAt(e->position().toPoint());
    if (const int head = headAt(e->position().toPoint()); head >= 0 && e->button() == Qt::LeftButton) {
        m_pressed = m_heads[head].channel;
        m_from = m_to = e->position().toPoint();
        return;
    }
    if (e->button() != Qt::LeftButton || s.what == Spot::Nothing)
        return;
    if (s.what == Spot::Arrow || (s.what == Spot::Row && isVisit(s.index) && !cards())) {
        setOpen(s.index, !isOpen(s.index));
        return;
    }
    const int offset = offsetAt(s).value_or(0);
    select(s.index, false);
    emit picked(s.index, offset);
}

void EventList::mouseDoubleClickEvent(QMouseEvent *e)
{
    const Spot s = spotAt(e->position().toPoint());
    if (e->button() == Qt::LeftButton && (s.what == Spot::Arrow || (s.what == Spot::Row && !isVisit(s.index))))
        setOpen(s.index, !isOpen(s.index));
}

void EventList::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint at = e->position().toPoint();
    if (m_pressed >= 0 && (e->buttons() & Qt::LeftButton)) {
        m_to = at;
        if (m_drag < 0 && (m_to - m_from).manhattanLength() >= QApplication::startDragDistance()) {
            m_drag = m_pressed;
            viewport()->setCursor(Qt::ClosedHandCursor);
        }
        if (m_drag >= 0 && cards() && m_shape == Shape::Columns) // on to columns that are out of sight
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() + (at.x() > viewport()->width() - 20 ? 20 : at.x() < 20 ? -20 : 0));
        viewport()->update();
        return;
    }
    const Spot s = spotAt(at);
    viewport()->setCursor(s.what != Spot::Nothing ? Qt::PointingHandCursor : headAt(at) >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
    if (s == m_hover)
        return;
    m_hover = s;
    viewport()->update();
}

bool EventList::viewportEvent(QEvent *e)
{
    if (e->type() == QEvent::Leave) {
        m_hover = {};
        viewport()->update();
    } else if (e->type() == QEvent::ToolTip) {
        const auto *h = static_cast<QHelpEvent *>(e);
        const Spot s = spotAt(h->pos());
        QString t;
        if (s.what == Spot::Arrow)
            t = isOpen(s.index) ? (cards() ? tr("Close (-)") : tr("Close (Left)")) : isVisit(s.index) ? (cards() ? tr("Show each one (+)") : tr("Show each one (Right)")) : tr("Show more pictures (Right)");
        else if (const auto at = offsetAt(s))
            t = tr("Play from %1").arg(m_items[s.index].what.start.addMSecs(*at * 100).toString(QStringLiteral("HH:mm:ss")));
        else if (headAt(h->pos()) >= 0)
            t = tr("Drag to put this camera in another place");
        t.isEmpty() ? QToolTip::hideText() : QToolTip::showText(h->globalPos(), t, viewport());
        return true;
    }
    return QAbstractScrollArea::viewportEvent(e);
}

bool EventList::event(QEvent *e)
{
    // While a camera is dragged, Esc is for that, and not for the player or the window.
    if (e->type() == QEvent::ShortcutOverride && m_pressed >= 0 && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
        e->accept();
        return true;
    }
    return QAbstractScrollArea::event(e);
}

void EventList::keyPressEvent(QKeyEvent *e)
{
    const int at = selected();
    if (e->key() == Qt::Key_Escape && m_pressed >= 0) {
        m_pressed = m_drag = -1;
        viewport()->setCursor(Qt::ArrowCursor);
        viewport()->update();
        return;
    }
    const int by = e->key() == Qt::Key_Up || e->key() == Qt::Key_Left ? -1 : e->key() == Qt::Key_Down || e->key() == Qt::Key_Right ? 1 : 0;
    if (by && at >= 0 && (e->modifiers() & Qt::ControlModifier)) { // the camera it is of, to another place
        const int channel = m_items[at].channel;
        drop(channel, int(cameras().indexOf(channel)) + by);
        return;
    }
    if (cards() && by && at >= 0) {
        const bool upright = e->key() == Qt::Key_Up || e->key() == Qt::Key_Down;
        if (const int to = upright == (m_shape == Shape::Columns) ? at + by : beside(at, by); to != at)
            select(to, true);
        return;
    }
    if (cards() && at >= 0 && (e->key() == Qt::Key_Plus || e->key() == Qt::Key_Minus)) {
        int up = at;
        while (up > 0 && m_items[up].inside)
            --up;
        setOpen(up, e->key() == Qt::Key_Plus);
        return;
    }
    switch (e->key()) {
    case Qt::Key_Down: select(at < 0 ? 0 : at + 1, true); break;
    case Qt::Key_Up: select(at < 0 ? 0 : at - 1, true); break;
    case Qt::Key_Right: setOpen(at, true); break;
    case Qt::Key_Left:
        if (at >= 0 && !isOpen(at) && m_items[at].inside) { // to the visit it is in
            int up = at;
            while (up > 0 && m_items[up].inside)
                --up;
            select(up, false);
        } else
            setOpen(at, false);
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter: select(at, true); break;
    default: e->ignore(); // the page has some of its own; scrolling keys come back from there
        if (e->key() == Qt::Key_PageDown || e->key() == Qt::Key_PageUp || e->key() == Qt::Key_Home || e->key() == Qt::Key_End) {
            QScrollBar *b = verticalScrollBar();
            b->setValue(e->key() == Qt::Key_Home ? 0 : e->key() == Qt::Key_End ? b->maximum() : b->value() + (e->key() == Qt::Key_PageDown ? 1 : -1) * b->pageStep());
            e->accept();
        }
    }
}
