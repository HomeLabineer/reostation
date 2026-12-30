// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EventList.h"
#include "EventStore.h"
#include "Theme.h"
#include "Timeline.h"

#include <QHelpEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QToolTip>

using Shot = eventpictures::Shot;

static constexpr int kPad = 10, kGap = 8, kArrow = 26, kText = 150;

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
    if (index < 0 || index >= m_items.size() || isOpen(index) == on)
        return;
    on ? void(m_open.insert(m_keys[index])) : void(m_open.remove(m_keys[index]));
    int last = index;
    if (isVisit(index)) {
        build();
        last += on ? int(m_items[index].each.size()) : 0;
    } else
        measure();
    if (on) { // as much of it in view as fits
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
    const int y = verticalScrollBar()->value(), closed = m_tops[index] + mainSize().height() + 2 * kPad;
    if (m_tops[index] < top())
        verticalScrollBar()->setValue(m_tops[index] - over());
    else if (closed > y + viewport()->height())
        verticalScrollBar()->setValue(closed - viewport()->height());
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
// Between two columns, what is open has the width of one and stands in the middle.
int EventList::left(int i) const { return m_right[i] ? across() + kGap : m_half[i] ? 0 : (viewport()->width() - across()) / 2; }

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
    m_half.clear();
    m_right.clear();
    m_headTops.clear();
    int y = 0;
    const int closed = mainSize().height() + 2 * kPad;
    bool beginning = true; // of a day; never beside one of the day before
    const auto rows = [&](qsizetype until) {
        while (m_tops.size() < until) {
            const int i = int(m_tops.size());
            const bool half = two() && !isOpen(i) && !m_items[i].inside, right = half && i > 0 && !beginning && m_half[i - 1] && !m_right[i - 1];
            beginning = false;
            m_half << half;
            m_right << right;
            if (right) {
                m_tops << m_tops[i - 1];
                m_high << closed;
                continue;
            }
            m_tops << y;
            const int c = columns(i);
            m_high << closed + (isOpen(i) && !isVisit(i) ? (secondCount(i) + c - 1) / c * (secondSize(i).height() + kGap) : 0);
            y += m_high.last() + kGap;
        }
    };
    for (const Head &h : std::as_const(m_heads)) {
        m_headTops << y;
        y += kHead;
        beginning = true;
        rows(qMin(m_tops.size() + h.rows, m_items.size()));
    }
    rows(m_items.size());
    verticalScrollBar()->setPageStep(viewport()->height() - over());
    verticalScrollBar()->setRange(0, qMax(0, y - (m_heads.isEmpty() || m_heads.last().rows ? kGap : 0) - viewport()->height()));
}

int EventList::top() const { return verticalScrollBar()->value() + over(); }

int EventList::rowAt(int y) const
{
    const int at = lastAt(y);
    return at > 0 && at < m_right.size() && m_right[at] ? at - 1 : at;
}

int EventList::lastAt(int y) const
{
    const auto it = std::upper_bound(m_tops.begin(), m_tops.end(), y);
    return qBound(0, int(it - m_tops.begin()) - 1, qMax(0, int(m_items.size()) - 1));
}

QRect EventList::rowRect(int i) const { return {left(i) + inset(i), m_tops[i] - verticalScrollBar()->value(), across() - inset(i), m_high[i]}; }

QRect EventList::headRect(int i) const
{
    const int own = m_headTops[i] - verticalScrollBar()->value();
    // It stays at the top until the next one pushes it out.
    const int most = i + 1 < m_headTops.size() ? m_headTops[i + 1] - verticalScrollBar()->value() - kHead : 0;
    return {0, own < 0 ? qMin(0, qMax(own, most)) : own, viewport()->width(), kHead};
}

QRect EventList::arrowRect(int i) const
{
    const QRect r = rowRect(i);
    return {r.x() + 4, r.y() + kPad, kArrow + 2, mainSize().height()};
}

QRect EventList::pictureRect(int i, int which) const
{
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
    int i = rowAt(p.y() + verticalScrollBar()->value());
    if (!rowRect(i).contains(p) && i + 1 < m_items.size() && m_right[i + 1])
        ++i;
    if (!rowRect(i).contains(p))
        return {};
    if (arrowRect(i).contains(p))
        return {i, Spot::Arrow, 0};
    for (int k = 0; k < (m_items[i].each.size() == 2 ? 2 : 3); ++k)
        if (pictureRect(i, k).contains(p))
            return {i, Spot::Main, k};
    if (isOpen(i) && !isVisit(i))
        for (int k = 0, n = secondCount(i); k < n; ++k)
            if (secondRect(i, k).contains(p))
                return {i, Spot::Second, k};
    return {i, Spot::Row, 0};
}

std::optional<int> EventList::offsetAt(const Spot &s) const
{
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
    int first = rowAt(top());
    const int last = lastAt(bottom);
    while (first < last && m_tops[first] + m_high[first] <= top()) // only a heading is left of its day
        ++first;
    // Someone opened a row to see it, so that comes before the rest.
    for (int i = first; i <= last; ++i)
        if (const auto &e = m_store->entry(m_keys[i]); isOpen(i) && !isVisit(i) && !e.all && !e.failed)
            return Wanted{m_items[i], true};
    for (int i = first; i <= qMin(last + 3, int(m_items.size()) - 1); ++i) // and a few below, for scrolling
        if (isVisit(i)) {
            for (const Item &one : shots(m_items[i]))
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
    for (int i = rowAt(y), last = lastAt(y + viewport()->height()); i <= last && i < m_items.size(); ++i)
        paintRow(p, i);
    paintHeads(p);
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
        const QRect line = r.adjusted(2, 0, -kPad, -4);
        p.setFont(bold);
        p.setPen(c.text);
        QRect used;
        p.drawText(line, Qt::AlignVCenter | Qt::AlignLeft, m_heads[i].text, &used);
        p.setFont(font());
        p.setPen(c.muted);
        p.drawText(line.adjusted(used.width() + 10, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, m_heads[i].about);
    }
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
    if (e->button() != Qt::LeftButton || s.what == Spot::Nothing)
        return;
    if (s.what == Spot::Arrow || (s.what == Spot::Row && isVisit(s.index))) {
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
    const Spot s = spotAt(e->position().toPoint());
    if (s == m_hover)
        return;
    m_hover = s;
    viewport()->setCursor(s.what == Spot::Nothing ? Qt::ArrowCursor : Qt::PointingHandCursor);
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
            t = isOpen(s.index) ? tr("Close (Left)") : isVisit(s.index) ? tr("Show each one (Right)") : tr("Show more pictures (Right)");
        else if (const auto at = offsetAt(s))
            t = tr("Play from %1").arg(m_items[s.index].what.start.addMSecs(*at * 100).toString(QStringLiteral("HH:mm:ss")));
        t.isEmpty() ? QToolTip::hideText() : QToolTip::showText(h->globalPos(), t, viewport());
        return true;
    }
    return QAbstractScrollArea::viewportEvent(e);
}

void EventList::keyPressEvent(QKeyEvent *e)
{
    const int at = selected();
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
