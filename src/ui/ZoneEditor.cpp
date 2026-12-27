// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ZoneEditor.h"
#include "Async.h"
#include "EventPictures.h"
#include "EventStore.h"
#include "Theme.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

ZoneCanvas::ZoneCanvas(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(480, 270);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
}

void ZoneCanvas::setPicture(const QImage &i)
{
    m_picture = i;
    update();
}

void ZoneCanvas::setNote(const QString &t)
{
    m_note = t;
    update();
}

void ZoneCanvas::setGrid(int columns, int rows, const QString &cells)
{
    m_grid = true;
    m_columns = qMax(1, columns);
    m_rows = qMax(1, rows);
    m_cells = cells.size() == m_columns * m_rows ? cells : QString(m_columns * m_rows, u'1');
    m_before.clear();
    update();
}

void ZoneCanvas::setBoxes(const QList<QRectF> &boxes)
{
    m_grid = false;
    m_boxes = boxes;
    m_before.clear();
    m_selected = -1;
    setCursor(Qt::CrossCursor);
    update();
}

QRectF ZoneCanvas::area() const
{
    const QSizeF shape = m_picture.isNull() ? QSizeF(16, 9) : QSizeF(m_picture.size());
    const QSizeF s = shape.scaled(size(), Qt::KeepAspectRatio);
    return {QPointF((width() - s.width()) / 2, (height() - s.height()) / 2), s};
}

QPointF ZoneCanvas::spot(const QPointF &p) const
{
    const QRectF a = area();
    return {qBound(0.0, (p.x() - a.x()) / a.width(), 1.0), qBound(0.0, (p.y() - a.y()) / a.height(), 1.0)};
}

void ZoneCanvas::remember()
{
    if (const State now{m_cells, m_boxes}; !(now == m_start))
        m_before << m_start;
    emit changed();
}

void ZoneCanvas::undo()
{
    if (m_before.isEmpty())
        return;
    const State s = m_before.takeLast();
    m_cells = s.cells;
    m_boxes = s.boxes;
    m_selected = -1;
    update();
    emit changed();
}

void ZoneCanvas::fill(bool watched)
{
    m_start = {m_cells, m_boxes};
    m_cells.fill(watched ? u'1' : u'0');
    remember();
    update();
}

void ZoneCanvas::removeBox()
{
    if (m_selected < 0 || m_selected >= m_boxes.size())
        return;
    m_start = {m_cells, m_boxes};
    m_boxes.removeAt(m_selected);
    m_selected = -1;
    remember();
    update();
}

// Every cell this part touches.
void ZoneCanvas::paintCells(const QRectF &r)
{
    const int x0 = qBound(0, int(r.left() * m_columns), m_columns - 1), x1 = qBound(0, int(std::ceil(r.right() * m_columns)) - 1, m_columns - 1);
    const int y0 = qBound(0, int(r.top() * m_rows), m_rows - 1), y1 = qBound(0, int(std::ceil(r.bottom() * m_rows)) - 1, m_rows - 1);
    for (int y = y0; y <= qMax(y0, y1); ++y)
        for (int x = x0; x <= qMax(x0, x1); ++x)
            m_cells[y * m_columns + x] = m_on ? u'1' : u'0';
}

int ZoneCanvas::cornerAt(const QPointF &p, int *box) const
{
    const QRectF a = area();
    for (int i = int(m_boxes.size()) - 1; i >= 0; --i) {
        const QRectF &b = m_boxes[i];
        const QPointF all[] = {b.topLeft(), b.topRight(), b.bottomLeft(), b.bottomRight()};
        for (int k = 0; k < 4; ++k)
            if (std::abs(a.x() + all[k].x() * a.width() - p.x()) < 9 && std::abs(a.y() + all[k].y() * a.height() - p.y()) < 9) {
                *box = i;
                return k;
            }
    }
    return -1;
}

void ZoneCanvas::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !area().adjusted(-10, -10, 10, 10).contains(e->position()))
        return;
    m_down = true;
    m_start = {m_cells, m_boxes};
    m_from = m_last = spot(e->position());
    m_drawn = {};
    m_corner = -1;
    if (m_grid) {
        if (m_brush)
            mouseMoveEvent(e);
        return;
    }
    int box = -1;
    m_corner = cornerAt(e->position(), &box);
    for (int i = int(m_boxes.size()) - 1; i >= 0 && box < 0; --i)
        if (m_boxes[i].contains(m_from))
            box = i;
    m_selected = box;
    if (box >= 0) {
        m_grabbed = m_boxes[box];
    } else if (m_boxes.size() >= m_most) {
        m_down = false;
        emit refused();
    }
    update();
    emit changed();
}

void ZoneCanvas::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_down) {
        if (!m_grid) {
            int box = -1;
            const int corner = cornerAt(e->position(), &box);
            const bool in = std::any_of(m_boxes.begin(), m_boxes.end(), [&](const QRectF &b) { return b.contains(spot(e->position())); });
            setCursor(corner == 0 || corner == 3 ? Qt::SizeFDiagCursor : corner > 0 ? Qt::SizeBDiagCursor : in ? Qt::SizeAllCursor : Qt::CrossCursor);
        } else {
            setCursor(Qt::CrossCursor);
        }
        return;
    }
    const QPointF at = spot(e->position());
    if (m_grid && m_brush) {
        // About as wide as a finger, and without holes when the mouse is quick.
        const double w = 3.0 / m_columns, h = w * area().width() / area().height();
        const int steps = 1 + int(qMax(std::abs(at.x() - m_last.x()) / w, std::abs(at.y() - m_last.y()) / h) * 2);
        for (int i = 0; i <= steps; ++i) {
            const QPointF p = m_last + (at - m_last) * i / steps;
            paintCells({p.x() - w / 2, p.y() - h / 2, w, h});
        }
    } else if (m_grid || m_selected < 0) {
        m_drawn = QRectF(m_from, at).normalized();
    } else if (m_corner < 0) {
        QRectF b = m_grabbed.translated(at - m_from);
        b.moveLeft(qBound(0.0, b.left(), 1 - b.width()));
        b.moveTop(qBound(0.0, b.top(), 1 - b.height()));
        m_boxes[m_selected] = b;
    } else {
        const QPointF fixed = m_corner == 0 ? m_grabbed.bottomRight() : m_corner == 1 ? m_grabbed.bottomLeft() : m_corner == 2 ? m_grabbed.topRight() : m_grabbed.topLeft();
        m_boxes[m_selected] = QRectF(fixed, at).normalized();
    }
    m_last = at;
    update();
}

void ZoneCanvas::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !m_down)
        return;
    m_down = false;
    const bool real = m_drawn.width() > 0.008 && m_drawn.height() > 0.008; // not just a click
    if (m_grid && !m_brush && real) {
        paintCells(m_drawn);
    } else if (!m_grid && m_selected < 0 && real) {
        m_boxes << m_drawn;
        m_selected = int(m_boxes.size()) - 1;
    } else if (!m_grid && m_selected >= 0 && (m_boxes[m_selected].width() < 0.008 || m_boxes[m_selected].height() < 0.008)) {
        m_boxes[m_selected] = m_grabbed; // squeezed to nothing
    }
    m_drawn = {};
    remember();
    update();
}

void ZoneCanvas::keyPressEvent(QKeyEvent *e)
{
    if (e->matches(QKeySequence::Undo))
        undo();
    else if (!m_grid && (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace))
        removeBox();
    else
        QWidget::keyPressEvent(e);
}

void ZoneCanvas::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing);
    const auto &c = theme::now();
    const QRectF a = area();
    p.fillRect(rect(), c.stage);
    if (m_picture.isNull()) {
        p.fillRect(a, QColor(0x23, 0x27, 0x2f));
        p.setPen(QColor(0xaa, 0xb1, 0xbd));
        p.drawText(a, Qt::AlignCenter | Qt::TextWordWrap, m_note);
    } else {
        p.drawImage(a, m_picture);
    }
    const auto place = [&](const QRectF &r) { return QRectF(a.x() + r.x() * a.width(), a.y() + r.y() * a.height(), r.width() * a.width(), r.height() * a.height()); };
    if (m_grid) {
        // One shape for all ignored cells, or the seams between them would show.
        QPainterPath off;
        off.setFillRule(Qt::WindingFill);
        for (int y = 0; y < m_rows; ++y)
            for (int x = 0; x < m_columns;) {
                const int from = x;
                while (x < m_columns && m_cells[y * m_columns + x] == u'0')
                    ++x;
                if (x > from)
                    off.addRect(place({double(from) / m_columns, double(y) / m_rows, double(x - from) / m_columns, 1.0 / m_rows}));
                else
                    ++x;
            }
        p.setRenderHint(QPainter::Antialiasing, false);
        p.fillPath(off, QColor(20, 22, 28, 165));
        p.save();
        p.setClipPath(off);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(255, 255, 255, 60), 1));
        for (double x = a.left() - a.height(); x < a.right(); x += 14)
            p.drawLine(QPointF(x, a.bottom()), QPointF(x + a.height(), a.top()));
        p.restore();
    } else {
        for (int i = 0; i < m_boxes.size(); ++i) {
            const QRectF r = place(m_boxes[i]);
            p.setPen(QPen(i == m_selected ? c.accent : QColor(255, 255, 255, 170), i == m_selected ? 2.5 : 1.5));
            p.setBrush(QColor(0, 0, 0, i == m_selected ? 190 : 235));
            p.drawRect(r);
            if (i == m_selected)
                for (const QPointF &k : {r.topLeft(), r.topRight(), r.bottomLeft(), r.bottomRight()}) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(c.accent);
                    p.drawEllipse(k, 5, 5);
                }
        }
    }
    if (!m_drawn.isEmpty()) {
        p.setPen(QPen(c.accent, 2));
        p.setBrush(m_grid && m_on ? QColor(255, 255, 255, 50) : QColor(0, 0, 0, 120));
        p.drawRect(place(m_drawn));
    }
}

// ---- The window --------------------------------------------------------------------------------

QString ZoneEditor::summary(const device::Field &f, const QJsonValue &now)
{
    if (f.kind == device::Field::Masks) {
        const auto n = now.toArray().size();
        return !n ? tr("Nothing") : n == 1 ? tr("1 spot") : tr("%1 spots").arg(n);
    }
    const QString s = now.toString();
    const auto on = s.count(u'1');
    if (on == s.size())
        return tr("The whole picture");
    return !on ? tr("Nowhere") : tr("%1% of the picture").arg(qBound(1, qRound(100.0 * double(on) / double(s.size())), 99));
}

ZoneEditor::ZoneEditor(const bc::Endpoint &ep, const Camera &cam, const device::Field &f, const QJsonValue &now, bool several, QWidget *parent) : QDialog(parent), m_field(f)
{
    const bool masks = f.kind == device::Field::Masks;
    setWindowTitle(masks ? tr("%1: privacy masks").arg(cam.name) : QStringLiteral("%1: %2").arg(cam.name, f.label));
    m_canvas = new ZoneCanvas;
    m_canvas->setNote(tr("Loading a picture from the camera…"));
    auto *bar = new QHBoxLayout;
    bar->setSpacing(4);
    const auto button = [&](const QString &text, const QString &tip, auto fn) {
        auto *b = new QToolButton;
        b->setText(text);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::TabFocus);
        b->setAutoRaise(true);
        connect(b, &QToolButton::clicked, this, fn);
        bar->addWidget(b);
        return b;
    };
    if (masks) {
        QList<QRectF> all;
        for (const auto &v : now.toArray()) {
            const QJsonArray r = v.toArray();
            all << QRectF(r[0].toDouble(), r[1].toDouble(), r[2].toDouble(), r[3].toDouble());
        }
        m_canvas->setMost(qMax(1, f.max));
        m_canvas->setBoxes(all);
        m_remove = button(tr("Remove"), tr("Remove the selected mask (Delete)"), [this] { m_canvas->removeBox(); });
    } else {
        m_canvas->setGrid(f.columns, f.rows, now.toString());
        const auto choice = [&](const QString &a, const QString &tipA, const QString &b, const QString &tipB, auto fn) {
            auto *box = new QWidget;
            box->setObjectName(QStringLiteral("segment"));
            box->setAttribute(Qt::WA_StyledBackground);
            auto *row = new QHBoxLayout(box);
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(0);
            auto *group = new QButtonGroup(this);
            for (const bool second : {false, true}) {
                auto *t = new QToolButton;
                t->setText(second ? b : a);
                t->setToolTip(second ? tipB : tipA);
                t->setCheckable(true);
                t->setChecked(!second);
                t->setFocusPolicy(Qt::TabFocus);
                group->addButton(t);
                row->addWidget(t);
                connect(t, &QToolButton::clicked, this, [fn, second] { fn(second); });
            }
            bar->addWidget(box);
        };
        choice(tr("Ignore"), tr("Draw over areas to ignore"), tr("Watch"), tr("Draw over areas to watch again"), [this](bool on) { m_canvas->setWatching(on); });
        bar->addSpacing(6);
        choice(tr("Box"), tr("Drag to select a rectangular area"), tr("Brush"), tr("Draw freely"), [this](bool on) { m_canvas->setBrush(on); });
        bar->addSpacing(6);
        button(tr("Watch all"), tr("Watch the whole picture"), [this] { m_canvas->fill(true); });
        button(tr("Ignore all"), tr("Ignore the whole picture, then draw the areas to watch"), [this] { m_canvas->fill(false); });
    }
    m_undo = button(tr("Undo"), tr("Ctrl+Z"), [this] { m_canvas->undo(); });
    bar->addStretch();
    m_text = new QLabel;
    m_text->setObjectName(QStringLiteral("muted"));
    bar->addWidget(m_text);

    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(18, 16, 18, 16);
    box->setSpacing(10);
    box->addLayout(bar);
    box->addWidget(m_canvas, 1);
    auto *hint = new QLabel(masks ? tr("Drag to draw a black box. It covers live video and all new recordings, on every device. You can't recover what's under it later.")
                                  : tr("The camera ignores striped areas. It only detects people, animals and vehicles in the areas you watch."));
    hint->setObjectName(QStringLiteral("muted"));
    hint->setWordWrap(true);
    box->addWidget(hint);
    auto *foot = new QHBoxLayout;
    if (several) {
        m_all = new QCheckBox(tr("Use this zone for motion and all other detections"));
        foot->addWidget(m_all);
    }
    foot->addStretch();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Apply"));
    buttons->button(QDialogButtonBox::Ok)->setToolTip(tr("To apply this to the camera, click Save on the settings page"));
    buttons->button(QDialogButtonBox::Ok)->setProperty("primary", true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    foot->addWidget(buttons);
    box->addLayout(foot);
    connect(m_canvas, &ZoneCanvas::changed, this, &ZoneEditor::tell);
    connect(m_canvas, &ZoneCanvas::refused, this, [this] { m_text->setText(tr("This camera supports up to %1 masks").arg(m_field.max)); });
    tell();
    resize(1040, 720);

    runAsync(this, [ep, cam] {
        bc::Session s(ep);
        s.login();
        return EventStore::image(eventpictures::glance(s, cam, 1600));
    }, [this](const QImage &i) {
        m_seen = !i.isNull();
        m_canvas->setPicture(i);
        m_canvas->setNote(tr("Couldn't load a picture from this camera"));
    }, [this](const QString &e) { m_canvas->setNote(tr("Couldn't load a picture from this camera.\n%1").arg(e)); });
}

void ZoneEditor::tell()
{
    m_undo->setEnabled(m_canvas->canUndo());
    if (m_remove)
        m_remove->setEnabled(m_canvas->selected() >= 0);
    const QString s = summary(m_field, value());
    m_text->setText(m_field.kind == device::Field::Masks ? tr("Hidden: %1").arg(s) : value().toString().contains(u'1') ? tr("Watched: %1").arg(s) : tr("No activity will be detected"));
}

QJsonValue ZoneEditor::value() const
{
    if (m_field.kind != device::Field::Masks)
        return m_canvas->cells();
    QJsonArray all;
    for (const QRectF &r : m_canvas->boxes())
        all << QJsonArray{r.x(), r.y(), r.width(), r.height()};
    return all;
}

bool ZoneEditor::forAll() const { return m_all && m_all->isChecked(); }
