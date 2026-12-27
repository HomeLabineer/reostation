// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "PtzPad.h"
#include "Devices.h"
#include "Async.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSlider>
#include <QSpinBox>
#include <QWidgetAction>
#include <QGridLayout>
#include <QInputDialog>
#include <QMenu>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>

// One camera's movement. Commands go out one after the other and only the newest wish counts, so
// a stop can neither overtake the move it belongs to nor wait behind older ones.
struct PtzPad::Motor {
    int channel = 0;
    Device device; // kept, so that it can be stopped even when the recorder was just taken out
    QString wanted, sent; // empty: standing still
    bool busy = false;
    int tries = 0;
    QMutex line;         // held while a command is under way
    bool closed = false; // guarded by line
};

static QIcon arrow(int x, int y)
{
    QPixmap p(48, 48);
    p.fill(Qt::transparent);
    QPainter g(&p);
    g.setRenderHint(QPainter::Antialiasing);
    g.translate(24, 24);
    g.rotate(qRadiansToDegrees(std::atan2(-y, x)));
    g.setPen(QPen(Qt::white, 5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath path;
    path.moveTo(-5, -11);
    path.lineTo(7, 0);
    path.lineTo(-5, 11);
    g.drawPath(path);
    return p;
}

PtzPad::PtzPad(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("ptzPad"));
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet(QStringLiteral(
        "#ptzPad{background:rgba(0,0,0,185);border-radius:14px}"
        "QToolButton{color:white;background:transparent;border:1px solid transparent;border-radius:9px;font-weight:600}"
        "QToolButton:hover{background:rgba(255,255,255,35)}QToolButton:pressed{background:#f2a93b;color:#1f2a36}"
        "QToolButton:focus{border-color:#f2a93b}QToolButton::menu-indicator{image:none}"));
    auto *grid = new QGridLayout(this);
    grid->setContentsMargins(6, 6, 6, 6);
    grid->setSpacing(2);
    const auto add = [&](int row, int col, const QString &name) {
        auto *b = new QToolButton;
        b->setFixedSize(40, 36);
        b->setIconSize({22, 22});
        b->setAccessibleName(name);
        b->setToolTip(name);
        b->setFocusPolicy(Qt::TabFocus);
        grid->addWidget(b, row, col);
        return b;
    };
    const auto held = [this](QToolButton *b, const QString &op) {
        b->setProperty("op", op);
        connect(b, &QToolButton::pressed, this, [this, op] { hold(op); });
        connect(b, &QToolButton::released, this, &PtzPad::halt);
    };
    const QStringList names{tr("Up and left"), tr("Up"), tr("Up and right"), tr("Left"), {}, tr("Right"), tr("Down and left"), tr("Down"), tr("Down and right")};
    for (int i = 0; i < 9; ++i) {
        if (i == 4)
            continue;
        const int x = i % 3 - 1, y = 1 - i / 3;
        auto *b = add(i / 3, i % 3, names[i]);
        b->setIcon(arrow(x, y));
        held(b, ptz::direction(x, y));
        m_arrows << b;
    }
    m_more = add(1, 1, tr("Saved positions and speed"));
    m_more->setText(QStringLiteral("•••"));
    m_menu = new QMenu(this);
    m_more->setMenu(m_menu);
    m_more->setPopupMode(QToolButton::InstantPopup);
    connect(m_menu, &QMenu::aboutToShow, this, &PtzPad::fillMenu);
    m_out = add(3, 0, tr("Zoom out (Page Down)"));
    m_out->setText(QStringLiteral("−"));
    m_in = add(3, 2, tr("Zoom in (Page Up)"));
    m_in->setText(QStringLiteral("+"));
    held(m_out, QStringLiteral("ZoomDec"));
    held(m_in, QStringLiteral("ZoomInc"));
    hide();
}

PtzPad::~PtzPad() { reset(); }

void PtzPad::reset()
{
    // Nobody will be left to stop a camera that is still turning, so do it here and now.
    for (const auto &m : std::as_const(m_motors)) {
        QMutexLocker lock(&m->line);
        m->closed = true;
        if (m->busy || !m->sent.isEmpty())
            for (int i = 0; i < 2; ++i)
                try {
                    NvrHttp http(m->device.ep, m->device.cert);
                    ptz::stop(http, m->channel);
                    break;
                } catch (const std::exception &) {
                }
    }
    m_motors.clear();
    m_able.clear();
    m_channel = -1;
    m_x = m_y = m_z = 0;
}

void PtzPad::setChannel(int channel)
{
    channel = devices::firstLens(channel); // both lenses sit on the same motor
    if (channel == m_channel)
        return;
    halt();
    m_x = m_y = m_z = 0;
    m_channel = channel;
    if (channel >= 0 && !m_able.contains(channel))
        ask(channel);
    refresh();
}

void PtzPad::ask(int channel)
{
    const Device d = devices::of(channel);
    if (!d.valid())
        return;
    runAsync(this, [d, channel] {
        NvrHttp http(d.ep, d.cert);
        return ptz::read(http, channel);
    }, [this, channel, host = d.ep.host](const ptz::Able &a) {
        if (host != devices::of(channel).ep.host)
            return;
        m_able[channel] = a;
        if (channel == m_channel)
            refresh();
    }, [](const QString &) {}); // asked again the next time this camera is opened
}

bool PtzPad::usable() const { return m_able.value(m_channel).any(); }

bool PtzPad::moving() const
{
    const auto m = m_motors.value(m_channel);
    return m && !m->wanted.isEmpty();
}

int PtzPad::speed() const { return m_able.value(m_channel).speed ? QList<int>{8, 25, 50}[m_pace] : 0; }

void PtzPad::refresh()
{
    const ptz::Able a = m_able.value(m_channel);
    for (QToolButton *b : std::as_const(m_arrows)) {
        const QString op = b->property("op").toString();
        const bool side = op.startsWith(u"Left") || op.startsWith(u"Right"), up = op.endsWith(u"Up") || op.endsWith(u"Down");
        b->setVisible((!side || a.pan) && (!up || a.tilt));
    }
    m_more->setVisible(a.places || a.speed || a.extras() || !a.patrols.isEmpty());
    m_in->setVisible(a.zoom);
    m_out->setVisible(a.zoom);
    emit changed();
}

void PtzPad::hold(const QString &op)
{
    if (!usable() || op.isEmpty())
        return;
    auto &m = m_motors[m_channel];
    if (!m) {
        m = std::make_shared<Motor>();
        m->channel = m_channel;
        m->device = devices::of(m_channel);
    }
    m->wanted = op;
    pump(m);
}

void PtzPad::halt()
{
    if (const auto m = m_motors.value(m_channel)) {
        m->wanted.clear();
        pump(m);
    }
}

void PtzPad::pump(const std::shared_ptr<Motor> &m)
{
    if (m->busy || m->wanted == m->sent || m->closed)
        return;
    m->busy = true;
    const QString op = m->wanted;
    runAsync(this, [m, op, pace = speed()] {
        QMutexLocker lock(&m->line);
        if (m->closed)
            return true;
        NvrHttp http(m->device.ep, m->device.cert);
        op.isEmpty() ? ptz::stop(http, m->channel) : ptz::move(http, m->channel, op, pace);
        return true;
    }, [this, m, op](bool) {
        m->busy = false;
        m->tries = 0;
        m->sent = op;
        pump(m);
    }, [this, m, op](const QString &why) {
        m->busy = false;
        if (!op.isEmpty()) {
            // It may have been heard all the same, so tell it to stop.
            m->sent = op;
            m->wanted.clear();
            emit failed(tr("Couldn't move the camera. %1").arg(why));
            pump(m);
        } else if (++m->tries < 8) {
            QTimer::singleShot(250, this, [this, m] { pump(m); });
        } else {
            m->tries = 0;
            m->sent.clear();
            emit failed(tr("The camera may still be moving. It didn't confirm the stop, so check it. %1").arg(why));
        }
    });
}

bool PtzPad::key(int key, bool down)
{
    if (!usable())
        return false;
    const ptz::Able a = m_able.value(m_channel);
    const auto set = [down](int &axis, int to) { axis = down ? to : axis == to ? 0 : axis; };
    switch (key) {
    case Qt::Key_Left: if (!a.pan) return false; set(m_x, -1); break;
    case Qt::Key_Right: if (!a.pan) return false; set(m_x, 1); break;
    case Qt::Key_Up: if (!a.tilt) return false; set(m_y, 1); break;
    case Qt::Key_Down: if (!a.tilt) return false; set(m_y, -1); break;
    case Qt::Key_PageUp: if (!a.zoom) return false; set(m_z, 1); break;
    case Qt::Key_PageDown: if (!a.zoom) return false; set(m_z, -1); break;
    default: return false;
    }
    if (m_x || m_y)
        hold(ptz::direction(m_x, m_y));
    else if (m_z)
        hold(m_z > 0 ? QStringLiteral("ZoomInc") : QStringLiteral("ZoomDec"));
    else
        halt();
    return true;
}

// Something other than turning by hand.
void PtzPad::once(const std::function<void(NvrHttp &, int)> &what, bool reread)
{
    const int channel = m_channel;
    runAsync(this, [d = devices::of(channel), channel, what] {
        NvrHttp http(d.ep, d.cert);
        what(http, channel);
        return true;
    }, [this, channel, reread](bool) {
        if (reread)
            ask(channel);
    }, [this](const QString &why) { emit failed(why); });
}

void PtzPad::fillMenu()
{
    m_menu->clear();
    qDeleteAll(m_menu->findChildren<QMenu *>(Qt::FindDirectChildrenOnly)); // clear() leaves those behind
    const ptz::Able a = m_able.value(m_channel);
    for (const ptz::Place &p : a.saved)
        m_menu->addAction(p.name, this, [this, p] { once([id = p.id](NvrHttp &h, int ch) { ptz::go(h, ch, id); }); });
    if (a.places) {
        if (a.saved.isEmpty())
            m_menu->addAction(tr("No saved positions yet"))->setEnabled(false);
        m_menu->addSeparator();
        m_menu->addAction(tr("Save this position…"), this, [this, a] {
            auto *d = new QInputDialog(window());
            d->setAttribute(Qt::WA_DeleteOnClose);
            d->setWindowTitle(tr("Save this position"));
            d->setLabelText(tr("Name"));
            connect(d, &QInputDialog::textValueSelected, this, [this, id = a.freeId, channel = m_channel](const QString &t) {
                if (const QString name = t.trimmed().left(31); !name.isEmpty() && channel == m_channel)
                    once([p = ptz::Place{id, name}](NvrHttp &h, int ch) { ptz::savePlace(h, ch, p); }, true);
            });
            d->open();
        })->setEnabled(a.freeId >= 0);
        if (!a.saved.isEmpty()) {
            auto *remove = m_menu->addMenu(tr("Remove a position"));
            for (const ptz::Place &p : a.saved)
                remove->addAction(p.name, this, [this, p] { once([p](NvrHttp &h, int ch) { ptz::removePlace(h, ch, p); }, true); });
        }
    }
    if (!a.patrols.isEmpty() || (a.freePatrol >= 0 && a.saved.size() > 1)) {
        m_menu->addSeparator();
        for (const ptz::Place &p : a.patrols) {
            m_menu->addAction(tr("Start patrol %1").arg(p.name), this, [this, p] { once([id = p.id](NvrHttp &h, int ch) { ptz::patrol(h, ch, id, true); }); });
            m_menu->addAction(tr("Stop patrol %1").arg(p.name), this, [this, p] { once([id = p.id](NvrHttp &h, int ch) { ptz::patrol(h, ch, id, false); }); });
        }
        if (a.freePatrol >= 0 && a.saved.size() > 1)
            m_menu->addAction(tr("New patrol…"), this, [this, a] { makePatrol(a); });
        if (!a.patrols.isEmpty()) {
            auto *remove = m_menu->addMenu(tr("Remove a patrol"));
            for (const ptz::Place &p : a.patrols)
                remove->addAction(p.name, this, [this, p] { once([p](NvrHttp &h, int ch) { ptz::removePatrol(h, ch, p); }, true); });
        }
    }
    fillExtras(a);
    if (a.speed) {
        m_menu->addSeparator();
        const QStringList paces{tr("Slow"), tr("Normal speed"), tr("Fast")};
        for (int i = 0; i < 3; ++i) {
            QAction *one = m_menu->addAction(paces[i], this, [this, i] { m_pace = i; });
            one->setCheckable(true);
            one->setChecked(i == m_pace);
        }
    }
}

void PtzPad::fillExtras(const ptz::Able &a)
{
    if (!a.extras())
        return;
    m_menu->addSeparator();
    const auto toggle = [this](QMenu *in, const QString &text, bool on, const std::function<void(NvrHttp &, int, bool)> &set) {
        QAction *one = in->addAction(text, this, [this, on, set] { once([on, set](NvrHttp &h, int ch) { set(h, ch, !on); }, true); });
        one->setCheckable(true);
        one->setChecked(on);
        return one;
    };
    if (a.tracks)
        toggle(m_menu, tr("Track people and animals"), *a.tracks, [](NvrHttp &h, int ch, bool on) { ptz::setTracking(h, ch, on); })->setObjectName(QStringLiteral("track"));
    if (a.guard) {
        auto *guard = m_menu->addMenu(tr("Home position"));
        guard->addAction(tr("Go to home position"), this, [this] { once([](NvrHttp &h, int ch) { ptz::goToGuard(h, ch); }); })->setEnabled(a.guard->set);
        guard->addAction(tr("Set current position as home"), this, [this] { once([](NvrHttp &h, int ch) { ptz::setGuardHere(h, ch); }, true); })->setObjectName(QStringLiteral("guardHere"));
        toggle(guard, tr("Return home after %1 seconds").arg(a.guard->seconds), a.guard->on && a.guard->set, [](NvrHttp &h, int ch, bool on) { ptz::setGuard(h, ch, on); })->setEnabled(a.guard->set);
    }
    if (a.focus || a.autoFocus) {
        auto *focus = m_menu->addMenu(tr("Focus"));
        if (a.autoFocus)
            toggle(focus, tr("Autofocus"), *a.autoFocus, [](NvrHttp &h, int ch, bool on) { ptz::setAutoFocus(h, ch, on); })->setObjectName(QStringLiteral("autoFocus"));
        if (a.focus) {
            auto *holder = new QWidgetAction(focus);
            auto *w = new QWidget;
            auto *row = new QHBoxLayout(w);
            row->setContentsMargins(12, 6, 12, 8);
            auto *slider = new QSlider(Qt::Horizontal);
            slider->setObjectName(QStringLiteral("focus"));
            slider->setRange(a.focusMin, a.focusMax);
            slider->setPageStep(qMax(1, (a.focusMax - a.focusMin) / 20));
            slider->setValue(a.focusAt);
            slider->setMinimumWidth(180);
            slider->setAccessibleName(tr("Focus"));
            row->addWidget(new QLabel(tr("Focus")));
            row->addWidget(slider);
            holder->setDefaultWidget(w);
            focus->addAction(holder);
            // The motor takes a while, so it only gets where the slider comes to rest.
            auto *rest = new QTimer(slider);
            rest->setSingleShot(true);
            rest->setInterval(350);
            connect(slider, &QSlider::valueChanged, rest, qOverload<>(&QTimer::start));
            connect(rest, &QTimer::timeout, this, [this, slider, channel = m_channel] {
                const int at = slider->value();
                if (channel != m_channel) // another camera is open by now
                    return;
                m_able[channel].focusAt = at;
                once([at](NvrHttp &h, int ch) { ptz::focusAt(h, ch, at); });
            });
        }
    }
}

// Goes round the saved positions, one after the other.
void PtzPad::makePatrol(const ptz::Able &a)
{
    auto *d = new QDialog(window());
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName(QStringLiteral("patrol"));
    d->setWindowTitle(tr("New patrol"));
    auto *form = new QFormLayout(d);
    form->setContentsMargins(20, 18, 20, 18);
    auto *name = new QLineEdit;
    name->setMaxLength(31);
    form->addRow(tr("&Name"), name);
    QList<QCheckBox *> stops;
    auto *list = new QVBoxLayout;
    for (const ptz::Place &p : a.saved) {
        auto *c = new QCheckBox(p.name);
        c->setChecked(stops.size() < 16);
        stops << c;
        list->addWidget(c);
    }
    form->addRow(tr("Patrol stops"), list);
    auto *stay = new QSpinBox;
    stay->setRange(1, 30);
    stay->setValue(10);
    stay->setSuffix(tr(" seconds"));
    form->addRow(tr("&Time at each stop"), stay);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *go = b->addButton(tr("Save"), QDialogButtonBox::AcceptRole);
    go->setProperty("primary", true);
    form->addRow(b);
    const auto look = [=] {
        const auto n = std::count_if(stops.begin(), stops.end(), [](QCheckBox *c) { return c->isChecked(); });
        go->setEnabled(!name->text().trimmed().isEmpty() && n >= 2 && n <= 16);
    };
    connect(name, &QLineEdit::textChanged, d, look);
    for (QCheckBox *c : std::as_const(stops))
        connect(c, &QCheckBox::toggled, d, look);
    look();
    connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
    connect(b, &QDialogButtonBox::accepted, d, [=, this, channel = m_channel] {
        QList<ptz::Place> visits;
        for (int i = 0; i < stops.size(); ++i)
            if (stops[i]->isChecked())
                visits << a.saved[i];
        if (channel == m_channel)
            once([id = a.freePatrol, n = name->text().trimmed(), visits, s = stay->value()](NvrHttp &h, int ch) { ptz::savePatrol(h, ch, id, n, visits, s); }, true);
        d->accept();
    });
    d->open();
}
