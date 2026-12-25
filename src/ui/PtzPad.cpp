#include "PtzPad.h"
#include "Async.h"

#include <QGridLayout>
#include <QInputDialog>
#include <QMenu>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QToolButton>

// One camera's movement. Commands go out one after the other and only the newest wish counts, so
// a stop can neither overtake the move it belongs to nor wait behind older ones.
struct PtzPad::Motor {
    int channel = 0;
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

PtzPad::~PtzPad() { setDevice({}, {}); }

void PtzPad::setDevice(const bc::Endpoint &ep, const QByteArray &certificate)
{
    // Nobody will be left to stop a camera that is still turning, so do it here and now.
    for (const auto &m : std::as_const(m_motors)) {
        QMutexLocker lock(&m->line);
        m->closed = true;
        if (m->busy || !m->sent.isEmpty())
            for (int i = 0; i < 2; ++i)
                try {
                    NvrHttp http(m_ep, m_cert);
                    ptz::stop(http, m->channel);
                    break;
                } catch (const std::exception &) {
                }
    }
    m_motors.clear();
    m_able.clear();
    m_channel = -1;
    m_x = m_y = m_z = 0;
    m_ep = ep;
    m_cert = certificate;
}

void PtzPad::setChannel(int channel)
{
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
    if (m_ep.host.isEmpty())
        return;
    runAsync(this, [ep = m_ep, cert = m_cert, channel] {
        NvrHttp http(ep, cert);
        return ptz::read(http, channel);
    }, [this, channel, host = m_ep.host](const ptz::Able &a) {
        if (host != m_ep.host)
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
    m_more->setVisible(a.places || a.speed || !a.patrols.isEmpty());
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
    runAsync(this, [ep = m_ep, cert = m_cert, m, op, pace = speed()] {
        QMutexLocker lock(&m->line);
        if (m->closed)
            return true;
        NvrHttp http(ep, cert);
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
            emit failed(tr("The camera didn't move. %1").arg(why));
            pump(m);
        } else if (++m->tries < 8) {
            QTimer::singleShot(250, this, [this, m] { pump(m); });
        } else {
            m->tries = 0;
            m->sent.clear();
            emit failed(tr("The camera may still be turning: it didn't answer to stop. %1").arg(why));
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
    runAsync(this, [ep = m_ep, cert = m_cert, channel, what] {
        NvrHttp http(ep, cert);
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
    if (!a.patrols.isEmpty()) {
        m_menu->addSeparator();
        for (const ptz::Place &p : a.patrols) {
            m_menu->addAction(tr("Start patrol %1").arg(p.name), this, [this, p] { once([id = p.id](NvrHttp &h, int ch) { ptz::patrol(h, ch, id, true); }); });
            m_menu->addAction(tr("Stop patrol %1").arg(p.name), this, [this, p] { once([id = p.id](NvrHttp &h, int ch) { ptz::patrol(h, ch, id, false); }); });
        }
    }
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
