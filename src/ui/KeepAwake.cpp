// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "KeepAwake.h"
#include "LiveView.h"
#include "MpvWidget.h"
#include "Report.h"

#ifndef Q_OS_WIN
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#endif
#include <QEvent>
#include <QRandomGenerator>
#include <QTimer>
#include <QWindow>

#ifndef Q_OS_WIN // see KeepAwake_win.cpp
static const QString kPortal = QStringLiteral("org.freedesktop.portal.Desktop"), kRequest = QStringLiteral("org.freedesktop.portal.Request");
static const QString kSaver = QStringLiteral("org.freedesktop.ScreenSaver");

static void closeRequest(const QString &path)
{
    QDBusConnection::sessionBus().send(QDBusMessage::createMethodCall(kPortal, path, kRequest, QStringLiteral("Close")));
}

static void uninhibit(uint cookie)
{
    QDBusMessage m = QDBusMessage::createMethodCall(kSaver, QStringLiteral("/org/freedesktop/ScreenSaver"), kSaver, QStringLiteral("UnInhibit"));
    QDBusConnection::sessionBus().send(m << cookie);
}
#endif

KeepAwake::KeepAwake(QObject *parent) : QObject(parent)
{
    // Windows tell when they change; that a recording was paused or another page opened is seen here.
    m_look = new QTimer(this);
    m_look->setInterval(1000);
    connect(m_look, &QTimer::timeout, this, &KeepAwake::look);
    // A desktop service that starts late, or once more, knows nothing of us. A moment later it is ready.
    m_again = new QTimer(this);
    m_again->setSingleShot(true);
    m_again->setInterval(1500);
    connect(m_again, &QTimer::timeout, this, [this] {
        if (m_wanted && m_by == Nobody && m_asking == Nobody)
            ask(Portal);
    });
#ifndef Q_OS_WIN
    auto *services = new QDBusServiceWatcher(this);
    services->setConnection(QDBusConnection::sessionBus());
    services->setWatchMode(QDBusServiceWatcher::WatchForOwnerChange);
    services->addWatchedService(kPortal);
    services->addWatchedService(kSaver);
    connect(services, &QDBusServiceWatcher::serviceOwnerChanged, this, [this](const QString &name, const QString &before) {
        if (!before.isEmpty() && m_by == (name == kPortal ? Portal : ScreenSaver)) {
            listen(false);
            m_by = Nobody;
        }
        if (m_wanted && m_by == Nobody)
            m_again->start();
    });
#endif
}

KeepAwake::~KeepAwake() { release(); }

void KeepAwake::watch(QWidget *window)
{
    m_windows.removeAll(nullptr);
    m_windows << window;
    window->installEventFilter(this);
    look();
}

bool KeepAwake::eventFilter(QObject *o, QEvent *e)
{
    switch (e->type()) {
    case QEvent::Show: // only now it surely has a window of the desktop, which knows whether anything of it can be seen
        if (auto *w = qobject_cast<QWidget *>(o); w && w->windowHandle())
            w->windowHandle()->installEventFilter(this);
        [[fallthrough]];
    case QEvent::Hide: case QEvent::Expose: case QEvent::WindowStateChange:
        if (!std::exchange(m_soon, true)) // when the window has dealt with it
            QMetaObject::invokeMethod(this, [this] {
                m_soon = false;
                look();
            }, Qt::QueuedConnection);
        break;
    default:
        break;
    }
    return QObject::eventFilter(o, e);
}

static bool showsVideo(const QWidget *window)
{
    for (const auto *l : window->findChildren<LiveView *>())
        if (l->isVisible() && l->active())
            return true;
    for (const auto *v : window->findChildren<MpvWidget *>())
        if (v->isVisible() && v->running())
            return true;
    return false;
}

void KeepAwake::look()
{
    bool full = false, wanted = false, unseen = false;
    for (const auto &w : std::as_const(m_windows))
        if (w && w->isVisible() && w->isFullScreen()) {
            full = true;
            if (w->isMinimized() || !showsVideo(w))
                continue;
            (w->windowHandle() && w->windowHandle()->isExposed() ? wanted : unseen) = true;
        }
    if (full != m_look->isActive())
        full ? m_look->start() : m_look->stop();
    // On Wayland this is how a window learns that it was minimized. But a busy desktop makes it look like that
    // for a moment, too.
    if (wanted || !unseen || !m_wanted)
        m_unseen.invalidate();
    else if (!m_unseen.isValid())
        m_unseen.start();
    if (wanted == m_wanted || (m_unseen.isValid() && !m_unseen.hasExpired(1500)))
        return;
    m_wanted = wanted;
    wanted ? ask(Portal) : release();
}

#ifndef Q_OS_WIN
// The portal also works inside a sandbox. Not every desktop has it, or lets it do this.
void KeepAwake::ask(By by)
{
    m_asking = by;
    const int serial = ++m_serial;
    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString why = tr("Showing cameras in full screen");
    QDBusMessage m;
    if (by == Portal) {
        const QString token = QStringLiteral("reostation%1").arg(QRandomGenerator::global()->generate());
        m_request = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(bus.baseService().mid(1).replace(u'.', u'_'), token);
        listen(true); // first, or a quick answer would be missed
        m = QDBusMessage::createMethodCall(kPortal, QStringLiteral("/org/freedesktop/portal/desktop"), QStringLiteral("org.freedesktop.portal.Inhibit"), QStringLiteral("Inhibit"));
        m << QString() << 8u /* being idle */ << QVariantMap{{QStringLiteral("handle_token"), token}, {QStringLiteral("reason"), why}};
    } else {
        m = QDBusMessage::createMethodCall(kSaver, QStringLiteral("/org/freedesktop/ScreenSaver"), kSaver, QStringLiteral("Inhibit"));
        m << QStringLiteral("ReoStation") << why;
    }
    auto *w = new QDBusPendingCallWatcher(bus.asyncCall(m), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w, by, serial] {
        w->deleteLater();
        const QVariant what = w->isError() ? QVariant() : w->reply().arguments().value(0);
        const QString path = what.value<QDBusObjectPath>().path(); // of the portal's request
        const uint cookie = what.typeId() == QMetaType::UInt ? what.toUInt() : 0; // or what the screen saver knows it by
        const bool good = by == Portal ? !path.isEmpty() : what.typeId() == QMetaType::UInt;
        if (serial != m_serial) { // nobody wants it any more
            if (good)
                by == Portal ? closeRequest(path) : uninhibit(cookie);
            return;
        }
        if (!good) {
            refused(by, w->isError() ? w->error().message() : QStringLiteral("odd answer"));
            return;
        }
        m_asking = Nobody;
        m_by = by;
        if (by == ScreenSaver)
            m_cookie = cookie;
    });
}

// The portal says yes at once, and only later whether the desktop has done it.
void KeepAwake::answered(uint response, const QVariantMap &)
{
    if (response == 0 || (m_by != Portal && m_asking != Portal))
        return;
    if (m_by == Portal)
        closeRequest(m_request);
    m_by = Nobody;
    refused(Portal, QStringLiteral("the desktop refused"));
}

void KeepAwake::refused(By by, const QString &why)
{
    logbook::add(QStringLiteral("screen"), QStringLiteral("%1 doesn't keep it on: %2").arg(by == Portal ? kPortal : kSaver, why));
    if (by == Portal) {
        listen(false);
        ask(ScreenSaver);
    } else {
        m_asking = Nobody;
    }
}

void KeepAwake::release()
{
    ++m_serial; // an answer still on its way is given back
    m_asking = Nobody;
    listen(false);
    if (m_by == Portal)
        closeRequest(m_request);
    else if (m_by == ScreenSaver)
        uninhibit(m_cookie);
    m_by = Nobody;
}

void KeepAwake::listen(bool on)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString signal = QStringLiteral("Response");
    if (on)
        bus.connect(kPortal, m_request, kRequest, signal, this, SLOT(answered(uint, QVariantMap)));
    else if (!m_request.isEmpty())
        bus.disconnect(kPortal, m_request, kRequest, signal, this, SLOT(answered(uint, QVariantMap)));
}
#endif
