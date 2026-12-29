// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Filmstrip.h"
#include "Theme.h"
#include "Timeline.h"

#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QToolButton>
#include <cmath>

static constexpr int kArrow = 16;

Filmstrip::Filmstrip(Timeline *line, TimelinePreview *preview, QWidget *parent) : QWidget(parent), m_line(line), m_preview(preview)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMouseTracking(true);
    m_arrow = new QToolButton(this);
    m_arrow->setObjectName(QStringLiteral("filmArrow"));
    m_arrow->setFocusPolicy(Qt::TabFocus);
    m_arrow->setCheckable(true);
    m_arrow->setIconSize({14, 14});
    m_arrow->setCursor(Qt::PointingHandCursor);
    // As the handles that bring back a sidebar, and as quiet as the buttons that put one away.
    m_arrow->setStyleSheet(QStringLiteral("QToolButton{border:none;padding:0;border-radius:4px;background:#f2a83b}QToolButton:hover,QToolButton:focus{background:#ffc266}"
                                          "QToolButton:checked{background:rgba(128,136,148,45)}QToolButton:checked:hover,QToolButton:checked:focus{background:rgba(128,136,148,110)}"));
    connect(m_arrow, &QToolButton::clicked, this, &Filmstrip::setOpen);
    m_later = new QTimer(this); // not while someone still moves the timeline
    m_later->setSingleShot(true);
    connect(m_later, &QTimer::timeout, this, &Filmstrip::ask);
    connect(line, &Timeline::viewChanged, this, &Filmstrip::refresh);
    connect(preview->pictures(), &PastPictures::got, this, [this](int channel, const QDateTime &at, const QImage &image) {
        if (channel != m_cam.channel || !m_open)
            return;
        if (const double shape = double(image.width()) / qMax(1, image.height()); qAbs(m_shape.value(channel) - shape) > 0.05) {
            m_shape[channel] = shape; // other widths, so other times
            refresh();
            return;
        }
        for (Tile &t : m_tiles)
            if (t.at == at)
                t.image = image;
        update();
    });
    connect(preview->pictures(), &PastPictures::filled, this, [this] { m_busy = m_later->isActive(); });
    setOpen(false);
}

void Filmstrip::setOpen(bool on)
{
    m_open = on;
    m_preview->drop(); // it lies somewhere else then
    setFixedHeight(on ? kArrow + High + 4 : kArrow);
    m_arrow->setChecked(on);
    m_arrow->setIcon(on ? theme::icon(QStringLiteral("down")) : theme::icon(QStringLiteral("up"), QColor(0x231500)));
    m_arrow->setToolTip(on ? tr("Hide the row of pictures") : tr("Show a row of pictures above the timeline"));
    m_arrow->setAccessibleName(m_arrow->toolTip());
    refresh();
}

void Filmstrip::refresh()
{
    const auto from = m_open && isVisible() && m_preview->source ? m_preview->source() : std::nullopt;
    if (!from || from->cam.battery || width() < 50) {
        m_tiles.clear();
        m_busy = false;
        m_later->stop();
        m_preview->pictures()->fill({}, {});
        update();
        return;
    }
    m_cam = from->cam;
    // As many as fit, without gaps. They hang on the time of day rather than on the window, so they move
    // along with the timeline instead of being other ones after every little push.
    const double shape = qBound(0.6, m_shape.value(m_cam.channel, 16.0 / 9), 3.6);
    const double wide = width() / qMax(1.0, std::round(width() / (High * shape)));
    const double perPixel = m_line->secondsPerPixel(), seconds = wide * perPixel, begin = m_line->firstSecond();
    QList<Tile> now;
    bool missing = false;
    for (qint64 k = qint64(std::floor(begin / seconds)); double(k) * seconds < begin + width() * perPixel - 0.001; ++k) {
        Tile t;
        t.x = (double(k) * seconds - begin) / perPixel;
        t.width = wide;
        const QDateTime a = m_line->timeOf(double(k) * seconds), b = m_line->timeOf(double(k + 1) * seconds), middle = m_line->timeOf((double(k) + 0.5) * seconds);
        // A camera that only records when something happens may have nothing in the very middle.
        QDateTime best;
        for (const Span &s : from->footage) {
            if (s.end <= a || s.start >= b)
                continue;
            // The last moments of one that belongs to the picture next to it would only show the same again.
            if ((s.start < a || s.end > b) && qMax(a, s.start).msecsTo(qMin(b, s.end)) < qMin(6000.0, seconds * 250))
                continue;
            const QDateTime near = qBound(s.start, middle, s.end.addSecs(-1));
            if (!best.isValid() || qAbs(near.secsTo(middle)) < qAbs(best.secsTo(middle)))
                best = near;
        }
        if (best.isValid())
            if (const auto at = PastPictures::moment(from->footage, best, perPixel)) {
                t.at = *at;
                for (const Tile &old : std::as_const(m_tiles)) // the usual case, and cheaper than looking on disk
                    if (old.at == t.at && !old.image.isNull())
                        t.image = old.image;
                if (t.image.isNull())
                    t.image = m_preview->pictures()->known(m_cam, t.at);
                missing |= t.image.isNull();
            }
        now << t;
    }
    m_tiles = now;
    m_preview->pictures()->fill({}, {}); // what was wanted a moment ago
    m_busy = missing && !m_preview->pictures()->resting();
    missing ? m_later->start(250) : m_later->stop();
    update();
}

void Filmstrip::ask()
{
    if (m_preview->ready && !m_preview->ready()) { // what plays comes first
        m_later->start(300);
        return;
    }
    QList<QDateTime> all;
    for (const Tile &t : std::as_const(m_tiles))
        if (t.at.isValid() && t.image.isNull() && !all.contains(t.at))
            all << t.at;
    m_preview->pictures()->fill(m_cam, all);
}

void Filmstrip::paintEvent(QPaintEvent *)
{
    if (!m_open)
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    for (const Tile &t : std::as_const(m_tiles)) {
        const QRectF r(t.x + 1, kArrow, t.width - 2, High);
        if (t.image.isNull()) {
            QColor c = palette().alternateBase().color();
            if (!t.at.isValid())
                c.setAlphaF(0.35f);
            p.fillRect(r, c);
            continue;
        }
        p.fillRect(r, QColor(0x0b, 0x0c, 0x0f));
        const QSizeF size = QSizeF(t.image.size()).scaled(r.size(), Qt::KeepAspectRatio);
        p.drawImage(QRectF(r.center().x() - size.width() / 2, r.center().y() - size.height() / 2, size.width(), size.height()), t.image);
    }
}

void Filmstrip::resizeEvent(QResizeEvent *)
{
    m_arrow->setGeometry(width() / 2 - 22, 0, 44, kArrow - 2);
    refresh();
}

void Filmstrip::showEvent(QShowEvent *) { refresh(); }

const Filmstrip::Tile *Filmstrip::under(double x) const
{
    for (const Tile &t : m_tiles)
        if (t.at.isValid() && x >= t.x && x < t.x + t.width)
            return &t;
    return nullptr;
}

void Filmstrip::mouseReleaseEvent(QMouseEvent *e)
{
    if (const Tile *t = e->button() == Qt::LeftButton && e->position().y() >= kArrow ? under(e->position().x()) : nullptr)
        emit picked(t->at);
}

void Filmstrip::mouseMoveEvent(QMouseEvent *e)
{
    const Tile *t = e->position().y() >= kArrow ? under(e->position().x()) : nullptr;
    setCursor(t ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setToolTip(t ? t->at.toString(QStringLiteral("HH:mm:ss")) : QString());
}
