// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "LayoutEditor.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

static constexpr double kSmallest = 0.08, kGrip = 12, kSnap = 10;

LayoutEditor::LayoutEditor(QWidget *parent) : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
}

void LayoutEditor::setTiles(const QList<Placement> &tiles)
{
    m_tiles = tiles;
    m_hasSelection = false;
    update();
    emit changed();
}

QRectF LayoutEditor::pixels(const QRectF &r) const
{
    return {r.x() * width(), r.y() * height(), r.width() * width(), r.height() * height()};
}

int LayoutEditor::edgesAt(const QRectF &r, const QPointF &p) const
{
    int e = 0;
    if (p.x() < r.left() + kGrip) e |= Qt::LeftEdge;
    else if (p.x() > r.right() - kGrip) e |= Qt::RightEdge;
    if (p.y() < r.top() + kGrip) e |= Qt::TopEdge;
    else if (p.y() > r.bottom() - kGrip) e |= Qt::BottomEdge;
    return e;
}

int LayoutEditor::tileAt(const QPointF &p) const
{
    for (int i = int(m_tiles.size()) - 1; i >= 0; --i)
        if (pixels(m_tiles[i].rect).contains(p))
            return i;
    return -1;
}

double LayoutEditor::snap(double v, bool horizontal, double tolerance) const
{
    double best = v, distance = tolerance;
    const auto consider = [&](double line) {
        if (qAbs(line - v) < distance) {
            distance = qAbs(line - v);
            best = line;
        }
    };
    for (double line : {0.0, 0.5, 1.0})
        consider(line);
    for (int i = 0; i + 1 < m_tiles.size(); ++i) {
        const QRectF &r = m_tiles[i].rect;
        consider(horizontal ? r.left() : r.top());
        consider(horizontal ? r.right() : r.bottom());
    }
    return best;
}

// Gives the selected tile the camera's own proportions, holding the side opposite the dragged one.
QRectF LayoutEditor::shaped(QRectF r, int edges) const
{
    if (!m_keepShape || !width() || !height())
        return r;
    const double ratio = m_shapes.value(m_tiles.last().channel, 16.0 / 9) * height() / width(); // in page fractions
    double w = r.width(), h = w / ratio;
    if (!(edges & (Qt::LeftEdge | Qt::RightEdge))) {
        h = r.height();
        w = h * ratio;
    }
    const double right = edges & Qt::LeftEdge ? r.right() : 1 - r.left();
    const double down = edges & Qt::TopEdge ? r.bottom() : 1 - r.top();
    const double shrink = qMin(1.0, qMin(right / w, down / h));
    w *= shrink;
    h *= shrink;
    return {edges & Qt::LeftEdge ? r.right() - w : r.left(), edges & Qt::TopEdge ? r.bottom() - h : r.top(), w, h};
}

// The same place and size the picture itself gives it, so one covers the other.
QRectF LayoutEditor::labelOf(const Placement &t) const
{
    const QRect r = pixels(t.rect).toRect().adjusted(1, 1, -1, -1);
    const QString text = fontMetrics().elidedText(m_names.value(t.channel), Qt::ElideRight, r.width() - 32);
    const QSize s(fontMetrics().horizontalAdvance(text) + 16, fontMetrics().height() + 6);
    return layouts::labelRect(r.size(), s, m_labels.value(t.channel)).translated(r.topLeft());
}

QRectF LayoutEditor::labelRect(int channel) const
{
    for (const Placement &t : m_tiles)
        if (t.channel == channel)
            return labelOf(t);
    return {};
}

void LayoutEditor::setLabels(const QHash<int, QPointF> &l)
{
    m_labels = l;
    update();
    emit labelsChanged();
}

void LayoutEditor::setKeepShape(bool on)
{
    m_keepShape = on;
    if (on && m_hasSelection)
        setSelectedRect(m_tiles.last().rect);
}

void LayoutEditor::setSelectedRect(const QRectF &wanted)
{
    if (!m_hasSelection)
        return;
    QRectF r = wanted;
    r.setSize({qBound(kSmallest, r.width(), 1.0), qBound(kSmallest, r.height(), 1.0)});
    // Follow whichever side was changed.
    const bool heightOnly = qAbs(r.width() - m_tiles.last().rect.width()) < 1e-6 && qAbs(r.height() - m_tiles.last().rect.height()) > 1e-6;
    r.moveTo(qBound(0.0, r.x(), 1 - r.width()), qBound(0.0, r.y(), 1 - r.height()));
    m_tiles.last().rect = shaped(r, heightOnly ? Qt::BottomEdge : Qt::RightEdge);
    update();
    emit changed();
}

void LayoutEditor::add(int channel)
{
    for (const Placement &p : m_tiles)
        if (p.channel == channel)
            return;
    m_tiles.append({channel, QRectF(0.35, 0.35, 0.3, 0.3)});
    m_hasSelection = true;
    m_tiles.last().rect = shaped(m_tiles.last().rect, Qt::RightEdge);
    update();
    emit changed();
}

void LayoutEditor::removeSelected()
{
    if (!m_hasSelection || m_tiles.size() < 2) // a layout needs at least one camera
        return;
    m_tiles.removeLast();
    m_hasSelection = false;
    update();
    emit changed();
}

void LayoutEditor::mousePressEvent(QMouseEvent *e)
{
    const int i = tileAt(e->position());
    m_hasSelection = i >= 0;
    if (m_hasSelection) {
        m_tiles.append(m_tiles.takeAt(i)); // to the front
        m_down = e->button() == Qt::LeftButton;
        m_press = e->position();
        m_start = m_tiles.last().rect;
        m_edges = edgesAt(pixels(m_start), m_press);
        const QRectF label = labelOf(m_tiles.last());
        m_onLabel = label.contains(m_press);
        m_labelStart = label.topLeft();
    }
    setFocus();
    update();
    emit changed();
}

void LayoutEditor::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_down) {
        const int i = tileAt(e->position()), g = i < 0 ? 0 : edgesAt(pixels(m_tiles[i].rect), e->position());
        if (i >= 0 && labelOf(m_tiles[i]).contains(e->position())) {
            setCursor(Qt::OpenHandCursor);
            return;
        }
        const bool lr = g & (Qt::LeftEdge | Qt::RightEdge), tb = g & (Qt::TopEdge | Qt::BottomEdge);
        const bool falling = g == (Qt::LeftEdge | Qt::TopEdge) || g == (Qt::RightEdge | Qt::BottomEdge);
        setCursor(i < 0 ? Qt::ArrowCursor : lr && tb ? (falling ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor)
                  : lr ? Qt::SizeHorCursor : tb ? Qt::SizeVerCursor : Qt::SizeAllCursor);
        return;
    }
    if (m_onLabel) {
        const Placement &t = m_tiles.last();
        const QRect r = pixels(t.rect).toRect().adjusted(1, 1, -1, -1);
        const QSize s = labelOf(t).size().toSize();
        const QPointF to = m_labelStart + e->position() - m_press - r.topLeft();
        QPointF place = layouts::labelPlace(r.size(), s, to);
        if (!(e->modifiers() & Qt::AltModifier))
            for (double x : {0.0, 0.5, 1.0}) {
                const QPoint line = layouts::labelRect(r.size(), s, {x, x}).topLeft();
                if (qAbs(line.x() - to.x()) < kSnap)
                    place.setX(x);
                if (qAbs(line.y() - to.y()) < kSnap)
                    place.setY(x);
            }
        m_labels[t.channel] = place;
        setCursor(Qt::ClosedHandCursor);
        update();
        emit labelsChanged();
        return;
    }
    const double dx = (e->position().x() - m_press.x()) / width(), dy = (e->position().y() - m_press.y()) / height();
    const bool free = e->modifiers() & Qt::AltModifier;
    const double tx = free ? 0 : kSnap / width(), ty = free ? 0 : kSnap / height();
    QRectF r = m_start;
    if (!m_edges) {
        const auto place = [&](double start, double length, bool horizontal, double t) {
            const double a = snap(start, horizontal, t), b = snap(start + length, horizontal, t) - length;
            const double at = qAbs(a - start) > 1e-9 && (qAbs(b - start) < 1e-9 || qAbs(a - start) <= qAbs(b - start)) ? a : b;
            return qBound(0.0, at, 1 - length);
        };
        r.moveTo(place(r.x() + dx, r.width(), true, tx), place(r.y() + dy, r.height(), false, ty));
    } else {
        if (m_edges & Qt::LeftEdge)
            r.setLeft(qBound(0.0, snap(r.left() + dx, true, tx), r.right() - kSmallest));
        if (m_edges & Qt::RightEdge)
            r.setRight(qBound(r.left() + kSmallest, snap(r.right() + dx, true, tx), 1.0));
        if (m_edges & Qt::TopEdge)
            r.setTop(qBound(0.0, snap(r.top() + dy, false, ty), r.bottom() - kSmallest));
        if (m_edges & Qt::BottomEdge)
            r.setBottom(qBound(r.top() + kSmallest, snap(r.bottom() + dy, false, ty), 1.0));
        r = shaped(r, m_edges);
    }
    m_tiles.last().rect = r;
    update();
    emit changed();
}

void LayoutEditor::mouseReleaseEvent(QMouseEvent *) { m_down = m_onLabel = false; }

void LayoutEditor::keyPressEvent(QKeyEvent *e)
{
    const QPointF d = e->key() == Qt::Key_Left ? QPointF(-0.01, 0) : e->key() == Qt::Key_Right ? QPointF(0.01, 0)
                      : e->key() == Qt::Key_Up ? QPointF(0, -0.01) : e->key() == Qt::Key_Down ? QPointF(0, 0.01) : QPointF();
    if (!d.isNull() && m_hasSelection && e->modifiers() & Qt::ControlModifier) {
        QPointF &l = m_labels[m_tiles.last().channel];
        l = {qBound(0.0, l.x() + 2 * d.x(), 1.0), qBound(0.0, l.y() + 2 * d.y(), 1.0)};
        update();
        emit labelsChanged();
    } else if (!d.isNull() && m_hasSelection) {
        QRectF r = m_tiles.last().rect;
        if (e->modifiers() & Qt::ShiftModifier)
            r.setSize({r.width() + d.x(), r.height() + d.y()});
        else
            r.translate(d);
        setSelectedRect(r);
    } else if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) {
        removeSelected();
    } else {
        QWidget::keyPressEvent(e);
    }
}

void LayoutEditor::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < m_tiles.size(); ++i) {
        const QRectF r = pixels(m_tiles[i].rect).adjusted(2, 2, -2, -2);
        const bool on = m_hasSelection && i + 1 == m_tiles.size();
        const QColor line = on ? QColor(0xf2, 0xa9, 0x3b) : QColor(255, 255, 255, 170);
        // Hide the outline of tiles behind this one.
        p.fillRect(r, QColor(0, 0, 0, on ? 40 : 90));
        p.setPen(QPen(line, on ? 3 : 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r);
        if (on) {
            p.setBrush(line);
            p.setPen(Qt::NoPen);
            for (const QPointF &c : {r.topLeft(), r.topRight(), r.bottomLeft(), r.bottomRight()})
                p.drawRect(QRectF(c.x() - 5, c.y() - 5, 10, 10));
        }
        const QRectF label = labelOf(m_tiles[i]);
        p.setPen(QPen(line, 1.5));
        p.setBrush(QColor(0, 0, 0, 200));
        p.drawRoundedRect(label, 4, 4);
        p.setPen(Qt::white);
        p.drawText(label, Qt::AlignCenter, fontMetrics().elidedText(m_names.value(m_tiles[i].channel), Qt::ElideRight, int(label.width()) - 14));
    }
}
