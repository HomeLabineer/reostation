// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "AlertList.h"
#include "EventStore.h"
#include "RecentAlerts.h"
#include "Theme.h"
#include "Timeline.h"

#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QStyledItemDelegate>

static constexpr int kGap = 6, kBar = 10, kStrip = 24, kInside = 16;

static QString symbol(int kind)
{
    switch (kind) {
    case Detection::Visitor: return QStringLiteral("bell");
    case Detection::Person: return QStringLiteral("person");
    case Detection::Vehicle: return QStringLiteral("vehicle");
    case Detection::Animal: return QStringLiteral("animal");
    case Detection::Package: return QStringLiteral("package");
    case Detection::Zone: return QStringLiteral("zone");
    default: return QStringLiteral("motion");
    }
}

// The picture, and on its lower edge what it is, where and when.
class AlertPainter : public QStyledItemDelegate
{
public:
    explicit AlertPainter(AlertList *list) : QStyledItemDelegate(list), m_list(list) {}
    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &index) const override
    {
        const auto &c = theme::of(m_list);
        const AlertList::Item &item = m_list->at(index.row());
        const int kind = Timeline::mainKind(item.what.kinds);
        const QRect whole(o.rect.topLeft(), QSize(m_list->width() - kBar, o.rect.height() - kGap)), r = whole.adjusted(item.inside ? kInside : 0, 0, 0, 0);
        p->save();
        if (item.inside) // a line along all of them, up to the row they belong to
            p->fillRect(QRect(whole.x() + 5, whole.y() - kGap, 3, o.rect.height()), Timeline::colour(kind));
        p->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QPainterPath shape;
        shape.addRoundedRect(r, 8, 8);
        p->setClipPath(shape);
        const QPixmap pic = m_list->picture(index.row());
        p->fillRect(r, pic.isNull() ? c.raised : c.stage);
        if (pic.isNull()) {
            p->setOpacity(0.35);
            theme::icon(symbol(kind), c.muted).paint(p, QRect(r.center().x() - 17, r.y() + (r.height() - kStrip) / 2 - 17, 34, 34));
            p->setOpacity(1);
        } else {
            const QSizeF s = QSizeF(pic.size()).scaled(r.size(), Qt::KeepAspectRatioByExpanding);
            p->drawPixmap(QRectF(QRectF(r).center() - QPointF(s.width() / 2, s.height() / 2), s), pic, pic.rect());
        }
        const QRect strip(r.x(), r.bottom() + 1 - kStrip, r.width(), kStrip);
        p->fillRect(strip, QColor(0, 0, 0, 165));
        const QRect badge(strip.x() + 4, strip.y() + 3, 18, 18);
        p->setPen(Qt::NoPen);
        p->setBrush(Timeline::colour(kind));
        p->drawRoundedRect(badge, 5, 5);
        theme::icon(symbol(kind), Qt::white).paint(p, badge.adjusted(2, 2, -2, -2));
        QFont f = o.font;
        f.setPointSizeF(f.pointSizeF() * 0.9);
        f.setFeature("tnum", 1);
        const QString time = index.data(Qt::DisplayRole).toString();
        const QFontMetrics fm(f);
        const int wide = fm.horizontalAdvance(time);
        p->setFont(f);
        p->setPen(QColor(255, 255, 255, 215));
        const QRect text = strip.adjusted(28, 0, -8, 0);
        p->drawText(text, Qt::AlignVCenter | Qt::AlignRight, time);
        f.setWeight(QFont::DemiBold);
        p->setFont(f);
        p->setPen(Qt::white);
        p->drawText(text, Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(f).elidedText(item.camera, Qt::ElideRight, text.width() - wide - 8));
        if (!item.each.isEmpty()) {
            const QString many = QString::number(item.each.size());
            const int digits = QFontMetrics(f).horizontalAdvance(many);
            const QRect chip(r.right() - 5 - digits - 30, r.y() + 6, digits + 30, 22);
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(0, 0, 0, 165));
            p->drawRoundedRect(chip, 11, 11);
            p->setPen(Qt::white);
            p->drawText(chip.adjusted(9, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, many);
            const QPointF tip(chip.right() - 11, chip.center().y() + (item.open ? -1.5 : 2.5)); // of the arrow
            const double up = item.open ? 4 : -4;
            p->setPen(QPen(Qt::white, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->setBrush(Qt::NoBrush);
            p->drawPolyline(QPolygonF({tip + QPointF(-4, up), tip, tip + QPointF(4, up)}));
        }
        p->setClipping(false);
        const bool focus = (o.state & QStyle::State_HasFocus) && m_list->hasFocus(), hover = o.state & QStyle::State_MouseOver;
        const double line = focus || hover ? 2 : 1; // always one, or a night picture has no edge on a dark page
        p->setPen(QPen(focus ? c.accent : hover ? c.muted : c.border, line));
        p->setBrush(Qt::NoBrush);
        p->drawRoundedRect(QRectF(r).adjusted(line / 2, line / 2, -line / 2, -line / 2), 7.5, 7.5);
        p->restore();
    }

private:
    AlertList *m_list;
};

AlertList::AlertList(EventStore *store, QWidget *parent) : QListWidget(parent), m_store(store)
{
    setObjectName(QStringLiteral("alertList"));
    setAccessibleName(tr("Recent alerts"));
    setItemDelegate(new AlertPainter(this));
    setVerticalScrollMode(ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setMouseTracking(true);
    setUniformItemSizes(true);
    setMinimumHeight(60);
    viewport()->setAutoFillBackground(false);
    viewport()->setCursor(Qt::PointingHandCursor);
    connect(this, &QListWidget::itemClicked, this, [this](QListWidgetItem *i) { emit picked(row(i)); });
}

// The same with a scroll bar as without, or everything would jump when it comes.
int AlertList::rowHeight() const { return (width() - kBar) * 9 / 16 + kGap; }

std::pair<int, int> AlertList::rowsInView() const
{
    const int y = verticalScrollBar()->value(), high = qMax(1, rowHeight());
    // Without any it is hidden and has no size of its own yet.
    return {y / high, (y + qMax(isHidden() && parentWidget() ? parentWidget()->height() - 130 : height(), 1) - 1) / high};
}

QPixmap AlertList::picture(int row) const
{
    constexpr auto Best = eventpictures::Shot::Best;
    const QString key = EventStore::key(m_items[row].channel, m_items[row].what);
    for (const QString &k : {key, m_had.value(m_ids[row])}) // one of when it was shorter is better than none
        if (const auto &e = m_store->entry(k); e.main.contains(Best))
            if (const QPixmap p = m_store->picture(k, Best, e.main[Best]); !p.isNull())
                return p;
    return {};
}

QString AlertList::id(const Item &i)
{
    return QStringLiteral("%1 %2%3").arg(i.channel).arg(i.what.start.toMSecsSinceEpoch()).arg(i.inside ? QStringLiteral(" inside") : QString());
}

void AlertList::setItems(const QList<Item> &items, const QDateTime &now)
{
    QHash<QString, QString> had;
    for (int i = 0; i < m_items.size(); ++i) {
        const QString key = EventStore::key(m_items[i].channel, m_items[i].what);
        had[m_ids[i]] = m_store->entry(key).main.contains(eventpictures::Shot::Best) ? key : m_had.value(m_ids[i]);
    }
    const int high = qMax(1, rowHeight()), y = verticalScrollBar()->value(), first = y / high;
    const QString anchor = y > 0 ? m_ids.value(first) : QString(); // at the very top, new ones may show
    QStringList ids;
    for (const auto &i : items)
        ids << id(i);
    // Rows come and go one by one, so that the selected one stays selected and a screen reader isn't told about all of them.
    for (int i = count() - 1; i >= 0; --i)
        if (!ids.contains(m_ids[i])) {
            m_ids.removeAt(i);
            m_items.removeAt(i);
            delete takeItem(i);
        }
    for (int i = 0; i < ids.size(); ++i) {
        if (const auto at = m_ids.indexOf(ids[i]); at != i) {
            if (at > i) { // hardly ever: those with the same time changed places
                m_ids.removeAt(at);
                m_items.removeAt(at);
                delete takeItem(int(at));
            }
            m_ids.insert(i, ids[i]);
            m_items.insert(i, items[i]);
            insertItem(i, new QListWidgetItem);
        }
        m_items[i] = items[i];
        QListWidgetItem *w = item(i);
        const Detection &d = items[i].what;
        const bool several = !items[i].each.isEmpty();
        const QDateTime there = devices::moved(now, devices::ahead(items[i].channel)); // where it was recorded
        const QString when = several ? recent::during(d.start, items[i].last, there) : items[i].inside ? d.start.toString(QStringLiteral("HH:mm:ss")) : recent::when(d.start, there), what = Timeline::names(d.kinds);
        const QString exact = d.start.toString(QStringLiteral("ddd d MMM, HH:mm:ss")) + (several ? u'–' + items[i].last.toString(QStringLiteral("HH:mm:ss")) : QString());
        const QString many = several ? tr("%1 sightings").arg(items[i].each.size()) : QString(), hint = items[i].open ? tr("Click to hide them") : tr("Click to see each one");
        const std::pair<int, QString> texts[] = {{Qt::DisplayRole, when}, {Qt::AccessibleTextRole, QStringLiteral("%1, %2, %3").arg(what, items[i].camera, when) + (several ? QStringLiteral(", ") + many + QStringLiteral(", ") + (items[i].open ? tr("open") : tr("closed")) : many)},
                                                 {Qt::ToolTipRole, theme::tip(QStringLiteral("%1  ·  %2  ·  %3").arg(items[i].camera, what, exact) + (several ? QStringLiteral("  ·  %1\n%2").arg(many, hint) : many))}};
        for (const auto &[role, t] : texts)
            if (w->data(role).toString() != t)
                w->setData(role, t);
        w->setSizeHint({width() - kBar, high});
    }
    had.removeIf([&](const auto &i) { return !ids.contains(i.key()); });
    m_had = had;
    if (const auto at = m_ids.indexOf(anchor); !anchor.isEmpty() && at >= 0) {
        doItemsLayout();
        verticalScrollBar()->setValue(int(at) * high + y % high);
    }
    viewport()->update();
    emit viewChanged();
}

bool AlertList::event(QEvent *e)
{
    // Page Up turns the cameras' pages, but not from in here.
    if (e->type() == QEvent::ShortcutOverride)
        if (const auto *k = static_cast<QKeyEvent *>(e); !(k->modifiers() & ~Qt::KeypadModifier))
            switch (k->key()) {
            case Qt::Key_Up: case Qt::Key_Down: case Qt::Key_PageUp: case Qt::Key_PageDown: case Qt::Key_Home: case Qt::Key_End:
            case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space:
                e->accept();
                return true;
            }
    return QListWidget::event(e);
}

void AlertList::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space) {
        if (currentRow() >= 0)
            emit picked(currentRow());
        return;
    }
    QListWidget::keyPressEvent(e);
}

void AlertList::resizeEvent(QResizeEvent *e)
{
    QListWidget::resizeEvent(e);
    for (int i = 0; i < count(); ++i)
        item(i)->setSizeHint({width() - kBar, rowHeight()});
    emit viewChanged();
}

void AlertList::scrollContentsBy(int dx, int dy)
{
    QListWidget::scrollContentsBy(dx, dy);
    emit viewChanged();
}
