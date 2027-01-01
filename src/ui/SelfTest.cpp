// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Autostart.h"
#include "SelfTest.h"
#include "CameraList.h"
#include "CameraWindow.h"
#include "Find.h"
#include "Movie.h"
#include "Timeline.h"
#include "Volumes.h"
#include "AlertSettings.h"
#include "GroupingSettings.h"
#include "CarePanel.h"
#include "WeekEditor.h"
#include "CutPage.h"
#include "Diagnostics.h"
#include "DoorWatch.h"
#include "Devices.h"
#include "PinLock.h"
#include "SettingsPage.h"
#include "CutSave.h"
#include "EventsPage.h"
#include "DayCalendar.h"
#include "Help.h"
#include "LiveLine.h"
#include "LiveView.h"
#include "LayoutEditor.h"
#include "MainWindow.h"
#include "MpvWidget.h"
#include "PlaybackView.h"
#include "PtzPad.h"
#include "AlertList.h"
#include "CameraPick.h"
#include "RecentAlerts.h"
#include "Sidebar.h"
#include "Talker.h"
#include "KeepAwake.h"
#include "Theme.h"
#include "RecorderPage.h"
#include "SaveDialog.h"
#include "CopySettings.h"
#include "Filmstrip.h"
#include "EditorStart.h"
#include "AboutPage.h"
#include "Updates.h"
#include "ZoneEditor.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QUrl>
#include <QApplication>
#ifndef Q_OS_WIN
#include <QDBusInterface>
#include <QDBusReply>
#endif
#include <QListWidget>
#include <QStyleHints>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QAbstractItemView>
#include <QCheckBox>
#include <QDateTimeEdit>
#include <QProcess>
#include <QSlider>
#include <QDialogButtonBox>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLabel>
#include <QImage>
#include <QLineEdit>
#include <QPainter>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QStandardPaths>
#include <QPlainTextEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>
#include <QImage>
#include <QLineF>
#include <QNativeGestureEvent>
#include <QPointingDevice>
#include <QWheelEvent>
#include <QWindow>
#include <QtTest>
#include <cstdio>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#undef near // names from the days of 16 bits
#undef far
#undef small
#else
#include <sys/resource.h>
#endif
#include <ctime>
#include <functional>

#ifdef Q_OS_WIN // no D-Bus there, so what the pretend desktop would say stays empty
struct QDBusInterface {
    QDBusInterface(const QString &, const QString &, const QString &) {}
    bool isValid() const { return false; }
    template<typename... T> int call(const T &...) { return 0; }
};
template<typename T> struct QDBusReply {
    QDBusReply(int) {}
    T value() const { return {}; }
};
#endif

static void openMenu(QToolButton *b)
{
#ifdef Q_OS_WIN // where the button really waits until its menu is closed
    b->menu()->popup(b->mapToGlobal(QPoint(0, b->height())));
#else
    b->showMenu();
#endif
}

class MailCatcher : public QObject // instead of a mail program
{
    Q_OBJECT
public:
    QUrl got;
public slots:
    void take(const QUrl &u) { got = u; }
};

static bool waitFor(const std::function<bool()> &done, int ms)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms && !qApp->property("ending").toBool()) {
        QEventLoop l;
        QTimer::singleShot(50, &l, &QEventLoop::quit);
        if (l.exec() < 0) // it has quit already, and no loop waits any more
            QThread::msleep(50);
    }
    return done();
}

// Two fingers on a touchpad, as the desktop reports them to the window.
static void pinch(QWidget *on, QPointF at, const QList<double> &steps)
{
    const auto send = [&](Qt::NativeGestureType t, double by) {
        const QPointF in = on->mapTo(on->window(), at);
        QNativeGestureEvent e(t, QPointingDevice::primaryPointingDevice(), 2, in, in, on->mapToGlobal(at), by, {});
        QCoreApplication::sendEvent(on->window()->windowHandle(), &e);
    };
    send(Qt::BeginNativeGesture, 0);
    for (double by : steps) {
        send(Qt::RotateNativeGesture, 1); // comes along with it
        send(Qt::ZoomNativeGesture, by);
    }
    send(Qt::EndNativeGesture, 0);
}

void runSelfTest(MainWindow *w, const QString &dir, const QString &at, const QString &part)
{
    QTimer::singleShot(0, w, [=] {
        QDir().mkpath(dir);
        int failures = 0;
        QElapsedTimer clock;
        const auto check = [&](const char *what, bool ok) {
            std::printf("%s  %s (%lld ms)\n", ok ? "ok  " : "FAIL", what, static_cast<long long>(clock.restart()));
            std::fflush(stdout);
            failures += !ok;
        };
        const auto shot = [&](const QString &name) { w->grab().save(dir + u'/' + name + QStringLiteral(".png")); };
        clock.start();
        if (part == u"single") { // SINGLE=3 tools/pretend-recorder/try.sh
            const auto dialog = [&]() -> QDialog * {
                for (auto *d : w->findChildren<QDialog *>(QStringLiteral("recorderDialog")))
                    if (d->isVisible())
                        return d;
                return nullptr;
            };
            check("a camera with web access off asks", waitFor([&] { return dialog() != nullptr; }, 25000) && !w->connected());
            if (QDialog *d = dialog()) {
                d->findChildren<QLineEdit *>()[2]->setText(QStringLiteral("demo"));
                for (auto *b : d->findChildren<QPushButton *>())
                    if (b->isDefault())
                        b->click();
            }
            QMessageBox *box = nullptr;
            check("and is asked whether to turn it on", waitFor([&] { return (box = w->findChild<QMessageBox *>(QStringLiteral("webOff"))) && box->isVisible(); }, 25000));
            if (box) {
                box->grab().save(dir + QStringLiteral("/single-web.png"));
                for (auto *b : box->buttons())
                    if (box->buttonRole(b) == QMessageBox::AcceptRole)
                        b->click();
            }
        }
        if (part == u"old") { // OLD=1: firmware from years ago
            QDialog *d = nullptr;
            check("a device with outdated encryption doesn't connect", waitFor([&] { return (d = w->findChild<QDialog *>(QStringLiteral("recorderDialog"))) && d->isVisible(); }, 25000) && !w->connected());
            if (d) {
                d->findChildren<QLineEdit *>()[2]->setText(QStringLiteral("demo"));
                for (auto *b : d->findChildren<QPushButton *>())
                    if (b->isDefault())
                        b->click();
            }
            check("and the dialog says why", waitFor([&] { return w->lastError().contains(QStringLiteral("outdated encryption")); }, 20000));
            waitFor([] { return false; }, 400);
            for (auto *x : w->findChildren<QDialog *>(QStringLiteral("recorderDialog")))
                if (x->isVisible())
                    x->grab().save(dir + QStringLiteral("/old.png"));
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"certificate") { // the settings remember another one than the recorder has
            QDialog *d = nullptr;
            check("another certificate is not taken for the recorder", waitFor([&] { return (d = w->findChild<QDialog *>(QStringLiteral("recorderDialog"))) && d->isVisible(); }, 15000) && !w->connected());
            QCheckBox *trust = d ? d->findChild<QCheckBox *>() : nullptr;
            check("and the dialog says so", trust && trust->isVisible() && w->lastError().contains(QStringLiteral("security certificate")));
            const auto connectWith = [&](bool trusted) {
                d->findChildren<QLineEdit *>()[2]->setText(QStringLiteral("demo"));
                d->findChild<QCheckBox *>()->setChecked(trusted);
                for (auto *b : d->findChildren<QPushButton *>())
                    if (b->isDefault())
                        b->click();
            };
            if (trust) {
                connectWith(false);
                waitFor([] { return false; }, 2500);
                check("typing the password doesn't get round it", !w->connected() && !w->findChild<QMessageBox *>(QStringLiteral("webOff")));
                d = nullptr;
                for (auto *x : w->findChildren<QDialog *>(QStringLiteral("recorderDialog")))
                    if (x->isVisible())
                        d = x;
                if (d) {
                    d->grab().save(dir + QStringLiteral("/certificate.png"));
                    connectWith(true);
                }
            }
        }
        const auto asking = [&] {
            const auto all = w->findChildren<QDialog *>();
            return std::any_of(all.begin(), all.end(), [](QDialog *d) { return d->isVisible(); });
        };
        if (part == u"full") { // LATE=10 try.sh -- --full-screen ...: a wall computer that is faster than its recorder
            check("it opens in full screen", waitFor([&] { return w->isFullScreen(); }, 3000));
            check("and says that the recorder isn't there yet", waitFor([&] { return w->toastText().startsWith(QStringLiteral("Can't reach")) && w->toastShown(); }, 9000) && !w->connected());
            check("without a question nobody may be there to answer", !asking());
            check("it goes on trying", waitFor([&] { return w->connected(); }, 60000));
        }
        check("connects", waitFor([&] { return w->connected(); }, 15000));
        if (!w->connected()) {
            std::printf("      %s\n", qPrintable(w->lastError()));
            QApplication::exit(1);
            return;
        }
        int online = 0;
        for (const Camera &c : w->cameras())
            online += c.online && !c.battery;
        check("every online camera shows live video", waitFor([&] { return w->live()->playing() >= online; }, 20000));
        waitFor([] { return false; }, 1500);
        shot(QStringLiteral("1-live"));
        if (part == u"full") {
            check("and shows the cameras, still in full screen", w->isFullScreen() && !asking() && w->live()->isVisible() && w->live()->maximised() < 0);
            w->setFull(false);
            check("full screen can be left", waitFor([&] { return !w->isFullScreen(); }, 3000));
            check("for a window that is smaller", waitFor([&] { return w->width() < w->screen()->size().width() && w->height() < w->screen()->size().height(); }, 3000));
            w->startedAgain("-");
            waitFor([] { return false; }, 500);
            check("the desktop starting it again changes nothing", !w->isFullScreen());
            w->startedAgain("");
            waitFor([] { return false; }, 500);
            check("somebody doing so only brings it to the front", !w->isFullScreen() && w->isVisible());
            w->startedAgain("+");
            check("and asking for full screen gives that", waitFor([&] { return w->isFullScreen(); }, 3000));
            waitFor([] { return false; }, 1000); // the desktop has to agree first
            w->setFull(false);
            waitFor([] { return false; }, 1000);
            check("and it can be left once more", !w->isFullScreen() && w->width() < w->screen()->size().width());
            using Opens = Settings::Opens;
            Settings s;
            check("with nothing set up there is a question first", s.opens(false, true) == Opens::Window);
            Settings::Recorder r;
            r.host = QStringLiteral("a");
            s.put(r);
            s.tray = true;
            check("the desktop starts it in the tray", s.opens(true, false) == Opens::Tray && s.opens(false, false) == Opens::Window && s.opens(true, true) == Opens::Full);
            s.startFull = true;
            check("or in full screen, if it opens like that", s.opens(true, false) == Opens::Full && s.opens(false, false) == Opens::Full);
            auto *box = w->findChild<QCheckBox *>(QStringLiteral("startFull"));
            w->showSettings();
            w->settingsPage()->open(SettingsPage::Program);
            waitFor([] { return false; }, 500);
            if (auto *area = w->settingsPage()->findChild<QScrollArea *>())
                area->ensureWidgetVisible(box, 0, 200);
            waitFor([] { return false; }, 300);
            shot(QStringLiteral("full-settings"));
            if (!NvrHttp::readOnly) { // only with settings of its own
                QCheckBox *tray = nullptr, *sign = nullptr;
                for (auto *b : w->findChildren<QCheckBox *>()) {
                    if (b->text().startsWith(QStringLiteral("Keep ReoStation running")))
                        tray = b;
                    if (b->text() == QStringLiteral("Start ReoStation when I sign in"))
                        sign = b;
                }
                autostart::set(false);
                w->setTray(false);
                box->setChecked(false);
                sign->setChecked(false);
                sign->click();
                check("starting at sign-in needs the tray", autostart::on() && tray->isChecked());
                box->click();
                tray->click();
                check("but not in full screen", autostart::on() && sign->isChecked() && !tray->isChecked());
                box->click();
                check("and without that it does again", autostart::on() && tray->isChecked());
                tray->click();
                check("no tray, no start", !autostart::on() && !sign->isChecked());
            }
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        const QDateTime when = QDateTime::fromString(at, Qt::ISODate);
        if (part == u"single") {
            // RTSP is off, so even Fluent has come over the native protocol.
            LiveView *live = w->live();
            const auto all = devices::all();
            check("it is one camera, and no recorder", w->cameras().size() == 1 && all.size() == 1 && all[0].single && w->cameras()[0].name == u"Backyard" && all[0].name == u"Backyard");
            check("Fluent plays without RTSP", live->view(0)->videoSize().width() == 640);
            live->maximise(0);
            check("Clear, too", waitFor([&] { return live->view(0)->videoSize().width() > 640; }, 10000));
            shot(QStringLiteral("single-live"));
            PlaybackView *pb = w->playback();
            w->showPlayback(0);
            pb->goTo(when);
            check("its memory card plays", waitFor([&] { return pb->hasPicture(); }, 10000));
            check("with detections", waitFor([&] { return pb->detectionCount() > 0; }, 20000));
            EventsPage *ev = w->events();
            w->showEvents();
            ev->setDay(when.date());
            check("and events", waitFor([&] { return ev->loaded() && !ev->list()->items().isEmpty() && ev->store().entry(EventStore::key(0, ev->list()->items()[0].what)).ready(); }, 20000));
            w->showRecorder();
            check("it tells about itself", waitFor([&] { return w->recorder()->loaded(); }, 10000));
            waitFor([] { return false; }, 1500);
            shot(QStringLiteral("single-device"));
            SettingsPage *page = w->settingsPage();
            w->showSettings();
            page->open(0);
            check("the camera has settings", waitFor([&] { return page->ready() && page->findChild<QWidget *>(QStringLiteral("scope.table")); }, 10000));
            page->open(SettingsPage::Recorder);
            check("and so has its system", waitFor([&] { return page->ready() && page->care() && page->care()->ready(); }, 10000));
            QStringList wrong;
            for (auto *l : page->care()->window()->findChildren<QLabel *>())
                if (l->isVisible() && page->isAncestorOf(l) && l->text().contains(QStringLiteral("recorder"), Qt::CaseInsensitive))
                    wrong << l->text();
            for (const QString &t : std::as_const(wrong))
                std::printf("      says recorder: %s\n", qPrintable(t));
            check("nothing there speaks of a recorder", wrong.isEmpty());
            shot(QStringLiteral("single-system"));
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        const int ch = w->cameras().size() > 3 ? w->cameras()[3].channel : w->cameras().first().channel;
        PlaybackView *pb = w->playback();
        const auto wants = [&](const char *p) { return part.isEmpty() || part == QLatin1StringView(p); };
        // Live page: sound, quality, layouts.
        LiveView *live = w->live();
        const int first = w->cameras().first().channel, second = w->cameras()[1].channel;
        if (wants("live")) {
        clock.restart();
        live->setSound(first);
        check("live sound plays", waitFor([&] { return live->view(first)->audible(); }, 8000));
        live->setSound(second);
        check("sound moves to another camera", waitFor([&] { return live->view(second)->audible() && !live->view(first)->audible(); }, 8000));
        waitFor([] { return false; }, 1000);
        check("picture survives the switch", live->playing() >= online);
        shot(QStringLiteral("live-sound"));
        live->setSound(-1);
        check("sound stops", waitFor([&] { return !live->view(second)->audible(); }, 3000));
        const int fluentWidth = live->view(first)->videoSize().width();
        const auto scroll = [](MpvWidget *v) {
            const QPointF at(v->width() / 2.0, v->height() / 2.0);
            for (int i = 0; i < 4; ++i) {
                QWheelEvent e(at, v->mapToGlobal(at), {}, {0, 120}, Qt::NoButton, {}, Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(v, &e);
            }
        };
        scroll(live->view(first));
        check("no zoom with several cameras", live->view(first)->zoom() == 1);
        const QString arranged = live->layoutKey();
        pinch(live->view(first), {60, 60}, QList<double>(8, 0.1));
        check("nor by pinching, and all stay", live->view(first)->zoom() == 1 && live->maximised() < 0 && live->layoutKey() == arranged);
        live->maximise(first);
        check("a single camera opens Clear", waitFor([&] { return live->view(first)->hasPicture() && live->view(first)->videoSize().width() > fluentWidth; }, 10000));
        scroll(live->view(first));
        std::printf("      %d boxes on the live picture\n", [&] {
            live->setBoxes(true);
            waitFor([&] { return live->view(first)->boxCount() > 0; }, 5000);
            shot(QStringLiteral("live-boxes"));
            return live->view(first)->boxCount();
        }());
        std::printf("      PTZ controls: %s\n", live->pad()->usable() ? "yes" : "no");
        check("a single camera zooms", live->view(first)->zoom() > 2);
        live->setClear(false);
        check("and can go Fluent", waitFor([&] { return live->view(first)->hasPicture() && live->view(first)->videoSize().width() == fluentWidth; }, 10000));
        live->setClear(true);
        live->maximise(-1);
        check("back to several, Fluent and unzoomed", waitFor([&] { return live->playing() >= online && live->view(first)->videoSize().width() == fluentWidth; }, 15000)
              && live->view(first)->zoom() == 1);
        for (const char *k : {"grid", "one-large", "two-large", "fitted"}) {
            live->setLayoutKey(QString::fromLatin1(k));
            waitFor([] { return false; }, 600);
            shot(QStringLiteral("layout-") + QString::fromLatin1(k));
        }
        clock.restart();
        live->edit();
        LayoutEditor *ed = live->editor();
        ed->setTiles({{first, QRectF(0, 0, 0.7, 0.7)}, {second, QRectF(0.7, 0, 0.3, 0.4)}, {w->cameras()[2].channel, QRectF(0.5, 0.55, 0.45, 0.4)}});
        QTest::mousePress(ed, Qt::LeftButton, {}, QPoint(int(ed->width() * 0.72), int(ed->height() * 0.75)));
        QTest::mouseRelease(ed, Qt::LeftButton, {}, QPoint(int(ed->width() * 0.72), int(ed->height() * 0.75)));
        waitFor([] { return false; }, 800);
        shot(QStringLiteral("layout-editing"));
        const bool picked = ed->selected() == w->cameras()[2].channel;
        check("a click selects a camera", picked);
        ed->setKeepShape(true); // from here the selected camera should have no black bars
        check("saves an own layout", [&] {
            live->findChild<QToolButton *>(QStringLiteral("saveLayout"))->click(); // without typing a name
            return live->layoutKey() == QStringLiteral("custom:My layout");
        }());
        waitFor([] { return false; }, 800);
        shot(QStringLiteral("layout-mine"));
        {
            const MpvWidget *v = live->view(w->cameras()[2].channel);
            const double tile = double(v->width()) / v->height(), video = double(v->videoSize().width()) / v->videoSize().height();
            check("no black bars after saving", qAbs(tile / video - 1) < 0.02);
        }
        check("only its cameras stream", live->shown() == 3 && live->playing() == 3);
        live->setLayoutKey(QStringLiteral("fitted"));
        check("the others come back", waitFor([&] { return live->playing() >= online; }, 15000));

        w->setNames(false);
        check("names go away", !live->view(first)->titleShown());
        waitFor([] { return false; }, 300);
        shot(QStringLiteral("live-no-names"));
        w->setNames(true);
        check("and come back", live->view(first)->titleShown());
        w->setClock(false);
        const QString plain = live->view(first)->label();
        w->setClock(true);
        const auto hour = [&] { return QTime::fromString(live->view(first)->label().right(8), QStringLiteral("HH:mm:ss")); };
        check("the date and time join them", waitFor([&] { return hour().isValid() && qAbs(hour().secsTo(QTime::currentTime())) < 3; }, 3000) && live->view(first)->label().startsWith(plain));
        const QTime was = hour();
        waitFor([] { return false; }, 2200);
        check("and move on", was.secsTo(hour()) >= 1);
        shot(QStringLiteral("live-clock"));
        w->setNames(false);
        check("the time alone", !live->view(first)->label().startsWith(plain) && hour().isValid());
        w->setNames(true);
        w->setClock(false);
        check("and without", live->view(first)->label() == plain);
        w->setSidebar(true);
        live->findChild<QToolButton *>(QStringLiteral("fullScreen"))->click();
        waitFor([&] { return w->isFullScreen(); }, 3000);
        w->setSidebar(false); // whatever this person likes
        check("full screen", waitFor([&] { return w->isFullScreen() && !w->cameraList()->isVisible(); }, 3000));
        waitFor([] { return false; }, 1000);
        shot(QStringLiteral("live-full"));
        check("every camera keeps playing", live->playing() >= online);
        waitFor([] { return false; }, 3500);
        shot(QStringLiteral("live-full-idle"));
        w->setSidebar(true);
        check("the sidebar in full screen", w->isFullScreen() && waitFor([&] { return w->cameraList()->isVisible(); }, 2000));
        waitFor([] { return false; }, 600);
        shot(QStringLiteral("live-full-sidebar"));
        w->setSidebar(false);
        w->setFull(false);
        check("and back", waitFor([&] { return !w->isFullScreen() && w->cameraList()->isVisible(); }, 3000));
        w->setSidebar(false);
        check("no sidebar in a window", waitFor([&] { return !w->cameraList()->isVisible(); }, 2000));
        waitFor([] { return false; }, 600);
        shot(QStringLiteral("live-no-sidebar"));
        w->setSidebar(true);
        {
            QMenu *menu = nullptr;
            for (QAction *a : w->findChildren<QAction *>())
                if (a->menu() && a->isCheckable())
                    menu = a->menu();
            const auto told = [&] {
                for (QAction *a : menu ? menu->actions() : QList<QAction *>())
                    if (!a->isEnabled() && a->isVisible() && !a->text().isEmpty())
                        return a->text();
                return QString();
            };
            check("the menu tells what the cameras write", waitFor([&] { return !told().isEmpty(); }, 8000));
            std::printf("      %s\n", qPrintable(told()));
            if (menu)
                menu->grab().save(dir + QStringLiteral("/labels-menu.png"));
            w->showSettings();
            waitFor([] { return false; }, 500);
            if (auto *area = w->settingsPage()->findChild<QScrollArea *>())
                area->ensureWidgetVisible(w->alertSettings(), 0, 0);
            waitFor([] { return false; }, 300);
            shot(QStringLiteral("labels-settings"));
            w->showLive();
            waitFor([&] { return live->playing() >= online; }, 15000);
        }
        clock.restart();
        w->live()->maximise(w->cameras().first().channel);
        check("one camera in full quality", waitFor([&] { return w->live()->playing() == 1; }, 5000));
        waitFor([] { return false; }, 3500);
        shot(QStringLiteral("2-single"));

        }
        if (wants("pages")) {
        const int all = int(w->cameras().size());
        live->setLayoutKey(QStringLiteral("pages-2"));
        clock.restart();
        check("two at a time", live->pageCount() == (all + 1) / 2 && waitFor([&] { return live->playing() == 2; }, 15000));
        waitFor([] { return false; }, 1200);
        shot(QStringLiteral("pages-1"));
        const int before = live->largest();
        clock.restart();
        // Keys only reach a window that has the focus, and the desktop may not give it to a test.
        const auto turn = [&](Qt::Key key) {
            w->activateWindow();
            if (waitFor([&] { return w->isActiveWindow(); }, 500)) {
                QTest::keyClick(w->windowHandle(), key);
                return;
            }
            std::printf("      no focus, so the key itself is not tested\n");
            for (QAction *a : live->actions())
                if (a->shortcut() == QKeySequence(key))
                    a->trigger();
        };
        turn(Qt::Key_PageDown);
        check("the next page is there at once", live->pageAt() == 1 && live->largest() != before && live->playing() == qMin(2, all - 2));
        waitFor([] { return false; }, 1200);
        shot(QStringLiteral("pages-2"));
        {
            // And moves: a picture kept out of sight must not come back old or stuck.
            MpvWidget *v = live->view(live->largest());
            const double a = v->position();
            waitFor([] { return false; }, 3000);
            const double moved = v->position() - a;
            std::printf("      moved %.2f s in three seconds\n", moved);
            check("and is live", moved > 2.3 && moved < 3.7);
        }
        turn(Qt::Key_PageUp);
        turn(Qt::Key_PageUp);
        check("it goes round", live->pageAt() == live->pageCount() - 1);
        live->setTurn(1);
        const int was = live->pageAt();
        check("pages turn by themselves", waitFor([&] { return live->pageAt() != was; }, 2500));
        live->maximise(first);
        const int stay = live->pageAt();
        waitFor([] { return false; }, 1800);
        check("but not while one camera is open", live->pageAt() == stay && live->maximised() == first);
        live->maximise(-1);
        live->setTurn(0);
        // A layout of one's own, with a second page.
        live->setLayoutKey(QStringLiteral("fitted"));
        live->edit();
        LayoutEditor *ed = live->editor();
        ed->setTiles({{first, QRectF(0, 0, 0.6, 0.6)}, {second, QRectF(0.6, 0, 0.4, 0.5)}});
        live->findChild<QToolButton *>(QStringLiteral("addPage"))->click();
        waitFor([] { return false; }, 900);
        bool others = ed->tiles().size() == all - 2;
        for (const Placement &p : ed->tiles())
            others &= p.channel != first && p.channel != second;
        check("a new page begins with the cameras left over", others);
        shot(QStringLiteral("pages-editing"));
        check("saves a layout with pages", live->saveEdit(QStringLiteral("Two pages")) && live->pageCount() == 2 && live->pageAt() == 1);
        live->setPage(0);
        check("each with its own cameras", waitFor([&] { return live->playing() == 2; }, 8000) && live->largest() == first);
        shot(QStringLiteral("pages-mine"));
        {
            const QSizeF screen = w->screen()->size();
            const double full = screen.width() / screen.height();
            const auto shape = [&] { return double(ed->width()) / ed->height(); };
            const auto near = [](double a, double b) { return qAbs(a / b - 1) < 0.01; };
            live->edit();
            check("a new layout has the proportions of the full screen", near(shape(), full));
            live->cancelEdit();
            auto state = layouts::State::load(LiveView::statePath);
            check("and keeps them", state.find(QStringLiteral("Two pages")) && near(state.find(QStringLiteral("Two pages"))->shape, full));
            live->setLayoutKey(QStringLiteral("fitted"));
            const QSize before = w->size();
            w->resize(before.width(), before.height() - 160);
            waitFor([] { return false; }, 500);
            live->edit();
            check("whatever the window looks like", near(shape(), full));
            auto *keep = live->findChild<QCheckBox *>(QStringLiteral("keepShape"));
            keep->setChecked(false);
            live->cancelEdit();
            live->edit();
            check("video proportions are kept again the next time", keep->isChecked());
            ed->setTiles({{second, QRectF(0.7, 0, 0.3, 0.3)}, {first, QRectF(0, 0, 0.7, 0.7)}, {w->cameras()[2].channel, QRectF(0, 0.7, 0.2, 0.2)}});
            const auto mine = ed->tiles();
            QMenu *fit = live->findChild<QToolButton *>(QStringLiteral("fitTo"))->menu();
            const auto choose = [&](const QString &name) { // and which ones it says the layout has now
                emit fit->aboutToShow();
                for (QAction *a : fit->actions())
                    if (a->text() == name)
                        a->trigger();
                waitFor([] { return false; }, 400);
                emit fit->aboutToShow();
                QStringList now;
                for (QAction *a : fit->actions())
                    if (a->isChecked())
                        now << a->text();
                return now.contains(name);
            };
            check("a layout can be made for the window", choose(QStringLiteral("This window")) && ed->tiles().size() == 3 && !near(shape(), full));
            live->saveEdit(QStringLiteral("Window"));
            waitFor([] { return false; }, 500);
            state = layouts::State::load(LiveView::statePath);
            const QWidget *stage = live->findChild<QWidget *>(QStringLiteral("stage"));
            check("which it then fills", state.find(QStringLiteral("Window")) && near(state.find(QStringLiteral("Window"))->shape, double(stage->width()) / stage->height()));
            shot(QStringLiteral("pages-window"));
            live->edit();
            check("or for a common shape", choose(QStringLiteral("4:3")) && near(shape(), 4.0 / 3));
            shot(QStringLiteral("pages-4-3"));
            fit->popup(live->mapToGlobal(QPoint(40, 60)));
            waitFor([] { return false; }, 400);
            fit->grab().save(dir + QStringLiteral("/pages-fit-menu.png"));
            fit->close();
            check("even an upright one", choose(QStringLiteral("9:16, upright")) && near(shape(), 9.0 / 16));
            choose(QStringLiteral("This screen, for full screen"));
            shot(QStringLiteral("pages-fitted"));
            check("fits it to this screen", ed->tiles() != mine && ed->tiles().size() == 3 && near(shape(), full) && std::max_element(ed->tiles().begin(), ed->tiles().end(), [](const auto &a, const auto &b) { return a.rect.width() * a.rect.height() < b.rect.width() * b.rect.height(); })->channel == first);
            live->cancelEdit();
            state = layouts::State::load(LiveView::statePath);
            check("and Cancel forgets it", live->layoutKey() == u"custom:Window" && state.find(QStringLiteral("Window"))->tiles != ed->tiles());
            live->setLayoutKey(QStringLiteral("fitted"));
            w->resize(before);
            // Sidebars that stay open in full screen take their part of it.
            const auto goFull = [&](bool on) {
                w->setWindowState(w->windowState().setFlag(Qt::WindowFullScreen, on));
                const bool ok = waitFor([&] { return w->isFullScreen() == on && (w->size() == w->screen()->size()) == on; }, 8000);
                waitFor([] { return false; }, 700);
                return ok;
            };
            const bool nav = Settings::load().sidebarFull, list = Settings::load().recentFull;
            for (const int open : {0, 1, 2}) {
                bool ok = goFull(true);
                w->setSidebar(open > 0);
                w->setRecent(open > 1);
                ok = goFull(false) && ok;
                live->edit();
                ok = choose(QStringLiteral("This screen, for full screen")) && ok;
                live->saveEdit(QStringLiteral("Screen"));
                ok = goFull(true) && ok;
                state = layouts::State::load(LiveView::statePath);
                const double made = state.find(QStringLiteral("Screen"))->shape, there = double(stage->width()) / stage->height();
                if (!near(made, there))
                    std::printf("      made for %.3f, there is %.3f in %d x %d\n", made, there, w->width(), w->height());
                check(open == 0 ? "in full screen there are no bars" : open == 1 ? "nor beside one sidebar" : "nor between two", ok && near(made, there));
                shot(QStringLiteral("pages-full-%1").arg(open));
                goFull(false);
            }
            goFull(true);
            w->setSidebar(nav);
            w->setRecent(list);
            goFull(false);
            live->setLayoutKey(QStringLiteral("fitted"));
            waitFor([] { return false; }, 300);
        }
        live->setLayoutKey(QStringLiteral("fitted"));
        check("all come back", waitFor([&] { return live->playing() >= online; }, 15000));
        }
        if (wants("follow")) {
        const auto see = [&](int channel, int kinds) { live->see({channel, kinds}); };
        const auto quiet = [&] { for (const Camera &c : w->cameras()) see(c.channel, 0); };
        live->setLayoutKey(QStringLiteral("fitted"));
        const int home = [&] { live->setLayoutKey(QStringLiteral("one-large")); return live->largest(); }();
        const int other = home == second ? first : second, third = [&] {
            for (const Camera &c : w->cameras())
                if (c.channel != home && c.channel != other)
                    return c.channel;
            return -1;
        }();
        live->setLayoutKey(QStringLiteral("fitted"));
        live->findChild<QToolButton *>(QStringLiteral("follow"))->click();
        check("following brings a large picture", live->following() && live->layoutKey() == u"one-large" && w->door()->running());
        waitFor([&] { return live->playing() >= online; }, 10000);
        clock.restart();
        see(other, Detection::Motion);
        check("the camera with motion becomes large", waitFor([&] { return live->largest() == other; }, 1000) && live->followed() == other);
        check("without loading anything again", live->playing() >= online);
        waitFor([] { return false; }, 300);
        shot(QStringLiteral("follow-motion"));
        see(third, Detection::Person);
        check("a person takes over, after a moment", live->largest() == other && waitFor([&] { return live->largest() == third; }, 6000));
        see(other, Detection::Animal);
        waitFor([] { return false; }, 5000);
        check("an animal doesn't", live->largest() == third);
        shot(QStringLiteral("follow-person"));
        live->maximise(first);
        see(home, Detection::Visitor);
        waitFor([] { return false; }, 1000);
        check("a camera someone opened stays", live->maximised() == first && live->shown() == 1);
        live->maximise(-1);
        check("then the doorbell has the place", waitFor([&] { return live->largest() == home; }, 2000));
        quiet();
        clock.restart();
        check("it all goes back once it is quiet", waitFor([&] { return live->followed() < 0 && live->largest() == home; }, 32000));
        live->setLayoutKey(QStringLiteral("grid"));
        check("an even grid turns it off", !live->following());
        live->setLayoutKey(QStringLiteral("fitted"));
        waitFor([&] { return live->playing() >= online; }, 15000);
        if (part == u"follow") {
            live->setFollow(true);
            const int before = live->followed();
            std::printf("      waiting for a scene: type \"play dog\" into the pretend recorder\n");
            std::fflush(stdout);
            const bool came = waitFor([&] { return live->followed() != before; }, 15000);
            std::printf("      followed on its own: %s\n", came ? qPrintable(live->findChild<QLabel *>(QStringLiteral("followText"))->text()) : "no");
            waitFor([] { return false; }, 2500);
            shot(QStringLiteral("follow-scene"));
            live->setLayoutKey(QStringLiteral("fitted"));
        }
        }
        if (wants("recordings")) {
        w->showPlayback(ch);
        w->playback()->setBoxes(false);
        w->playback()->setClear(false);
        clock.restart();
        w->playback()->goTo(when);
        check("a recording plays", waitFor([&] { return w->playback()->hasPicture(); }, 10000));
        check("detections load", waitFor([&] { return w->playback()->detectionCount() > 0; }, 20000));
        waitFor([] { return false; }, 3000);
        const qint64 off = when.secsTo(w->playback()->now());
        std::printf("      asked for %s, now showing %s\n", qPrintable(when.toString(Qt::ISODate)), qPrintable(w->playback()->now().toString(Qt::ISODate)));
        check("the clock follows the picture", off >= 0 && off < 25);
        shot(QStringLiteral("3-recordings"));
        w->setClock(true);
        {
            const QString t = w->playback()->video()->label();
            const QTime shown = QTime::fromString(t.right(8), QStringLiteral("HH:mm:ss"));
            std::printf("      label: %s\n", qPrintable(t));
            check("the label tells when it was recorded", shown.isValid() && qAbs(shown.secsTo(w->playback()->now().time())) <= 1 && t.contains(QString::number(when.date().year())));
        }
        shot(QStringLiteral("recordings-clock"));
        w->setClock(false);
        {   // Zoom with a real wheel event, and compare with an enlargement of the picture before.
            MpvWidget *v = w->playback()->video();
            v->setPaused(true);
            waitFor([] { return false; }, 700);
            const QImage before = v->grabFramebuffer().convertToFormat(QImage::Format_Grayscale8);
            const double dpr = before.width() / double(v->width());
            const auto wheel = [&](QPointF at, int notches) {
                for (int i = 0; i < qAbs(notches); ++i) {
                    QWheelEvent e(at, v->mapToGlobal(at), {}, {0, notches > 0 ? 120 : -120}, Qt::NoButton, {}, Qt::NoScrollPhase, false);
                    QCoreApplication::sendEvent(v, &e);
                }
            };
            // How far the picture is from where the zoom says it is, in pixels of the picture before.
            // Compares with the picture before, shifted a little every way; the best match tells.
            const auto offset = [&] {
                waitFor([] { return false; }, 500);
                const QImage after = v->grabFramebuffer().convertToFormat(QImage::Format_Grayscale8);
                const QPointF o = v->pictureToWidget({0, 0}), c = v->pictureToWidget({1, 1});
                const QSizeF fit = QSizeF(v->videoSize()).scaled(v->size(), Qt::KeepAspectRatio);
                const QPointF fo((v->width() - fit.width()) / 2, (v->height() - fit.height()) / 2);
                double best = 1e9, still = 0;
                QPoint found;
                for (int dy = -5; dy <= 5; ++dy)
                    for (int dx = -5; dx <= 5; ++dx) {
                        double sum = 0;
                        int n = 0;
                        for (int y = 60; y < v->height() - 60; y += 4)
                            for (int x = 60; x < v->width() - 60; x += 4) {
                                const double px = (x - o.x()) / (c.x() - o.x()), py = (y - o.y()) / (c.y() - o.y());
                                if (px < 0.02 || px > 0.98 || py < 0.03 || py > 0.97)
                                    continue;
                                const QPoint was(int((fo.x() + px * fit.width()) * dpr) + dx, int((fo.y() + py * fit.height()) * dpr) + dy);
                                sum += qAbs(qGray(after.pixel(int(x * dpr), int(y * dpr))) - qGray(before.pixel(was)));
                                ++n;
                            }
                        const double d = n ? sum / n : 1e9;
                        if (!dx && !dy)
                            still = d;
                        if (d < best) {
                            best = d;
                            found = {dx, dy};
                        }
                    }
                std::printf("      best match %d,%d px off (differs by %.1f, unshifted %.1f)\n", found.x(), found.y(), best, still);
                return qMax(qAbs(found.x()), qAbs(found.y()));
            };
            const QPointF at(v->width() * 0.3, v->height() * 0.45);
            const QPointF o0 = v->pictureToWidget({0, 0}), c0 = v->pictureToWidget({1, 1});
            const QPointF spot((at.x() - o0.x()) / (c0.x() - o0.x()), (at.y() - o0.y()) / (c0.y() - o0.y()));
            clock.restart();
            wheel(at, 5);
            const int d1 = offset();
            const double miss = QLineF(v->pictureToWidget(spot), at).length();
            std::printf("      zoom %.2f, pointer drifted %.1f px\n", v->zoom(), miss);
            check("wheel zooms to the pointer", v->zoom() > 2.9 && miss < 2 && d1 <= 1);
            shot(QStringLiteral("5-zoomed"));
            const QPointF o1 = v->pictureToWidget({0, 0});
            const QPoint a(v->width() / 2, v->height() / 2), b = a + QPoint(-120, 0);
            QTest::mousePress(v, Qt::LeftButton, {}, a);
            for (QPoint p : {a + QPoint(-40, 0), b}) {
                QMouseEvent m(QEvent::MouseMove, p, v->mapToGlobal(QPointF(p)), Qt::NoButton, Qt::LeftButton, {});
                QCoreApplication::sendEvent(v, &m);
            }
            QTest::mouseRelease(v, Qt::LeftButton, {}, b);
            const int d2 = offset();
            std::printf("      dragged %.0f px\n", v->pictureToWidget({0, 0}).x() - o1.x());
            check("dragging moves it without a click", qAbs(v->pictureToWidget({0, 0}).x() - o1.x() + 120) < 2 && d2 <= 1 && v->isPaused());
            wheel(at, -20);
            check("zooms back out", v->zoom() == 1 && offset() == 0);
            wheel(at, 1);
            check("one notch is a quarter more", qAbs(v->zoom() - 1.25) < 1e-9);
            wheel(at, -1);
            // Two fingers up on a touchpad: the same as a notch, in small steps
            for (int i = 0; i < 24; ++i) {
                QWheelEvent e(at, v->mapToGlobal(at), {0, 1}, {0, 5}, Qt::NoButton, {}, Qt::ScrollUpdate, false);
                QCoreApplication::sendEvent(v, &e);
            }
            std::printf("      small steps zoom %.3f\n", v->zoom());
            check("small steps add up to the same", qAbs(v->zoom() - 1.25) < 1e-6);
            wheel(at, -1);
            check("and back", v->zoom() == 1);
            // Pinching
            int steps = 0, ends = 0, clicks = 0;
            QObject here;
            QObject::connect(v, &MpvWidget::zoomed, &here, [&](bool done) { ++(done ? ends : steps); });
            QObject::connect(v, &MpvWidget::clicked, &here, [&] { ++clicks; });
            QObject::connect(v, &MpvWidget::doubleClicked, &here, [&] { ++clicks; });
            const QPointF f0 = v->pictureToWidget({0, 0}), f1 = v->pictureToWidget({1, 1});
            const QPointF aim((at.x() - f0.x()) / (f1.x() - f0.x()), (at.y() - f0.y()) / (f1.y() - f0.y()));
            pinch(v, at, QList<double>(24, 0.05));
            const double off = QLineF(v->pictureToWidget(aim), at).length();
            std::printf("      pinched to %.2f, %.1f px off, %d steps, %d end\n", v->zoom(), off, steps, ends);
            check("pinching zooms to the pointer", qAbs(v->zoom() - std::pow(1.05, 24)) < 1e-6 && off < 2 && offset() <= 1);
            check("with one end and no click", steps == 24 && ends == 1 && !clicks && v->isPaused());
            shot(QStringLiteral("5-pinched"));
            pinch(v, at, QList<double>(40, -0.1));
            check("pinching out stops at the full picture", v->zoom() == 1 && offset() == 0);
            steps = ends = 0;
            pinch(v, at, {-0.1, -0.1});
            check("where nothing happens", v->zoom() == 1 && !steps && !ends);
            pinch(v, at, QList<double>(50, 0.004)); // the least a desktop reports
            check("a slow pinch works, too", qAbs(v->zoom() - std::pow(1.004, 50)) < 1e-6);
            pinch(v, at, QList<double>(9, 0.9));
            check("not further than the wheel", v->zoom() == 16);
            pinch(v, at, QList<double>(9, -5));
            check("nor wrong with odd numbers", v->zoom() == 1);
            v->setZoomable(false);
            pinch(v, at, QList<double>(9, 0.1));
            check("nothing where zooming is off", v->zoom() == 1);
            v->setZoomable(true);
            {
                QDialog box(w);
                box.open();
                waitFor([] { return false; }, 300);
                pinch(v, at, QList<double>(9, 0.1));
                check("nor behind a dialog", v->zoom() == 1);
            }
            waitFor([] { return false; }, 300);
            pinch(v, at, QList<double>(9, 0.1));
            check("but after it", v->zoom() > 2);
            v->resetZoom();
            v->setPaused(false);
        }
        check("sound plays", waitFor([&] { return w->playback()->audible(); }, 5000));
        for (int round = 0; round < 2; ++round) {
            w->playback()->toggleMute();
            check("mutes", waitFor([&] { return !w->playback()->audible(); }, 3000));
            waitFor([] { return false; }, 1500);
            w->playback()->toggleMute();
            check("sound comes back", waitFor([&] { return w->playback()->audible(); }, 3000));
        }
        for (int s : {-600, 90, -300}) { // within what the pretend recorder has; the clock only moves once pictures arrive
            const QDateTime t = when.addSecs(s);
            w->playback()->goTo(t);
            check("jumps to another time", waitFor([&] { const auto d = t.msecsTo(w->playback()->now()); return d > 300 && d < 9000; }, 10000));
        }
        {   // Which cameras, from the button below the picture.
            auto *button = pb->findChild<QToolButton *>(QStringLiteral("recordingCamerasButton"));
            auto *menu = pb->findChild<QMenu *>(QStringLiteral("recordingCameras"));
            check("the button names the camera", button->isVisible() && button->text().startsWith(w->cameras()[3].name.left(8)));
            const auto pick = [&](int what) {
                for (QAction *a : menu->actions())
                    if (!a->isSeparator() && a->data().toInt() == what)
                        a->trigger();
            };
            const QDateTime moment = pb->now();
            pick(first);
            check("another camera joins at the same moment", waitFor([&] { return pb->playing() == 2 && qAbs(moment.secsTo(pb->now())) < 15; }, 12000) && button->text().startsWith(u'2'));
            pick(first);
            check("and leaves again", waitFor([&] { return pb->playing() == 1 && qAbs(moment.secsTo(pb->now())) < 30; }, 12000) && pb->channels() == QList<int>{ch});
        }

        }
        if (wants("events")) {
        EventsPage *ev = w->events();
        EventList *list = ev->list();
        const auto click = [&](const QRect &r) { QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, r.center()); };
        const auto ready = [&](int i) { return ev->store().entry(EventStore::key(list->items()[i].channel, list->items()[i].what)); };
        w->showEvents();
        ev->setDay(when.date());
        clock.restart();
        check("events are found", waitFor([&] { return ev->loaded() && !list->items().isEmpty(); }, 30000));
        if (!list->items().isEmpty()) {
            check("the first row has its three pictures", waitFor([&] { return ready(0).ready(); }, 15000));
            const int rows = qMin(3, int(list->items().size()));
            check("so do the next ones", waitFor([&] { for (int i = 0; i < rows; ++i) if (!ready(i).ready()) return false; return true; }, 15000));
            shot(QStringLiteral("events"));
            click(list->arrowRect(0));
            check("a row opens", list->isOpen(0));
            check("and fills with a picture for each second", waitFor([&] { return ready(0).all && ready(0).seconds.size() >= 4; }, 20000));
            const Detection first = list->items()[0].what;
            std::printf("      %lld pictures for %lld seconds\n", static_cast<long long>(ready(0).seconds.size()), static_cast<long long>(first.start.secsTo(first.end)));
            shot(QStringLiteral("events-open"));
            const int k = qMin(5, list->secondCount(0) - 1);
            const QDateTime there = first.start.addMSecs(ready(0).seconds.value(k) * 100);
            click(list->secondRect(0, k));
            check("a picture plays from its moment", waitFor([&] { return ev->video()->hasPicture() && qAbs(there.msecsTo(ev->now())) < 3500; }, 10000));
            std::printf("      asked for %s, now %s\n", qPrintable(there.toString(Qt::ISODateWithMs)), qPrintable(ev->now().toString(Qt::ISODateWithMs)));
            waitFor([] { return false; }, 700);
            shot(QStringLiteral("events-playing"));
            const int row = list->selected();
            pinch(ev->video(), {ev->video()->width() * 0.6, ev->video()->height() * 0.4}, QList<double>(8, 0.1));
            check("pinching zooms here, too", ev->video()->zoom() > 2 && list->selected() == row && !ev->video()->isPaused());
            pinch(ev->video(), {ev->video()->width() * 0.6, ev->video()->height() * 0.4}, QList<double>(12, -0.1));
            check("and back out", ev->video()->zoom() == 1);
            const QDateTime before = ev->now();
            QTest::keyClick(list, Qt::Key_Space);
            waitFor([] { return false; }, 400);
            const QDateTime stopped = ev->now();
            waitFor([] { return false; }, 800);
            check("the space bar pauses", ev->now() == stopped && stopped >= before && ev->video()->isPaused());
            QTest::keyClick(list, Qt::Key_Down);
            check("the down key plays the next one", waitFor([&] { const auto in = list->items()[1].what.start.msecsTo(ev->now()); return list->selected() == 1 && ev->video()->position() > 0.5 && in > 500 && in < 9000; }, 10000));
            const int one = list->items()[0].channel;
            ev->setCamera(one);
            bool only = !list->items().isEmpty();
            for (const auto &i : list->items())
                only &= i.channel == one;
            check("one camera only", only);
            // Several cameras at once, from the menu and from the sidebar.
            ev->setCamera(-1);
            const auto from = [&] {
                QSet<int> out;
                for (const auto &i : list->items())
                    out << i.channel;
                return out;
            };
            auto *menu = ev->findChild<QMenu *>(QStringLiteral("eventCameras"));
            {   // the calendar says which days have something
                auto *days = ev->findChild<DayCalendar *>();
                auto *menu = qobject_cast<QMenu *>(days->window());
                check("the calendar opens", menu != nullptr);
                if (menu) {
                    menu->popup(ev->mapToGlobal(QPoint(60, 60)));
                    check("days with recordings are marked", waitFor([&] { return days->complete() && days->recorded() == QSet<int>{ev->day().day()}; }, 8000));
                    days->grab().save(dir + QStringLiteral("/events-days.png"));
                    days->showPreviousMonth();
                    emit menu->aboutToShow(); // a hidden desktop closes menus by itself
                    check("a month without has none", waitFor([&] { return days->complete() && days->recorded().isEmpty(); }, 8000));
                    days->showNextMonth();
                    check("and back again", waitFor([&] { return days->recorded().size() == 1; }, 3000));
                    menu->hide();
                }
            }
            auto *button = ev->findChild<QToolButton *>(QStringLiteral("eventCamerasButton"));
            QTimer::singleShot(0, button, [button] { openMenu(button); });
            const bool opens = waitFor([&] { return menu->isVisible(); }, 2000); // a hidden desktop may not allow it
            for (int ch : {0, 1})
                for (QAction *a : menu->actions())
                    if (!a->isSeparator() && a->data().toInt() == ch)
                        QTest::mouseClick(menu, Qt::LeftButton, {}, menu->actionGeometry(a).center());
            std::printf("      the menu %s\n", opens ? "is open" : "can't be opened on this desktop");
            check("a checklist stays open for more than one", menu->isVisible() == opens && ev->chosen() == QSet<int>{0, 1});
            menu->grab().save(dir + QStringLiteral("/events-cameras.png"));
            menu->close();
            check("and shows only their events", from() == QSet<int>{0, 1} && button->text().startsWith(u'2'));
            waitFor([] { return false; }, 300);
            shot(QStringLiteral("events-two-cameras"));
            w->cameraList()->toggle(1);
            check("the sidebar takes one out", ev->chosen() == QSet<int>{0} && from() == QSet<int>{0});
            w->cameraList()->toggle(0);
            check("without any it is all of them", ev->chosen().isEmpty() && from().size() == 4);
            for (int ch : {0, 1, 2, 3})
                w->cameraList()->toggle(ch);
            check("and so it is with every one", ev->chosen().isEmpty() && button->text().startsWith(EventsPage::tr("All cameras")));
            // An empty list has to say that the buttons are why.
            ev->setCamera(3); // only an animal there
            QList<QToolButton *> kinds;
            for (auto *b : ev->findChildren<QToolButton *>())
                if (b->property("kind").isValid())
                    kinds << b;
            const auto press = [&](int kind) {
                for (auto *b : kinds)
                    if (b->property("kind").toInt() == kind)
                        b->click();
            };
            press(Detection::Animal);
            check("filters that hide everything are named", list->items().isEmpty() && list->emptyText().contains(QStringLiteral("hidden by your filters")) && list->emptyText().contains(QStringLiteral("Animals")) && !list->emptyText().contains(QStringLiteral("People")));
            std::printf("      %s\n", qPrintable(list->emptyText()));
            waitFor([] { return false; }, 300);
            shot(QStringLiteral("events-filtered"));
            press(Detection::Animal);
            check("and come back", !list->items().isEmpty());
            ev->setCamera(-1);
            w->showLive();
            check("leaving stops the player", !ev->now().isValid());
        }
        }
        if (part == u"close" || part == u"quit") { // the program should end by itself
            w->setTray(part == u"quit");
            QTimer::singleShot(5000, qApp, [] {
                std::printf("FAIL  it didn't end\n");
                QApplication::exit(1);
            });
            QTimer::singleShot(0, w, [w, part] { part == u"quit" ? w->quit() : void(w->close()); }); // from outside this test's own loops
            return;
        }
        if (part == u"zones") { // changes settings, so only the pretend recorder is taken
            check("this is the pretend recorder", !NvrHttp::readOnly);
            if (NvrHttp::readOnly) {
                QApplication::exit(1);
                return;
            }
            const auto openPage = [&] {
                w->showSettings();
                w->settingsPage()->open(first);
                return waitFor([&] { return w->settingsPage()->ready() && w->settingsPage()->findChild<QWidget *>(QStringLiteral("scope.table")); }, 10000);
            };
            const auto draw = [&](const QString &field) -> ZoneEditor * {
                w->settingsPage()->findChild<QWidget *>(field)->findChild<QPushButton *>()->click();
                ZoneEditor *z = nullptr;
                waitFor([&] {
                    z = nullptr; // closed ones only go once this test is over
                    for (auto *one : w->findChildren<ZoneEditor *>())
                        if (one->isVisible())
                            z = one;
                    return z && z->hasPicture();
                }, 10000);
                return z && z->hasPicture() ? z : nullptr;
            };
            const auto drag = [&](ZoneCanvas *c, QPointF a, QPointF b) {
                const QRectF r = c->area();
                const auto at = [&](QPointF f) { return QPoint(qRound(r.x() + f.x() * r.width()), qRound(r.y() + f.y() * r.height())); };
                QTest::mousePress(c, Qt::LeftButton, {}, at(a));
                QMouseEvent move(QEvent::MouseMove, QPointF(at(b)), c->mapToGlobal(QPointF(at(b))), Qt::NoButton, Qt::LeftButton, {});
                QCoreApplication::sendEvent(c, &move);
                QTest::mouseRelease(c, Qt::LeftButton, {}, at(b));
            };
            const auto save = [&] {
                QPushButton *b = nullptr;
                for (auto *x : w->settingsPage()->findChildren<QPushButton *>())
                    if (x->text() == SettingsPage::tr("Save"))
                        b = x;
                QTimer::singleShot(700, w, [] { // says yes to what it asks
                    if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                        for (auto *x : box->buttons())
                            if (box->buttonRole(x) == QMessageBox::AcceptRole)
                                x->click();
                });
                b->click();
                return waitFor([&] { return !w->settingsPage()->changes() && w->settingsPage()->ready() && w->settingsPage()->findChild<QWidget *>(QStringLiteral("scope.table")); }, 15000);
            };
            check("the camera's settings have zones", openPage());
            clock.restart();
            ZoneEditor *z = draw(QStringLiteral("scope.table"));
            check("the drawing window has a picture", z);
            if (z) {
                z->canvas()->fill(true);
                drag(z->canvas(), {0.0, 0.0}, {0.999, 0.45});
                z->findChild<QCheckBox *>()->setChecked(true);
                waitFor([] { return false; }, 300);
                z->grab().save(dir + QStringLiteral("/zone-editor.png"));
                z->accept();
                waitFor([] { return false; }, 300);
                check("it is used for all kinds", w->settingsPage()->changes() == 4);
                check("and saved", save());
                NvrHttp http(w->endpoint(), {});
                const QString kept = http.read(QStringLiteral("GetAiAlarm"), {{"channel", first}, {"ai_type", "people"}}).value.value(u"AiAlarm").toObject().value(u"scope").toObject().value(u"area").toString();
                check("the recorder has it", kept.startsWith(u'0') && kept.endsWith(u'1') && kept.contains(QStringLiteral("0000011111")));
            }
            z = draw(QStringLiteral("scope.table"));
            if (z) {
                z->canvas()->fill(false);
                z->accept();
                waitFor([] { return false; }, 300);
                check("no motion zone at all is one change", w->settingsPage()->changes() == 1 && save());
                NvrHttp http(w->endpoint(), {});
                const auto zone = [&](const char *type) { return http.read(QStringLiteral("GetAiAlarm"), {{"channel", first}, {"ai_type", type}}).value.value(u"AiAlarm").toObject().value(u"scope").toObject().value(u"area").toString(); };
                check("people and animals keep theirs", zone("people").contains(u'1') && zone("dog_cat").contains(u'1'));
            }
            z = draw(QStringLiteral("area"));
            check("masks open too", z);
            if (z) {
                drag(z->canvas(), {0.1, 0.5}, {0.4, 0.7});
                waitFor([] { return false; }, 300);
                z->grab().save(dir + QStringLiteral("/mask-editor.png"));
                z->accept();
                waitFor([] { return false; }, 300);
                if (auto *area = w->settingsPage()->findChild<QScrollArea *>())
                    area->ensureWidgetVisible(w->settingsPage()->findChild<QWidget *>(QStringLiteral("area")), 0, 260);
                waitFor([] { return false; }, 300);
                shot(QStringLiteral("zones-settings"));
                check("a mask is saved", save());
            }
            waitFor([] { return false; }, 2500);
            w->showLive();
            live->maximise(first);
            const auto darkAt = [&](QPointF p) {
                const QImage i = live->view(first)->grabFramebuffer();
                const QPointF at = live->view(first)->pictureToWidget(p) * (double(i.width()) / live->view(first)->width());
                return i.rect().contains(at.toPoint()) && qGray(i.pixel(at.toPoint())) < 25;
            };
            check("and hides that spot in live video", waitFor([&] { return live->playing() == 1 && darkAt({0.25, 0.6}) && !darkAt({0.7, 0.6}); }, 12000));
            shot(QStringLiteral("zones-live"));
        }
        if (part == u"late") { // RECORDERS=2 LATE=15: the second one is only there after a while
            check("one is there already", w->cameras().size() == 4 && w->unreachable().contains(QStringLiteral("Cabin")));
            w->showPlayback(first);
            pb->goTo(when);
            check("a recording plays", waitFor([&] { return pb->hasPicture(); }, 10000));
            check("the late one is found", waitFor([&] { return !w->unreachable().contains(QStringLiteral("Cabin")); }, 60000));
            waitFor([] { return false; }, 1500);
            check("without taking the recording away", pb->isVisible() && pb->hasPicture() && w->cameras().size() == 4);
            w->showLive();
            check("its cameras join on the live page", w->cameras().size() == 8 && waitFor([&] { return live->playing() == 8; }, 15000));
            // One that can't be reached asks again, with what was typed.
            w->showSettings();
            w->settingsPage()->open(SettingsPage::Program);
            w->findChild<QPushButton *>(QStringLiteral("addRecorder"))->click();
            const auto dialog = [&]() -> QDialog * {
                for (auto *d : w->findChildren<QDialog *>(QStringLiteral("recorderDialog")))
                    if (d->isVisible())
                        return d;
                return nullptr;
            };
            waitFor([&] { return dialog() != nullptr; }, 3000);
            if (QDialog *d = dialog()) {
                const auto fields = d->findChildren<QLineEdit *>();
                fields[0]->setText(QStringLiteral("127.0.0.1"));
                fields[2]->setText(QStringLiteral("demo"));
                fields[3]->setText(QStringLiteral("Nowhere"));
                for (auto *b : d->findChildren<QPushButton *>())
                    if (b->isDefault())
                        b->click();
            }
            waitFor([&] { return dialog() == nullptr; }, 2000);
            check("a wrong one asks again, as it was typed", waitFor([&] {
                QDialog *d = dialog();
                return d && d->findChildren<QLineEdit *>()[3]->text() == u"Nowhere";
            }, 25000) && w->cameras().size() == 8);
            if (QDialog *d = dialog())
                d->reject();
        }
        if (part == u"report") { // against whatever is set up; says what leaks, but not what it is
            w->report();
            ReportDialog *d = nullptr;
            check("a report is made", waitFor([&] { return (d = w->findChild<ReportDialog *>()) && d->ready(); }, 40000));
            QStringList secret{QDir::homePath(), QSysInfo::machineHostName()};
            for (const auto &r : Settings::load().recorders)
                secret << r.host << r.name;
            for (const Device &x : devices::all())
                secret << x.ep.password;
            for (const Camera &c : w->cameras())
                secret << c.name << c.uid;
            const QString t = d ? d->text() : QString();
            int leaks = 0;
            for (const QString &x : std::as_const(secret))
                leaks += x.size() > 2 && t.contains(x, Qt::CaseInsensitive);
            std::printf("      %lld private things looked for, %d found\n", static_cast<long long>(secret.size()), leaks);
            check("with nothing private in it", !t.isEmpty() && !leaks);
            QFile f(dir + QStringLiteral("/report.txt"));
            if (f.open(QIODevice::WriteOnly))
                f.write(t.toUtf8());
        }
        const auto order = [&](const QString &line) { // only the pretend recorder knows this
            const Device d = devices::all().first();
            NvrHttp http(d.ep, d.cert);
            return http.read(QStringLiteral("DemoOrder"), {{"line", line}}).value;
        };
        const auto shownDialog = [&](const QString &name) -> QDialog * {
            for (auto *d : w->findChildren<QDialog *>(name))
                if (d->isVisible())
                    return d;
            return nullptr;
        };
        if (part == u"buttons") { // pictures, light and siren
            check("this is the pretend recorder", !NvrHttp::readOnly);
            if (NvrHttp::readOnly) {
                QApplication::exit(1);
                return;
            }
            const QString pictures = Settings::load().clipFolder + QStringLiteral("/Pictures");
            QDir(pictures).removeRecursively(); // of the last run
            const auto files = [&] { return QDir(pictures).entryList({QStringLiteral("*.jpg")}, QDir::Files); };
            const auto size = [&](const QString &start) {
                for (const QString &f : files())
                    if (f.startsWith(start))
                        return QImage(pictures + u'/' + f).size();
                return QSize();
            };
            w->takePicture();
            check("a picture of each camera", waitFor([&] { return files().size() == 4 && w->toastText().contains(u'4'); }, 20000));
            check("in full quality", size(QStringLiteral("Backyard")) == QSize(1920, 1080) && size(QStringLiteral("Doorbell")) == QSize(600, 800));
            const int light = 3;
            live->maximise(light);
            waitFor([&] { return live->playing() == 1; }, 12000);
            w->takePicture();
            check("one of a single camera", waitFor([&] { return files().size() == 5; }, 5000));
            w->showPlayback(light);
            pb->goTo(when);
            waitFor([&] { return pb->hasPicture(); }, 12000);
            w->takePicture();
            check("and of a recording, named by its time", waitFor([&] { return files().filter(QStringLiteral("Backyard-20261224")).size() == 1; }, 5000));
            w->showLive();
            live->maximise(light);
            auto *lamp = live->findChild<QToolButton *>(QStringLiteral("light")), *siren = live->findChild<QToolButton *>(QStringLiteral("siren"));
            check("light and siren have buttons", waitFor([&] { return lamp->isVisible() && siren->isVisible(); }, 10000));
            shot(QStringLiteral("buttons-live"));
            const auto lit = [&] {
                const Device d = devices::of(light);
                NvrHttp http(d.ep, d.cert);
                return deter::read(http, light).lit;
            };
            lamp->click();
            check("the light goes on", waitFor([&] { return lamp->isChecked() && lamp->isEnabled(); }, 5000) && lit());
            lamp->click();
            check("and off", waitFor([&] { return !lamp->isChecked() && lamp->isEnabled(); }, 5000) && !lit());
            siren->click();
            QMessageBox *box = nullptr;
            check("the siren asks first", waitFor([&] { return (box = w->findChild<QMessageBox *>(QStringLiteral("sureBox"))) && box->isVisible(); }, 3000) && siren->text() == LiveView::tr("Siren"));
            if (box) {
                box->grab().save(dir + QStringLiteral("/buttons-siren.png"));
                check("with Cancel as the answer to Return", box->defaultButton() == box->button(QMessageBox::Cancel));
                box->button(QMessageBox::Cancel)->click();
                waitFor([] { return false; }, 700);
                check("cancelling keeps it quiet", siren->text() == LiveView::tr("Siren"));
                siren->click();
                waitFor([&] {
                    box = nullptr;
                    for (auto *b : w->findChildren<QMessageBox *>(QStringLiteral("sureBox")))
                        if (b->isVisible())
                            box = b;
                    return box != nullptr;
                }, 3000);
                for (auto *b : box->buttons())
                    if (box->buttonRole(b) == QMessageBox::AcceptRole)
                        b->click();
            }
            check("then it sounds", waitFor([&] { return siren->text() == LiveView::tr("Stop siren"); }, 5000));
            siren->click();
            check("and stops without asking", waitFor([&] { return siren->text() == LiveView::tr("Siren"); }, 5000));
            // All of them at once: three have a light, all four a siren.
            live->maximise(-1);
            auto *allLights = live->findChild<QToolButton *>(QStringLiteral("allLights")), *allSirens = live->findChild<QToolButton *>(QStringLiteral("allSirens"));
            const auto sureBox = [&]() -> QMessageBox * {
                QMessageBox *found = nullptr;
                waitFor([&] {
                    for (auto *b : w->findChildren<QMessageBox *>(QStringLiteral("sureBox")))
                        if (b->isVisible())
                            found = b;
                    return found != nullptr;
                }, 2500);
                return found;
            };
            const auto say = [&](QMessageBox *b, QMessageBox::ButtonRole role) {
                for (auto *x : b->buttons())
                    if (b->buttonRole(x) == role)
                        x->click();
                waitFor([] { return false; }, 400);
            };
            const auto count = [&] { return order(QStringLiteral("count")); };
            const auto litNow = [&] {
                int n = 0;
                const Device d = devices::of(0);
                NvrHttp http(d.ep, d.cert);
                for (const auto &a : deter::readAll(http, {0, 1, 2, 3}))
                    n += a.lit;
                return n;
            };
            check("buttons for all cameras", allLights->isVisible() && allSirens->isVisible() && allLights->isEnabled() && allSirens->isEnabled());
            shot(QStringLiteral("buttons-all"));
            allLights->click();
            box = sureBox();
            check("all lights ask first", box && box->text().contains(u'3') && !allLights->isChecked());
            if (box)
                say(box, QMessageBox::AcceptRole);
            check("then go on", waitFor([&] { return allLights->isChecked() && allLights->isEnabled(); }, 5000) && litNow() == 3);
            allLights->click();
            check("and off without asking", waitFor([&] { return !allLights->isChecked() && allLights->isEnabled(); }, 5000) && litNow() == 0);
            int sounded = count()["sirens"].toInt();
            allSirens->click();
            box = sureBox();
            if (box)
                box->grab().save(dir + QStringLiteral("/buttons-all-sure.png"));
            check("all sirens ask, with Cancel as the default", box && box->text().contains(u'4') && box->defaultButton() == box->button(QMessageBox::Cancel));
            if (box)
                say(box, QMessageBox::RejectRole);
            check("cancelling sounds none", count()["sirens"].toInt() == sounded);
            allSirens->click();
            if ((box = sureBox()))
                say(box, QMessageBox::AcceptRole);
            check("then all four sound", waitFor([&] { return allSirens->isChecked(); }, 5000) && count()["sirens"].toInt() == sounded + 4);
            allSirens->click();
            check("and stop at once", waitFor([&] { return !allSirens->isChecked(); }, 5000) && !sureBox());
            // Leaving cameras out.
            w->showSettings();
            w->settingsPage()->open(SettingsPage::Program);
            const auto include = [&](const char *n) { return w->findChild<QCheckBox *>(QString::fromLatin1(n)); };
            check("the settings list who takes part", include("inSirens0") && include("inLights3") && !include("inLights0"));
            include("inSirens0")->click();
            if (auto *area = w->settingsPage()->findChild<QScrollArea *>())
                area->ensureWidgetVisible(include("inSirens3"), 0, 120);
            waitFor([] { return false; }, 300);
            shot(QStringLiteral("buttons-who"));
            w->showLive();
            sounded = count()["sirens"].toInt();
            allSirens->click();
            box = sureBox();
            check("one that is left out isn't asked", box && box->text().contains(u'3') && !box->informativeText().contains(QStringLiteral("Doorbell")));
            if (box)
                say(box, QMessageBox::AcceptRole);
            check("and stays quiet", waitFor([&] { return allSirens->isChecked(); }, 5000) && count()["sirens"].toInt() == sounded + 3);
            allSirens->click();
            waitFor([&] { return !allSirens->isChecked(); }, 5000);
            for (const char *n : {"inSirens1", "inSirens2", "inSirens3"})
                include(n)->click();
            check("without anyone left it is grey", !allSirens->isEnabled() && allSirens->toolTip().contains(QStringLiteral("No cameras are selected")));
            for (const char *n : {"inSirens0", "inSirens1", "inSirens2", "inSirens3"})
                include(n)->click();
            live->maximise(light);
            waitFor([&] { return siren->isVisible(); }, 5000);
            // The PIN, set from the check box.
            w->showSettings();
            w->settingsPage()->open(SettingsPage::Program);
            const auto option = [&](const char *n) { return w->findChild<QCheckBox *>(QString::fromLatin1(n)); };
            option("sirenPin")->click();
            QDialog *set = nullptr;
            waitFor([&] {
                for (auto *d : w->findChildren<QDialog *>())
                    if (d->isVisible() && d->findChildren<QLineEdit *>().size() == 2)
                        set = d;
                return set != nullptr;
            }, 3000);
            check("a PIN has to be set first", set && !option("sirenPin")->isChecked());
            if (set) {
                for (auto *e : set->findChildren<QLineEdit *>())
                    e->setText(QStringLiteral("2468"));
                for (auto *b : set->findChildren<QPushButton *>())
                    if (b->isDefault())
                        b->click();
            }
            waitFor([] { return false; }, 500);
            check("then it is asked for", option("sirenPin")->isChecked());
            if (auto *area = w->settingsPage()->findChild<QScrollArea *>())
                area->ensureWidgetVisible(option("sirenPin"), 0, 200);
            waitFor([] { return false; }, 300);
            shot(QStringLiteral("buttons-settings"));
            w->showLive();
            siren->click();
            const auto pin = [&]() -> QDialog * { return shownDialog(QStringLiteral("pinDialog")); };
            check("the siren wants the PIN", waitFor([&] { return pin() != nullptr; }, 3000));
            const auto type = [&](const QString &t) {
                if (QDialog *d = pin()) {
                    d->findChild<QLineEdit *>()->setText(t);
                    d->findChild<QPushButton *>()->click();
                }
                waitFor([] { return false; }, 700);
            };
            if (pin())
                pin()->grab().save(dir + QStringLiteral("/buttons-pin.png"));
            type(QStringLiteral("1111"));
            check("a wrong one does nothing", pin() && siren->text() == LiveView::tr("Siren"));
            type(QStringLiteral("2468"));
            check("the right one sounds it", waitFor([&] { return siren->text() == LiveView::tr("Stop siren"); }, 5000) && !pin());
            // The PIN of one camera can't be got round through all of them.
            siren->click();
            waitFor([&] { return siren->text() == LiveView::tr("Siren"); }, 5000);
            live->maximise(-1);
            allSirens->click();
            check("all sirens want it, too", waitFor([&] { return pin() != nullptr; }, 3000) && !allSirens->isChecked());
            if (pin())
                pin()->reject();
            live->maximise(light);
            siren->click();
            waitFor([&] { return pin() != nullptr; }, 3000);
            type(QStringLiteral("2468"));
            waitFor([&] { return siren->text() == LiveView::tr("Stop siren"); }, 5000);
            option("allowSiren")->click(); // off while it sounds
            check("stopping always works", siren->isEnabled());
            siren->click();
            check("a siren that is off is greyed out", waitFor([&] { return !siren->isEnabled(); }, 5000) && siren->isVisible() && siren->toolTip() == LiveView::tr("Turned off in ReoStation's settings"));
            option("allowLight")->click();
            live->maximise(-1);
            check("so are those for all", allSirens->isVisible() && !allSirens->isEnabled() && allLights->isVisible() && !allLights->isEnabled() && allLights->toolTip() == siren->toolTip());
            live->maximise(light);
            waitFor([&] { return siren->isVisible(); }, 5000);
            check("and so is the light", !lamp->isEnabled() && lamp->toolTip() == siren->toolTip());
            waitFor([] { return false; }, 300);
            shot(QStringLiteral("buttons-off"));
            live->maximise(0); // the doorbell has no light
            check("a camera without a light shows none", waitFor([&] { return siren->isVisible() && !lamp->isVisible(); }, 8000));
            order(QStringLiteral("count"));
        }
        if (part == u"demo") { // films the short clip for the README; see tools/demo-set/clip.py
            const QString frames = dir + QStringLiteral("/frames");
            QDir().mkpath(frames);
            QFile log(dir + QStringLiteral("/frames.txt"));
            [[maybe_unused]] const bool open = log.open(QIODevice::WriteOnly);
            QPointF pointer(w->width() * 0.62, w->height() * 0.7);
            QString says;
            bool pressed = false;
            int n = 0;
            QElapsedTimer film;
            QTimer camera;
            QObject::connect(&camera, &QTimer::timeout, w, [&] {
                const qint64 at = film.elapsed();
                QImage i = w->grab().toImage().convertToFormat(QImage::Format_RGB32);
                for (auto *d : w->findChildren<QDialog *>())
                    if (d->isVisible()) {
                        QPainter p(&i);
                        p.fillRect(QRect(QPoint(), w->size()), QColor(0, 0, 0, 110));
                        p.drawPixmap(w->rect().center() - d->rect().center(), d->grab());
                    }
                i.save(frames + QStringLiteral("/%1.bmp").arg(n++, 4, 10, QLatin1Char('0')));
                log.write(QStringLiteral("%1\t%2\t%3\t%4\t%5\n").arg(at).arg(pointer.x()).arg(pointer.y()).arg(pressed).arg(says).toUtf8());
            });
            const auto rest = [](int ms) { waitFor([] { return false; }, ms); };
            const auto go = [&](const QPointF &to, int ms = 650) {
                const QPointF from = pointer;
                QElapsedTimer t;
                t.start();
                while (t.elapsed() < ms) {
                    const double x = double(t.elapsed()) / ms, e = x * x * (3 - 2 * x);
                    pointer = from + (to - from) * e;
                    rest(20);
                }
                pointer = to;
                pressed = true;
                rest(180);
                pressed = false;
            };
            const auto middle = [&](QWidget *b) { return QPointF(b->mapTo(w, b->rect().center())); };
            QPushButton *answer = nullptr;
            for (auto *b : w->findChildren<QPushButton *>())
                if (b->parentWidget() && b->parentWidget()->objectName() == u"toast")
                    answer = b;
            // Everything that takes time to load has been on screen before.
            w->showEvents();
            w->events()->setDay(when.date());
            waitFor([&] { return w->events()->loaded() && !w->events()->list()->items().isEmpty(); }, 20000);
            for (int i = 0; i < qMin(6, int(w->events()->list()->items().size())); ++i)
                waitFor([&] { return w->events()->store().entry(EventStore::key(w->events()->list()->items()[i].channel, w->events()->list()->items()[i].what)).ready(); }, 15000);
            rest(500);
            QTest::mouseClick(w->events()->list()->viewport(), Qt::LeftButton, {}, w->events()->list()->pictureRect(0, 1).center());
            waitFor([&] { return w->events()->video()->hasPicture(); }, 8000);
            rest(1500);
            shot(QStringLiteral("demo-events"));
            const int yard = 3;
            const QDateTime dog = when.addSecs(7);
            w->showPlayback(yard);
            pb->setBoxes(false);
            pb->showCameras({yard});
            pb->goTo(dog.addSecs(1));
            waitFor([&] { return pb->hasPicture() && pb->detectionCount() > 0; }, 15000);
            rest(1500);
            w->showLive();
            waitFor([&] { return live->playing() >= online; }, 12000);
            RecentAlerts::clock = [] { return QDateTime::fromString(QStringLiteral("2026-12-25T11:20:20"), Qt::ISODate); }; // like CLOCK
            RecentAlerts *latest = w->recent();
            if (!latest->isVisible())
                w->alerts()->handle()->click();
            waitFor([&] {
                bool all = latest->items().size() >= 4;
                for (int i = 0; all && i < 5 && i < latest->items().size(); ++i)
                    all = latest->hasPicture(i);
                return all;
            }, 25000);
            order(QStringLiteral("play delivery"));
            rest(5500);
            says = QStringLiteral("All your cameras, live, with the latest alerts");
            film.start();
            camera.start(100);
            waitFor([&] { return answer && answer->isVisible() && w->toastText().contains(QStringLiteral("at the door")); }, 15000);
            says = QStringLiteral("Someone's at the door");
            rest(700);
            go(middle(answer));
            answer->click();
            says = QStringLiteral("One click to answer");
            rest(2300);
            const auto named = [&](QWidget *in, const QString &text) {
                QPushButton *found = nullptr;
                for (auto *b : in->findChildren<QPushButton *>())
                    if (b->text() == text && b->isVisibleTo(w))
                        found = b;
                return found;
            };
            says = QStringLiteral("See what happened, day and night");
            go(middle(named(w, QStringLiteral("Events"))));
            w->showEvents();
            rest(1100);
            EventList *list = w->events()->list();
            const auto pick = [&](int row, int picture, int ms) {
                const QPoint at = list->pictureRect(row, picture).center();
                go(QPointF(list->viewport()->mapTo(w, at)));
                QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, at);
                rest(ms);
            };
            int night = -1, dogRow = -1;
            for (int i = 0; i < list->items().size(); ++i) {
                const auto &e = list->items()[i];
                if (night < 0 && e.what.start.time().hour() > 18 && e.channel != 0)
                    night = i;
                if (e.channel == yard)
                    dogRow = i;
            }
            if (night >= 0)
                pick(night, 0, 3000);
            if (dogRow >= 0)
                pick(dogRow, 1, 1000);
            says = QStringLiteral("Look closer, with detection boxes");
            go(middle(named(w->events(), QStringLiteral("Open in Recordings"))));
            w->showPlayback(yard);
            pb->goTo(dog.addSecs(2));
            rest(500);
            QToolButton *boxes = nullptr;
            for (auto *b : pb->findChildren<QToolButton *>())
                if (b->toolTip().startsWith(QStringLiteral("Show detection boxes")))
                    boxes = b;
            if (boxes) {
                go(middle(boxes));
                boxes->click();
            }
            rest(4300);
            says = QStringLiteral("Keep just the part you want");
            pb->selectRange(dog, dog.addSecs(14));
            QPushButton *cutIt = named(pb, QStringLiteral("Cut"));
            go(middle(cutIt));
            camera.stop(); // nobody wants to watch it load
            cutIt->click();
            CutPage *cut = w->cut();
            waitFor([&] { return cut->ready() && cut->stripsReady(); }, 40000);
            const qint64 first = cut->edit().pieces().first().from, end = cut->edit().pieces().last().to;
            cut->seek(first + 500);
            rest(700);
            camera.start(100);
            rest(600);
            CutLanes *lanes = cut->lanes();
            const auto drag = [&](qint64 from, qint64 to) {
                const double y = lanes->laneRect(0).center().y();
                const QPointF a(lanes->xOf(from), y), z(lanes->xOf(to), y);
                const auto mouse = [&](QEvent::Type t, const QPointF &at, Qt::MouseButtons held) {
                    QMouseEvent e(t, at, lanes->mapToGlobal(at), t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, held, {});
                    QApplication::sendEvent(lanes, &e);
                    pointer = lanes->mapTo(w, at);
                };
                go(lanes->mapTo(w, a));
                pressed = true;
                mouse(QEvent::MouseButtonPress, a, Qt::LeftButton);
                QElapsedTimer t;
                t.start();
                while (t.elapsed() < 1100) {
                    const double x = double(t.elapsed()) / 1100;
                    mouse(QEvent::MouseMove, a + (z - a) * (x * x * (3 - 2 * x)), Qt::LeftButton);
                    rest(30);
                }
                mouse(QEvent::MouseMove, z, Qt::LeftButton);
                mouse(QEvent::MouseButtonRelease, z, Qt::NoButton);
                pressed = false;
                rest(250);
            };
            drag(first, first + 4000);
            drag(cut->edit().pieces().last().to, end - 4000);
            const auto pieces = cut->edit().pieces();
            std::printf("      the cut went from %lld to %lld ms\n", static_cast<long long>(end - first), static_cast<long long>(pieces.last().to - pieces.first().from));
            says = QStringLiteral("Then save it as a video");
            cut->seek(pieces.first().from);
            cut->setPlaying(true);
            for (auto *b : cut->findChildren<QPushButton *>())
                if (b->text().contains(QStringLiteral("video"), Qt::CaseInsensitive) && b->isVisibleTo(w)) {
                    go(middle(b), 900);
                    break;
                }
            rest(2600);
            camera.stop();
            std::printf("%d frames in %lld ms\n", n, static_cast<long long>(film.elapsed()));
            QApplication::exit(0);
            return;
        }
        if (part == u"help") {
            const auto shows = [&](const QString &id) { return waitFor([&] { return !w->helpPanel()->isHidden() && w->helpPanel()->topic() == id; }, 2000); };
            auto *button = w->findChild<QToolButton *>(QStringLiteral("helpButton"));
            for (QStackedWidget *all = w->findChild<QStackedWidget *>(); int i : {0, 1, 2, 3, 4, 5, 6})
                std::printf("      %s needs %d\n", all->widget(i)->metaObject()->className(), all->widget(i)->minimumSizeHint().width());
            w->resize(1600, 900);
            waitFor([] { return false; }, 400);
            const int before = w->findChild<QStackedWidget *>()->width();
            button->click();
            check("help opens beside the live view", shows(QStringLiteral("live")));
            check("and leaves room for it", waitFor([&] { return w->findChild<QStackedWidget *>()->width() == before - HelpPanel::Width; }, 1000) && live->playing() == online);
            shot(QStringLiteral("help-live"));
            live->maximise(w->cameras().first().channel);
            check("it follows to a single camera", shows(QStringLiteral("talk")));
            live->maximise(-1);
            check("and back", shows(QStringLiteral("live")));
            live->edit();
            check("to the layouts", shows(QStringLiteral("layouts")));
            live->escape();
            w->showEvents();
            w->events()->setDay(when.date());
            check("to the events", shows(QStringLiteral("events")));
            waitFor([&] { return w->events()->loaded(); }, 15000);
            waitFor([] { return false; }, 1500);
            shot(QStringLiteral("help-events"));
            check("the window keeps its size", w->width() == 1600);
            w->showPlayback(first);
            check("to the recordings", shows(QStringLiteral("recordings")));
            w->showSettings();
            w->settingsPage()->open(SettingsPage::Program);
            check("to the settings", shows(QStringLiteral("settings")));
            w->settingsPage()->open(first);
            check("of a camera, too", shows(QStringLiteral("camera-settings")));
            w->resize(1010, 760);
            waitFor([] { return false; }, 500);
            const QRect panel = w->helpPanel()->geometry(), all = w->centralWidget()->rect();
            check("in a small window it lies over the page", all.contains(panel) && panel.right() == all.right());
            shot(QStringLiteral("help-small"));
            w->resize(1440, 880);
            w->findChild<QPushButton *>(QStringLiteral("allHelp"))->click();
            HelpPage *page = w->helpPage();
            check("all topics open where the panel was", w->helpPanel()->isHidden() && page->isVisible() && page->topic() == u"camera-settings");
            check("every topic has a title and a summary", !help::topics().isEmpty() && std::all_of(help::topics().begin(), help::topics().end(), [](const auto &t) { return !t.title.isEmpty() && !t.summary.isEmpty() && !t.brief.isEmpty(); }));
            page->open(QStringLiteral("cutting"));
            waitFor([] { return false; }, 400);
            shot(QStringLiteral("help-page"));
            page->searchBox()->setText(QStringLiteral("zone"));
            check("search finds the zones first", page->list()->count() > 0 && page->list()->item(0)->data(Qt::UserRole).toString() == u"zones");
            waitFor([] { return false; }, 300);
            shot(QStringLiteral("help-search"));
            QTest::keyClick(page->searchBox(), Qt::Key_Return);
            check("and Enter opens it", page->topic() == u"zones");
            page->searchBox()->setText(QStringLiteral("qqqq"));
            check("nothing is said to be nothing", page->list()->isHidden());
            page->searchBox()->clear();
            theme::setMode(theme::Mode::Light);
            waitFor([] { return false; }, 500);
            page->open(QStringLiteral("shortcuts"));
            waitFor([] { return false; }, 300);
            shot(QStringLiteral("help-light"));
            theme::setMode(theme::Mode::Dark);
            w->showLive();
            w->resize(1600, 900);
            button->click();
            shows(QStringLiteral("live"));
            QTest::keyClick(w, Qt::Key_Escape);
            check("Esc closes the panel", waitFor([&] { return w->helpPanel()->isHidden() && !button->isChecked(); }, 1000));
            check("and gives the room back", waitFor([&] { return w->findChild<QStackedWidget *>()->width() == before; }, 1000));
        }
        if (part == u"updates") { // asks a page of this test's own, never GitHub
            QTcpServer web;
            web.listen(QHostAddress::LocalHost);
            QByteArray status = "200 OK", answer;
            int asked = 0;
            QByteArray last;
            QObject::connect(&web, &QTcpServer::newConnection, w, [&] {
                while (QTcpSocket *s = web.nextPendingConnection())
                    QObject::connect(s, &QTcpSocket::readyRead, s, [&, s] {
                        last += s->readAll();
                        if (!last.contains("\r\n\r\n"))
                            return;
                        ++asked;
                        s->write("HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(answer.size()) + "\r\nConnection: close\r\n\r\n" + answer);
                        s->disconnectFromHost();
                    });
            });
            const auto release = [](const char *tag) { return QByteArray("{\"tag_name\":\"") + tag + "\",\"html_url\":\"https://github.com/HomeLabineer/reostation/releases/tag/" + tag + "\"}"; };
            updates::address = QUrl(QStringLiteral("http://127.0.0.1:%1/latest").arg(web.serverPort()));
            auto *button = w->about()->findChild<QPushButton *>(QStringLiteral("checkUpdates")), *get = w->about()->findChild<QPushButton *>(QStringLiteral("getUpdate"));
            auto *text = w->about()->findChild<QLabel *>(QStringLiteral("updateText"));
            auto *daily = w->findChild<QCheckBox *>(QStringLiteral("dailyUpdates"));
            waitFor([] { return false; }, 1000);
            w->showAbout();
            w->about()->findChild<QPushButton *>(QStringLiteral("license"))->click();
            QPlainTextEdit *licence = nullptr;
            waitFor([&] { return (licence = w->about()->findChild<QPlainTextEdit *>()) && licence->isVisible(); }, 2000);
            check("the license can be read", licence && licence->toPlainText().contains(QStringLiteral("GNU GENERAL PUBLIC LICENSE")) && licence->toPlainText().size() > 30000);
            if (licence)
                static_cast<QDialog *>(licence->window())->reject();
            {   // the log, and settings that can't be saved
                check("there is a log", logbook::path().endsWith(u"/reostation.log"));
                w->about()->findChild<QPushButton *>(QStringLiteral("viewLog"))->click();
                QPlainTextEdit *log = nullptr;
                waitFor([&] {
                    log = nullptr; // the one with the license may still be going
                    for (auto *t : w->about()->findChildren<QPlainTextEdit *>())
                        if (t->isVisible())
                            log = t;
                    return log != nullptr;
                }, 2000);
                check("it can be read", log && log->toPlainText().contains(QStringLiteral("started: ReoStation")));
                if (log) {
                    log->window()->grab().save(dir + QStringLiteral("/updates-log.png"));
                    static_cast<QDialog *>(log->window())->reject();
                }
                const QString folder = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/reostation");
#ifdef Q_OS_WIN
                const bool lockable = false; // files can be written there all the same
#else
                const bool lockable = true;
#endif
                if (lockable && !NvrHttp::readOnly) { // only with settings of its own
                    const auto was = QFile::permissions(folder);
                    QFile::setPermissions(folder, QFile::ReadOwner | QFile::ExeOwner);
                    Settings::readOnly = false;
                    Settings::load().save();
                    Settings::load().save();
                    Settings::readOnly = true;
                    QFile::setPermissions(folder, was);
                    check("unsaved settings are told", waitFor([&] { return w->toastText().startsWith(QStringLiteral("Couldn't save your settings")); }, 2000));
                    check("and logged, once", [] { const auto said = logbook::last(1000).filter(QStringLiteral("settings: couldn't be saved")); return said.size() == 1 && !said.first().contains(QStringLiteral("times")); }());
                }
            }
            check("nobody is asked unasked", asked == 0 && !daily->isChecked());
            w->showAbout();
            const auto ask = [&] {
                last.clear();
                button->click();
                waitFor([&] { return button->isEnabled(); }, 15000);
                return text->text();
            };
            answer = release("v99.1.0");
            check("a newer version is found", ask().contains(QStringLiteral("ReoStation 99.1.0 is available")) && get->isVisible());
            shot(QStringLiteral("updates-new"));
            check("the question says nothing about anyone", !last.contains(REOSTATION_VERSION) && !last.contains("Demo") && !last.contains("Linux") && last.toLower().contains("accept-language: en\r\n") && last.count("\r\n") < 12);
            std::printf("%s", last.constData());
            answer = release("v" REOSTATION_VERSION);
            check("this one is the latest", ask().contains(QStringLiteral("latest version")) && !get->isVisible());
            status = "404 Not Found";
            check("before the first release", ask().contains(QStringLiteral("No version has been published")));
            status = "403 Forbidden";
            check("GitHub has had enough", ask().contains(QStringLiteral("too many requests")));
            status = "200 OK";
            answer = "<html>";
            check("nonsense is not a version", ask().contains(QStringLiteral("couldn't be read")));
            answer = release("v99.2.0");
            const int before = asked;
            daily->click();
            check("the daily check tells about it", waitFor([&] { return w->toastText().contains(QStringLiteral("99.2.0")) || w->lastNotice().contains(QStringLiteral("99.2.0")); }, 8000) && asked == before + 1);
            daily->click();
            daily->click();
            waitFor([] { return false; }, 1500);
            check("and asks once a day", asked == before + 1);
            daily->click();
            w->showSettings();
            if (auto *area = w->settingsPage()->findChild<QScrollArea *>())
                area->ensureWidgetVisible(daily, 0, 200);
            waitFor([] { return false; }, 400);
            shot(QStringLiteral("updates-settings"));
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"sides" || part == u"swapped") { // recent alerts work like the sidebar at the other edge: in a window, in a narrow one and in full screen
            RecentAlerts *ra = w->recent();
            const auto rest = [](int ms) { waitFor([] { return false; }, ms); };
            auto *menu = ra->findChild<QMenu *>(QStringLiteral("recentCameras"));
            auto *pick = ra->findChild<QToolButton *>(QStringLiteral("recentCamerasButton"));
            auto *tool = w->findChild<QAction *>(QStringLiteral("recentOn"));
            QWidget *stage = live->findChild<QWidget *>(QStringLiteral("stage"));
            RecentAlerts::clock = [] { return QDateTime::fromString(QStringLiteral("2026-12-24T14:26:00"), Qt::ISODate); };
            Sidebar *nav = w->navigation(), *side = w->alerts();
            const auto whole = [&] {
                bool inside = true;
                for (QWidget *b : live->findChildren<QAbstractButton *>())
                    if (b->isVisible() && !b->parentWidget()->objectName().startsWith(u"tileBar"))
                        inside &= w->rect().contains(QRect(b->mapTo(w, QPoint()), b->size())) && b->visibleRegion().boundingRect().width() == b->width();
                return inside;
            };
            const auto at = [&](const QWidget *x) { return QRect(x->mapTo(w, QPoint()), x->size()); };
            const auto mirrored = [&](QRect r) { return QRect(w->width() - r.right() - 1, r.y(), r.width(), r.height()); };
            const auto beside = [&] { // the edge of the window, all of its height, and the pictures right next to it
                const QRect r = at(ra), other = at(nav->panel());
                return r.height() == w->height() && r.width() == Sidebar::Width && (!nav->open() || r == mirrored(other));
            };
            const auto surfaces = [](const QImage &i) { // of the light theme: how many in a hundred pixels
                const QList<QRgb> light{0xfff3f4f7, 0xffffffff, 0xffeef0f4, 0xffe4e7ee, 0xffd9dde5};
                qint64 n = 0;
                for (int y = 0; y < i.height(); ++y)
                    for (int x = 0; x < i.width(); ++x)
                        n += light.contains(i.pixel(x, y) | 0xff000000);
                return 100.0 * double(n) / double(qMax(1, i.width() * i.height()));
            };
            const auto brightest = [](const QImage &i, const QRect &r) {
                int most = 0;
                for (int y = r.top(); y <= r.bottom(); ++y)
                    for (int x = r.left(); x <= r.right(); ++x)
                        most = qMax(most, qGray(i.pixel(x, y)));
                return most;
            };
            const auto dark = [&](const QWidget *panel) { // on its own, and along all four of its edges
                const QImage all = w->grab().toImage();
                const QRect r = at(panel);
                int edges = 0;
                for (const QRect &line : {QRect(r.x(), r.y(), 2, r.height()), QRect(r.right() - 1, r.y(), 2, r.height()), QRect(r.x(), r.y(), r.width(), 2), QRect(r.x(), r.bottom() - 1, r.width(), 2)})
                    edges = qMax(edges, brightest(all, line));
                const double part = surfaces(all.copy(r));
                std::printf("      light: %.2f %%, edges up to %d\n", part, edges);
                return part < 1 && edges < 90;
            };
            // Neither handle covers a button, also none that comes with the pointer.
            const auto clear = [&](const Sidebar *s) {
                bool ok = s->handle()->isVisible();
                for (const auto &c : w->cameras())
                    if (QWidget *v = live->view(c.channel); v->isVisible() && v->width() > 10) {
                        QEvent in(QEvent::Enter), out(QEvent::Leave);
                        QCoreApplication::sendEvent(v, &in);
                        for (auto *b : v->findChildren<QAbstractButton *>())
                            ok &= !b->isVisible() || !at(b).intersects(at(s->handle()));
                        QCoreApplication::sendEvent(v, &out);
                    }
                for (QWidget *b : w->findChildren<QAbstractButton *>())
                    if (b != s->handle() && b->isVisible() && b->window() == w)
                        ok &= !at(b).intersects(at(s->handle()));
                return ok;
            };
            const auto edgeTest = [&](const QString &name) {
                w->setRecent(true);
                check("alerts are there", waitFor([&] { return ra->items().size() >= 4 && ra->hasPicture(0) && ra->hasPicture(1) && ra->hasPicture(2) && ra->hasPicture(3); }, 25000));
                for (const char *t : {"light", "dark"}) {
                    const auto called = [&](const char *what) { return QStringLiteral("%1-%2-%3").arg(name, QLatin1StringView(what), QLatin1StringView(t)); };
                    w->setTheme(QLatin1StringView(t));
                    w->setRecent(true);
                    w->setSidebar(true);
                    rest(500);
                    check("as high as the window, and mirrored", beside() && mirrored(at(nav->hideButton())) == at(side->hideButton()) && !side->handle()->isVisible() && !nav->handle()->isVisible());
                    shot(called("window"));
                    side->hideButton()->click();
                    nav->hideButton()->click();
                    rest(400);
                    check("the buttons in them put them away", !ra->isVisible() && !nav->panel()->isVisible() && !tool->isChecked());
                    check("and there are two handles, a pair", clear(side) && clear(nav) && mirrored(at(nav->handle())) == at(side->handle()));
                    shot(called("window-hidden"));
                    side->handle()->click();
                    nav->handle()->click();
                    check("which bring them back", ra->isVisible() && nav->panel()->isVisible() && tool->isChecked());

                    w->setFull(true);
                    waitFor([&] { return w->isFullScreen(); }, 3000);
                    w->setRecent(true); // whatever full screen had before
                    w->setSidebar(true);
                    rest(1200);
                    const QRect pictures = at(stage), left = at(nav->edge() == Qt::LeftEdge ? nav->panel() : ra), right = at(nav->edge() == Qt::LeftEdge ? ra : nav->panel());
                    check("in full screen, too, with nothing between them and the pictures", beside() && pictures.left() == left.right() + 1 && pictures.right() == right.left() - 1 && pictures.height() == w->height());
                    check("both are dark there", dark(ra) && dark(nav->panel()));
                    openMenu(pick);
                    rest(300);
                    const QImage m = menu->grab().toImage();
                    menu->grab().save(dir + u'/' + called("full-menu") + QStringLiteral(".png"));
                    check("and so is the menu", surfaces(m) < 3);
                    menu->close();
                    shot(called("full"));
                    QPushButton *leave = nullptr;
                    for (auto *b : w->findChildren<QPushButton *>())
                        if (b->text() == MainWindow::tr("Exit full screen"))
                            leave = b;
                    check("beside the button to leave", leave && !at(leave).intersects(at(ra)) && !at(leave).intersects(at(nav->panel())) && at(leave).right() < right.left());
                    w->setTheme(QStringLiteral("dark"));
                    w->setTheme(QStringLiteral("light"));
                    rest(300);
                    check("another theme changes nothing now", dark(ra) && dark(nav->panel()));
                    w->setTheme(QLatin1StringView(t));
                    side->hideButton()->click();
                    nav->hideButton()->click();
                    QTest::mouseMove(w->windowHandle(), w->rect().center());
                    rest(400);
                    check("handles in full screen, with every button on the pictures free", clear(side) && clear(nav) && at(stage) == w->rect());
                    shot(called("full-hidden"));
                    check("they go with the pointer", waitFor([&] { return !side->handle()->isVisible() && !nav->handle()->isVisible(); }, 6000));
                    QTest::mouseMove(w->windowHandle(), w->rect().center() + QPoint(40, 40));
                    check("and come back with it", waitFor([&] { return side->handle()->isVisible() && nav->handle()->isVisible(); }, 2000));
                    w->setFull(false);
                    waitFor([&] { return !w->isFullScreen(); }, 3000);
                    rest(600);
                    check("the window still has them", ra->isVisible() && nav->panel()->isVisible());
                    const QColor back = w->grab().toImage().pixelColor(at(ra).x() + 5, at(ra).y() + 5);
                    check("in its own theme", back == theme::now().surface && theme::now().dark == (t == std::string_view("dark")));
                    w->setFull(true);
                    waitFor([&] { return w->isFullScreen(); }, 3000);
                    rest(300);
                    check("and full screen remembers that it has none", !ra->isVisible() && !nav->panel()->isVisible());
                    w->setFull(false);
                    waitFor([&] { return !w->isFullScreen(); }, 3000);
                    rest(500);
                }
                // From one edge to the other with the keyboard.
                w->setRecent(false);
                w->activateWindow();
                const auto place = [&](const QWidget *x) { return x == nav->handle() || nav->panel()->isAncestorOf(x) ? (nav->edge() == Qt::LeftEdge ? 0 : 2) : x == side->handle() ? (side->edge() == Qt::LeftEdge ? 0 : 2) : 1; };
                live->setFocus();
                QWidget *first = nullptr;
                QList<int> way;
                bool handled = false;
                for (int i = 0; i < 80; ++i) {
                    QTest::keyClick(w, Qt::Key_Tab);
                    QWidget *f = w->focusWidget();
                    if (!f || f == first)
                        break;
                    if (!first)
                        first = f;
                    handled |= f == side->handle();
                    if (way.isEmpty() || way.last() != place(f))
                        way << place(f);
                }
                check("Tab goes from left to right, and to the handle", handled && way == QList<int>({1, 2, 0})); // it began in the middle
                side->handle()->setFocus(Qt::TabFocusReason);
                rest(200);
                shot(name + QStringLiteral("-focus"));
                QTest::keyClick(side->handle(), Qt::Key_Space);
                check("a key presses it", ra->isVisible());

                // Too narrow for both: the one opened last stays.
                const QSize size = w->size();
                w->resize(900, 640);
                rest(700);
                std::printf("      narrow: %d x %d, pictures %d wide, live needs %d\n", w->width(), w->height(), stage->width(), live->minimumSizeHint().width());
                const int narrow = w->width();
                check("a narrow window keeps every button whole", narrow < 1300 && whole() && stage->width() >= 320);
                check("one sidebar gives way", ra->isVisible() && !nav->panel()->isVisible() && nav->handle()->isVisible());
                shot(name + QStringLiteral("-narrow"));
                nav->handle()->click();
                rest(300);
                check("and its handle turns that round", !ra->isVisible() && !tool->isChecked() && nav->panel()->isVisible() && side->handle()->isVisible() && whole() && w->width() == narrow);
                tool->trigger();
                rest(300);
                check("as the key does", ra->isVisible() && !nav->panel()->isVisible());
                w->resize(size);
                rest(400);
                check("with room there are both again", ra->isVisible() && nav->panel()->isVisible());
                // Help takes the place of the alerts, and gives it back.
                const auto helping = [&] { // at the edge of the alerts, with nothing of them in sight
                    const QRect h = at(w->helpPanel());
                    return w->helpPanel()->isVisible() && !ra->isVisible() && !side->handle()->isVisible() && nav->panel()->isVisible() && h.height() == w->height()
                        && (side->edge() == Qt::LeftEdge ? h.left() == 0 : h.right() == w->width() - 1) && !h.intersects(at(nav->panel()));
                };
                const auto remembered = [] { const Settings s = Settings::load(); return std::pair(s.recent, s.recentFull); };
                const auto kept = remembered();
                const int pictures = stage->width();
                w->setHelp(true);
                rest(400);
                std::printf("      pictures %d wide, with help %d\n", pictures, stage->width());
                check("help opens where the alerts were", helping() && pictures - stage->width() <= HelpPanel::Width - Sidebar::Width);
                shot(name + QStringLiteral("-help"));
                const int asked = ra->asked();
                rest(2500);
                check("which ask for nothing meanwhile", ra->asked() == asked);
                w->showEvents();
                rest(300);
                check("it stays on another page", w->helpPanel()->isVisible());
                w->showLive();
                rest(300);
                check("and is still there on the way back", helping());
                w->setHelp(false);
                rest(300);
                check("closing it brings the alerts back", ra->isVisible() && tool->isChecked() && stage->width() == pictures && remembered() == kept);
                w->setHelp(true);
                rest(200);
                QTest::keyClick(w, Qt::Key_E);
                rest(300);
                check("their key closes it, too", ra->isVisible() && !w->helpPanel()->isVisible() && remembered() == kept);
                w->setRecent(false);
                w->setHelp(true);
                rest(300);
                check("without alerts it is in the same place", helping());
                w->setHelp(false);
                rest(300);
                check("and their handle comes back", !ra->isVisible() && side->handle()->isVisible());
                w->setRecent(true);
                w->showEvents();
                rest(300);
                check("on other pages there is neither the list nor its handle", !ra->isVisible() && !side->handle()->isVisible() && nav->panel()->isVisible());
                shot(name + QStringLiteral("-events"));
                w->showLive();
                waitFor([&] { return live->playing() >= online && ra->isVisible(); }, 15000);
            };
            if (part == u"swapped") {
                auto *box = w->findChild<QCheckBox *>(QStringLiteral("swapBox"));
                w->showSettings();
                w->settingsPage()->open(SettingsPage::Program);
                rest(300);
                if (auto *area = w->settingsPage()->findChild<QScrollArea *>())
                    area->ensureWidgetVisible(box, 0, 200);
                check("they aren't swapped at first", !box->isChecked() && nav->edge() == Qt::LeftEdge && side->edge() == Qt::RightEdge);
                box->click();
                rest(300);
                check("a setting swaps them at once", nav->edge() == Qt::RightEdge && side->edge() == Qt::LeftEdge && at(nav->panel()).right() == w->width() - 1);
                shot(QStringLiteral("swapped-settings"));
                w->showLive();
                waitFor([&] { return live->playing() >= online; }, 15000);
            }
            edgeTest(part);
            if (part == u"swapped") {
                auto *swap = w->findChild<QAction *>(QStringLiteral("swap"));
                check("both have it in their menu", nav->panel()->actions().contains(swap) && ra->actions().contains(swap) && ra->contextMenuPolicy() == Qt::ActionsContextMenu);
                QTimer::singleShot(400, w, [] { // a hidden desktop may close it before
                    if (QWidget *m = QApplication::activePopupWidget())
                        m->close();
                });
                const QPoint middle = ra->list()->viewport()->rect().center();
                QContextMenuEvent right(QContextMenuEvent::Mouse, middle, ra->list()->viewport()->mapToGlobal(middle));
                QCoreApplication::sendEvent(ra->list()->viewport(), &right);
                check("also over an alert", right.isAccepted());
                for (const Sidebar *s : {nav, side})
                    for (QWidget *b : {static_cast<QWidget *>(s->handle()), static_cast<QWidget *>(s->hideButton())}) {
                        QTimer::singleShot(400, w, [] {
                            if (QWidget *m = QApplication::activePopupWidget())
                                m->close();
                        });
                        QContextMenuEvent click(QContextMenuEvent::Mouse, b->rect().center(), b->mapToGlobal(b->rect().center()));
                        QCoreApplication::sendEvent(b, &click);
                        check("its button says so, and it is true", b->toolTip().contains(QStringLiteral("\nRight-click to swap")) && click.isAccepted());
                    }
                // In Recordings the handle of the navigation is where the buttons on the pictures are.
                PlaybackView *pb = w->playback();
                for (auto *b : w->findChildren<QPushButton *>())
                    if (b->text() == MainWindow::tr("Recordings"))
                        b->click();
                pb->showCameras({0, 1, 2, 3});
                pb->goTo(when);
                w->setFull(true);
                waitFor([&] { return w->isFullScreen(); }, 3000);
                w->setSidebar(false);
                rest(4000);
                QTest::mouseMove(w->windowHandle(), w->rect().center() + QPoint(9, 9));
                waitFor([&] { return nav->handle()->isVisible(); }, 2000);
                bool shown = false, free = nav->handle()->isVisible() && !side->handle()->isVisible();
                for (auto *b : pb->findChildren<QAbstractButton *>())
                    if (b->isVisible()) {
                        shown = true;
                        free &= !at(b).intersects(at(nav->handle()));
                    }
                check("buttons on recordings stay free", shown && free);
                shot(QStringLiteral("swapped-recordings"));
                w->setFull(false);
                waitFor([&] { return !w->isFullScreen(); }, 3000);
                w->showLive();
                rest(500);
                swap->trigger();
                rest(300);
                check("which puts them back", nav->edge() == Qt::LeftEdge && at(nav->panel()).x() == 0 && at(ra).right() == w->width() - 1 && !w->findChild<QCheckBox *>(QStringLiteral("swapBox"))->isChecked());
                check("with the keys still their own", [&] {
                    QTest::keyClick(w, Qt::Key_B, Qt::ControlModifier);
                    const bool one = !nav->open() && side->open();
                    QTest::keyClick(w, Qt::Key_B, Qt::ControlModifier);
                    return one && nav->open();
                }());
            }
            RecentAlerts::clock = {};
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"sidebar") { // the latest alerts beside live video; the tests decide what time it is
            RecentAlerts *ra = w->recent();
            AlertList *list = ra->list();
            EventsPage *ev = w->events();
            const auto rest = [](int ms) { waitFor([] { return false; }, ms); };
            const auto tool = [&] { return w->findChild<QAction *>(QStringLiteral("recentOn")); };
            const auto chip = [](QWidget *in, int kind) -> QToolButton * {
                for (auto *b : in->findChildren<QToolButton *>())
                    if (b->property("kind").toInt() == kind)
                        return b;
                return nullptr;
            };
            auto *menu = ra->findChild<QMenu *>(QStringLiteral("recentCameras"));
            auto *pick = ra->findChild<QToolButton *>(QStringLiteral("recentCamerasButton"));
            const auto entry = [&](int what) -> QAction * {
                for (QAction *x : menu->actions())
                    if (!x->isSeparator() && x->data().toInt() == what)
                        return x;
                return nullptr;
            };
            const auto flip = [&](int kind) { entry(CameraPick::Kinds + kind)->trigger(); };
            const auto pictures = [&](int rows) { return waitFor([&] { for (int i = 0; i < rows; ++i) if (!ra->hasPicture(i)) return false; return ra->items().size() >= rows; }, 25000); };
            QDateTime base = QDateTime::fromString(QStringLiteral("2026-12-24T14:26:00"), Qt::ISODate);
            QElapsedTimer since;
            since.start();
            RecentAlerts::clock = [&] { return base.addMSecs(since.elapsed()); };
            const auto setTime = [&](const char *t) {
                base = QDateTime::fromString(QString::fromLatin1(t), Qt::ISODate);
                since.start();
            };
            QWidget *stage = live->findChild<QWidget *>(QStringLiteral("stage"));
            const int wide = stage->width();
            check("it is off at first, and asks for nothing", !ra->isVisible() && !tool()->isChecked() && ra->asked() == 0);
            check("the toolbar has no button for it", std::ranges::none_of(live->findChildren<QToolButton *>(), [&](const QToolButton *b) { return b->defaultAction() == tool(); }));
            check("but its handle is there", w->alerts()->handle()->isVisible());
            w->alerts()->handle()->click();
            check("which shows it beside the pictures", waitFor([&] { return ra->isVisible() && stage->width() == wide - Sidebar::Width; }, 1000) && tool()->isChecked());
            check("alerts are found", waitFor([&] { return ra->items().size() == 4; }, 15000));
            bool order4 = true;
            for (int i = 1; i < ra->items().size(); ++i)
                order4 &= ra->items()[i - 1].what.start >= ra->items()[i].what.start;
            check("the latest first", order4 && ra->items()[0].what.kinds & Detection::Visitor);
            check("each gets its picture", pictures(4));
            check("which the events page has, too", ev->store().entry(EventStore::key(ra->items()[0].channel, ra->items()[0].what)).ready());
            check("live video plays on", live->playing() >= online);
            rest(400);
            const int before = ra->asked();
            rest(6000);
            check("then it is quiet", ra->asked() == before + 6 || ra->asked() == before); // the days before are looked up once
            std::printf("      asked %d times\n", ra->asked());
            shot(QStringLiteral("sidebar-first"));

            // Something new: the camera says so, the recorder has it, and it comes by itself.
            const auto see = [&](int channel, const char *what) { w->door()->take("<body><AlarmEventList><AlarmEvent><channelId>" + QByteArray::number(channel) + "</channelId><status>none</status><AItype>" + what + "</AItype></AlarmEvent></AlarmEventList></body>"); };
            const int quiet = ra->asked();
            see(3, "dog_cat");
            check("when a camera sees something, the recorder is asked", waitFor([&] { return ra->asked() == quiet + 1; }, 11000));
            setTime("2026-12-24T14:32:29");
            see(3, "none");
            clock.restart();
            check("a new alert comes by itself, at the top", waitFor([&] { return ra->items().size() == 5 && ra->items()[0].channel == 3; }, 9000));
            check("first without a picture", !ra->hasPicture(0) && list->picture(0).isNull());
            rest(200);
            shot(QStringLiteral("sidebar-waiting"));
            check("then with one", waitFor([&] { return ra->hasPicture(0) && !list->picture(0).isNull(); }, 25000));
            ev->shared()->learn(1, base.date(), base.addSecs(-100), base, {{base.addSecs(-90), base.addSecs(-80), Detection::Motion}, {base.addSecs(-65), base.addSecs(-55), Detection::Motion}, {base.addSecs(-40), base.addSecs(-30), Detection::Motion}}); // the demo has no such events
            flip(Detection::Motion);
            check("motion comes with its entry", waitFor([&] { return ra->items().size() == 6; }, 1000) && ra->buttons() & Detection::Motion);
            check("which isn't the one of the events page", !chip(ev, Detection::Motion)->isChecked());
            pictures(6);
            rest(300);
            shot(QStringLiteral("sidebar-dark"));
            const auto visit = [&] { const auto all = ra->items(); return int(std::ranges::find_if(all, [](const auto &i) { return !i.each.isEmpty(); }) - all.begin()); };
            const auto press = [&](int row) { list->scrollToItem(list->item(row)); QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(row)).center()); };
            const int three = visit();
            check("what goes on is one alert", three < ra->items().size() && ra->items()[three].each.size() == 3);
            press(three);
            check("a click opens it", !ev->isVisible() && ra->items().size() == 9 && ra->items()[three + 1].what.start == ra->items()[three].each[2].start);
            list->scrollToItem(list->item(three), QAbstractItemView::PositionAtTop);
            check("each one has a picture", waitFor([&] { return ra->hasPicture(three + 1) && ra->hasPicture(three + 2) && !list->picture(three + 1).isNull(); }, 25000));
            rest(300);
            shot(QStringLiteral("sidebar-visit"));
            press(three);
            check("and another click closes it", ra->items().size() == 6 && !ev->isVisible());
            list->scrollToTop();
            w->setTheme(QStringLiteral("light"));
            rest(500);
            shot(QStringLiteral("sidebar-light"));
            w->setTheme(QStringLiteral("dark"));
            for (int k : {Detection::Person, Detection::Vehicle, Detection::Animal, Detection::Motion})
                flip(k);
            check("without any kind it says why it is empty", ra->items().isEmpty() && !list->isVisible() && ra->stateText().contains(QStringLiteral("Nothing is turned on")));
            shot(QStringLiteral("sidebar-empty"));
            for (int k : {Detection::Person, Detection::Vehicle, Detection::Animal})
                flip(k);
            check("and they come back", ra->items().size() == 5);

            // Whose alerts: those of the cameras on screen.
            const auto from = [&] {
                QSet<int> out;
                for (const auto &i : ra->items())
                    out << i.channel;
                return out;
            };
            live->maximise(3);
            rest(600);
            check("one open camera changes nothing", from() == QSet<int>{0, 1, 2, 3} && w->width() == 1440);
            shot(QStringLiteral("sidebar-single"));
            live->maximise(-1);
            live->setLayoutKey(QStringLiteral("pages-2"));
            check("a page shows its own", from() == QSet<int>{0, 1} && live->around() == QSet<int>{0, 1});
            live->setPage(1);
            check("the next one, too", from() == QSet<int>{2, 3});
            live->maximise(2);
            rest(300);
            check("also with one of them open", from() == QSet<int>{2, 3});
            live->maximise(-1);
            live->setLayoutKey(QStringLiteral("fitted"));
            live->setGroups({{1, QStringLiteral("Front of house"), {0, 1}}});
            live->setGroup(1);
            check("and a group its own", from() == QSet<int>{0, 1});
            live->setGroup(0);
            live->setGroups({});
            waitFor([&] { return live->playing() >= online; }, 15000);

            // Or of cameras chosen here.
            const QSet<int> page{0, 1, 2, 3};
            check("it follows the screen at first", pick->text().startsWith(QStringLiteral("Cameras on")) && entry(-4)->isChecked() && !entry(-1)->isChecked() && !entry(3)->isChecked());
            entry(3)->trigger();
            check("one camera can be chosen", from() == QSet<int>{3} && pick->text().startsWith(w->cameras()[3].name) && !entry(-4)->isChecked());
            entry(0)->trigger();
            check("and another with it", from() == QSet<int>{0, 3} && pick->text().startsWith(u'2') && ev->chosen().isEmpty());
            live->setLayoutKey(QStringLiteral("pages-2"));
            check("whatever is on screen", from() == QSet<int>{0, 3});
            live->setLayoutKey(QStringLiteral("fitted"));
            ra->setGroups({{1, QStringLiteral("Front of house"), {0, 1}}});
            entry(-11)->trigger();
            check("a group, too", from() == QSet<int>{0, 1} && pick->text().startsWith(QStringLiteral("Front of")) && entry(-11)->isChecked());
            openMenu(pick);
            rest(300);
            menu->grab().save(dir + QStringLiteral("/sidebar-menu.png"));
            menu->close();
            shot(QStringLiteral("sidebar-group"));
            entry(-1)->trigger();
            check("or all of them", from() == page && entry(-1)->isChecked());
            entry(-4)->trigger();
            check("and back to those on screen", from() == page && entry(-4)->isChecked());
            ra->setGroups({});
            waitFor([&] { return live->playing() >= online; }, 15000);

            // Keys
            list->setFocus();
            list->setCurrentRow(0);
            QTest::keyClick(list, Qt::Key_Down);
            check("keys move through it", list->currentRow() == 1);
            check("a screen reader gets it all", list->item(1)->data(Qt::AccessibleTextRole).toString().contains(QStringLiteral("Doorbell, ")) && list->item(1)->data(Qt::AccessibleTextRole).toString().contains(ra->items()[1].camera));
            std::printf("      %s\n", qPrintable(list->item(1)->data(Qt::AccessibleTextRole).toString()));
            rest(200);
            shot(QStringLiteral("sidebar-keys"));

            // A click opens exactly that event, whatever the events page leaves out.
            w->showEvents();
            ev->setCamera(1);
            chip(ev, Detection::Animal)->click();
            ev->setDay(when.date().addDays(-2));
            rest(300);
            const int asked = ra->asked();
            rest(3000);
            check("hidden, it asks for nothing", ra->asked() == asked);
            w->showLive();
            waitFor([&] { return live->playing() >= online && !ra->items().isEmpty(); }, 15000);
            const EventList::Item dog = ra->items()[0];
            rest(500);
            QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(0)).center());
            EventList *rows = ev->list();
            const auto there = [&] { const int i = rows->selected(); return i >= 0 && rows->items()[i].channel == dog.channel && rows->items()[i].what.start == dog.what.start; };
            check("a click opens the events page at this one", ev->isVisible() && ev->day() == dog.what.start.date() && there());
            check("and plays it", waitFor([&] { return ev->video()->hasPicture() && ev->now() >= dog.what.start.addSecs(-5) && ev->now() <= dog.what.end.addSecs(5); }, 10000));
            check("in view", rows->viewport()->rect().contains(rows->pictureRect(rows->selected(), 1)));
            check("the choices there stay", ev->chosen() == QSet<int>{1} && !chip(ev, Detection::Animal)->isChecked());
            waitFor([&] { return ev->loaded(); }, 15000);
            rest(800);
            check("and it is still there when all is found", there());
            shot(QStringLiteral("sidebar-event"));
            chip(ev, Detection::Vehicle)->click();
            check("touching the filters ends the exception", !there());
            chip(ev, Detection::Vehicle)->click();
            chip(ev, Detection::Animal)->click();
            ev->setCamera(-1);
            // With the keyboard.
            w->showLive();
            waitFor([&] { return live->playing() >= online; }, 15000);
            list->setFocus();
            list->setCurrentRow(2);
            const EventList::Item third = ra->items()[2];
            QTest::keyClick(list, Qt::Key_Return);
            check("Enter does the same", ev->isVisible() && rows->selected() >= 0 && rows->items()[rows->selected()].what.start == third.what.start && rows->items()[rows->selected()].channel == third.channel);
            w->showLive();
            waitFor([&] { return live->playing() >= online; }, 15000);

            // Other days
            setTime("2026-12-25T00:10:00");
            ra->setButtons(ra->buttons());
            check("after midnight they are from yesterday", waitFor([&] { return ra->items().size() == 9; }, 15000) && list->item(0)->text() == RecentAlerts::tr("Yesterday %1").arg(QStringLiteral("21:47")));
            pictures(3);
            rest(300);
            shot(QStringLiteral("sidebar-midnight"));
            setTime("2026-12-10T12:00:00");
            ra->setButtons(ra->buttons());
            rest(100);
            check("with nothing yet it says that it looks", ra->items().isEmpty() && ra->stateText().startsWith(QStringLiteral("Looking")));
            check("and then that there is nothing", waitFor([&] { return ra->stateText().startsWith(QStringLiteral("No alerts")); }, 20000));
            shot(QStringLiteral("sidebar-nothing"));
            // Without the recorder
            setTime("2026-12-24T14:33:30");
            ra->setButtons(ra->buttons());
            check("what is known is there at once", ra->items().size() == 5);
            try {
                order(QStringLiteral("quit"));
            } catch (const bc::Error &) { // it can't answer any more
            }
            for (int i = 0; i < 2; ++i) {
                see(0, "people");
                rest(200);
                see(0, "none");
                waitFor([&] { return ra->stateText().startsWith(QStringLiteral("Can't check")); }, 24000);
            }
            check("a recorder that is gone is told, calmly", ra->stateText().startsWith(QStringLiteral("Can't check")) && ra->items().size() == 5);
            const int tries = ra->asked();
            rest(5000);
            check("and not asked all the time", ra->asked() <= tries + 1);
            shot(QStringLiteral("sidebar-gone"));
            tool()->trigger();
            check("it goes away again", waitFor([&] { return !ra->isVisible() && stage->width() == live->width(); }, 1000));
            RecentAlerts::clock = {};
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"visits") { // several sightings of the same kind, which the demo doesn't have
            EventsPage *ev = w->events();
            EventList *list = ev->list();
            const auto rest = [](int ms) { waitFor([] { return false; }, ms); };
            const auto click = [&](const QRect &r) { QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, r.center()); };
            const QDate day = when.date();
            const auto at = [&](const char *t, int kinds) { const QDateTime s(day, QTime::fromString(QString::fromLatin1(t), Qt::ISODate)); return Detection{s, s.addSecs(12), kinds}; };
            const QList<Detection> dogs{at("14:26:20", Detection::Animal), at("14:27:10", Detection::Animal), at("14:28:00", Detection::Animal), at("14:29:00", Detection::Animal)};
            ev->shared()->learn(3, day, day.startOfDay(), day.addDays(1).startOfDay().addSecs(120), dogs + QList{at("14:28:20", Detection::Person)});
            w->showEvents();
            ev->setDay(day);
            check("events are found", waitFor([&] { return ev->loaded() && !list->items().isEmpty(); }, 30000));
            const auto visit = [&] { const auto all = list->items(); return int(std::ranges::find_if(all, [](const auto &i) { return !i.each.isEmpty(); }) - all.begin()); };
            const int v = visit(), rows = int(list->items().size());
            check("a visit is one row", v < rows && list->items()[v].each.size() == 4 && list->items()[v].channel == 3);
            check("whoever comes meanwhile has another", std::ranges::any_of(list->items(), [](const auto &i) { return i.channel == 3 && i.each.isEmpty() && i.what.kinds == Detection::Person; }));
            list->select(v, false);
            check("its pictures are of the first, the middle and the last one", waitFor([&] { return ev->store().entry(EventStore::key(3, dogs[0])).ready() && ev->store().entry(EventStore::key(3, dogs[2])).ready() && ev->store().entry(EventStore::key(3, dogs[3])).ready(); }, 40000));
            rest(300);
            shot(QStringLiteral("visits"));
            click(list->pictureRect(v, 1));
            check("a click on one plays that one", waitFor([&] { return ev->video()->hasPicture() && ev->now() >= dogs[2].start.addSecs(-5) && ev->now() <= dogs[2].end.addSecs(6); }, 12000));
            std::pair<QDateTime, QDateTime> range;
            const auto listen = QObject::connect(ev, &EventsPage::saveRequested, w, [&](const QList<int> &, const QDateTime &from, const QDateTime &to) { range = {from, to}; });
            const auto closed = [&] {
                rest(300);
                for (auto *d : w->findChildren<QDialog *>())
                    if (d->isVisible())
                        d->reject();
                rest(100);
            };
            check("all of a visit can be saved", ev->saveAll()->isVisible() && ev->saveAll()->text().contains(u'4'));
            shot(QStringLiteral("visits-playing"));
            ev->saveAll()->click();
            check("from the first to the last", range == std::pair(dogs[0].start.addSecs(-5), dogs[3].end.addSecs(5)));
            closed();
            list->setFocus();
            QTest::keyClick(list, Qt::Key_S);
            check("or only the one that plays", range == std::pair(dogs[2].start.addSecs(-5), dogs[2].end.addSecs(5)));
            closed();
            QTest::keyClick(list, Qt::Key_S, Qt::ShiftModifier);
            check("also with the keyboard", range.first == dogs[0].start.addSecs(-5));
            closed();
            QObject::disconnect(listen);
            // The menu turns it on and off for this list, until it is set anew.
            const auto grouped = [&](QWidget *in, const char *menu) -> QAction * {
                for (QAction *x : in->findChild<QMenu *>(QString::fromLatin1(menu))->actions())
                    if (x->text() == u"Group repeated alerts")
                        return x;
                return nullptr;
            };
            QAction *here = grouped(ev, "eventCameras"), *there = grouped(w->recent(), "recentCameras");
            check("both menus have it, checked", here && there && here->isChecked() && there->isChecked());
            here->trigger();
            check("unchecked, each one has a row", list->items().size() == rows + 3 && !ev->saveAll()->isVisible() && there->isChecked() && w->groupingSettings()->grouping().on);
            here->trigger();
            check("and back", list->items().size() == rows && ev->saveAll()->isVisible() && here->isChecked());
            click(list->arrowRect(v));
            check("the arrow opens it", list->items().size() == rows + 4 && list->items()[v + 1].what.start == dogs[3].start && list->selected() == v);
            check("each one has its three", waitFor([&] { return ev->store().entry(EventStore::key(3, dogs[1])).ready(); }, 30000));
            click(list->arrowRect(v + 1));
            waitFor([&] { return ev->store().entry(EventStore::key(3, dogs[3])).all; }, 25000);
            rest(300);
            shot(QStringLiteral("visits-open"));
            click(list->arrowRect(v + 1));
            click(list->pictureRect(v + 2, 0));
            check("and can be played", waitFor([&] { return ev->video()->hasPicture() && ev->now() >= dogs[2].start.addSecs(-5) && ev->now() <= dogs[2].end.addSecs(6) && list->selected() == v + 2; }, 12000));
            check("without the player all of it stays in one column", ev->escape() && list->two() && list->pictureRect(v, 0).x() == list->pictureRect(v + 1, 0).x() && list->pictureRect(v + 1, 0).x() == list->pictureRect(v + 4, 0).x());
            check("with the next one beside it", list->arrowRect(v + 5).y() < list->arrowRect(v + 4).y() && qAbs(list->arrowRect(v + 5).x() - list->arrowRect(v).x()) > 400);
            rest(300);
            shot(QStringLiteral("visits-column"));
            list->select(v, false); // its arrow may be out of sight in a low window
            click(list->arrowRect(v));
            check("closed, the row stands for all", list->items().size() == rows && list->selected() == v);
            // As it is set.
            GroupingSettings *set = w->groupingSettings();
            auto *on = set->findChild<QCheckBox *>(QStringLiteral("grouping"));
            auto *breaks = set->findChild<QComboBox *>(QStringLiteral("groupingPause"));
            auto *advanced = set->findChild<QPushButton *>(QStringLiteral("groupingAdvanced"));
            w->showSettings();
            rest(500);
            const auto see = [&](const QString &name) {
                if (auto *area = set->window()->findChild<SettingsPage *>()->findChild<QScrollArea *>())
                    area->ensureWidgetVisible(set, 0, 60);
                rest(300);
                shot(name);
            };
            see(QStringLiteral("visits-settings"));
            check("by default it groups all, after five minutes", on->isChecked() && breaks->currentData().toInt() == 5 && set->box(Detection::Person)->isChecked() && set->box(Detection::Motion)->isChecked() && set->note().isEmpty());
            on->click();
            check("it can be turned off", list->items().size() == rows + 3 && !breaks->isEnabled() && !here->isChecked() && !there->isChecked());
            on->click();
            check("and on again", list->items().size() == rows && breaks->isEnabled());
            set->box(Detection::Animal)->click();
            check("or off for one kind", list->items().size() == rows + 3 && !set->box(3, Detection::Animal)->isChecked());
            set->box(Detection::Animal)->click();
            breaks->setCurrentIndex(breaks->findData(1));
            emit breaks->activated(breaks->currentIndex());
            check("another break is used at once", list->items().size() == rows); // they are closer than that
            breaks->setCurrentIndex(breaks->findData(5));
            emit breaks->activated(breaks->currentIndex());
            check("the cameras are closed away at first", !set->box(3, Detection::Animal)->isVisible());
            advanced->click();
            check("and open with a click", set->box(3, Detection::Animal)->isVisible() && set->box(3, Detection::Animal)->isChecked());
            rest(300);
            check("in view", !set->box(3, Detection::Animal)->visibleRegion().isEmpty());
            set->box(3, Detection::Animal)->click();
            check("one camera can have its own choices", list->items().size() == rows + 3 && set->grouping().cameras.size() == 1 && set->reset(3)->isVisible());
            rest(200);
            shot(QStringLiteral("visits-cameras"));
            set->reset(3)->click();
            check("and go back to those of all", list->items().size() == rows && set->grouping().cameras.isEmpty() && set->box(3, Detection::Animal)->isChecked());
            advanced->click();
            check("closed again", !set->box(3, Detection::Animal)->isVisible());
            // From the list beside live video.
            w->showLive();
            rest(300);
            ev->openEvent({dogs[1], 3, w->cameras()[3].name});
            w->showEvents();
            check("an alert that is part of it opens it", list->items().size() == rows + 4 && list->selected() >= 0 && list->items()[list->selected()].what.start == dogs[1].start && list->items()[list->selected()].inside);
            rest(300);
            check("in view", list->viewport()->rect().contains(list->pictureRect(list->selected(), 1)));
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"days") { // DAYS=3: the same recordings on 22, 23 and 24 December
            EventsPage *ev = w->events();
            EventList *list = ev->list();
            auto *cal = ev->findChild<DayCalendar *>();
            auto *view = cal->findChild<QAbstractItemView *>();
            auto *menu = qobject_cast<QMenu *>(cal->window());
            auto *button = qobject_cast<QToolButton *>(ev->findChild<QWidget *>(QStringLiteral("eventDays")));
            const auto rest = [](int ms) { waitFor([] { return false; }, ms); };
            const QDate last = when.date(), before = last.addDays(-1), first3 = last.addDays(-2);
            const auto click = [&](const QDate &d, Qt::KeyboardModifiers held) { // of the month that is shown
                bool inside = false;
                for (int r = 1; r < view->model()->rowCount(); ++r)
                    for (int c = 0; c < view->model()->columnCount(); ++c) {
                        const auto i = view->model()->index(r, c);
                        inside |= i.data().toInt() == 1;
                        if (inside && i.data().toInt() == d.day()) {
                            QTest::mouseClick(view->viewport(), Qt::LeftButton, held, view->visualRect(i).center());
                            return;
                        }
                    }
            };
            const auto tool = [&](const QString &name) -> QToolButton * {
                for (auto *b : ev->findChildren<QToolButton *>())
                    if (b->accessibleName() == name)
                        return b;
                return nullptr;
            };
            const auto from = [&] {
                QList<QDate> out;
                for (const auto &i : list->items())
                    if (!out.contains(i.what.start.date()))
                        out << i.what.start.date();
                return out;
            };
            const auto wait = [&] { return waitFor([&] { return ev->loaded(); }, 20000); };
            const auto known = [&](const QDate &d) {
                int n = 0;
                for (const Camera &c : w->cameras())
                    n += ev->store().found(c.channel, d) != nullptr;
                return n;
            };
            const auto pictures = [&] { return waitFor([&] { return !list->wanted(); }, 40000); };
            w->showEvents();
            ev->setDay(last);
            check("one day has no headings", wait() && list->items().size() == 9 && list->heads().isEmpty() && button->text() == u"Thu 24 Dec 2026");
            menu->popup(ev->mapToGlobal(QPoint(60, 60)));
            waitFor([&] { return cal->complete(); }, 8000);
            check("three days have dots", cal->recorded() == QSet<int>{22, 23, 24});
            menu->popup(ev->mapToGlobal(QPoint(60, 60))); // a hidden desktop closes menus by itself
            const bool opens = menu->isVisible();
            click(before, Qt::ControlModifier);
            check("Ctrl+click adds a day", ev->days() == QList{last, before});
            check("the calendar stays", opens && menu->isVisible());
            check("what was there still is, and the other day is on its way", list->items().size() >= 9 && list->heads().size() == 2 && list->heads()[0].rows == 9);
            shot(QStringLiteral("days-looking"));
            check("then both are there, the newest first", wait() && from() == QList{last, before} && list->items().size() == 18);
            check("the button names them", button->text().startsWith(QStringLiteral("23 – 24 Dec"))); // and the year, if it isn't this one
            click(last.addDays(-4), Qt::ControlModifier);
            check("a day without recordings, too", wait() && list->heads().size() == 3 && list->heads()[2].about == u"No events" && button->text() == u"3 days");
            rest(200);
            menu->grab().save(dir + QStringLiteral("/days-calendar-dark.png"));
            pictures();
            shot(QStringLiteral("days-dark"));
            w->setTheme(QStringLiteral("light"));
            rest(500);
            menu->grab().save(dir + QStringLiteral("/days-calendar-light.png"));
            shot(QStringLiteral("days-light"));
            w->setTheme(QStringLiteral("dark"));
            click(last.addDays(-20), Qt::ShiftModifier);
            check("too many are turned down, and nothing changes", ev->days().size() == 3 && cal->parentWidget()->findChild<QLabel *>(QStringLiteral("muted"))->text() == u"Up to 14 days at a time");
            rest(100);
            menu->grab().save(dir + QStringLiteral("/days-too-many.png"));
            menu->popup(ev->mapToGlobal(QPoint(60, 60)));
            waitFor([&] { return menu->focusWidget() == view; }, 1000);
            check("the open calendar has the keyboard", menu->isVisible() && menu->focusWidget() == view);
            const QDate stood = cal->selectedDate();
            QTest::keyClick(menu->windowHandle(), Qt::Key_Down); // as it comes from the desktop
            check("an arrow key moves in it", cal->selectedDate() == stood.addDays(7));
            cal->setSelectedDate(last.addDays(-13));
            QTest::keyClick(view, Qt::Key_Space, Qt::ControlModifier);
            check("the keyboard picks, too", ev->days() == QList{last, before, last.addDays(-4), last.addDays(-13)});
            QTest::keyClick(view, Qt::Key_Space, Qt::ControlModifier);
            rest(100);
            menu->grab().save(dir + QStringLiteral("/days-keyboard.png"));
            click(last.addDays(-4), Qt::ControlModifier);
            check("another Ctrl+click takes a day out", ev->days() == QList{last, before});
            menu->popup(ev->mapToGlobal(QPoint(60, 60)));
            click(last, {});
            check("a plain click is one day again, and closes it", ev->days() == QList{last} && !menu->isVisible() && list->heads().isEmpty() && list->items().size() == 9);
            click(first3, Qt::ShiftModifier);
            check("what was found before is there at once", list->items().size() >= 18 && list->heads().value(1).rows == 9);
            check("Shift+click takes all in between", ev->days() == QList{last, before, first3} && wait() && list->items().size() == 27);

            // Playing, and what is on screen
            list->select(9, true);
            check("an event of the second day plays", waitFor([&] { return ev->video()->hasPicture() && ev->now().date() == before; }, 10000));
            pictures();
            shot(QStringLiteral("days-playing"));
            click(first3, Qt::ControlModifier);
            rest(500);
            check("and plays on when another day goes", ev->now().date() == before && list->selected() == 9 && ev->days().size() == 2);
            click(before, Qt::ControlModifier);
            check("but not without its own", !ev->now().isValid());

            // The arrows beside the button
            ev->setDays({last, before, last});
            tool(QStringLiteral("Previous day"))->click();
            check("back goes to the day before them", ev->days() == QList{first3});
            ev->setDays({first3, before});
            tool(QStringLiteral("Next day"))->click();
            check("and forward to the day after", ev->days() == QList{last});
            check("which was reused", ev->loaded() && list->items().size() == 9);

            // Cameras and filters are for all days
            ev->setDays({last, before});
            wait();
            auto *sorted = ev->findChild<QToolButton *>(QStringLiteral("eventsByCamera"));
            const auto inOrder = [&](const QList<int> &want) { // one camera after the other, each with its newest first
                QList<int> cams;
                for (int i = 0; i < list->items().size(); ++i) {
                    const auto &x = list->items()[i];
                    if (cams.isEmpty() || cams.last() != x.channel)
                        cams << x.channel;
                    else if (list->items()[i - 1].what.start < x.what.start)
                        return false;
                }
                return cams == want;
            };
            QList<int> all;
            for (const Camera &c : w->cameras())
                if (std::ranges::any_of(list->items(), [&](const auto &i) { return i.channel == c.channel; }))
                    all << c.channel;
            const auto byTime = list->heads();
            list->select(12, true);
            waitFor([&] { return ev->video()->hasPicture(); }, 10000);
            const QDateTime picked = list->items()[12].what.start;
            QTest::mouseClick(sorted, Qt::LeftButton);
            check("by camera", inOrder(all) && all.size() > 2 && list->items().size() == 18 && list->heads().size() == 2 * all.size());
            check("what plays stays picked and in view", list->items().value(list->selected()).what.start == picked && ev->playerOpen() && list->viewport()->rect().contains(list->pictureRect(list->selected(), 0)));
            check("each day of a camera has a heading", list->heads()[0].text == w->cameras()[all[0]].name && list->heads()[0].about.startsWith(byTime[0].text) && list->heads()[1].about.startsWith(byTime[1].text));
            check("it is remembered", Settings::load().eventsByCamera || Settings::readOnly);
            pictures();
            shot(QStringLiteral("days-by-camera-playing"));
            ev->escape();
            ev->choose({all[0], all[2]});
            check("only the chosen cameras", inOrder({all[0], all[2]}) && list->heads().size() == 4);
            ev->setCamera(-1);
            ev->setDay(last);
            wait();
            check("the date can be read", button->width() >= button->sizeHint().width());
            check("one day needs no dates", list->heads().size() == all.size() && list->heads()[0].about.endsWith(QStringLiteral("events")) && !list->heads()[0].about.contains(u'·'));
            list->verticalScrollBar()->setValue(0);
            pictures();
            shot(QStringLiteral("days-by-camera"));
            w->setTheme(QStringLiteral("light"));
            rest(500);
            shot(QStringLiteral("days-by-camera-light"));
            w->setTheme(QStringLiteral("dark"));
            QTest::mouseClick(sorted, Qt::LeftButton);
            check("and by time again", list->heads().isEmpty() && list->items().size() == 9);
            ev->setDays({last, before});
            wait();
            ev->setCamera(3); // only an animal there
            check("one camera, on every day", list->items().size() == 2 && list->heads().size() == 2 && list->heads()[1].rows == 1);
            QToolButton *animals = nullptr, *people = nullptr;
            for (auto *b : ev->findChildren<QToolButton *>()) {
                animals = b->property("kind").toInt() == Detection::Animal ? b : animals;
                people = b->property("kind").toInt() == Detection::Person ? b : people;
            }
            animals->click();
            check("filters that hide everything are named", list->items().isEmpty() && list->heads().isEmpty() && list->emptyText().startsWith(QStringLiteral("2 events are hidden")));
            animals->click();
            ev->setCamera(-1);

            // From a recent alert
            EventList::Item dog;
            for (const auto &i : list->items())
                if (i.channel == 3 && i.what.start.date() == before)
                    dog = i;
            animals->click();
            const int shown = int(list->items().size());
            ev->openEvent(dog);
            check("an alert of one of these days leaves them as they are", ev->days().size() == 2 && list->items().size() == shown + 1 && list->selected() >= 0 && list->items()[list->selected()].what.start == dog.what.start && list->heads()[1].rows == 9);
            people->click();
            people->click();
            check("and touching the filters ends the exception", list->items().size() == shown);
            animals->click();
            dog.what.start = dog.what.start.addDays(-1);
            dog.what.end = dog.what.end.addDays(-1);
            ev->openEvent(dog);
            check("one of another day is that day alone", ev->days() == QList{first3} && list->selected() >= 0);

            // One thing at a time, the newest first
            ev->setDays({first3, last, before});
            ev->setCameras(w->cameras()); // forgets what was found
            bool order = true;
            waitFor([&] {
                order &= (known(before) == 0 || known(last) == 4) && (known(first3) == 0 || known(before) == 4);
                return ev->loaded();
            }, 30000);
            check("days come one after the other, the newest first", order && known(first3) == 4);
            w->showLive();
            w->showEvents();
            check("they stay while other pages are open", ev->days().size() == 3 && list->items().size() == 27);
            ev->setDays({QDate::currentDate().addDays(3)});
            check("there is no day after today", ev->days() == QList{QDate::currentDate()} && !tool(QStringLiteral("Next day"))->isEnabled());
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"arrange") { // DAYS=2: events by camera, in sections, columns and rows, and cameras dragged into another order
            EventsPage *ev = w->events();
            EventList *list = ev->list();
            const auto rest = [](int ms) { waitFor([] { return false; }, ms); };
            const auto pictures = [&] { return waitFor([&] { return !list->wanted(); }, 40000); };
            const QDate day = when.date();
            const auto at = [&](const char *t, int kinds) { const QDateTime s(day, QTime::fromString(QString::fromLatin1(t), Qt::ISODate)); return Detection{s, s.addSecs(12), kinds}; };
            const QList<Detection> dogs{at("14:26:20", Detection::Animal), at("14:27:10", Detection::Animal), at("14:28:00", Detection::Animal), at("14:29:00", Detection::Animal)};
            ev->shared()->learn(3, day, day.startOfDay(), day.addDays(1).startOfDay().addSecs(120), dogs + QList{at("14:28:20", Detection::Person)});
            w->showEvents();
            ev->setDay(day);
            check("events are found", waitFor([&] { return ev->loaded() && !list->items().isEmpty(); }, 30000));
            auto *button = ev->findChild<QToolButton *>(QStringLiteral("eventsByCamera"));
            const auto way = [&](int n) { button->menu()->actions()[n]->trigger(); rest(200); };
            const auto names = [&] {
                QStringList out;
                for (const auto &h : list->heads())
                    out << h.text;
                return out;
            };
            const auto drag = [&](int head, QPoint by) {
                const QPoint from = list->headRect(head).topLeft() + QPoint(30, 15);
                QTest::mousePress(list->viewport(), Qt::LeftButton, {}, from);
                for (int i = 1; i <= 4; ++i) {
                    const QPoint to = from + by * i / 4;
                    QMouseEvent e(QEvent::MouseMove, to, list->viewport()->mapToGlobal(to), Qt::NoButton, Qt::LeftButton, {});
                    QApplication::sendEvent(list->viewport(), &e);
                }
                return from + by;
            };
            const auto drop = [&](QPoint p) { QTest::mouseRelease(list->viewport(), Qt::LeftButton, {}, p); rest(100); };
            const QStringList usual{w->cameras()[0].name, w->cameras()[1].name, w->cameras()[2].name, w->cameras()[3].name};
            const auto visit = [&] { const auto all = list->items(); return int(std::ranges::find_if(all, [](const auto &i) { return !i.each.isEmpty(); }) - all.begin()); };
            way(1);
            check("columns: one beside the other, in the usual order", button->isChecked() && names() == usual && list->headRect(1).x() > list->headRect(0).right() && list->headRect(3).y() == 0);
            check("all of them fit", list->headRect(3).right() <= list->viewport()->width() && !list->horizontalScrollBar()->maximum());
            pictures();
            shot(QStringLiteral("arrange-columns"));
            const int v = visit(), rows = int(list->items().size());
            check("a visit has its number", v < rows && list->pictureRect(v, 0).x() > list->headRect(3).x());
            QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->arrowRect(v).center());
            check("which opens it below", list->items().size() == rows + 4 && list->pictureRect(v + 1, 0).y() > list->pictureRect(v, 0).bottom());
            pictures();
            shot(QStringLiteral("arrange-columns-open"));
            QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->arrowRect(v).center());
            QPoint p = drag(3, {-list->headRect(3).x() + 5, 0});
            shot(QStringLiteral("arrange-columns-drag"));
            drop(p);
            const QStringList moved{usual[3], usual[0], usual[1], usual[2]};
            check("a dragged camera goes there", names() == moved);
            QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->pictureRect(list->items().size() - 1, 0).center());
            check("a click plays", waitFor([&] { return ev->video()->hasPicture(); }, 12000));
            check("beside the player it stays in view", list->viewport()->rect().contains(list->pictureRect(list->selected(), 0)));
            shot(QStringLiteral("arrange-columns-playing"));
            const int was = list->selected();
            list->setFocus();
            QTest::keyClick(list, Qt::Key_Left);
            check("an arrow key goes to the column beside it", list->selected() != was && list->items()[list->selected()].camera == moved[2]);
            ev->escape();
            way(2);
            check("rows: one below the other, in the same order", names() == moved && list->headRect(1).y() > list->headRect(0).bottom() && list->pictureRect(1, 0).y() == list->pictureRect(0, 0).y() && list->pictureRect(1, 0).x() > list->pictureRect(0, 0).right());
            pictures();
            shot(QStringLiteral("arrange-rows"));
            p = drag(0, {0, 60});
            shot(QStringLiteral("arrange-rows-drag"));
            QTest::keyClick(list, Qt::Key_Escape);
            drop(p);
            check("Esc leaves it where it was", names() == moved);
            p = drag(0, {0, 60});
            drop(p);
            check("or it goes two further down", names() == QStringList({usual[0], usual[1], usual[3], usual[2]}));
            ev->setDays({day, day.addDays(-1)});
            waitFor([&] { return ev->loaded(); }, 20000);
            check("several days share a row", list->heads().size() == 4);
            pictures();
            shot(QStringLiteral("arrange-rows-days"));
            way(0);
            check("sections keep the order, with a heading for each day", list->heads().size() == 8 && names().first() == usual[0] && names()[4] == usual[3]);
            list->select(0, false);
            QTest::keyClick(list, Qt::Key_Down, Qt::ControlModifier);
            check("the keyboard moves a camera, too", names()[0] == usual[1] && names()[2] == usual[0]);
            ev->choose({w->cameras()[0].channel, w->cameras()[3].channel});
            check("only the chosen cameras", names() == QStringList({usual[0], usual[0], usual[3], usual[3]}));
            p = drag(2, {0, -40});
            drop(p);
            check("dragged among those", names().first() == usual[3]);
            ev->setCamera(-1);
            check("the others keep their places", names()[0] == usual[1] && names()[2] == usual[3] && names()[4] == usual[0] && names()[6] == usual[2]);
            button->menu()->actions().last()->trigger();
            check("and back to the usual order", names()[0] == usual[0] && names()[6] == usual[3] && !button->menu()->actions().last()->isEnabled());
            way(1);
            w->setTheme(QStringLiteral("light"));
            rest(500);
            pictures();
            shot(QStringLiteral("arrange-columns-light"));
            button->click();
            check("a click on the button turns it off", !button->isChecked() && list->heads().size() == 2);
            button->click();
            check("and on again as it was", list->shape() == EventList::Shape::Columns && list->heads().size() == 4);
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"groups") {
            EventsPage *ev = w->events();
            auto *button = live->findChild<QToolButton *>(QStringLiteral("liveGroup"));
            auto *cameras = ev->findChild<QMenu *>(QStringLiteral("eventCameras"));
            auto *chosen = ev->findChild<QToolButton *>(QStringLiteral("eventCamerasButton"));
            const auto entry = [](QMenu *m, const QString &text) -> QAction * {
                for (QAction *x : m->actions())
                    if (x->text() == text)
                        return x;
                return nullptr;
            };
            const auto dialog = [&](const QString &name) {
                QDialog *d = nullptr;
                waitFor([&] {
                    for (auto *x : w->findChildren<QDialog *>(name))
                        if (x->isVisible())
                            d = x;
                    return d != nullptr;
                }, 2000);
                return d;
            };
            const auto press = [](QDialog *d, QDialogButtonBox::StandardButton b) { d->findChild<QDialogButtonBox *>()->button(b)->click(); };
            const QString everyone = QStringLiteral("All cameras"), save = QStringLiteral("Save as group…"), change = QStringLiteral("Edit groups…"), front = QStringLiteral("Front of house");
            check("without groups the live view has nothing new", button->isHidden() && live->group() == 0);
            w->showEvents();
            ev->setDay(when.date());
            waitFor([&] { return ev->loaded(); }, 15000);
            check("and the events only a way to make one", entry(cameras, save) && !entry(cameras, save)->isEnabled() && !entry(cameras, change));
            w->cameraList()->toggle(0);
            w->cameraList()->toggle(1);
            check("some cameras can be saved", entry(cameras, save)->isEnabled());
            entry(cameras, save)->trigger();
            if (QDialog *d = dialog(QStringLiteral("groupDialog"))) {
                auto *ok = d->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save);
                check("a group needs a name", !ok->isEnabled());
                d->findChild<QLineEdit *>()->setText(front);
                d->grab().save(dir + QStringLiteral("/groups-save.png"));
                press(d, QDialogButtonBox::Save);
            }
            check("the group is there and shown", waitFor([&] { return chosen->text().startsWith(front); }, 1000) && entry(cameras, front) && entry(cameras, front)->isChecked());
            cameras->grab().save(dir + QStringLiteral("/groups-menu.png"));
            entry(cameras, everyone)->trigger();
            check("all come back", ev->chosen().isEmpty() && !entry(cameras, front)->isChecked());
            entry(cameras, front)->trigger();
            check("one click shows only the group", ev->chosen() == QSet<int>{0, 1} && std::all_of(ev->list()->items().begin(), ev->list()->items().end(), [](const auto &i) { return i.channel < 2; }));
            waitFor([] { return false; }, 400);
            shot(QStringLiteral("groups-events"));
            // The same group with other cameras.
            w->cameraList()->toggle(2);
            entry(cameras, save)->trigger();
            if (QDialog *d = dialog(QStringLiteral("groupDialog"))) {
                check("its name is suggested", d->findChild<QLineEdit *>()->text() == front);
                press(d, QDialogButtonBox::Save);
            }
            check("and it has three cameras now", waitFor([&] { return chosen->text().startsWith(front); }, 1000) && ev->chosen() == QSet<int>{0, 1, 2});

            {   // The Recordings page has them, too, in step with the sidebar.
                auto *list = pb->findChild<QMenu *>(QStringLiteral("recordingCameras"));
                auto *which = pb->findChild<QToolButton *>(QStringLiteral("recordingCamerasButton"));
                const auto on = [&] { // in the sidebar
                    int n = 0;
                    for (auto *b : w->cameraList()->findChildren<QPushButton *>())
                        n += b->isChecked();
                    return n;
                };
                const auto name = [&](int i) { return w->cameras()[i].name; };
                w->showPlayback(3);
                pb->setBoxes(false);
                pb->goTo(when);
                waitFor([&] { return pb->playing() == 1 && pb->now(3).isValid(); }, 10000);
                check("recordings start with one camera", which->text().startsWith(name(3)) && entry(list, name(3))->isChecked() && !entry(list, front)->isChecked());
                entry(list, name(3))->trigger();
                check("the last one stays", pb->channels() == QList<int>{3} && entry(list, name(3))->isChecked() && pb->now(3).isValid());
                const auto together = [&](int n) { return waitFor([&] { return pb->playing() == n && qAbs(when.secsTo(pb->now())) < 45; }, 15000); };
                entry(list, front)->trigger();
                check("a group plays at the same moment", pb->channels() == QList<int>{0, 1, 2} && together(3));
                check("the button and the sidebar say so", which->text().startsWith(front) && entry(list, front)->isChecked() && on() == 3);
                waitFor([] { return false; }, 1000);
                shot(QStringLiteral("groups-recordings"));
                entry(list, front)->trigger();
                check("picked again it just plays on", pb->playing() == 3 && pb->now(0).isValid() && entry(list, front)->isChecked());
                pb->enlarge(1);
                entry(list, front)->trigger();
                check("and comes back from a large camera", pb->enlarged() == -1 && together(3));
                w->cameraList()->toggle(3);
                check("the sidebar's button adds one", pb->channels().size() == 4 && which->text().startsWith(everyone) && entry(list, everyone)->isChecked() && entry(list, name(0))->isChecked() && !entry(list, save)->isEnabled());
                entry(list, name(0))->trigger();
                check("the menu takes one out", pb->channels() == QList<int>{1, 2, 3} && which->text().startsWith(u'3') && on() == 3);
                QTest::keyClick(pb, Qt::Key_Space);
                entry(list, name(1))->trigger();
                check("a paused page stays paused", waitFor([&] { return pb->playing() == 2; }, 15000) && pb->video()->isPaused() && on() == 2);
                QTest::keyClick(pb, Qt::Key_Space);
                entry(list, save)->trigger();
                if (QDialog *d = dialog(QStringLiteral("groupDialog"))) {
                    check("the name of the last group is suggested", d->findChild<QLineEdit *>()->text() == front);
                    d->findChild<QLineEdit *>()->setText(QStringLiteral("Back"));
                    press(d, QDialogButtonBox::Save);
                }
                check("the cameras on screen become a group everywhere", waitFor([&] { return which->text().startsWith(QStringLiteral("Back")); }, 1000) && entry(cameras, QStringLiteral("Back")) && entry(button->menu(), QStringLiteral("Back")));
                pb->goTo(when); // there isn't much left of the recording
                entry(list, everyone)->trigger();
                check("all cameras at once", pb->channels().size() == 4 && on() == 4 && together(4));
                // A recorder that has no place left for one of them.
                order(QStringLiteral("full 3"));
                pb->setCameras(w->cameras()); // it doesn't know yet what was recorded
                pb->showCameras({0});
                pb->goTo(when);
                entry(list, front)->trigger();
                const auto full = [&] { const auto all = pb->channels(); return std::count_if(all.begin(), all.end(), [&](int ch) { return pb->video(ch)->message().startsWith(QStringLiteral("Too many")); }); };
                check("what doesn't fit says so", waitFor([&] { return pb->playing() == 2 && full() == 1; }, 20000));
                std::printf("      message: %s\n", qPrintable(w->toastText()));
                check("on its picture only", !w->toastText().contains(QStringLiteral("refused")));
                waitFor([] { return false; }, 500);
                shot(QStringLiteral("groups-recordings-full"));
                for (int ch : pb->channels())
                    if (pb->video(ch)->message().startsWith(QStringLiteral("Too many"))) {
                        w->cameraList()->toggle(ch);
                        break;
                    }
                check("with fewer all play", waitFor([&] { return pb->playing() == 2 && full() == 0 && pb->channels().size() == 2; }, 15000));
                order(QStringLiteral("full"));
                // A group with a camera of a recorder that is away keeps it.
                const auto known = pb->findChild<CameraPick *>(QStringLiteral("recordingCamerasButton"));
                const QList<CameraGroup> some{{1, front, {0, 1, 2}}, {2, QStringLiteral("Both"), {0, devices::base(5)}}, {3, QStringLiteral("Cabin"), {devices::base(5)}}};
                pb->setGroups(some);
                entry(list, QStringLiteral("Both"))->trigger();
                check("of a group what is there", pb->channels() == QList<int>{0} && which->text().startsWith(QStringLiteral("Both")) && !entry(list, QStringLiteral("Cabin"))->isEnabled());
                w->cameraList()->toggle(1);
                QSet<int> kept;
                const auto listen = QObject::connect(known, &CameraPick::groupWanted, w, [&](const QSet<int> &c) { kept = c; });
                entry(list, save)->trigger();
                QObject::disconnect(listen);
                if (QDialog *d = dialog(QStringLiteral("groupDialog")))
                    press(d, QDialogButtonBox::Cancel);
                check("and the rest isn't lost", kept == QSet<int>{0, 1, devices::base(5)});
                emit w->cameraList()->clicked(2);
                check("a click on a name begins anew", pb->channels() == QList<int>{2} && which->text().startsWith(name(2)));
                w->showLive();
                w->showPlayback(-1);
                check("and is still there on coming back", pb->channels() == QList<int>{2} && which->text().startsWith(name(2)));
                // Taking the second group away leaves the page as it is.
                pb->setGroups({some[0]});
                entry(list, front)->trigger();
                for (const auto &[t, mode] : {std::pair("dark", theme::Mode::Dark), {"light", theme::Mode::Light}}) {
                    theme::setMode(mode);
                    pb->goTo(when);
                    together(3);
                    for (const QSize size : {QSize(1010, 700), QSize(1440, 880)}) {
                        w->resize(size);
                        waitFor([] { return false; }, 900);
                        shot(QStringLiteral("groups-recordings-%1-%2").arg(QLatin1StringView(t)).arg(size.width()));
                        QTimer::singleShot(0, which, [which] { openMenu(which); });
                        waitFor([&] { return list->isVisible(); }, 1000);
                        list->grab().save(dir + QStringLiteral("/groups-recordings-menu-%1.png").arg(QLatin1StringView(t)));
                        list->close();
                    }
                }
                theme::setMode(theme::Mode::Dark);
                // The rest of this test knows one group only.
                entry(list, change)->trigger();
                if (QDialog *d = dialog(QStringLiteral("groupsDialog"))) {
                    d->grab().save(dir + QStringLiteral("/groups-edit-two.png"));
                    QToolButton *last = nullptr;
                    for (auto *b : d->findChildren<QToolButton *>())
                        if (b->property("group").isValid())
                            last = b;
                    last->click();
                    press(d, QDialogButtonBox::Save);
                }
                check("groups are edited from here, too", !entry(list, QStringLiteral("Back")) && !entry(cameras, QStringLiteral("Back")) && which->text().startsWith(front));
            }

            w->showLive();
            waitFor([&] { return live->playing() == online; }, 12000);
            check("the live view offers it", !button->isHidden() && button->text().startsWith(everyone) && live->shown() == online);
            entry(button->menu(), front)->trigger();
            check("and shows only its cameras", waitFor([&] { return live->playing() == 3 && live->shown() == 3; }, 8000) && !live->showsNow(3) && button->text().startsWith(front));
            waitFor([] { return false; }, 400);
            shot(QStringLiteral("groups-live"));
            live->setLayoutKey(QStringLiteral("pages-2"));
            check("in pages, too", live->pageCount() == 2);
            live->setLayoutKey(QStringLiteral("one-large"));
            live->setFollow(true);
            live->see({3, Detection::Visitor});
            waitFor([] { return false; }, 700);
            check("nobody follows a camera outside of it", live->followed() == -1 && !live->showsNow(3));
            live->see({2, Detection::Person});
            check("but one of its own", waitFor([&] { return live->largest() == 2; }, 3000));
            live->setFollow(false);
            live->maximise(3);
            check("any camera still opens alone", waitFor([&] { return live->playing() == 1; }, 8000));
            live->maximise(-1);
            check("and goes back to the group", live->group() > 0 && waitFor([&] { return live->playing() == 3; }, 8000));
            // A layout of one's own says itself which cameras it has.
            live->setLayoutKey(QStringLiteral("fitted"));
            live->edit();
            live->editor()->setTiles({{0, QRectF(0, 0, 0.5, 1)}, {3, QRectF(0.5, 0, 0.5, 1)}});
            check("an own layout keeps its cameras", live->saveEdit(QStringLiteral("Mine")) && button->isHidden() && live->group() == 0 && waitFor([&] { return live->playing() == 2 && live->showsNow(3); }, 8000));
            live->setLayoutKey(QStringLiteral("fitted"));
            check("a ready-made one has the group again", !button->isHidden() && waitFor([&] { return live->playing() == 3 && !live->showsNow(3); }, 8000));
            // A group whose recorder is away.
            const int id = live->group();
            const CameraGroup far{id + 1, QStringLiteral("Cabin"), {devices::base(5)}}, near{id, front, {0, 1, 2}};
            live->setGroups({near, far});
            check("a group nobody of is there can't be picked", !entry(button->menu(), far.name)->isEnabled());
            live->setGroup(far.id);
            check("and hides nobody", live->group() == 0 && waitFor([&] { return live->playing() == online; }, 8000));
            live->setGroups({near});
            live->setGroup(id);

            entry(button->menu(), change)->trigger();
            if (QDialog *d = dialog(QStringLiteral("groupsDialog"))) {
                d->findChild<QLineEdit *>()->setText(QStringLiteral("Street & yard"));
                waitFor([] { return false; }, 200);
                d->grab().save(dir + QStringLiteral("/groups-edit.png"));
                press(d, QDialogButtonBox::Save);
            }
            check("a new name changes nothing else", live->group() == id && button->text().startsWith(QStringLiteral("Street && yard")) && live->shown() == 3 && chosen->text().startsWith(QStringLiteral("Street && yard")));
            entry(button->menu(), change)->trigger();
            if (QDialog *d = dialog(QStringLiteral("groupsDialog"))) {
                for (auto *b : d->findChildren<QToolButton *>())
                    if (b->property("group").isValid())
                        b->click();
                press(d, QDialogButtonBox::Save);
            }
            check("without the group all are back", button->isHidden() && live->group() == 0 && waitFor([&] { return live->playing() == online; }, 8000) && !entry(cameras, change));
        }
        if (part == u"smooth") { // the window never stands still, whatever is changed
            QList<int> there;
            for (const Camera &c : w->cameras())
                if (c.online)
                    there << c.channel;
            check("all play", waitFor([&] { return live->playing() == there.size(); }, 20000));
            std::printf("      %d cameras\n", int(there.size()));
            QElapsedTimer last;
            qint64 worst = 0;
            QTimer beat;
            QObject::connect(&beat, &QTimer::timeout, [&] { worst = std::max(worst, last.restart()); });
            const auto during = [&](const char *what, const std::function<void()> &change) {
                waitFor([] { return false; }, 600);
                worst = 0;
                last.start();
                beat.start(5);
                change();
                waitFor([] { return false; }, 1200);
                worst = std::max(worst, last.elapsed());
                beat.stop();
                std::printf("      %s: it stood still for %lld ms at most\n", what, worst);
                return worst;
            };
            qint64 most = 0;
            for (const char *key : {"grid", "one-large", "two-large", "fitted", "pages-2", "fitted"})
                most = std::max(most, during(key, [&] { live->setLayoutKey(QString::fromLatin1(key)); }));
            most = std::max(most, during("a smaller window", [&] { w->resize(w->width() - 200, w->height() - 120); }));
            most = std::max(most, during("ten sizes in a row", [&] {
                for (int i = 0; i < 10; ++i) {
                    w->resize(w->width() + (i % 2 ? 40 : -40), w->height());
                    QCoreApplication::processEvents();
                }
            }));
            most = std::max(most, during("one camera", [&] { live->maximise(second); }));
            most = std::max(most, during("all again", [&] { live->maximise(-1); }));
            most = std::max(most, during("full screen", [&] { w->setWindowState(Qt::WindowFullScreen); }));
            most = std::max(most, during("a grid in full screen", [&] { live->setLayoutKey(QStringLiteral("grid")); }));
            most = std::max(most, during("and back", [&] { w->setWindowState(Qt::WindowNoState); }));
            live->edit();
            LayoutEditor *ed = live->editor();
            ed->setTiles(layouts::arrange(layouts::Preset::Grid, there, {}, QSizeF(ed->size())));
            waitFor([] { return false; }, 300);
            const auto drag = [&](const QPoint &from, const QPoint &by) { // as quickly as a mouse tells it
                QTest::mousePress(ed, Qt::LeftButton, {}, from);
                for (int i = 1; i <= 60; ++i) {
                    QMouseEvent e(QEvent::MouseMove, from + by * i / 60, ed->mapToGlobal(from + by * i / 60), Qt::NoButton, Qt::LeftButton, {});
                    QCoreApplication::sendEvent(ed, &e);
                    if (i % 2 == 0)
                        QCoreApplication::processEvents();
                }
                QTest::mouseRelease(ed, Qt::LeftButton, {}, from + by);
            };
            const QPoint middle(ed->width() / 2, ed->height() / 2);
            live->maximise(-1);
            waitFor([] { return false; }, 300);
            const auto was = ed->tiles();
            most = std::max(most, during("sixty steps of a drag in the editor", [&] { drag(middle / 2, middle / 4); }));
            check("the drag did something", ed->tiles().size() == was.size() && !std::equal(was.begin(), was.end(), ed->tiles().begin(), [](const auto &a, const auto &b) { return a.rect == b.rect; }));
            most = std::max(most, during("sixty steps of another size", [&] { drag(middle - QPoint(3, 3), -middle / 3); }));
            QTest::keyClick(ed, Qt::Key_Escape);
            check("nothing makes the window stand still", most < 1000); // on a fast computer 100 to 300
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"unseen") { // out of sight nothing is loaded, but for what someone listens to
            const auto rest = [](int ms) { waitFor([] { return false; }, ms); };
            const int usually = std::exchange(LiveView::unseenMs, 1500);
            const auto back = qScopeGuard([usually] { LiveView::unseenMs = usually; });
            const auto show = [&] {
                w->hide();
                w->show();
                return waitFor([&] { return w->windowHandle()->isExposed(); }, 3000);
            };
            check("all play", waitFor([&] { return live->playing() == 4; }, 15000));
            w->showMinimized();
            rest(800);
            check("a short look at something else changes nothing", live->playing() == 4 && !live->unseen());
            check("minimized for longer they pause", waitFor([&] { return live->unseen() && live->playing() == 0; }, 4000));
            rest(1500);
            check("and stay so", live->playing() == 0 && live->view(first)->message() == LiveView::tr("Paused while out of sight"));
            w->setWindowState(Qt::WindowNoState);
            check("and come back by themselves", show() && waitFor([&] { return !live->unseen() && live->playing() == 4; }, 15000) && live->view(first)->message().isEmpty());
            live->answer(second); // with its sound
            live->maximise(-1);
            check("one with its sound on", waitFor([&] { return live->playing() == 4 && live->view(second)->audible(); }, 15000));
            w->showMinimized();
            check("goes on alone", waitFor([&] { return live->unseen() && live->playing() == 1; }, 5000) && live->view(second)->hasPicture());
            const double at = live->view(second)->position();
            rest(4000);
            check("and can still be heard", live->view(second)->audible() && live->view(second)->position() > at + 3 && live->playing() == 1);
            live->setSound(-1);
            check("until nobody listens any more", waitFor([&] { return live->playing() == 0; }, 3000));
            w->setWindowState(Qt::WindowNoState);
            check("all are back again", show() && waitFor([&] { return live->playing() == 4; }, 15000));
            w->showPlayback(second);
            pb->goTo(when);
            check("a recording with sound", waitFor([&] { return pb->playing() == 1 && pb->audible(); }, 15000));
            w->showMinimized();
            rest(1500);
            const double then = pb->video()->position();
            rest(4000);
            check("goes on as well", pb->audible() && qAbs(pb->video()->position() - then - 4) < 0.7);
            w->setWindowState(Qt::WindowNoState);
            show();
            w->showLive();
            live->setSound(-1);
            QPointer<CameraWindow> beside = w->openWindow(first);
            check("a camera window", waitFor([&] { return beside->live()->playing() == 1; }, 15000));
            beside->showMinimized();
            rest(800);
            check("goes on for a moment, too", beside->live()->playing() == 1);
            check("then it pauses", waitFor([&] { return beside->live()->playing() == 0; }, 4000));
            beside->close();
            check("the player leaves nothing behind in the graphics driver", [] {
                using Fence = GLsync(QOPENGLF_APIENTRYP)(GLenum, GLbitfield);
                return !reinterpret_cast<Fence>(MpvWidget::glFunction("glFenceSync"))(0x9117, 0);
            }());
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"awake") { // the screen stays on in full screen; tools/pretend-recorder/desktop.py is the desktop
#ifdef Q_OS_WIN // it does what it is told, and can't be asked
            auto *awake = w->findChild<KeepAwake *>();
            const auto full = [&](bool on) { w->setWindowState(w->windowState().setFlag(Qt::WindowFullScreen, on)); };
            waitFor([] { return false; }, 1500);
            check("in a window the screen may go off", !awake->on());
            full(true);
            check("in full screen it stays on", waitFor([&] { return awake->on(); }, 5000));
            w->showSettings();
            check("not for the settings", waitFor([&] { return !awake->on(); }, 5000));
            w->showLive();
            check("but for live video again", waitFor([&] { return awake->on(); }, 5000));
            full(false);
            check("and no longer in a window", waitFor([&] { return !awake->on(); }, 5000));
#else
            QDBusInterface desk(QStringLiteral("io.github.homelabineer.Test"), QStringLiteral("/Test"), QStringLiteral("io.github.homelabineer.Test"));
            const auto services = [&](const char *who) { desk.call(QStringLiteral("Screen"), QString::fromLatin1(who)); };
            const auto kept = [&] { return QDBusReply<QString>(desk.call(QStringLiteral("Kept"))).value().section(QStringLiteral(" ("), 0, 0); };
            const auto asked = [&] { return QDBusReply<QString>(desk.call(QStringLiteral("Kept"))).value().section(QStringLiteral(" ("), 1).chopped(1).toInt(); };
            const auto rest = [](int ms) { waitFor([] { return false; }, ms); };
            const QString portal = QStringLiteral("portal: 8, Showing cameras in full screen"), saver = QStringLiteral("screensaver: ReoStation, Showing cameras in full screen");
            const auto becomes = [&](const QString &what, int ms = 3000) {
                const bool ok = waitFor([&] { return kept() == what; }, ms);
                if (!ok)
                    std::printf("      kept on by: “%s”\n", qPrintable(kept()));
                return ok;
            };
            const auto full = [&](QWidget *of, bool on) {
                of->setWindowState(of->windowState().setFlag(Qt::WindowFullScreen, on));
                return waitFor([&] { return of->isFullScreen() == on; }, 3000);
            };
            if (!desk.isValid()) {
                check("this is the hidden desktop", false);
                QApplication::exit(1);
                return;
            }
            services("portal screensaver");
            rest(1500);
            check("in a window the screen may go off", kept().isEmpty() && asked() == 0);
            check("in full screen it stays on", full(w, true) && becomes(portal));
            rest(3000);
            check("asked for once", asked() == 1 && kept() == portal);
            live->maximise(first);
            rest(1500);
            check("one camera is the same", asked() == 1 && kept() == portal);
            live->maximise(-1);
            w->showSettings();
            check("not for the settings", becomes({}));
            w->showPlayback(first);
            pb->goTo(when);
            check("but for a recording that plays", waitFor([&] { return pb->playing() == 1; }, 15000) && becomes(portal));
            QTest::keyClick(pb, Qt::Key_Space);
            check("not one that is paused", becomes({}));
            QTest::keyClick(pb, Qt::Key_Space);
            check("until it goes on", becomes(portal));
            w->showLive();
            rest(1500);
            check("and live again", becomes(portal));
            w->hide();
            check("a hidden window lets it go off", becomes({}, 1000));
            w->show();
            check("and back again it doesn't", waitFor([&] { return w->isFullScreen(); }, 3000) && becomes(portal));
            w->showMinimized();
            check("nor does a minimized one", becomes({}, 5000));
            w->setWindowState(Qt::WindowFullScreen);
            w->activateWindow();
            if (!waitFor([&] { return w->windowHandle()->isExposed(); }, 3000)) { // here no program may bring itself back
                w->hide();
                w->show();
            }
            check("back once more", becomes(portal, 5000));
            check("leaving full screen ends it", full(w, false) && becomes({}, 1000));
            // A camera in a window of its own
            QPointer<CameraWindow> own = w->openWindow(second);
            waitFor([&] { return own->live()->playing() == 1; }, 15000);
            check("a camera window isn't enough", !waitFor([&] { return !kept().isEmpty(); }, 1500));
            check("but in full screen", full(own, true) && becomes(portal));
            full(w, true);
            const int before = asked();
            rest(1500);
            check("two are kept on once", kept() == portal && asked() == before);
            own->close();
            rest(1500);
            check("and until the last one ends", kept() == portal && asked() == before);
            full(w, false);
            check("which it does", becomes({}, 1000));
            // Other desktops
            services("screensaver");
            check("without a portal the screen saver is asked", full(w, true) && becomes(saver));
            full(w, false);
            check("and told", becomes({}, 1000));
            services("refusing-portal screensaver");
            full(w, true);
            check("also when the portal can't", becomes(saver));
            services("portal");
            check("a service that comes back is asked again", becomes(portal, 6000));
            full(w, false);
            becomes({});
            services("");
            full(w, true);
            rest(1500);
            check("without any it goes on, and says so in the log", live->playing() == 4 && kept().isEmpty() && logbook::last(20).join(u' ').contains(QStringLiteral("screen: org.freedesktop.ScreenSaver doesn't keep it on")) && !w->toastShown());
            services("screensaver");
            check("one that starts late is found", becomes(saver, 6000));
            services("refusing-portal");
            rest(4000);
            check("and a no is a no", kept().isEmpty());
            full(w, false);
            // On the way out
            services("portal");
            {
                QWidget one;
                MpvWidget film(MpvWidget::Mode::File, &one);
                KeepAwake awake;
                awake.watch(&one);
                one.showFullScreen();
                rest(1500);
                check("a window without a playing video isn't kept on", kept().isEmpty() && !awake.wanted());
            }
            full(w, true);
            QPointer<KeepAwake> awake = w->findChild<KeepAwake *>();
            check("on for the last time", becomes(portal) && waitFor([&] { return awake->on(); }, 1000));
            delete awake; // as when it quits; nothing is asked of the main window after this
            check("quitting lets it go off", becomes({}, 1000));
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
#endif
        }
        if (part == u"extras") { // BATTERY=2 tools/pretend-recorder/try.sh
            check("this is the pretend recorder", !NvrHttp::readOnly);
            if (NvrHttp::readOnly) {
                QApplication::exit(1);
                return;
            }
            const auto rest = [](int ms) { waitFor([] { return false; }, ms); };
            const auto wheel = [](MpvWidget *v, QPointF at) {
                for (int i = 0; i < 4; ++i) {
                    QWheelEvent e(at, v->mapToGlobal(at), {}, {0, 120}, Qt::NoButton, {}, Qt::NoScrollPhase, false);
                    QCoreApplication::sendEvent(v, &e);
                }
            };
            // Battery cameras
            const int weak = 1;
            check("a battery camera waits for a click", live->asleep(weak) && live->shown() == 3 && live->view(weak)->message().contains(QStringLiteral("Battery")));
            shot(QStringLiteral("extras-battery"));
            {   // nor do the alerts beside it wake it
                RecentAlerts *ra = w->recent();
                const QDateTime t = QDateTime::fromString(QStringLiteral("2026-12-24T14:26:00"), Qt::ISODate);
                RecentAlerts::clock = [t] { return t; };
                const auto known = [&] { return w->events()->store().found(weak, t.date()) != nullptr; };
                w->setRecent(true);
                check("recent alerts leave it alone", waitFor([&] { return ra->items().size() == 3 && ra->hasPicture(0) && ra->hasPicture(2); }, 20000) && !known());
                rest(3000);
                check("later, too", !known() && live->asleep(weak));
                w->door()->take("<body><AlarmEventList><AlarmEvent><channelId>1</channelId><status>none</status><AItype>people</AItype></AlarmEvent></AlarmEventList></body>");
                check("until it notices something itself", waitFor([&] { return ra->items().size() == 4; }, 9000) && live->asleep(weak));
                w->setRecent(false);
                RecentAlerts::clock = {};
            }
            LiveView::batteryMs = 4000;
            QTest::mouseClick(live->view(weak), Qt::LeftButton);
            check("then it plays", waitFor([&] { return live->view(weak)->hasPicture(); }, 4000));
            check("and goes back to sleep", waitFor([&] { return live->asleep(weak) && live->shown() == 3; }, 6000) && live->view(weak)->message().contains(QStringLiteral("Paused")));
            LiveView::batteryMs = 180000;
            live->maximise(weak);
            check("opened alone it plays at once", waitFor([&] { return live->view(weak)->hasPicture(); }, 10000));
            live->maximise(-1);
            // A camera that opens zoomed in
            const int cam = 3;
            live->maximise(cam);
            waitFor([&] { return live->view(cam)->hasPicture(); }, 10000);
            auto *keep = live->findChild<QToolButton *>(QStringLiteral("keepView"));
            check("nothing to keep before zooming", keep->isVisible() && !keep->isEnabled());
            wheel(live->view(cam), {live->view(cam)->width() * 0.7, live->view(cam)->height() * 0.6});
            const QRectF part = live->view(cam)->partAround();
            const auto near = [&](const QRectF &a) { return qAbs(a.x() - part.x()) < 0.02 && qAbs(a.y() - part.y()) < 0.02 && qAbs(a.width() - part.width()) < 0.02; };
            check("zoomed in there is", keep->isEnabled() && part.width() < 0.6);
            keep->click();
            live->maximise(-1);
            check("the others are never zoomed", live->view(cam)->zoom() == 1);
            live->maximise(cam);
            rest(1500);
            std::printf("      kept %.2f %.2f %.2f, opened %.2f %.2f %.2f, checked %d\n", part.x(), part.y(), part.width(), live->view(cam)->partAround().x(), live->view(cam)->partAround().y(), live->view(cam)->partAround().width(), keep->isChecked());
            check("it opens like that", near(live->view(cam)->partAround()) && keep->isChecked());
            live->setClear(!live->clear());
            waitFor([&] { return live->view(cam)->hasPicture(); }, 10000);
            w->resize(w->width() - 200, w->height() - 90);
            rest(800);
            check("in either quality and any size", near(live->view(cam)->partAround()));
            shot(QStringLiteral("extras-zoom"));
            w->resize(w->width() + 200, w->height() + 90);
            check("Esc goes straight back", live->escape() && live->maximised() < 0);
            live->maximise(cam);
            rest(300);
            keep->click();
            live->maximise(-1);
            live->maximise(cam);
            rest(300);
            check("and in full again", live->view(cam)->zoom() == 1);
            pinch(live->view(cam), {200, 150}, QList<double>(8, 0.1));
            check("a pinched zoom can be kept, too", keep->isEnabled() && !keep->isChecked() && live->view(cam)->zoom() > 2);
            check("and Esc undoes it first", live->escape() && live->view(cam)->zoom() == 1 && live->maximised() == cam);
            // Back to all cameras
            LiveView::minuteMs = 1200;
            live->setReturn(1);
            live->setSound(cam);
            rest(3000);
            check("nobody is sent back while listening", live->maximised() == cam);
            live->setSound(-1);
            check("but after a while without", waitFor([&] { return live->maximised() < 0; }, 4000));
            live->setReturn(0);
            live->maximise(cam);
            rest(2000);
            check("and never when it is off", live->maximised() == cam);
            live->maximise(-1);
            // Volumes
            const auto slider = [&](MpvWidget *v) { return v->findChild<QSlider *>(QStringLiteral("volume")); };
            live->setSound(first);
            waitFor([&] { return live->view(first)->audible(); }, 8000);
            check("no volume of its own at first", !slider(live->view(first))->isVisible() && live->view(first)->volume() == 100);
            w->findChild<QCheckBox *>(QStringLiteral("ownVolume"))->click();
            check("with the switch there is a slider", waitFor([&] { return slider(live->view(first))->isVisible(); }, 1000));
            slider(live->view(first))->setValue(35);
            check("it is quieter", waitFor([&] { return live->view(first)->volume() == 35; }, 2000) && live->view(2)->volume() == 100);
            shot(QStringLiteral("extras-volume"));
            w->findChild<QCheckBox *>(QStringLiteral("ownVolume"))->click();
            check("without the switch only the system counts", waitFor([&] { return live->view(first)->volume() == 100; }, 2000) && !slider(live->view(first))->isVisible());
            live->setSound(-1);
            // A window of its own
            live->maximise(cam);
            live->findChild<QToolButton *>(QStringLiteral("ownWindow"))->click();
            QPointer<CameraWindow> own = w->openWindow(cam); // the same one again
            check("a camera in its own window", own && waitFor([&] { return own->live()->playing() == 1 && live->playing() == 1; }, 15000));
            own->live()->setResting(false);
            rest(500);
            own->grab().save(dir + QStringLiteral("/extras-window.png"));
            check("has nothing of the layouts", !own->live()->findChild<QToolButton *>(QStringLiteral("follow"))->isVisible() && !own->live()->findChild<QToolButton *>(QStringLiteral("ownWindow"))->isVisible());
            pinch(own->live()->view(cam), {200, 150}, QList<double>(8, 0.1));
            check("a pinch zooms only the window it is in", own->live()->view(cam)->zoom() > 2 && live->view(cam)->zoom() == 1);
            own->live()->escape();
            pinch(live->view(cam), {200, 150}, QList<double>(8, 0.1));
            check("either way", own->live()->view(cam)->zoom() == 1 && live->view(cam)->zoom() > 2);
            live->escape();
            check("Esc doesn't empty it", !own->live()->escape() && own->live()->maximised() == cam);
            live->maximise(-1);
            w->showEvents();
            rest(1500);
            check("it plays on while the main window does something else", own->live()->playing() == 1 && live->playing() == 0);
            w->showLive();
            own->close();
            check("and closes for good", waitFor([&] { return !own || (!own->isVisible() && !own->live()->playing()); }, 3000));
            // The last hours
            live->maximise(cam);
            live->findChild<QToolButton *>(QStringLiteral("stripButton"))->click();
            check("the timeline below the picture", waitFor([&] { return live->timeline()->isVisible(); }, 2000));
            rest(1500);
            shot(QStringLiteral("extras-strip"));
            // Just after midnight the day has hardly begun, so not simply in the middle.
            const int past = QTime(0, 0).secsTo(QTime::currentTime());
            QTest::mouseClick(live->timeline(), Qt::LeftButton, {}, QPoint(past < 14400 ? live->timeline()->width() * past / 28800 : live->timeline()->width() / 2, 40));
            const qint64 ago = pb->now().secsTo(QDateTime::currentDateTime());
            check("a click opens the recording", pb->isVisible() && ago > qMin(3600, past / 3) && ago < 4 * 3600);
            w->showLive();
            live->findChild<QToolButton *>(QStringLiteral("stripButton"))->click();
            check("and it goes away", !live->timeline()->isVisible());
            // A message at the door
            live->maximise(first);
            auto *say = live->findChild<QToolButton *>(QStringLiteral("say"));
            check("the doorbell has messages", waitFor([&] { return say->isVisible() && say->menu()->actions().size() == 2; }, 8000));
            rest(300);
            shot(QStringLiteral("extras-say"));
            const int before = order(QStringLiteral("count"))["said"].toInt();
            say->menu()->actions().first()->trigger();
            check("one plays", waitFor([&] { return w->toastText().contains(QStringLiteral("Leave it at the door")); }, 5000) && order(QStringLiteral("count"))["said"].toInt() == before + 1);
            live->maximise(cam);
            rest(500);
            check("other cameras have none", !say->isVisible());
            // Hold to talk is only there where the camera can
            auto *talk = live->findChild<QToolButton *>(QStringLiteral("talk"));
            auto *lamp = live->findChild<QToolButton *>(QStringLiteral("light"));
            auto *bar = live->findChild<QWidget *>(QStringLiteral("talkBar"));
            const auto microphone = std::exchange(Talker::microphone, [](int rate, int bytes) -> Talker::Read {
                return [ms = bytes * 500 / rate](QByteArray &to) {
                    QThread::msleep(ulong(ms));
                    to.fill('\7');
                };
            });
            Talker::dry = false; // the pretend recorder has nobody to disturb
            const auto quiet = [&](LiveView *l) { return l->talker()->state() == Talker::State::Quiet; };
            const auto hold = [&](LiveView *l, bool down) { // V, as someone would
                l->window()->activateWindow();
                waitFor([&] { return l->isActiveWindow(); }, 3000);
                down ? QTest::keyPress(l, Qt::Key_V) : QTest::keyRelease(l, Qt::Key_V);
            };
            check("a camera that can talk has the button", talk->isVisible() && live->deterrents().value(cam).talks == std::optional(true));
            hold(live, true);
            check("and V works", waitFor([&] { return live->talker()->state() == Talker::State::Talking; }, 8000));
            hold(live, false);
            check("until it's let go", waitFor([&] { return quiet(live); }, 3000));
            live->maximise(-1);
            order(QStringLiteral("notalk %1").arg(cam + 1));
            order(QStringLiteral("notalk %1").arg(first + 1));
            live->maximise(cam);
            check("one without two-way audio has none", waitFor([&] { return !talk->isVisible() && lamp->isVisible() && bar->isVisible(); }, 8000));
            rest(300);
            shot(QStringLiteral("extras-no-talk"));
            hold(live, true);
            check("and V does nothing", quiet(live));
            hold(live, false);
            live->maximise(first);
            check("with nothing else either, the bar is gone", waitFor([&] { return live->deterrents().value(first).talks == std::optional(false) && !bar->isVisible(); }, 8000));
            rest(300);
            shot(QStringLiteral("extras-no-bar"));
            {
                QPointer<CameraWindow> mute = w->openWindow(cam);
                auto *there = mute->live()->findChild<QToolButton *>(QStringLiteral("talk"));
                mute->live()->setResting(false);
                check("nor in a window of its own", waitFor([&] { return mute->live()->deterrents().contains(cam) && !there->isVisible() && mute->live()->findChild<QToolButton *>(QStringLiteral("light"))->isVisible(); }, 8000));
                rest(300);
                mute->grab().save(dir + QStringLiteral("/extras-window-no-talk.png"));
                hold(mute->live(), true);
                check("where V does nothing, too", quiet(mute->live()));
                hold(mute->live(), false);
                mute->close();
            }
            live->maximise(2);
            check("the others keep it", waitFor([&] { return talk->isVisible() && live->deterrents().value(2).talks == std::optional(true); }, 8000));
            live->setCameras(w->cameras()); // as after connecting: nobody has been asked yet
            live->maximise(cam);
            check("and while nobody knows, it's there", talk->isVisible() && !live->deterrents().contains(cam));
            check("until the camera says no", waitFor([&] { return !talk->isVisible(); }, 8000));
            order(QStringLiteral("cantalk"));
            Talker::dry = true;
            Talker::microphone = microphone;
            // Looking for devices
            find::port = devices::all()[0].ep.port;
            find::last = 1;
            w->showSettings();
            w->settingsPage()->open(SettingsPage::Program);
            rest(300);
            if (auto *area = w->settingsPage()->findChild<QScrollArea *>()) {
                area->ensureWidgetVisible(w->findChild<QCheckBox *>(QStringLiteral("ownVolume")), 0, 200);
                rest(300);
                shot(QStringLiteral("extras-settings"));
            }
            w->findChild<QPushButton *>(QStringLiteral("addRecorder"))->click();
            QDialog *d = nullptr;
            waitFor([&] { return (d = w->findChild<QDialog *>(QStringLiteral("recorderDialog"))) && d->isVisible(); }, 3000);
            auto *address = d->findChild<QLineEdit *>(QStringLiteral("address"));
            address->setText(QStringLiteral("127.0.0"));
            d->findChild<QPushButton *>(QStringLiteral("find"))->click();
            auto *found = d->findChild<QListWidget *>(QStringLiteral("found"));
            check("devices on the network are found", waitFor([&] { return found->isVisible() && found->count() == 1; }, 15000));
            if (found->count()) {
                check("and known ones marked", found->item(0)->text().contains(QStringLiteral("already added")));
                emit found->itemClicked(found->item(0));
                check("a click takes the address", address->text() == u"127.0.0.1");
            }
            d->grab().save(dir + QStringLiteral("/extras-find.png"));
            d->reject();
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"side") { // with footage from tools/pretend-recorder/sideways.sh
            const int wide = 2;
            const auto lying = [](const QSize &s) { return s.width() > 2 * s.height(); };
            live->maximise(wide);
            check("Clear is upright", waitFor([&] { return live->view(wide)->hasPicture() && live->view(wide)->videoSize().width() > 1500; }, 12000) && lying(live->view(wide)->videoSize()));
            waitFor([] { return false; }, 1500);
            shot(QStringLiteral("side-live"));
            const QString still = dir + QStringLiteral("/side-snapshot.png"), clip = dir + QStringLiteral("/side.mp4"), piece = dir + QStringLiteral("/side-part.mp4");
            check("so is a picture of it", live->view(wide)->saveSnapshot(still) && lying(QImage(still).size()));
            {
                QList<QSize> told; // Fluent comes upright: nothing of the turning may be left over
                const auto c = QObject::connect(live->view(wide), &MpvWidget::videoSizeChanged, [&] { told << live->view(wide)->videoSize(); });
                live->setClear(false);
                check("Fluent comes after it", waitFor([&] { return live->view(wide)->hasPicture() && live->view(wide)->videoSize().width() < 1500; }, 12000));
                waitFor([] { return false; }, 700);
                live->setClear(true);
                check("and Clear again", waitFor([&] { return live->view(wide)->hasPicture() && live->view(wide)->videoSize().width() > 1500; }, 12000));
                waitFor([] { return false; }, 700);
                for (const QSize &s : std::as_const(told))
                    std::printf("      %d x %d\n", s.width(), s.height());
                check("and never stood upright", told.size() == 2 && std::all_of(told.begin(), told.end(), lying));
                QObject::disconnect(c);
            }
            w->showPlayback(wide);
            pb->setClear(true);
            pb->goTo(when);
            check("and the recording", waitFor([&] { return pb->hasPicture() && lying(pb->video()->videoSize()); }, 12000));
            waitFor([] { return false; }, 1000);
            shot(QStringLiteral("side-recording"));
            const Camera cam = w->cameras()[wide];
            const auto got = recordings::save(devices::of(wide).ep, cam, when, when.addSecs(6), true, clip, [](double) { return true; });
            VideoSource v(clip);
            const auto pic = movie::thumbnail(v, 1'000'000, 200);
            EventStore::image(pic).save(dir + QStringLiteral("/side-clip.png"));
            check("a saved clip plays upright", got.seconds > 4 && lying(v.size()) && lying({pic.width, pic.height}));
            movie::copyPart(clip, piece, 2'000'000, 4'000'000, [](double) { return true; });
            QProcess probe;
            for (const QString &f : {clip, piece}) {
                probe.start(QStringLiteral("ffprobe"), {"-v", "error", "-select_streams", "v", "-show_entries", "stream_side_data=rotation", "-of", "csv=p=0", f});
                probe.waitForFinished();
                std::printf("      turn written into the file: %s\n", probe.readAllStandardOutput().trimmed().constData());
            }
            bc::Session s(devices::of(wide).ep);
            s.login();
            const QImage now = EventStore::image(eventpictures::glance(s, cam, 1200));
            now.save(dir + QStringLiteral("/side-glance.png"));
            check("and what alerts and pictures show", lying(now.size()));
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"fluent") { // Fluent over RTSP and over Reolink's own protocol; ways fail and come back
            const auto now = [] {
#ifdef Q_OS_WIN
                FILETIME began, ended, kernel, user;
                GetProcessTimes(GetCurrentProcess(), &began, &ended, &kernel, &user);
                const auto secs = [](const FILETIME &t) { return double((quint64(t.dwHighDateTime) << 32) + t.dwLowDateTime) / 1e7; };
                return secs(kernel) + secs(user);
#else
                rusage u;
                getrusage(RUSAGE_SELF, &u);
                return double(u.ru_utime.tv_sec + u.ru_stime.tv_sec) + double(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e6;
#endif
            };
            const auto way = [&] { // how all of them come; -1: not all the same, or not all there
                int n = 0;
                for (const Camera &c : w->cameras())
                    n += !devices::secondLens(c.channel) && live->native(c.channel);
                return live->playing() < w->cameras().size() ? -1 : n == 4 ? 1 : n == 0 ? 0 : -1;
            };
            const auto moving = [&](bool lens = true) { // not a picture that stands still
                QHash<int, double> at;
                for (const Camera &c : w->cameras())
                    at[c.channel] = live->view(c.channel)->position();
                waitFor([] { return false; }, 1500);
                return std::ranges::all_of(w->cameras(), [&](const Camera &c) { return (!lens && devices::secondLens(c.channel)) || live->view(c.channel)->position() > at[c.channel] + 0.5; });
            };
            const int cams = int(w->cameras().size()), lenses = int(std::ranges::count_if(w->cameras(), [](const Camera &c) { return devices::secondLens(c.channel); }));
            const bc::Endpoint ep = devices::all().first().ep;
            const auto count = [&](const char *what) { return order(QStringLiteral("look"))[QLatin1StringView(what)].toInt(); };
            QElapsedTimer t;
            const auto restart = [&](bool native) {
                LiveView::nativeFirst = native;
                live->setCameras({});
                liveline::hurry(ep);
                waitFor([&] { return count("streams") == 0 && count("rtsp") == 0; }, 5000);
                waitFor([] { return false; }, 500);
                liveline::forget();
                order(QStringLiteral("recount"));
                t.start();
                live->setCameras(w->cameras());
            };
            for (const bool native : {false, true}) {
                restart(native);
                qint64 one = 0;
                while (live->playing() < w->cameras().size() && t.elapsed() < 15000) {
                    QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 5);
                    if (!one && live->playing())
                        one = t.elapsed();
                }
                const qint64 all = t.elapsed();
                check(native ? "plays natively" : "plays over RTSP", way() == int(native));
                waitFor([] { return false; }, 2000);
                const double before = now();
                t.restart();
                waitFor([] { return false; }, 5000);
                const double cpu = (now() - before) * 100000 / double(t.elapsed());
                const QJsonObject n = order(QStringLiteral("count"));
                std::printf("      %s: first picture %lld ms, all four %lld ms, %.1f%% of a core, native connections %d (%d opened, at most %d), RTSP %d (%d opened, at most %d)\n",
                            native ? "native" : "RTSP  ", one, all, cpu, n["native"].toInt(), n["nativeAll"].toInt(), n["nativeMost"].toInt(), n["rtsp"].toInt(), n["rtspAll"].toInt(), n["rtspMost"].toInt());
                for (const Camera &c : w->cameras())
                    if (devices::secondLens(c.channel))
                        check("a second lens keeps to RTSP", !live->native(c.channel));
                if (native)
                    check("on one connection, with a stream for each", n["nativeAll"].toInt() == 1 && n["signIns"].toInt() == 1 && n["streams"].toInt() == 4 && n["rtspAll"].toInt() == lenses && n["held"].toInt() == 0);
                shot(native ? QStringLiteral("fluent-native") : QStringLiteral("fluent-rtsp"));
            }
            { // still the native way: coming and going
                const int front = w->cameras()[0].channel, back = w->cameras()[1].channel;
                order(QStringLiteral("recount"));
                const QString layout = live->layoutKey();
                live->setClear(false);
                live->maximise(front);
                check("one camera leaves only its stream", waitFor([&] { return count("streams") == 1; }, 3000) && live->view(front)->hasPicture());
                live->maximise(-1);
                check("and the others come back", waitFor([&] { return way() == 1; }, 5000) && count("streams") == 4);
                live->setLayoutKey(QStringLiteral("pages-1"));
                live->setPage(1);
                check("pages, too", waitFor([&] { return live->pageCount() == cams && live->playing() == 1; }, 5000) && moving());
                live->setLayoutKey(layout);
                live->setActive(false);
                check("another page of the app stops all streams", waitFor([&] { return count("streams") == 0; }, 3000));
                live->setActive(true);
                check("and coming back starts them", waitFor([&] { return way() == 1; }, 5000));
                live->setSound(front);
                check("sound can be turned on later", waitFor([&] { return live->view(front)->audible(); }, 5000) && moving());
                live->setSound(-1);
                QPointer<CameraWindow> own = w->openWindow(back);
                check("a camera is watched twice", waitFor([&] { return own->live()->view(back)->hasPicture() && own->live()->native(back); }, 5000));
                waitFor([] { return false; }, 2000);
                check("with one stream", count("streams") == 4 && moving());
                own->grab().save(dir + QStringLiteral("/fluent-twice-window.png")); // the times in both pictures should agree
                shot(QStringLiteral("fluent-twice"));
                own->close();
                waitFor([] { return false; }, 500);
                check("and closing one leaves the other", way() == 1 && count("streams") == 4 && moving());
                check("all that without another sign-in", count("nativeAll") == 0 && count("rtsp") == lenses);

                waitFor([] { return false; }, 6000); // long enough to count as working
                order(QStringLiteral("recount"));
                order(QStringLiteral("drop"));
                check("one new connection takes the place of a lost one", waitFor([&] { return count("signIns") >= 1 && way() == 1 && count("streams") == 4; }, 5000) && moving(false));
                check("and a second lens comes back its own way", waitFor([&] { return count("rtsp") == lenses; }, 8000));
                order(QStringLiteral("mute 2"));
                check("a silent camera comes over RTSP", waitFor([&] { return !live->native(back) && live->view(back)->hasPicture() && live->playing() == cams; }, 15000) && moving());
                check("and only that one", live->native(front) && count("streams") == 3 && count("rtsp") == 1 + lenses);
                order(QStringLiteral("mend"));
            }
            for (const bool newest : {true, false}) {
                order(newest ? QStringLiteral("newest") : QStringLiteral("single"));
                restart(true);
                check(newest ? "a device that shows only the newest stream: all play" : "one that refuses a second stream: all play", waitFor([&] { return live->playing() == cams && count("rtsp") == 3 + lenses && count("streams") == 1; }, 15000) && moving());
                live->setActive(false);
                waitFor([] { return false; }, 300);
                live->setActive(true);
                check("the next time at once", waitFor([&] { return live->playing() == cams; }, 5000) && count("streams") == !newest && moving());
                order(QStringLiteral("mend"));
            }
            for (const bool native : {true, false}) {
                const QString first = native ? QStringLiteral("native") : QStringLiteral("rtsp");
                restart(native);
                check("starts the usual way", waitFor([&] { return way() == int(native); }, 15000));
                order(QStringLiteral("break ") + first);
                check("the other way takes over", waitFor([&] { return way() == int(!native); }, 20000));
                check("and goes on moving", moving(native)); // a second lens has no other way than RTSP
                if (!native)
                    break;
                order(QStringLiteral("mend"));
                order(QStringLiteral("break ") + (native ? QStringLiteral("rtsp") : QStringLiteral("native")));
                check("and back when that one fails", waitFor([&] { return way() == int(native); }, 20000) && moving(false));
                order(QStringLiteral("mend"));
            }
            LiveView::nativeFirst = true;
        }
        if (part == u"outage") { // the network, the recorder or a single stream goes away for a while and comes back
            const auto count = [&](const char *what) { return order(QStringLiteral("look"))[QLatin1StringView(what)].toInt(); };
            const auto native = [&] { return int(std::ranges::count_if(w->cameras(), [&](const Camera &c) { return live->native(c.channel); })); };
            const int all = int(w->cameras().size()), front = w->cameras()[0].channel, second = w->cameras()[1].channel;
            const QString away = LiveView::tr("No video. Reconnecting…");
            // Until it's done, looks at every picture all the time: is one ever black, and what is written on it?
            QSet<QString> said;
            int darkest = 255;
            const auto watching = [&](const std::function<bool()> &done, int ms) {
                said.clear();
                darkest = 255;
                QElapsedTimer t, asked;
                t.start();
                asked.start();
                for (;;) {
                    for (const Camera &c : w->cameras()) {
                        const QImage i = live->view(c.channel)->grabFramebuffer().scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                        darkest = qMin(darkest, qGray(i.pixel(0, 0)));
                        if (const QString m = live->view(c.channel)->message(); !m.isEmpty())
                            said << m;
                    }
                    if (asked.elapsed() > 200) {
                        if (done())
                            return true;
                        asked.start();
                    }
                    if (t.elapsed() > ms || qApp->property("ending").toBool())
                        return false;
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
                    QThread::msleep(10);
                }
            };
            const auto moving = [&] {
                QHash<int, double> at;
                for (const Camera &c : w->cameras())
                    at[c.channel] = live->view(c.channel)->position();
                watching([] { return false; }, 1200);
                return std::ranges::all_of(w->cameras(), [&](const Camera &c) { return live->view(c.channel)->position() > at[c.channel] + 0.5; });
            };
            const auto quiet = [&] {
                std::printf("      darkest picture %d, on screen: %s\n", darkest, qPrintable(QStringList(said.values()).join(QStringLiteral(", "))));
                return darkest > 40 && said.isEmpty();
            };
            liveline::times.alone = liveline::times.step = 3000; // the first pause before coming back
            check("all on the shared connection", waitFor([&] { return native() == all && live->playing() == all; }, 10000));
            waitFor([] { return false; }, 3500);
            order(QStringLiteral("recount"));
            check("and every picture is bright", moving() && quiet());

            order(QStringLiteral("stick 2"));
            waitFor([] { return false; }, 1500);
            const double stuck = live->view(second)->position();
            waitFor([] { return false; }, 700);
            check("one camera stands still", live->view(second)->position() < stuck + 0.3 && count("streams") == all);
            check("and goes on by itself", watching([&] { return live->view(second)->position() > stuck + 2; }, 6000) && quiet());
            check("the same way as before", moving() && quiet() && native() == all && count("nativeAll") == 0 && count("rtspAll") == 0);

            order(QStringLiteral("gone 14"));
            check("without a network it says so", watching([&] { return std::ranges::all_of(w->cameras(), [&](const Camera &c) { return live->view(c.channel)->message() == away; }); }, 15000));
            shot(QStringLiteral("outage-gone"));
            check("over the last pictures", darkest > 40 && said == QSet<QString>{away});
            waitFor([] { return false; }, 1000);
            const int before = count("streams");
            check("when it is back, all are, on one connection", watching([&] { return native() == all && std::ranges::all_of(w->cameras(), [&](const Camera &c) { return live->view(c.channel)->message().isEmpty(); }); }, 10000));
            std::printf("      streams meanwhile %d, opened %d native and %d RTSP connections\n", before, count("nativeAll"), count("rtspAll"));
            check("without RTSP", moving() && quiet() && count("streams") == all && count("rtspAll") == 0);

            live->setSound(front);
            waitFor([&] { return live->view(front)->audible(); }, 5000);
            order(QStringLiteral("shut"));
            check("RTSP steps in", waitFor([&] { return native() == 0 && live->playing() == all; }, 15000) && moving());
            order(QStringLiteral("mend"));
            order(QStringLiteral("recount"));
            check("they come back from it by themselves", watching([&] { return native() == all - 1; }, 20000));
            check("without a black picture or a message", quiet());
            check("except the one with its sound on", moving() && quiet() && !live->native(front) && count("rtsp") == 1 && count("streams") == all - 1);
            live->setSound(-1);
            check("which follows once that is off", watching([&] { return native() == all && count("rtsp") == 0; }, 8000) && moving() && quiet());
            check("all on one connection", count("nativeAll") <= 2 && count("streams") == all); // the alerts have their own

            order(QStringLiteral("shut"));
            check("RTSP once more", waitFor([&] { return native() == 0 && live->playing() == all; }, 15000) && moving());
            order(QStringLiteral("mend"));
            order(QStringLiteral("gone 14"));
            order(QStringLiteral("recount"));
            check("and the network goes away", waitFor([&] { return native() == all && std::ranges::all_of(w->cameras(), [&](const Camera &c) { return live->view(c.channel)->message() == away; }); }, 13000));
            check("back on the shared connection", watching([&] { return native() == all && count("streams") == all && std::ranges::all_of(w->cameras(), [&](const Camera &c) { return live->view(c.channel)->message().isEmpty(); }); }, 12000) && darkest > 40 && moving());
            std::printf("      opened %d native and %d RTSP connections\n", count("nativeAll"), count("rtspAll"));
        }
        if (part == u"clock") { // AHEAD=300, alone and with RECORDERS=2: recorders that don't know what time it is
            const bool two = devices::all().size() == 2;
            const auto told = [&] { return w->toastShown() && w->toastText().contains(two ? QStringLiteral("clocks of") : QStringLiteral("about 5 minutes ahead")); };
            check("a wrong clock is told", waitFor(told, 20000));
            std::printf("      %s\n", qPrintable(w->toastText()));
            check("with whose it is", w->toastText().contains(devices::all().first().name) && (!two || w->toastText().contains(QStringLiteral("Cabin"))));
            shot(QStringLiteral("clock-told"));
            int asked = 0;
            for (const Device &d : devices::all())
                asked = qMax(asked, NvrHttp(d.ep, d.cert).read(QStringLiteral("DemoOrder"), {{"line", "count"}}).value["clocks"].toInt());
            check("after a single question each", asked == 1);
            for (auto *b : w->findChildren<QPushButton *>())
                if (b->isVisible() && b->text() == u"Open settings")
                    b->click();
            check("its button opens the settings of that recorder", waitFor([&] { return w->settingsPage()->isVisible() && w->settingsPage()->opened() == SettingsPage::Recorder && w->settingsPage()->ready(); }, 15000));
            shot(QStringLiteral("clock-settings"));
            w->showRecorder(0);
            check("the recorder's page says it, too", waitFor([&] { return std::ranges::any_of(w->recorder()->findChildren<QLabel *>(), [](QLabel *l) { return l->text() == u"About 5 minutes ahead of this computer"; }); }, 10000));
            check("but it isn't told twice", !waitFor([&] { return w->toastShown() && w->toastText().contains(QStringLiteral("clock")); }, 5000));
            shot(QStringLiteral("clock-page"));
        }
        if (part == u"copy") { // settings of one camera to others, so only the pretend recorder is taken
            check("this is the pretend recorder", !NvrHttp::readOnly);
            if (NvrHttp::readOnly) {
                QApplication::exit(1);
                return;
            }
            SettingsPage *page = w->settingsPage();
            const auto bright = [&](int ch, int to = -1) {
                const Device d = devices::of(ch);
                NvrHttp http(d.ep, d.cert);
                if (to >= 0)
                    http.write(QStringLiteral("SetImage"), {{"Image", QJsonObject{{"channel", ch}, {"bright", to}}}});
                return http.read(QStringLiteral("GetImage"), {{"channel", ch}}).value["Image"].toObject()["bright"].toInt();
            };
            const auto written = [&] { return order(QStringLiteral("look"))["written"].toArray().toVariantList().size(); };
            const auto openCopy = [&]() -> CopySettings * {
                w->showSettings();
                page->open(1);
                QPushButton *b = nullptr;
                waitFor([&] { return page->ready() && (b = page->findChild<QPushButton *>(QStringLiteral("copySettings"))) && b->isVisible() && b->isEnabled(); }, 10000);
                if (!b)
                    return nullptr;
                b->click();
                for (auto *d : w->findChildren<CopySettings *>())
                    if (d->isVisible())
                        return d;
                return nullptr;
            };
            const auto box = [](CopySettings *d, const char *name) { return d->findChild<QCheckBox *>(QString::fromLatin1(name)); };
            const auto notes = [](CopySettings *d) {
                QStringList all;
                for (auto *l : d->findChildren<QLabel *>())
                    if (l->isVisible())
                        all << l->text();
                return all.join(u'|');
            };
            bright(1, 201);
            const int before = bright(3);
            qsizetype sent = written();
            CopySettings *d = openCopy();
            check("the copy window opens", d);
            if (!d) {
                QApplication::exit(1);
                return;
            }
            bool own = false;
            for (auto *b : d->findChildren<QCheckBox *>())
                own |= b->objectName().contains(QStringLiteral("osdChannel.name")) || b->objectName().contains(QStringLiteral("scope")) || b->objectName().startsWith(QStringLiteral("Mask")) || b->objectName().contains(QStringLiteral("Stream"));
            check("what belongs to one camera isn't offered", !own && box(d, "Image.bright") && box(d, "RecV20.scheduleEnable"));
            auto *go = d->findChild<QPushButton *>(QStringLiteral("copy"));
            check("nothing is selected to begin with", !go->isEnabled() && !box(d, "to0")->isChecked());
            shot(QStringLiteral("copy-empty"));
            const auto look = [&](const QString &name) { d->grab().save(dir + QStringLiteral("/copy-") + name + QStringLiteral(".png")); };
            box(d, "Image.bright")->setChecked(true);
            for (const char *to : {"to0", "to2", "to3"})
                box(d, to)->setChecked(true);
            check("the cameras are checked", waitFor([&] { return go->isEnabled(); }, 10000));
            look(QStringLiteral("ready"));
            check("looking changes nothing", written() == sent);
            // One takes it, one loses the line and one says no.
            order(QStringLiteral("cut SetImage 3"));
            order(QStringLiteral("refuse SetImage 4"));
            go->click();
            check("it finishes in spite of trouble", waitFor([&] { return !d->busy() && !go->isVisible(); }, 30000));
            waitFor([] { return false; }, 200);
            look(QStringLiteral("trouble"));
            const QString said = notes(d);
            std::printf("%s\n", qPrintable(said));
            check("and says how each went", said.contains(CopySettings::tr("Copied")) && said.contains(CopySettings::tr("The connection dropped. Check this camera's settings.")) && said.contains(QStringLiteral("Didn't accept")));
            check("the first has it, the last doesn't", bright(0) == 201 && bright(3) == before);
            const auto list = order(QStringLiteral("look"))["written"].toArray().toVariantList();
            check("only that one setting was sent", list.size() == sent + 2 && list[sent].toString() == QStringLiteral("SetImage 1") && list[sent + 1].toString() == QStringLiteral("SetImage 3"));
            d->close();
            order(QStringLiteral("refuse"));
            // All well: it closes by itself. A camera that has it already gets nothing.
            sent = written();
            d = openCopy();
            box(d, "Image.bright")->setChecked(true);
            for (const char *to : {"to0", "to3"})
                box(d, to)->setChecked(true);
            go = d->findChild<QPushButton *>(QStringLiteral("copy"));
            waitFor([&] { return go->isEnabled(); }, 10000);
            QPointer<CopySettings> gone = d;
            go->click();
            check("it closes once all is well", waitFor([&] { return !gone || !gone->isVisible(); }, 15000) && bright(3) == 201 && written() == sent + 1);
            check("and says so", w->toastText().contains(QStringLiteral("Settings copied to 2 cameras")));
            // A camera without such a setting is gray, and says why.
            d = openCopy();
            QCheckBox *odd = nullptr;
            for (auto *b : d->findChildren<QCheckBox *>()) {
                if (b->objectName().startsWith(QStringLiteral("to")) || b->objectName().startsWith(QStringLiteral("Image")))
                    continue;
                b->setChecked(true);
                waitFor([&] { return !notes(d).contains(CopySettings::tr("Checking…")); }, 8000);
                if (notes(d).contains(QStringLiteral("Can't take this"))) {
                    odd = b;
                    break;
                }
                b->setChecked(false);
            }
            bool gray = false;
            for (const char *to : {"to0", "to2", "to3"})
                gray |= !box(d, to)->isEnabled();
            check("a camera that can't take it is gray", odd && gray);
            if (odd) {
                std::printf("%s: %s\n", qPrintable(odd->objectName()), qPrintable(notes(d)));
                look(QStringLiteral("gray"));
                box(d, "Image.bright")->setChecked(true);
                waitFor([&] { return !notes(d).contains(CopySettings::tr("Checking…")); }, 8000);
                check("with another setting it only skips the first", notes(d).contains(QStringLiteral("Will skip")));
            }
            // Nobody is there any more: neither the page nor this window stays open.
            page->setPin(pin::seal(QStringLiteral("1234")));
            gone = d;
            for (auto *t : page->findChildren<QTimer *>(Qt::FindDirectChildrenOnly))
                if (t->isSingleShot() && t->interval() >= 60000)
                    t->start(50);
            check("the lock closes it, too", waitFor([&] { return page->locked() && (!gone || !gone->isVisible()); }, 5000));
            page->setPin({});
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"hover") { // pictures above the timeline of recordings
            const auto count = [&](const char *what) { return order(QStringLiteral("look"))[QLatin1StringView(what)].toInt(); };
            check("this is the pretend recorder", !NvrHttp::readOnly);
            if (NvrHttp::readOnly) {
                QApplication::exit(1);
                return;
            }
            QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/events/hover")).removeRecursively(); // of the last time
            const int cam = 3; // Backyard, with recordings until 14:34
            waitFor([&] { return live->playing() >= 4; }, 10000);
            const int lines = count("native");
            w->showPlayback(cam);
            pb->goTo(when);
            check("a recording plays", waitFor([&] { return pb->hasPicture(); }, 12000));
            auto *line = pb->findChild<Timeline *>();
            const QDateTime there(when.date(), QTime(14, 32, 14));
            line->showAround(there, 600);
            const auto point = [&](const QDateTime &t) {
                const double x = line->width() / 2.0 + double(there.secsTo(t)) / line->secondsPerPixel();
                QMouseEvent move(QEvent::MouseMove, QPointF(x, 40), line->mapToGlobal(QPointF(x, 40)), Qt::NoButton, Qt::NoButton, {});
                QCoreApplication::sendEvent(line, &move);
            };
            waitFor([] { return false; }, 1000); // the list of what was recorded
            const int asked = count("played");
            point(there);
            check("a picture appears above the timeline", waitFor([&] { return pb->preview()->isVisible(); }, 8000));
            shot(QStringLiteral("hover-picture"));
            const QRect at(pb->preview()->mapTo(pb, QPoint(0, 0)), pb->preview()->size()), bar(line->mapTo(pb, QPoint(0, 0)), line->size());
            check("in the right place", at.bottom() < bar.top() && at.left() >= bar.left() && at.right() <= bar.right() + 1 && at.height() > 60);
            check("for one question", count("played") == asked + 1);
            point(there.addSecs(-3600 * 2)); // nothing recorded then; it is outside the view, too
            QEvent out(QEvent::Leave);
            QCoreApplication::sendEvent(line, &out);
            check("it goes with the pointer", !pb->preview()->isVisible());
            point(there);
            check("the second time it is there at once", pb->preview()->isVisible() && count("played") == asked + 1);
            point(QDateTime(when.date(), QTime(14, 35, 0)));
            waitFor([] { return false; }, 700);
            check("where nothing was recorded nobody is asked", !pb->preview()->isVisible() && count("played") == asked + 1);
            // Someone sweeps along: only the last place counts, and the recorder isn't flooded.
            for (int i = 0; i < 40; ++i) {
                point(there.addSecs(i * 37 % 170 - 200));
                waitFor([] { return false; }, 15);
            }
            waitFor([] { return false; }, 900);
            const int swept = count("played") - asked - 1;
            std::printf("sweeping asked %d times\n", swept);
            check("sweeping asks little", swept >= 1 && swept <= 5);
            // The row above the timeline.
            QCoreApplication::sendEvent(line, &out);
            Filmstrip *film = pb->film();
            auto *arrow = film->findChild<QToolButton *>(QStringLiteral("filmArrow"));
            check("the row is closed at first", !film->isOpen() && film->tiles().isEmpty() && arrow->isVisible());
            const int tall = pb->video()->height();
            const auto full = [](Filmstrip *f) {
                int there = 0, wanted = 0;
                for (const auto &t : f->tiles()) {
                    wanted += t.at.isValid();
                    there += !t.image.isNull();
                }
                return std::pair(there, wanted);
            };
            arrow->click();
            check("the arrow opens it", film->isOpen());
            check("all of its pictures come", waitFor([&] { const auto [there, wanted] = full(film); return wanted > 3 && there == wanted; }, 20000));
            waitFor([] { return false; }, 300);
            shot(QStringLiteral("hover-row"));
            const auto &tiles = film->tiles();
            std::printf("%d tiles, video %d instead of %d high\n", int(tiles.size()), pb->video()->height(), tall);
            bool good = true;
            for (int i = 0; i < tiles.size(); ++i) {
                const double middle = tiles[i].x + tiles[i].width / 2, at = line->width() / 2.0 + double(there.secsTo(tiles[i].at)) / line->secondsPerPixel();
                good &= !tiles[i].at.isValid() || qAbs(at - middle) < tiles[i].width / 2 + 12; // above its own time
                good &= !i || qAbs(tiles[i].x - tiles[i - 1].x - tiles[i - 1].width) < 0.5;
            }
            if (!good || tiles.last().x + tiles.last().width < film->width() - 1)
                for (const auto &t : tiles)
                    std::printf("      %.1f wide %.1f: %s\n", t.x, t.width, qPrintable(t.at.toString(QStringLiteral("HH:mm:ss"))));
            check("side by side, each above its time", good && tiles.first().x <= 0 && tiles.last().x + tiles.last().width >= film->width() - 1);
            // After 14:34 nothing was recorded.
            check("empty where nothing was recorded", !tiles.last().at.isValid());
            int before = count("played");
            line->showAround(there.addSecs(3), 600);
            waitFor([] { return false; }, 900);
            check("a small push asks for next to nothing", count("played") - before <= 2);
            before = count("played");
            arrow->click();
            arrow->click();
            waitFor([] { return false; }, 700);
            check("closed and opened again nobody is asked", count("played") == before && full(film).first == full(film).second);
            line->showAround(there, 600);
            const auto target = tiles[1];
            QTest::mouseClick(film, Qt::LeftButton, {}, QPoint(int(target.x + target.width / 2), 50));
            check("a click goes there", waitFor([&] { return qAbs(pb->now().secsTo(target.at)) < 6; }, 8000));
            waitFor([&] { return pb->hasPicture(); }, 10000);
            arrow->click();
            check("the arrow closes it", !film->isOpen());
            // Busy: no pictures, but the recording plays on.
            order(QStringLiteral("full 1"));
            w->showPlayback(0);
            pb->goTo(QDateTime(when.date(), QTime(14, 20, 12)));
            waitFor([] { return false; }, 2500);
            check("no picture of another camera is left", !pb->preview()->isVisible());
            order(QStringLiteral("full"));
            pb->preview()->setOn(false);
            w->showPlayback(cam);
            pb->goTo(when);
            waitFor([&] { return pb->hasPicture(); }, 12000);
            line->showAround(there, 600);
            point(there);
            waitFor([] { return false; }, 400);
            check("switched off there are none", !pb->preview()->isVisible());
            pb->preview()->setOn(true);
            line->showAround(there.addSecs(12), 60);
            point(there.addSecs(12));
            waitFor([] { return false; }, 1500);
            w->showLive();
            check("leaving hangs up", waitFor([&] { return live->playing() >= 4 && count("native") <= lines; }, 8000));
            // The last hours in live view have them, too. The demo has no recordings of today, so it gets another day.
            live->maximise(cam);
            auto *strip = live->findChild<QToolButton *>(QStringLiteral("stripButton"));
            strip->click();
            check("the timeline in live view", waitFor([&] { return live->timeline()->isVisible() && live->playing() == 1; }, 8000));
            live->timeline()->setDay(when.date());
            live->timeline()->showAround(there, 600);
            const auto real = live->preview()->source;
            live->preview()->source = [=] {
                auto s = real();
                if (s)
                    s->footage = {{there.addSecs(-600), there.addSecs(60)}};
                return s;
            };
            QMouseEvent over(QEvent::MouseMove, QPointF(live->timeline()->width() / 2.0 - 60, 40), QPointF(), Qt::NoButton, Qt::NoButton, {});
            QCoreApplication::sendEvent(live->timeline(), &over);
            check("shows pictures as well", waitFor([&] { return live->preview()->isVisible(); }, 8000));
            shot(QStringLiteral("hover-live"));
            auto *more = live->film()->findChild<QToolButton *>(QStringLiteral("filmArrow"));
            check("live view has the arrow", more->isVisible());
            more->click();
            check("and the row", waitFor([&] { const auto [there, wanted] = full(live->film()); return wanted > 3 && there == wanted; }, 20000));
            shot(QStringLiteral("hover-live-row"));
            more->click();
            live->maximise(-1);
            check("which go with it", !live->preview()->isVisible() && !live->timeline()->isVisible());
            live->maximise(cam);
            strip->click();
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"columns") { // what can be put away: the column of Recordings, the player of Events, the last cut
            check("this is the pretend recorder", !NvrHttp::readOnly);
            if (NvrHttp::readOnly) {
                QApplication::exit(1);
                return;
            }
            const auto rest = [&](int ms) { waitFor([] { return false; }, ms); };
            // Recordings
            pb->film()->setOpen(true);
            w->showPlayback(3);
            pb->goTo(when);
            check("a recording plays", waitFor([&] { return pb->hasPicture(); }, 12000));
            bool early = false;
            check("the pictures come before the detections", waitFor([&] { early |= pb->detectionCount() && pb->film()->busy(); return pb->detectionCount() > 0; }, 20000) && !early);
            pb->film()->setOpen(false);
            Sidebar *col = w->dayColumn();
            const int narrow = pb->video()->width();
            check("the column is there", col->open() && !col->handle()->isVisible());
            shot(QStringLiteral("columns-recordings"));
            col->hideButton()->click();
            rest(400);
            const auto edge = [&] { return col->handle()->mapTo(w, QPoint(0, 0)).x(); };
            check("and goes away for a larger picture", !col->open() && pb->video()->width() > narrow + 200 && col->handle()->isVisible() && edge() + col->handle()->width() == w->width());
            shot(QStringLiteral("columns-without"));
            auto *date = pb->findChild<QToolButton *>(QStringLiteral("dayPick"));
            check("the date has a calendar", date->isVisible() && date->menu() && pb->dayPicker()->selectedDate() == when.date() && pb->dayPicker()->recorded().contains(when.date().day()));
            emit pb->dayPicker()->clicked(when.date().addDays(-1));
            check("which goes to another day", date->text().contains(when.date().addDays(-1).toString(QStringLiteral("d MMM"))));
            pb->goTo(when);
            QTest::keyClick(pb, Qt::Key_E);
            rest(300);
            check("E brings the column back", col->open() && !col->handle()->isVisible());
            w->findChild<QAction *>(QStringLiteral("swap"))->trigger();
            rest(400);
            check("it is opposite the navigation after a swap", pb->side()->mapTo(w, QPoint(0, 0)).x() < pb->video()->mapTo(w, QPoint(0, 0)).x());
            shot(QStringLiteral("columns-swapped"));
            col->hideButton()->click();
            rest(300);
            check("and so is its handle", col->handle()->isVisible() && edge() == 0);
            w->findChild<QAction *>(QStringLiteral("swap"))->trigger();
            QTest::keyClick(pb, Qt::Key_E);
            w->showLive();
            check("other pages don't have it", !col->handle()->isVisible());
            // Events
            EventsPage *ev = w->events();
            w->showEvents();
            ev->setDay(when.date());
            EventList *list = ev->list();
            check("events", waitFor([&] { return list->items().size() >= 6; }, 20000));
            check("two side by side while nothing plays", !ev->playerOpen() && list->two() && list->arrowRect(0).y() == list->arrowRect(1).y() && list->arrowRect(1).x() > list->arrowRect(0).x() + 400 && list->arrowRect(2).y() > list->arrowRect(1).y());
            waitFor([&] { return ev->store().entry(EventStore::key(list->items()[3].channel, list->items()[3].what)).ready(); }, 30000);
            const auto from0 = [&](int i) { return list->arrowRect(i).topLeft() - list->arrowRect(0).topLeft(); };
            const QPoint was1 = from0(1), was2 = from0(2), was3 = from0(3), was4 = from0(4);
            list->setOpen(1, true);
            rest(200);
            check("an open one stays in its column, and the other one stays put", from0(1) == was1 && from0(2) == was2 && from0(4) == was4 && list->secondRect(1, 0).x() > list->pictureRect(0, 2).right());
            check("what is below it moves down", from0(3).x() == was3.x() && from0(3).y() > was3.y() && list->arrowRect(3).y() > list->secondRect(1, 0).bottom());
            shot(QStringLiteral("columns-events"));
            list->setOpen(1, false);
            QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->pictureRect(3, 1).center());
            rest(300);
            check("a click on the right one opens the player with it", ev->playerOpen() && list->selected() == 3 && !list->two() && ev->video()->isVisible());
            check("it stays in sight", list->viewport()->rect().contains(list->arrowRect(3)));
            check("and it plays", waitFor([&] { return ev->video()->hasPicture(); }, 12000));
            shot(QStringLiteral("columns-player"));
            ev->findChild<QToolButton *>(QStringLiteral("closePlayer"))->click();
            rest(300);
            check("closed there are two again", !ev->playerOpen() && list->two() && !ev->video()->isVisible());
            list->select(0, true);
            check("and once more", waitFor([&] { return ev->video()->hasPicture(); }, 12000) && ev->escape() && !ev->playerOpen() && !ev->escape());
            // The video editor
            CutPage::discard(); // of an earlier test
            w->showCut();
            auto *start = w->findChild<EditorStart *>();
            auto *resume = start->findChild<QPushButton *>(QStringLiteral("editorResume"));
            check("without a cut the editor says how to begin", start->isVisible() && !resume->isVisible());
            shot(QStringLiteral("columns-editor"));
            CutPage *cut = w->cut();
            check("a cut", cut->open({w->cameras()[3]}, when, when.addSecs(12)).isEmpty() && waitFor([&] { return cut->ready(); }, 40000));
            w->showCut();
            check("opens there", cut->isVisible());
            w->showLive();
            w->showCut();
            check("and is still there after a look at live view", cut->isVisible() && cut->ready());
            {
                const int usually = std::exchange(CutPage::restMs, 1500);
                const auto back = qScopeGuard([usually] { CutPage::restMs = usually; });
                const qint64 middle = when.addSecs(5).toMSecsSinceEpoch();
                check("something is changed", cut->edit().split(middle) && cut->edit().split(middle + 3000) && cut->edit().setRemoved(1, true));
                cut->applied();
                cut->seek(middle - 1000);
                const QJsonObject edited = cut->edit().toJson();
                w->showLive();
                rest(700);
                check("left for a moment its players stay", cut->isOpen());
                check("for longer they go", waitFor([&] { return !cut->isOpen(); }, 4000) && !cut->findChild<MpvWidget *>());
                w->showCut();
                check("but nothing is lost", cut->isVisible() && waitFor([&] { return cut->ready() && cut->video(w->cameras()[3].channel); }, 5000) && cut->edit().toJson() == edited && cut->playhead() == middle - 1000);
                check("not even what can be undone", cut->edit().canUndo());
#ifndef Q_OS_WIN
                {
                    const QString own = CutPage::root + u'/' + QDir(CutPage::root).entryList({QStringLiteral("cut-*")}, QDir::Dirs).value(0);
                    QFile::setPermissions(own, QFile::ReadOwner | QFile::ExeOwner);
                    w->showLive();
                    rest(3500);
                    check("one that can't be written stays open", cut->isOpen());
                    QFile::setPermissions(own, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
                    check("until it can be", waitFor([&] { return !cut->isOpen(); }, 4000));
                    w->showCut();
                    check("and is whole again", waitFor([&] { return cut->ready(); }, 5000) && cut->edit().toJson() == edited && cut->edit().canUndo());
                }
#endif
                cut->edit().undo();
                cut->edit().undo();
                cut->edit().undo();
                check("up to the beginning", !cut->edit().canUndo() && cut->edit().pieces().size() == 1 && !cut->changed());
                cut->applied();
                rest(2500);
                check("nor does it go while it is on screen", cut->isOpen() && cut->isVisible());
            }
            const auto age = [](int hours) {
                const QString all = CutPage::root.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/cut") : CutPage::root;
                for (const QString &f : QDir(all).entryList({QStringLiteral("cut-*")}, QDir::Dirs))
                    if (QFile json(all + u'/' + f + QStringLiteral("/cut.json")); json.open(QIODevice::ReadWrite | QIODevice::ExistingOnly))
                        json.setFileTime(QDateTime::currentDateTime().addSecs(-3600 * hours), QFileDevice::FileModificationTime);
                return CutPage::saved() && !CutPage::saved()->fresh();
            };
            w->showLive();
            rest(700); // it is still being written
            check("the test can make it older", age(25));
            w->showCut();
            check("a day later it isn't in the way any more, but offered", start->isVisible() && resume->isVisible() && !cut->isOpen() && CutPage::hasSaved());
            shot(QStringLiteral("columns-editor-saved"));
            resume->click();
            check("it can be resumed", waitFor([&] { return cut->isVisible() && cut->ready(); }, 5000));
            w->showLive();
            w->showCut();
            check("and stays then", cut->isVisible());
            w->showLive();
            rest(700); // it is still being written
            age(25);
            w->showCut();
            QTimer::singleShot(300, w, [] {
                if (auto *m = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                    m->button(QMessageBox::Discard)->click();
            });
            start->findChild<QPushButton *>(QStringLiteral("editorDiscard"))->click();
            check("or discarded, once asked", start->isVisible() && !CutPage::hasSaved() && !resume->isVisible());
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"behind") { // AHEAD=... as for the part last: what happens now is looked for by the recorder's clock, not by this computer's
            check("its clock is known", waitFor([&] { return devices::now(first).date() == when.date(); }, 15000));
            RecentAlerts *ra = w->recent();
            w->setRecent(true);
            check("the latest alerts are those of its own last hour", waitFor([&] { return !ra->items().isEmpty() && ra->items().first().what.start.secsTo(devices::now(first)) < 3600; }, 25000));
            waitFor([&] { return ra->hasPicture(0); }, 10000);
            const QString age = ra->list()->item(0) ? ra->list()->item(0)->text() : QString();
            std::printf("      %s, %s\n", qPrintable(ra->items().isEmpty() ? QString() : ra->items().first().what.start.toString(Qt::ISODate)), qPrintable(age));
            check("and it says how long ago they were", age.contains(QStringLiteral("min ago")) || age == RecentAlerts::tr("Just now"));
            live->maximise(first);
            if (!live->timeline()->isVisible())
                live->findChild<QToolButton *>(QStringLiteral("stripButton"))->click();
            check("the timeline below live video shows its day", waitFor([&] { return live->timeline()->isVisible() && live->eventsKnown() > 0; }, 15000) && live->timeline()->timeOf(0).date() == when.date());
            waitFor([] { return false; }, 1500);
            shot(QStringLiteral("behind-live"));
#ifndef Q_OS_WIN
            AlertSettings *a = w->alertSettings();
            waitFor([&] { return a->box(first, Detection::Person) != nullptr; }, 5000);
            if (auto *on = a->findChildren<QCheckBox *>().first(); !on->isChecked())
                on->click();
            if (auto *b = a->box(first, Detection::Person); b && !b->isChecked())
                b->click();
            QDBusInterface desk(QStringLiteral("io.github.homelabineer.Test"), QStringLiteral("/Test"), QStringLiteral("io.github.homelabineer.Test"));
            desk.call(QStringLiteral("Hold"), true);
            w->setTray(true);
            w->close();
            waitFor([&] { return !w->isVisible(); }, 3000);
            order(QStringLiteral("ahead %1").arg(QDateTime::currentDateTime().secsTo(when.addSecs(5)))); // while there is footage
            emit w->settingsPage()->clockChanged(0);
            waitFor([&] { return qAbs(devices::now(first).secsTo(when)) < 15; }, 5000);
            w->door()->take("<body><AlarmEventList><AlarmEvent><channelId>0</channelId><status>MD</status><AItype>people</AItype></AlarmEvent></AlarmEventList></body>");
            waitFor([&] { return QDBusReply<QString>(desk.call(QStringLiteral("Last"))).value().contains(w->cameras()[0].name); }, 5000);
            desk.call(QStringLiteral("Press"), QStringLiteral("recording"));
            check("an alert opens the recording of that moment", waitFor([&] { return w->isVisible() && pb->isVisible() && pb->now().isValid(); }, 5000) && qAbs(pb->now().secsTo(devices::now(first))) < 30);
            std::printf("      %s, and its clock says %s\n", qPrintable(pb->now().toString(Qt::ISODate)), qPrintable(devices::now(first).toString(Qt::ISODate)));
            desk.call(QStringLiteral("Hold"), false);
#endif
            order(QStringLiteral("ahead 0")); // someone sets it
            emit w->settingsPage()->clockChanged(0);
            check("once its clock is right, that counts at once", waitFor([&] { return qAbs(devices::ahead(first)) < 3; }, 5000));
            w->showLive();
            live->maximise(first);
            check("for the timeline as well", waitFor([&] { return live->timeline()->timeOf(0).date() == QDate::currentDate(); }, 15000));
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"last") { // AHEAD=... so that it is Christmas Eve for the recorder: the last minutes from live view
            const auto openLast = [&](const char *text) -> SaveDialog * {
                w->showLive();
                live->maximise(3);
                auto *b = live->findChild<QToolButton *>(QStringLiteral("saveLast"));
                waitFor([&] { return b->isVisible(); }, 5000);
                for (QAction *a : b->menu()->actions())
                    if (a->text() == LiveView::tr(text))
                        a->trigger();
                SaveDialog *d = nullptr;
                waitFor([&] {
                    d = nullptr;
                    for (auto *one : w->findChildren<SaveDialog *>())
                        if (one->isVisible())
                            d = one;
                    return d != nullptr;
                }, 6000);
                return d;
            };
            SaveDialog *d = openLast("Last 2 minutes");
            check("the save window opens", d);
            if (!d) {
                QApplication::exit(1);
                return;
            }
            const auto times = d->findChildren<QDateTimeEdit *>();
            std::printf("%s to %s\n", qPrintable(times[0]->dateTime().toString(Qt::ISODate)), qPrintable(times[1]->dateTime().toString(Qt::ISODate)));
            check("by the recorder's clock", times[0]->dateTime().secsTo(times[1]->dateTime()) == 120 && qAbs(times[1]->dateTime().secsTo(QDateTime(when.date(), QTime(14, 35)))) < 60);
            check("named after the camera", d->titleEdit()->text() == QStringLiteral("Backyard"));
            d->grab().save(dir + QStringLiteral("/last-window.png"));
            // The pretend recorder's clock starts at the same time in every run, so an earlier one may have saved the very same.
            d->titleEdit()->setText(QStringLiteral("Backyard %1").arg(QDateTime::currentMSecsSinceEpoch()));
            QString saved;
            QObject::connect(d, &SaveDialog::saved, w, [&](const QString &s, const QString &) { saved = s; });
            QElapsedTimer t;
            t.start();
            QTimer::singleShot(0, w, [d] { d->begin(); });
            // It is shorter than two minutes, which a message box says; that has to be closed for the test to go on.
            QString warned;
            QTimer closer;
            QObject::connect(&closer, &QTimer::timeout, w, [&] {
                if (auto *m = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    warned = m->text();
                    m->accept();
                }
            });
            closer.start(100);
            check("it is saved", waitFor([&] { return !saved.isEmpty(); }, 25000));
            waitFor([&] { return !warned.isEmpty(); }, 3000);
            std::printf("%s after %lld ms\n%s\n", qPrintable(saved), (long long)t.elapsed(), qPrintable(warned));
            check("not before the recorder had the time to write it", t.elapsed() > 2500);
            check("and says that some is missing", warned.contains(QStringLiteral("Backyard")));
            check("there is a file", QDir(saved).entryList({QStringLiteral("*.mp4")}).size() == 1);
            // Nothing was recorded in the very last seconds.
            d = openLast("Last 30 seconds");
            if (check("again", d); d) {
                const auto now = d->findChildren<QDateTimeEdit *>();
                now[0]->setDateTime(QDateTime(when.date(), QTime(3, 0)));
                now[1]->setDateTime(QDateTime(when.date(), QTime(3, 1)));
                d->titleEdit()->setText(QStringLiteral("Nothing"));
                d->begin();
                const auto says = [&](const QString &what) { for (auto *l : d->findChildren<QLabel *>()) if (l->text().contains(what)) return true; return false; };
                check("no recording is said to be none", waitFor([&] { return says(SaveDialog::tr("There's no recording of this time.")); }, 15000));
                d->grab().save(dir + QStringLiteral("/last-none.png"));
                order(QStringLiteral("full 4"));
                now[0]->setDateTime(QDateTime(when.date(), QTime(14, 32, 12)));
                now[1]->setDateTime(QDateTime(when.date(), QTime(14, 32, 20)));
                d->begin();
                check("and a busy recorder to be busy", waitFor([&] { return says(SaveDialog::tr("The recorder is busy. Close other recordings and try again.")); }, 15000));
            }
            std::printf("%d failure(s)\n", failures);
            QApplication::exit(failures ? 1 : 0);
            return;
        }
        if (part == u"guard") { // what goes wrong sooner or later
            check("this is the pretend recorder", !NvrHttp::readOnly);
            if (NvrHttp::readOnly) {
                QApplication::exit(1);
                return;
            }
            const auto tile = [&] { return live->view(1); };
            order(QStringLiteral("offline 2"));
            check("a camera that goes away is shown so", waitFor([&] { return live->shown() == 3; }, 6000));
            check("and told, once it lasts", waitFor([&] { return w->lastTold().contains(QStringLiteral("Driveway is offline")); }, 8000));
            shot(QStringLiteral("guard-offline"));
            order(QStringLiteral("online 2"));
            check("it comes back by itself", waitFor([&] { return live->shown() == 4 && tile()->hasPicture(); }, 15000) && w->lastTold().contains(QStringLiteral("Driveway is back")));
            // Alerts from a line, and for a camera on another page.
            alerts::Seen heard{-1, 0};
            QObject::connect(w->door(), &DoorWatch::seen, w, [&heard](const alerts::Seen &s) { heard = s; });
            order(QStringLiteral("zone 3"));
            check("a line crossed is understood", waitFor([&] { return heard.channel == 2; }, 5000) && heard.kinds == Detection::Zone);
            live->setLayoutKey(QStringLiteral("pages-2"));
            check("the live page knows whom it shows", live->showsNow(0) && !live->showsNow(3));
            live->setLayoutKey(QStringLiteral("fitted"));
            // Quick changes of day leave no search open at the recorder.
            w->showPlayback(1);
            for (int i = 0; i < 8; ++i) {
                pb->goTo(when.addDays(i % 2 ? 0 : -1));
                waitFor([] { return false; }, 60);
            }
            EventsPage *ev = w->events();
            w->showEvents();
            for (int i = 0; i < 8; ++i) {
                ev->setDay(when.date().addDays(i % 2 ? 0 : -1));
                waitFor([] { return false; }, 45);
            }
            waitFor([] { return false; }, 5000);
            const int open = order(QStringLiteral("count"))["searches"].toInt(-1);
            std::printf("      searches left open: %d\n", open);
            check("every search is closed", open == 0);
            // An unfinished cut of an earlier run is not thrown away unasked.
            const QString old = CutPage::root + QStringLiteral("/cut-1");
            QDir().mkpath(old);
            QFile left(old + QStringLiteral("/cut.json"));
            if (left.open(QIODevice::WriteOnly))
                left.write("{}");
            left.close();
            const auto start = [&](QMessageBox::StandardButton say) {
                bool asked = false;
                QTimer::singleShot(700, w, [&asked, say] {
                    if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                        asked = true;
                        box->button(say)->click();
                    }
                });
                w->openCut({1}, when, when.addSecs(10));
                waitFor([] { return false; }, 900);
                return asked;
            };
            check("a new cut asks about the old one", start(QMessageBox::Cancel) && QFile::exists(left.fileName()) && !w->cut()->isOpen());
            check("which goes only", start(QMessageBox::Ok) && w->cut()->isOpen());
            check("once the new one is there", waitFor([&] { return w->cut()->ready(); }, 30000) && !QFile::exists(old) && CutPage::hasSaved());
            // A cut that gets nothing makes room for the last one again.
            const int pieces = int(w->cut()->edit().pieces().size());
            Camera nobody = w->cameras()[1];
            nobody.channel = 30; // nothing is plugged in there
            const QString none = w->cut()->open({nobody}, when, when.addSecs(10));
            check("a cut without recordings says so", none.isEmpty() && waitFor([&] { return w->toastText().contains(QStringLiteral("no recordings")); }, 20000) && !w->cut()->ready());
            w->showLive();
            w->showCut();
            check("and the last one is still there", w->cut()->ready() && int(w->cut()->edit().pieces().size()) == pieces);
            // Boxes switched on in live view don't start a recording nobody sees.
            w->showPlayback(1);
            pb->setClear(false);
            pb->goTo(when);
            check("a recording plays", waitFor([&] { return pb->playing() == 1; }, 15000));
            w->showLive();
            waitFor([] { return false; }, 1000);
            emit live->boxesChanged(true);
            check("recordings stay off while hidden", !waitFor([&] { return pb->playing() > 0; }, 5000));
            w->showPlayback(1);
            check("and come back with boxes", waitFor([&] { return pb->playing() == 1; }, 15000));
            emit live->boxesChanged(false);
            // Locked settings can be left without the PIN, twice, and still have their first page.
            const auto locks = w->settingsPage();
            locks->setPin(pin::seal(QStringLiteral("4711")));
            w->showLive();
            w->showSettings();
            locks->open(1);
            w->showLive();
            w->showSettings();
            check("locked settings survive being left", locks->locked());
            w->showLive();
            locks->setPin({});
            w->showSettings();
            locks->open(SettingsPage::Program);
            check("and open again", !locks->locked() && std::ranges::any_of(w->findChildren<QPushButton *>(), [&](QPushButton *b) { return b->property("recorder").isValid() && b->isVisibleTo(w); }));
            // Talking to one camera and right after to another; the window waits for neither.
            w->showLive();
            const auto microphone = std::exchange(Talker::microphone, [](int rate, int bytes) -> Talker::Read {
                return [ms = bytes * 500 / rate](QByteArray &to) {
                    QThread::msleep(ulong(ms));
                    to.fill('\7');
                };
            });
            Talker::dry = false; // the pretend recorder has nobody to disturb
            const auto talks = [&] { return waitFor([&] { return live->talker()->state() == Talker::State::Talking; }, 8000); };
            live->maximise(0);
            live->setTalking(true);
            check("talking through a camera", talks());
            QElapsedTimer took;
            took.start();
            live->talker()->close();
            check("ends at once", took.elapsed() < 50);
            live->maximise(1);
            live->setTalking(true);
            check("and goes on with the next", talks());
            live->maximise(-1);
            Talker::dry = true;
            Talker::microphone = microphone;
            // A changed password: one try, not dozens.
            w->showLive();
            waitFor([&] { return live->playing() == 4; }, 15000);
            order(QStringLiteral("password other"));
            waitFor([] { return false; }, 25000);
            check("it says that the password is wrong", w->lastTold().contains(QStringLiteral("password")));
            shot(QStringLiteral("guard-password"));
            bc::Endpoint right = devices::all().first().ep;
            right.password = QStringLiteral("other");
            const int wrong = NvrHttp(right, devices::all().first().cert).read(QStringLiteral("DemoOrder"), {{"line", "count"}}).value["wrong"].toInt(-1);
            std::printf("      sign-ins with the old password: %d\n", wrong);
            check("and doesn't get locked out", wrong >= 1 && wrong <= 2);
            w->showSettings();
            w->settingsPage()->open(SettingsPage::Program);
            for (auto *b : w->findChildren<QPushButton *>())
                if (b->property("recorder").isValid() && b->isVisibleTo(w))
                    b->click();
            waitFor([&] { return shownDialog(QStringLiteral("recorderDialog")) != nullptr; }, 3000);
            if (QDialog *d = shownDialog(QStringLiteral("recorderDialog"))) {
                d->findChildren<QLineEdit *>()[2]->setText(QStringLiteral("other"));
                for (auto *b : d->findChildren<QPushButton *>())
                    if (b->isDefault())
                        b->click();
            }
            waitFor([] { return false; }, 2000);
            w->showLive();
            check("the new one brings it all back", waitFor([&] { return live->playing() == 4; }, 20000));
        }
        if (part == u"ptz") { // PTZ=1 tools/pretend-recorder/try.sh
            check("this is the pretend recorder", !NvrHttp::readOnly);
            if (NvrHttp::readOnly) {
                QApplication::exit(1);
                return;
            }
            const int cam = 3, lens = cam + devices::Lens;
            check("the second lens is a picture of its own", w->cameras().size() == 5 && live->view(lens) && live->view(lens)->hasPicture());
            shot(QStringLiteral("ptz-live"));
            live->maximise(lens);
            check("in Clear, too", waitFor([&] { return live->playing() == 1 && live->view(lens)->hasPicture(); }, 12000));
            PtzPad *pad = live->pad();
            check("with the same controls", waitFor([&] { return pad->usable() && pad->able().focus; }, 10000));
            live->maximise(cam);
            check("as its camera", waitFor([&] { return live->playing() == 1 && pad->usable(); }, 12000));
            const auto fill = [&] { emit pad->menu()->aboutToShow(); };
            const auto press = [&](const QString &name) {
                fill();
                for (QAction *a : pad->menu()->findChildren<QAction *>(name))
                    a->trigger();
            };
            press(QStringLiteral("track"));
            check("tracking goes on", waitFor([&] { return pad->able().tracks.value_or(false); }, 5000));
            press(QStringLiteral("guardHere"));
            check("a home position is kept", waitFor([&] { return pad->able().guard && pad->able().guard->set && pad->able().guard->on; }, 5000));
            press(QStringLiteral("autoFocus"));
            check("autofocus goes off", waitFor([&] { return !pad->able().autoFocus.value_or(true); }, 5000));
            fill();
            if (auto *s = pad->menu()->findChild<QSlider *>(QStringLiteral("focus")))
                s->setValue(120);
            const auto focusNow = [&] {
                const Device d = devices::of(cam);
                NvrHttp http(d.ep, d.cert);
                return ptz::read(http, cam).focusAt;
            };
            waitFor([] { return false; }, 1200);
            check("the focus is set", focusNow() == 120);
            fill();
            for (QAction *a : pad->menu()->actions())
                if (a->text() == PtzPad::tr("New patrol…"))
                    a->trigger();
            QDialog *d = nullptr;
            check("a patrol can be made", waitFor([&] { return (d = w->findChild<QDialog *>(QStringLiteral("patrol"))) && d->isVisible(); }, 3000));
            if (d) {
                d->findChild<QLineEdit *>()->setText(QStringLiteral("Evening"));
                d->grab().save(dir + QStringLiteral("/ptz-patrol.png"));
                for (auto *b : d->findChildren<QPushButton *>())
                    if (d->findChild<QDialogButtonBox *>()->buttonRole(b) == QDialogButtonBox::AcceptRole)
                        b->click();
            }
            check("and is kept", waitFor([&] { return pad->able().patrols.size() == 1 && pad->able().patrols[0].name == u"Evening"; }, 5000));
            fill();
            pad->menu()->adjustSize();
            pad->menu()->grab().save(dir + QStringLiteral("/ptz-menu.png"));
            shot(QStringLiteral("ptz-single"));
            live->maximise(-1);
            w->showPlayback(lens);
            pb->goTo(when);
            check("recordings of the second lens play", waitFor([&] { return pb->hasPicture(); }, 12000));
            pb->setGroups({{1, QStringLiteral("Yard"), {cam}}});
            for (QAction *a : pb->findChild<QMenu *>(QStringLiteral("recordingCameras"))->actions())
                if (a->text() == u"Yard")
                    a->trigger();
            check("in a group a camera brings its second lens", pb->channels() == QList<int>{cam, lens} && waitFor([&] { return pb->playing() == 2; }, 12000));
            w->showLive();
        }
        if (part == u"look") { // the layout list and the sidebar handle, light and dark
            const auto shows = [&](const char *name) { // the theme button
                const QAction *b = w->findChild<QAction *>(QStringLiteral("look"));
                return waitFor([&] { return b->icon().pixmap(40, 40).toImage() == theme::icon(QLatin1StringView(name)).pixmap(40, 40).toImage(); }, 1500);
            };
            w->setTheme(QStringLiteral("light"));
            check("a sun while it is light", shows("light") && !shows("dark"));
            shot(QStringLiteral("look-sun"));
            w->setTheme(QStringLiteral("dark"));
            check("a moon while it is dark", shows("dark"));
            shot(QStringLiteral("look-moon"));
            w->setTheme(QStringLiteral("light"));
            theme::setMode(theme::Mode::Dark); // as if the system had; a hidden desktop has only one look
            emit QGuiApplication::styleHints()->colorSchemeChanged(Qt::ColorScheme::Dark);
            check("also when the system changes it", shows("dark"));
            w->setTheme(QStringLiteral("dark"));
            live->edit();
            live->saveEdit(QStringLiteral("Front of the house"));
            live->setLayoutKey(QStringLiteral("fitted"));
            auto *list = live->findChild<QComboBox *>();
            check("own layouts say so", list->findText(QStringLiteral("Custom: Front of the house")) > 0);
            auto *gone = live->findChild<QToolButton *>(QStringLiteral("deleteLayout"));
            live->setLayoutKey(QStringLiteral("custom:Front of the house"));
            auto *trash = live->findChild<QToolButton *>(QStringLiteral("trashLayout"));
            check("a layout of one's own can be deleted next to the list", waitFor([&] { return trash->isVisible(); }, 1000) && !gone->isVisible() && trash->mapTo(w, QPoint()).x() > list->mapTo(w, QPoint()).x() + list->width() && trash->mapTo(w, QPoint()).x() < list->mapTo(w, QPoint()).x() + list->width() + 20);
            for (const auto &[t, mode] : {std::pair("light", theme::Mode::Light), {"dark", theme::Mode::Dark}}) {
                theme::setMode(mode);
                waitFor([] { return false; }, 700);
                shot(QStringLiteral("look-own-%1").arg(QLatin1StringView(t)));
            }
            const auto answers = [&](QMessageBox::StandardButton b) { // to the question; false if there was none
                bool asked = false;
                QTimer::singleShot(600, w, [&asked, b] {
                    if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                        asked = box->text().contains(QStringLiteral("Front of the house"));
                        box->button(b)->click();
                    }
                });
                trash->click();
                return asked;
            };
            check("saying no keeps it", answers(QMessageBox::No) && list->findText(QStringLiteral("Custom: Front of the house")) > 0 && live->layoutKey() == u"custom:Front of the house");
            check("saying yes doesn't", answers(QMessageBox::Yes) && list->findText(QStringLiteral("Custom: Front of the house")) < 0 && live->layoutKey() == u"fitted");
            check("and ready-made ones have no such button", !trash->isVisible());
            live->edit();
            live->saveEdit(QStringLiteral("Front of the house"));
            live->maximise(first);
            check("nor has an open camera", !trash->isVisible());
            live->maximise(-1);
            check("which goes back to it", trash->isVisible());
            live->edit();
            check("while customizing there's only one", !trash->isVisible());
            waitFor([] { return false; }, 500);
            check("but in there", gone->isVisible() && w->rect().contains(QRect(gone->mapTo(w, QPoint()), gone->size())));
            shot(QStringLiteral("look-editing"));
            live->cancelEdit();
            live->setLayoutKey(QStringLiteral("fitted"));
            live->edit();
            check("nor for ready-made ones", !gone->isVisible());
            live->cancelEdit();
            for (const auto &[t, mode] : {std::pair("light", theme::Mode::Light), {"dark", theme::Mode::Dark}}) {
                theme::setMode(mode);
                w->setSidebar(false);
                waitFor([] { return false; }, 700);
                shot(QStringLiteral("look-%1").arg(QLatin1StringView(t)));
                list->showPopup();
                waitFor([] { return false; }, 500);
                list->view()->window()->grab().save(dir + QStringLiteral("/look-list-%1.png").arg(QLatin1StringView(t)));
                list->hidePopup();
                w->setSidebar(true);
            }
            live->setLayoutKey(QStringLiteral("custom:Front of the house"));
            live->edit();
            QTimer::singleShot(600, w, [] {
                if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                    box->button(QMessageBox::Yes)->click();
            });
            gone->click();
            check("deleting ends editing, too", list->findText(QStringLiteral("Custom: Front of the house")) < 0 && live->editor()->isHidden() && live->layoutKey() == u"fitted");
        }
        if (part == u"two") { // RECORDERS=2 tools/pretend-recorder/try.sh
            const auto all = devices::all();
            check("two recorders", all.size() == 2 && w->cameras().size() == 8 && all[1].name == u"Cabin");
            check("the third is missed, and named", waitFor([&] { return w->unreachable() == QStringList{QStringLiteral("Boathouse")}; }, 40000));
            const int far = 1001; // the second camera of the second recorder
            check("their cameras are told apart", w->cameras()[5].channel == far && w->cameras()[1].channel == 1 && w->cameras()[5].name == u"Driveway (Cabin)");
            check("all play live together", waitFor([&] { return live->playing() == 8; }, 20000));
            waitFor([] { return false; }, 1500);
            shot(QStringLiteral("two-live"));
            {   // the alerts beside them are from both
                RecentAlerts *ra = w->recent();
                RecentAlerts::clock = [] { return QDateTime::fromString(QStringLiteral("2026-12-24T14:40:00"), Qt::ISODate); };
                w->setRecent(true);
                const auto from = [&](int recorder) { return std::count_if(ra->items().begin(), ra->items().end(), [&](const auto &i) { return devices::numberOf(i.channel) == recorder; }); };
                check("recent alerts of both", waitFor([&] { return from(0) == 5 && from(1) == 5; }, 15000));
                check("with a picture from the right one", waitFor([&] { return ra->hasPicture(0) && ra->hasPicture(1); }, 15000));
                waitFor([] { return false; }, 300);
                shot(QStringLiteral("two-recent"));
                w->setRecent(false);
                RecentAlerts::clock = {};
            }
            live->maximise(far);
            check("one of the second opens in Clear", waitFor([&] { return live->playing() == 1 && live->view(far)->videoSize().width() >= 1280; }, 12000));
            const auto dark = [&](int ch) { // the second recorder is set to night
                const QImage i = live->view(ch)->grabFramebuffer().scaled(40, 30, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                int sum = 0;
                for (int y = 0; y < 30; ++y)
                    for (int x = 0; x < 40; ++x)
                        sum += qGray(i.pixel(x, y));
                return sum / 1200;
            };
            waitFor([] { return false; }, 1000);
            const int night = dark(far);
            live->maximise(1);
            waitFor([&] { return live->playing() == 1; }, 12000);
            waitFor([] { return false; }, 1000);
            std::printf("      brightness: %d there, %d here\n", night, dark(1));
            check("from the right recorder", night + 25 < dark(1));
            live->maximise(-1);
            // An event of the second recorder is about its own camera.
            int heard = -1;
            auto watches = w->findChildren<DoorWatch *>();
            check("both are listened to", watches.size() == 3 && std::count_if(watches.begin(), watches.end(), [](DoorWatch *d) { return d->running(); }) == 2);
            for (DoorWatch *d : std::as_const(watches))
                QObject::connect(d, &DoorWatch::seen, w, [&heard](const alerts::Seen &s) { heard = s.channel; });
            std::sort(watches.begin(), watches.end(), [](DoorWatch *a, DoorWatch *b) { return a->number() < b->number(); });
            const QByteArray person = "<body><AlarmEventList><AlarmEvent><channelId>1</channelId><status>none</status><AItype>people</AItype></AlarmEvent></AlarmEventList></body>";
            QList<int> channels;
            for (DoorWatch *d : std::as_const(watches)) {
                d->take(person);
                channels << heard;
            }
            check("events carry the right number", channels == QList<int>({1, 1001, 2001}));
            // Recordings of both side by side.
            w->showPlayback(1);
            pb->showCameras({1, far});
            pb->goTo(when);
            check("recordings of both play together", waitFor([&] { return pb->playing() == 2; }, 15000));
            check("with events of both", waitFor([&] { return pb->detectionCount() > 0; }, 20000));
            waitFor([] { return false; }, 1000);
            shot(QStringLiteral("two-recordings"));
            EventsPage *ev = w->events();
            w->showEvents();
            ev->setDay(when.date());
            check("events of both", waitFor([&] {
                bool a = false, b = false;
                for (const auto &i : ev->list()->items()) {
                    a |= i.channel < 1000;
                    b |= i.channel >= 1000;
                }
                return a && b && ev->loaded();
            }, 30000));
            waitFor([] { return false; }, 2500);
            shot(QStringLiteral("two-events"));
            w->showRecorder(1);
            check("the second recorder's page", waitFor([&] { return w->recorder()->loaded() && w->recorder()->number() == 1; }, 10000));
            waitFor([] { return false; }, 1500);
            shot(QStringLiteral("two-recorder"));
            {   // A bug report, with everything in it that must not get out.
                const Device cabin = devices::get(1);
                logbook::add(QStringLiteral("test"), QStringLiteral("rtsp://admin:%1@127.0.0.1:1/x, Front Yard (Cabin), Backyard, user %1, /home/%2/x").arg(cabin.ep.password, qEnvironmentVariable("USER")));
                w->showAbout();
                waitFor([] { return false; }, 400);
                w->findChild<QPushButton *>(QStringLiteral("report"))->click();
                ReportDialog *d = nullptr;
                check("a report is made", waitFor([&] { return (d = w->findChild<ReportDialog *>()) && d->ready(); }, 20000));
                if (d) {
                    const QString t = d->text();
                    QFile f(dir + QStringLiteral("/report.txt"));
                    if (f.open(QIODevice::WriteOnly))
                        f.write(t.toUtf8());
                    MailCatcher catcher;
                    QDesktopServices::setUrlHandler(QStringLiteral("mailto"), &catcher, "take");
                    d->findChild<QPushButton *>(QStringLiteral("reportMail"))->click();
                    QDesktopServices::unsetUrlHandler(QStringLiteral("mailto"));
                    const QUrl mail = catcher.got;
                    check("it can go by email, and only the report itself is copied", mail.path() == QLatin1StringView(diagnostics::kEmail) && !mail.toString().contains(QStringLiteral(REOSTATION_VERSION)) && QGuiApplication::clipboard()->text() == t);
                    waitFor([] { return false; }, 200);
                    QLabel *told = nullptr;
                    for (auto *l : d->findChildren<QLabel *>())
                        if (l->text().contains(QLatin1StringView(diagnostics::kEmail)))
                            told = l;
                    check("and the address can be read, for those without a mail program", told && told->width() >= told->sizeHint().width());
                    d->grab().save(dir + QStringLiteral("/report.png"));
                    QStringList leaks;
                    for (const QString &x : {QStringLiteral("127.0.0.1"), QStringLiteral("Cabin"), QStringLiteral("Boathouse"), QStringLiteral("Front Yard"), QStringLiteral("Backyard"), QStringLiteral("Driveway"),
                                             cabin.ep.password, QDir::homePath(), QSysInfo::machineHostName(), qEnvironmentVariable("USER"), QStringLiteral("DEMO0")})
                        if (!x.isEmpty() && t.contains(x))
                            leaks << x;
                    for (const QString &x : std::as_const(leaks))
                        std::printf("      leaks: %s\n", qPrintable(x == cabin.ep.password ? QStringLiteral("the password") : x));
                    check("with nothing private in it", leaks.isEmpty());
                    // After a crash, and with none of them in reach, only the settings know the names in the log.
                    diagnostics::State gone;
                    gone.settings.remember(w->reportNames());
                    const QString alone = diagnostics::scrubber(gone).clean(QStringLiteral("Front Yard (Cabin): Person, Backyard, Driveway, Can't reach Boathouse"));
                    std::printf("      %s\n", qPrintable(alone));
                    check("also of devices that can't be asked", !alone.contains(u"Yard") && !alone.contains(u"Cabin") && !alone.contains(u"Back") && !alone.contains(u"Drive") && !alone.contains(u"Boat") && alone.contains(u"Person"));
                    check("and with what helps", t.contains(QStringLiteral(REOSTATION_VERSION)) && t.contains(QStringLiteral("firmware v1.0.0")) && t.contains(QStringLiteral("1920 x 1080")) && t.contains(QStringLiteral("Log")) && t.contains(QStringLiteral("not connected")));
                    d->reject();
                }
            }
            // A setting goes to the recorder it belongs to, and to no other.
            const auto bright = [&](int number) {
                const Device d = devices::get(number);
                NvrHttp http(d.ep, d.cert);
                return http.read(QStringLiteral("GetImage"), {{"channel", devices::base(number) + 1}}).value.value(u"Image").toObject().value(u"bright").toInt();
            };
            const int here = bright(0), there = bright(1);
            {
                NvrHttp http(all[1].ep, all[1].cert);
                for (const auto &g : device::load(http, far, far).groups)
                    if (g.command == u"Image")
                        check("a setting is saved", device::save(http, g, {{"bright", there == 90 ? 91 : 90}}).isEmpty());
            }
            check("on that recorder only", bright(0) == here && bright(1) != there);
            w->showSettings();
            w->settingsPage()->open(SettingsPage::Program);
            waitFor([] { return false; }, 600);
            shot(QStringLiteral("two-settings"));
            w->settingsPage()->open(far);
            check("its cameras have settings", waitFor([&] { return w->settingsPage()->ready() && w->settingsPage()->findChild<QWidget *>(QStringLiteral("scope.table")); }, 10000));
            shot(QStringLiteral("two-camera-settings"));
            w->settingsPage()->open(SettingsPage::Program);
            for (auto *b : w->findChildren<QPushButton *>())
                if (b->property("removeRecorder").isValid() && b->property("removeRecorder").toInt() == 1 && b->isVisibleTo(w))
                    b->click();
            waitFor([] { return false; }, 400);
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                for (auto *b : box->buttons())
                    if (box->buttonRole(b) == QMessageBox::AcceptRole)
                        b->click();
            check("a recorder can be taken out", waitFor([&] { return w->cameras().size() == 4 && devices::all().size() == 1; }, 5000));
            w->showLive();
            check("the rest goes on", waitFor([&] { return live->playing() == 4; }, 15000));
            waitFor([] { return false; }, 600);
            shot(QStringLiteral("two-one-left"));
        }
        if (part == u"care") { // the settings that can do harm, so only on the pretend recorder
            check("this is the pretend recorder", !NvrHttp::readOnly);
            if (NvrHttp::readOnly) {
                QApplication::exit(1);
                return;
            }
            SettingsPage *page = w->settingsPage();
            w->showSettings();
            page->open(SettingsPage::Recorder);
            check("the recorder's page has users and disks", waitFor([&] { return page->ready() && page->care() && page->care()->ready() && !page->care()->users().isEmpty(); }, 15000));
            CarePanel *care = page->care();
            const auto show = [&](QWidget *what, const QString &name) {
                if (auto *area = page->findChild<QScrollArea *>())
                    area->ensureWidgetVisible(what, 0, 200);
                waitFor([] { return false; }, 400);
                shot(name);
            };
            show(care->findChild<QPushButton *>(QStringLiteral("restart")), QStringLiteral("care"));
            // A dialog that is open now; closed ones only go once this test is over.
            const auto dialog = [&](const QString &name) {
                QDialog *d = nullptr;
                waitFor([&] {
                    for (auto *x : w->findChildren<QDialog *>())
                        if (x->isVisible() && (name.isEmpty() || x->objectName() == name))
                            d = x;
                    return d != nullptr;
                }, 3000);
                return d;
            };
            const auto press = [&](QDialog *d, QDialogButtonBox::ButtonRole role) {
                for (auto *b : d->findChildren<QPushButton *>())
                    if (auto *box = d->findChild<QDialogButtonBox *>(); box && box->buttonRole(b) == role)
                        b->click();
            };
            const auto has = [&](const QString &n) { return std::any_of(care->users().begin(), care->users().end(), [&](const care::User &u) { return u.name == n; }); };
            care->findChild<QPushButton *>(QStringLiteral("addUser"))->click();
            if (QDialog *d = dialog(QStringLiteral("newUser")); d) {
                d->findChild<QLineEdit *>(QStringLiteral("name"))->setText(QStringLiteral("frontdesk"));
                d->findChild<QLineEdit *>(QStringLiteral("password"))->setText(QStringLiteral("demo-only"));
                d->findChild<QLineEdit *>(QStringLiteral("again"))->setText(QStringLiteral("demo-onl"));
                auto *box = d->findChild<QDialogButtonBox *>();
                bool off = true;
                for (auto *b : box->buttons())
                    off &= box->buttonRole(b) != QDialogButtonBox::AcceptRole || !b->isEnabled();
                check("two different passwords don't do", off);
                d->grab().save(dir + QStringLiteral("/care-user.png"));
                d->findChild<QLineEdit *>(QStringLiteral("again"))->setText(QStringLiteral("demo-only"));
                press(d, QDialogButtonBox::AcceptRole);
            }
            check("a user is added", waitFor([&] { return has(QStringLiteral("frontdesk")); }, 8000));
            for (auto *b : care->findChildren<QPushButton *>())
                if (b->property("user") == QStringLiteral("frontdesk"))
                    b->click();
            if (QDialog *d = dialog({}); d)
                press(d, QDialogButtonBox::AcceptRole);
            check("and removed", waitFor([&] { return !has(QStringLiteral("frontdesk")) && !care->users().isEmpty(); }, 8000));
            QPushButton *erase = nullptr;
            for (auto *b : care->findChildren<QPushButton *>())
                if (b->property("disk").toInt() == 1)
                    erase = b;
            erase->click();
            if (QDialog *d = dialog(QStringLiteral("eraseDisk")); d) {
                auto *go = d->findChild<QPushButton *>(QStringLiteral("erase"));
                const bool before = go->isEnabled();
                d->findChild<QLineEdit *>()->setText(QStringLiteral("eras"));
                const bool almost = go->isEnabled();
                d->findChild<QLineEdit *>()->setText(QStringLiteral("erase"));
                check("erasing needs the word", !before && !almost && go->isEnabled());
                d->grab().save(dir + QStringLiteral("/care-erase.png"));
                go->click();
            }
            check("the disk is empty then", waitFor([&] {
                for (auto *l : care->findChildren<QLabel *>())
                    if (l->text().contains(QStringLiteral("4.0 TB, 4.0 TB free")) || l->text().contains(QStringLiteral("4,0 TB, 4,0 TB")))
                        return true;
                return false;
            }, 8000));
            care->findChild<QPushButton *>(QStringLiteral("findUpdate"))->click();
            auto *install = care->findChild<QPushButton *>(QStringLiteral("installUpdate"));
            check("an update is found", waitFor([&] { return install->isVisible(); }, 8000));
            install->click();
            if (QDialog *d = dialog({}); d)
                press(d, QDialogButtonBox::AcceptRole);
            check("and runs through", waitFor([&] {
                for (auto *l : care->findChildren<QLabel *>())
                    if (l->text().contains(QStringLiteral("is restarting")))
                        return true;
                return false;
            }, 20000));
            // Restarting one camera. CAMERA=3: that one can be reached by itself, too.
            {
                const auto count = [&] { return order(QStringLiteral("count"))["restarts"].toInt(); };
                const auto ask = [&](int ch) {
                    page->open(ch);
                    waitFor([&] { return page->ready() && page->findChild<QPushButton *>(QStringLiteral("restartCamera")); }, 10000);
                    page->findChild<QPushButton *>(QStringLiteral("restartCamera"))->click();
                };
                ask(3);
                show(page->findChild<QPushButton *>(QStringLiteral("restartCamera")), QStringLiteral("care-restart"));
                QPointer<QDialog> d = dialog(QStringLiteral("restartDialog"));
                check("a recorder that doesn't pass it on: the camera itself is asked", d && count() == 0);
                const int port = devices::all()[0].ep.port;
                const auto direct = [&](const QString &address, const QString &password) {
                    d->findChild<QLineEdit *>(QStringLiteral("address"))->setText(address);
                    for (auto *e : d->findChildren<QLineEdit *>())
                        if (e->echoMode() == QLineEdit::Password)
                            e->setText(password);
                    d->findChild<QPushButton *>(QStringLiteral("restartGo"))->click();
                    const QPointer<QLabel> hint = d->findChild<QLabel *>(QStringLiteral("restartHint"));
                    waitFor([&] { return !hint || !d || !d->isVisible() || (!hint->text().isEmpty() && !hint->text().startsWith(u"Contacting")); }, 10000);
                    return hint && d && d->isVisible() ? hint->text() : QString();
                };
                if (d) {
                    check("its recorder isn't restarted by mistake", direct(QStringLiteral("127.0.0.1"), QStringLiteral("demo")).contains(QStringLiteral("recorder's address"))
                          && direct(QStringLiteral("127.0.0.1:%1").arg(port), QStringLiteral("demo")).contains(QStringLiteral("is a recorder")) && count() == 0);
                    d->grab().save(dir + QStringLiteral("/care-restart-direct.png"));
                    d->reject();
                    ask(1);
                    d = dialog(QStringLiteral("restartDialog"));
                    check("nor another camera", d && direct(QStringLiteral("127.0.0.1:%1").arg(port + 2), QStringLiteral("demo")).contains(QStringLiteral("different camera")));
                    d->reject();
                    ask(3);
                    d = dialog(QStringLiteral("restartDialog"));
                    check("the right one is", d && direct(QStringLiteral("127.0.0.1:%1").arg(port + 2), QStringLiteral("demo")).isEmpty() && w->toastText().contains(QStringLiteral("Backyard is restarting")) && count() == 0);
                }
                order(QStringLiteral("hub"));
                ask(2);
                QDialog *box = dialog(QStringLiteral("restartBox"));
                check("a hub passes it on, after a question", box && count() == 0);
                if (box)
                    press(box, QDialogButtonBox::AcceptRole);
                check("to that camera", waitFor([&] { return count() == 1; }, 8000));
                order(QStringLiteral("hub off"));
            }
            // Hours by day, on the first camera.
            page->open(first);
            check("the camera's page opens", waitFor([&] { return page->ready() && page->findChild<QWidget *>(QStringLiteral("schedule.table.TIMING")); }, 10000));
            QWidget *hours = page->findChild<QWidget *>(QStringLiteral("schedule.table.TIMING"));
            if (hours) {
                auto *kind = hours->findChild<QComboBox *>();
                const int at = kind->findData(QStringLiteral("week"));
                kind->setCurrentIndex(at);
                emit kind->activated(at);
                WeekEditor *week = nullptr;
                waitFor([&] { return (week = w->findChild<WeekEditor *>()) && week->isVisible(); }, 3000);
                check("a week opens", week);
                if (week) {
                    QTest::mouseClick(week->grid(), Qt::LeftButton, {}, week->grid()->dayName(2).center().toPoint());
                    waitFor([] { return false; }, 200);
                    week->grab().save(dir + QStringLiteral("/care-week.png"));
                    const QString wanted = week->table();
                    week->accept();
                    waitFor([] { return false; }, 200);
                    check("one day off is a change", page->changes() == 1 && wanted.count(u'0') == 24 && wanted.mid((int(QLocale().firstDayOfWeek()) + 2) % 7 * 24, 24) == QString(24, u'0'));
                    show(hours, QStringLiteral("care-hours"));
                }
            }
        }
        if (part == u"alerts") { // on a bus with tools/pretend-recorder/desktop.py, which presses every button
        const auto message = [](int channel, const char *status, const char *ai) {
            return "<body><AlarmEventList><AlarmEvent><channelId>" + QByteArray::number(channel) + "</channelId><status>" + status + "</status><AItype>" + ai + "</AItype></AlarmEvent></AlarmEventList></body>";
        };
        AlertSettings *a = w->alertSettings();
        check("the cameras' abilities are known", waitFor([&] { return a->box(first, Detection::Motion) != nullptr; }, 5000));
        w->showSettings();
        waitFor([] { return false; }, 700);
        if (auto *area = a->window()->findChild<SettingsPage *>()->findChild<QScrollArea *>())
            area->ensureWidgetVisible(a, 0, 200);
        waitFor([] { return false; }, 300);
        shot(QStringLiteral("alerts-off"));
        QCheckBox *on = a->findChildren<QCheckBox *>().first();
        if (!on->isChecked())
            on->click();
        for (int kind : {Detection::Person, Detection::Animal})
            if (auto *b = a->box(second, kind); b && !b->isChecked())
                b->click();
        waitFor([] { return false; }, 300);
        shot(QStringLiteral("alerts-on"));
        w->setTray(true);
        check("someone listens", w->door()->running());
        w->showLive();
        waitFor([&] { return live->playing() >= online; }, 15000);
        w->close();
        check("closing goes to the tray", waitFor([&] { return !w->isVisible() && live->playing() == 0; }, 3000));
        w->door()->take(message(second, "none", "vehicle")); // not chosen, unless this person did
        w->door()->take(message(second, "none", "none"));
        waitFor([] { return false; }, 900);
        const bool hidden = !w->isVisible();
        w->door()->take(message(second, "none", "dog_cat"));
#ifdef Q_OS_WIN // one message at a time, and nobody but us to click it
        const auto icon = [&] { // the one that shows it
            for (auto *i : w->findChildren<QSystemTrayIcon *>())
                if (i->isVisible())
                    return i;
            return static_cast<QSystemTrayIcon *>(nullptr);
        };
        const auto alert = [&](int channel, int rest) {
            waitFor([] { return false; }, rest);
            const bool away = !w->isVisible();
            if (auto *i = icon())
                emit i->messageClicked();
            return away && waitFor([&] { return w->isVisible(); }, 4000) && (live->maximised() == channel || pb->channels() == QList<int>{channel});
        };
        check("clicking an alert brings the window back", hidden && alert(second, 1500));
        check("with that camera", waitFor([&] { return live->maximised() == second && live->playing() == 1; }, 10000));
        shot(QStringLiteral("alerts-shown"));
        w->close();
        waitFor([&] { return !w->isVisible(); }, 3000);
        MainWindow::freshMs = 1000;
        const int third = w->cameras()[2].channel;
        if (auto *b = a->box(third, Detection::Person); b && !b->isChecked())
            b->click();
        w->door()->take(message(third, "MD", "people"));
        check("a late click opens the recording", alert(third, 2500) && pb->isVisible());
        MainWindow::freshMs = 30000;
        w->setTray(false); // closing would quit now, but it can be minimized
        w->showLive();
        w->showMinimized();
        waitFor([] { return false; }, 800);
        check("without the tray there's no icon", !icon());
        if (auto *b = a->box(first, Detection::Person); b && !b->isChecked())
            b->click();
        w->door()->take(message(first, "none", "none"));
        w->door()->take(message(first, "MD", "people"));
        check("but one comes with an alert", waitFor([&] { return icon() != nullptr; }, 3000));
        if (auto *i = icon())
            emit i->messageClicked();
        check("and goes with the click", waitFor([&] { return !icon() && !w->isMinimized() && live->maximised() == first; }, 5000));
#else
        QDBusInterface desk(QStringLiteral("io.github.homelabineer.Test"), QStringLiteral("/Test"), QStringLiteral("io.github.homelabineer.Test"));
        const auto told = [&] { return QDBusReply<QString>(desk.call(QStringLiteral("Last"))).value(); };
        check("an alert brings the window back", hidden && waitFor([&] { return w->isVisible(); }, 4000));
        check("with that camera", waitFor([&] { return live->maximised() == second && live->playing() == 1; }, 10000));
        shot(QStringLiteral("alerts-shown"));
        w->close();
        waitFor([&] { return !w->isVisible(); }, 3000);
        w->door()->take(message(second, "MD", "dog_cat")); // still there: no news
        w->door()->take(message(second, "none", "none"));
        w->door()->take(message(second, "MD", "dog_cat")); // again within the minute
        waitFor([] { return false; }, 1500);
        check("the same thing doesn't tell twice", !w->isVisible());
        // With a picture, and a choice.
        desk.call(QStringLiteral("Hold"), true);
        const int other = w->cameras()[3].channel;
        if (auto *b = a->box(other, Detection::Person); b && !b->isChecked())
            b->click();
        w->door()->take(message(other, "MD", "people"));
        check("an alert has a picture", waitFor([&] { return told().contains(w->cameras()[3].name) && told().contains(QStringLiteral("| picture 480x")); }, 8000));
        std::printf("      %s\n", qPrintable(told()));
        QFile::copy(QStringLiteral("/tmp/reostation-test-picture.ppm"), dir + QStringLiteral("/alerts-picture.ppm"));
        check("and offers both", told().contains(QStringLiteral("Live, Recording")));
        desk.call(QStringLiteral("Press"), QStringLiteral("recording"));
        check("its recording opens", waitFor([&] { return w->isVisible() && pb->isVisible() && pb->channels() == QList<int>{other}; }, 5000) && qAbs(pb->now().secsTo(QDateTime::currentDateTime())) < 30);
        w->showLive();
        w->close();
        waitFor([&] { return !w->isVisible(); }, 3000);
        MainWindow::freshMs = 1000;
        const int third = w->cameras()[2].channel;
        if (auto *b = a->box(third, Detection::Person); b && !b->isChecked())
            b->click();
        w->door()->take(message(third, "MD", "people"));
        waitFor([] { return false; }, 2500);
        std::printf("      %s\n", qPrintable(told()));
        desk.call(QStringLiteral("Press"), QStringLiteral("default"));
        check("a late click opens the recording", waitFor([&] { return pb->isVisible() && pb->channels() == QList<int>{third}; }, 5000));
        MainWindow::freshMs = 30000;
        w->showLive();
        w->close();
        waitFor([&] { return !w->isVisible(); }, 3000);
        w->door()->take(message(first, "none", "none"));
        if (auto *b = a->box(first, Detection::Person); b && !b->isChecked())
            b->click();
        w->door()->take(message(first, "MD", "people"));
        waitFor([&] { return told().contains(w->cameras()[0].name); }, 2000);
        desk.call(QStringLiteral("Close"));
        waitFor([] { return false; }, 3000);
        std::printf("      %s\n", qPrintable(told()));
        check("one that was closed stays closed", told().contains(QStringLiteral("no picture")));
        desk.call(QStringLiteral("Hold"), false);
        w->door()->take(message(second, "MD,visitor", "people")); // someone rings
        check("the doorbell does", waitFor([&] { return w->isVisible() && live->playing() >= 1; }, 8000));
        for (const Camera &c : w->cameras())
            if (auto *b = a->box(c.channel, Detection::Animal); b && !b->isChecked())
                b->click();
        w->close();
        waitFor([&] { return !w->isVisible(); }, 3000);
        // The video editor doesn't keep its players in the tray, and goes on where it was with the window.
        {
            const int usually = std::exchange(CutPage::restMs, 1000);
            const auto back = qScopeGuard([usually] { CutPage::restMs = usually; });
            w->toFront();
            CutPage *cut = w->cut();
            check("the editor opens", cut->open({w->cameras()[3]}, when, when.addSecs(5)).isEmpty() && waitFor([&] { return cut->ready(); }, 40000));
            w->showCut();
            waitFor([] { return false; }, 700); // it is being written
            w->close();
            check("in the tray it lets go of its players", waitFor([&] { return !w->isVisible() && !cut->isOpen(); }, 5000));
            w->toFront();
            check("and is there again with the window", waitFor([&] { return w->isVisible() && cut->isVisible() && cut->ready(); }, 5000));
            CutPage::discard();
            w->showLive();
            w->close();
            waitFor([&] { return !w->isVisible(); }, 3000);
        }
        std::printf("      waiting for an animal: type \"play dog\" into the pretend recorder\n");
        std::fflush(stdout);
        std::printf("      an alert from the recorder itself: %s\n", waitFor([&] { return w->isVisible(); }, 20000) ? "yes" : "none came");
#endif
        }
        if (wants("fold")) {
        w->showPlayback(ch);
        waitFor([] { return false; }, 800);
        for (const QSize size : {QSize(1280, 760), QSize(1700, 900)}) {
            w->resize(size);
            waitFor([] { return false; }, 700);
            bool inside = true;
            for (QWidget *b : pb->findChildren<QAbstractButton *>())
                if (b->isVisible())
                    inside &= w->rect().contains(QRect(b->mapTo(w, QPoint()), b->size())) && b->visibleRegion().boundingRect().width() == b->width();
            std::printf("      window is %d x %d\n", w->width(), w->height());
            check("every button of the recordings page is whole", inside);
            shot(QStringLiteral("fold-%1").arg(size.width()));
            w->showEvents();
            waitFor([] { return false; }, 700);
            inside = true;
            for (QWidget *b : w->events()->findChildren<QWidget *>())
                if (b->isVisible() && (qobject_cast<QAbstractButton *>(b) || qobject_cast<QComboBox *>(b)))
                    inside &= w->rect().contains(QRect(b->mapTo(w, QPoint()), b->size())) && b->visibleRegion().boundingRect().width() == b->width();
            check("and of the events page", inside);
            w->showLive();
            live->setFollow(true);
            live->see({first, Detection::Person | Detection::Vehicle | Detection::Animal});
            live->setSound(first);
            waitFor([] { return false; }, 700);
            inside = true;
            for (QWidget *b : live->findChildren<QAbstractButton *>())
                if (b->isVisible() && !b->parentWidget()->objectName().startsWith(u"tileBar"))
                    inside &= w->rect().contains(QRect(b->mapTo(w, QPoint()), b->size())) && b->visibleRegion().boundingRect().width() == b->width();
            check("and of the live page", inside);
            shot(QStringLiteral("fold-live-%1").arg(size.width()));
            live->see({first, 0});
            live->setLayoutKey(QStringLiteral("pages-2"));
            waitFor([] { return false; }, 500);
            inside = true;
            for (QWidget *b : live->findChildren<QAbstractButton *>())
                if (b->isVisible() && !b->parentWidget()->objectName().startsWith(u"tileBar"))
                    inside &= w->rect().contains(QRect(b->mapTo(w, QPoint()), b->size())) && b->visibleRegion().boundingRect().width() == b->width();
            check("and with pages", inside);
            live->setSound(-1);
            live->setLayoutKey(QStringLiteral("fitted"));
            w->showEvents();
            shot(QStringLiteral("fold-events-%1").arg(size.width()));
            w->showPlayback(ch);
        }
        }
        if (wants("split")) {
        w->showPlayback(ch);
        pb->setBoxes(false);
        pb->setClear(false);
        pb->goTo(when);
        waitFor([&] { return pb->hasPicture(); }, 10000);
        const int light = pb->video()->videoSize().width();
        clock.restart();
        pb->setBoxes(true);
        check("boxes bring Clear", waitFor([&] { return pb->video()->videoSize().width() > light; }, 10000));
        check("boxes show", waitFor([&] { return pb->video()->boxCount() > 0; }, 20000));
        shot(QStringLiteral("6-boxes"));
        pb->setClear(false);
        check("Fluent has none", waitFor([&] { return pb->video()->videoSize().width() == light && pb->hasPicture() && !pb->video()->boxCount(); }, 10000));

        // Split screen: every camera that recorded then, at the same moment.
        QList<int> several;
        for (const Camera &c : w->cameras())
            if (c.online)
                several << c.channel;
        clock.restart();
        pb->showCameras(several);
        const auto settled = [&] { // every camera shows its picture or says why not
            for (int c : several)
                if (!pb->video(c)->hasPicture() && (pb->video(c)->message().isEmpty() || pb->video(c)->message().startsWith(u"Load")))
                    return false;
            return pb->playing() > 1;
        };
        waitFor(settled, 12000);
        waitFor([] { return false; }, 1000); // cameras with a gap are found out
        std::printf("      all settled after %lld ms\n", static_cast<long long>(clock.elapsed()));
        const int together = pb->playing();
        std::printf("      %d of %d cameras have a recording then\n", together, int(several.size()));
        check("several recordings play together", together >= 2);
        const auto spread = [&] {
            QDateTime a, b;
            for (int c : several)
                if (const QDateTime t = pb->now(c); t.isValid() && pb->video(c)->hasPicture()) {
                    a = a.isValid() ? qMin(a, t) : t;
                    b = b.isValid() ? qMax(b, t) : t;
                }
            return a.msecsTo(b);
        };
        // They start at their own key frames, seconds apart; those ahead wait for the rest.
        std::printf("      %lld ms apart at first\n", static_cast<long long>(spread()));
        clock.restart();
        check("they line up", waitFor([&] { return spread() < 400; }, 9000));
        qint64 worst = 0;
        for (int i = 0; i < 30; ++i) {
            waitFor([] { return false; }, 300);
            worst = qMax(worst, spread());
        }
        std::printf("      at most %lld ms apart\n", static_cast<long long>(worst));
        check("they stay together", worst < 600);
        shot(QStringLiteral("7-split"));
        QList<int> heard;
        for (int c : several)
            if (pb->audible(c))
                heard << c;
        std::printf("      %d cameras heard at once\n", int(heard.size()));
        check("their sound plays together", heard.size() >= 2);
        if (heard.size() >= 2) {
            pb->setMuted(heard[0], true);
            check("one can be muted alone", waitFor([&] { return !pb->audible(heard[0]) && pb->audible(heard[1]); }, 3000));
            pb->setMuted(heard[0], false);
            check("and heard again", waitFor([&] { return pb->audible(heard[0]); }, 3000));
        }
        clock.restart();
        pb->enlarge(ch);
        check("one of them opens alone", waitFor([&] { return pb->playing() == 1 && pb->video()->videoSize().width() > 0; }, 10000));
        pb->escape();
        const bool back = waitFor([&] { return pb->playing() == together; }, 12000);
        check("and the others come back", back);
        if (!back)
            for (int c : several)
                std::printf("      channel %d: picture %d, at %s, \"%s\"\n", c, pb->video(c)->hasPicture(),
                            qPrintable(pb->now(c).toString(QStringLiteral("HH:mm:ss.zzz"))), qPrintable(pb->video(c)->message()));

        }
        if (wants("cut") || part == u"cut-all") {
        CutPage *cut = w->cut();
        const auto look = [&](const QString &name) { waitFor([] { return false; }, 700); shot(name); };
        w->showPlayback(ch);
        // With pictures of an earlier run in the folder, the recorder is left alone.
        if (!cut->restore()) {
            QList<int> two{ch};
            for (const Camera &c : w->cameras())
                if (c.online && c.channel != ch && (two.size() < 3 || part == u"cut-all"))
                    two << c.channel;
            pb->showCameras(two);
            clock.restart();
            w->openCut(two, when, when.addSecs(30));
            look(QStringLiteral("9-fetching"));
            check("footage arrives", waitFor([&] { return cut->ready(); }, 100000));
        } else {
            w->showCut();
            while (cut->edit().canUndo())
                cut->edit().undo();
        }
        for (const Footage &f : cut->footage())
            std::printf("      channel %d: %.1f s, %d x %d, %.1f pictures/s, sound %d, %d stretch(es)\n", f.channel, f.seconds, f.size.width(), f.size.height(), f.fps, f.sound, int(f.clock.stretches().size()));
        check("filmstrips appear", waitFor([&] { return cut->stripsReady(); }, 40000));
        Edit &e = cut->edit();
        const auto all = cut->footage();
        const int one = all.first().channel, last = all.last().channel;
        e = Edit(e.footage(), {when.toMSecsSinceEpoch(), when.addSecs(30).toMSecsSinceEpoch()}, all.size() > 1 ? int(Edit::All) : one);
        cut->applied();
        cut->seek(when.toMSecsSinceEpoch());
        const auto still = [&] {
            for (const Footage &f : all)
                if (cut->video(f.channel)->seeking() || !cut->video(f.channel)->hasPicture())
                    return false;
            return true;
        };
        const auto off = [&](int c) { // ms between the picture and the line
            for (const Footage &f : all)
                if (f.channel == c)
                    if (const auto us = f.find(cut->playhead()))
                        return std::abs(cut->video(c)->position() * 1000 - double(*us) / 1000);
            return 1e9;
        };
        check("pictures show", waitFor(still, 8000));
        waitFor([] { return false; }, 500);
        for (const Footage &f : all) { // sound alone counts as playing, so look
            const QImage i = cut->video(f.channel)->grabFramebuffer();
            int bright = 0;
            for (int k = 1; k < 20; ++k)
                bright = std::max(bright, qGray(i.pixel(i.width() * k / 20, i.height() / 2)));
            check("and are not black", bright > 30);
        }
        look(QStringLiteral("9-cut"));
        const qint64 t0 = when.toMSecsSinceEpoch();
        clock.restart();
        cut->seek(t0 + 12345);
        waitFor(still, 3000);
        std::printf("      picture is %.0f ms from the line\n", off(one));
        check("exact picture", off(one) < 110);
        const double before = cut->video(one)->position();
        QTest::keyClick(cut, Qt::Key_Period);
        waitFor([&] { return still() && cut->video(one)->position() != before; }, 3000);
        const double stepped = cut->video(one)->position() - before;
        std::printf("      one step is %.0f ms\n", stepped * 1000);
        check("steps one picture", stepped > 0.01 && stepped < 0.15);
        cut->seek(t0 + 8000);
        QTest::keyClick(cut, Qt::Key_S);
        cut->seek(t0 + 20000);
        QTest::keyClick(cut, Qt::Key_S);
        check("splits", e.pieces().size() == 3);
        cut->seek(t0 + 15000);
        QTest::keyClick(cut, Qt::Key_Delete);
        check("removes the middle", e.length() == 18000 && cut->playhead() == t0 + 20000);
        if (all.size() > 1) {
            const int row = cut->lanes()->rowOf(last);
            QTest::mouseClick(cut->lanes(), Qt::LeftButton, {}, QPoint(int(cut->lanes()->xOf(t0 + 25000)), int(cut->lanes()->laneRect(row).center().y())));
            check("a click switches the camera", e.pieces()[2].channel == last && cut->showing() == last);
        }
        look(QStringLiteral("9-cut-done"));
        const auto changed = e.pieces();
        QTest::keySequence(cut, QKeySequence::Undo);
        check("undo", e.pieces() != changed);
        QTest::keySequence(cut, QKeySequence::Redo);
        check("redo", e.pieces() == changed);
        {   // Zoom the last part with the wheel, and see that it is what the video will show.
            cut->seek(t0 + 25000);
            waitFor(still, 3000);
            MpvWidget *v = cut->video(cut->showing());
            const auto untouched = e.pieces();
            const QPointF at(v->width() * 0.7, v->height() * 0.4);
            for (int i = 0; i < 4; ++i) {
                QWheelEvent wheel(at, v->mapToGlobal(at), {}, {0, 120}, Qt::NoButton, {}, Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(v, &wheel);
            }
            const double by = e.pieces()[2].zoom();
            std::printf("      zoomed %.2f times\n", by);
            check("the wheel zooms this part only", by > 2.2 && by < 2.7 && e.pieces()[0].zoom() == 1);
            waitFor([] { return false; }, 1000);
            const double shape = double(v->width()) / v->height(), video = double(v->videoSize().width()) / v->videoSize().height();
            check("the picture keeps its shape", std::abs(shape / video - 1) < 0.01);
            look(QStringLiteral("9-cut-zoom"));
            // The saved picture next to the one on screen.
            const QString one = dir + QStringLiteral("/zoom.mp4");
            QFile::remove(one);
            movie::Plan plan = cut->plan();
            Edit brief({t0 + 25000, t0 + 26000}, {t0 + 25000, t0 + 26000}, e.pieces()[2].channel);
            brief.setView(0, e.pieces()[2].view);
            plan.edit = brief;
            movie::render(plan, one, [](double) { return true; });
            VideoSource made(one);
            const auto pic = movie::thumbnail(made, 0, 180);
            const QImage saved = QImage(reinterpret_cast<const uchar *>(pic.rgb.constData()), pic.width, pic.height, pic.width * 3, QImage::Format_RGB888).convertToFormat(QImage::Format_Grayscale8);
            const QSizeF inside = v->videoSize().scaled(QSize(pic.width, pic.height), Qt::KeepAspectRatio);
            const QImage seen = v->grabFramebuffer().scaled(inside.toSize(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
            const int dx = (pic.width - seen.width()) / 2, dy = (pic.height - seen.height()) / 2;
            // At this size the window's own shape can move it by a pixel; more would be a mistake.
            double least = 255;
            int n = 0;
            for (int sy = -1; sy <= 1; ++sy)
                for (int sx = -1; sx <= 1; ++sx) {
                    double sum = 0;
                    n = 0;
                    for (int y = 20; y < seen.height() - 20; y += 2)
                        for (int x = 20; x < seen.width() - 20; x += 2, ++n)
                            sum += std::abs(qGray(seen.pixel(x, y)) - qGray(saved.pixel(x + dx + sx, y + dy + sy)));
                    least = qMin(least, sum / qMax(1, n));
                }
            saved.save(dir + QStringLiteral("/zoom-saved.png"));
            seen.save(dir + QStringLiteral("/zoom-seen.png"));
            std::printf("      saved and seen differ by %.1f of 255\n", least);
            check("the saved video shows the same", n > 1000 && least < 9.5);
            QTest::keySequence(cut, QKeySequence::Undo);
            check("one undo takes the zoom back", e.pieces() == untouched);
            pinch(v, at, QList<double>(100, 0.008));
            check("so does a slow pinch", e.pieces()[2].zoom() > 2 && e.pieces()[0].zoom() == 1);
            QTest::keySequence(cut, QKeySequence::Undo);
            check("which is one step to undo", e.pieces() == untouched);
            QTest::keyClick(cut, Qt::Key_Z);
            check("Z zooms, too", e.pieces()[2].zoom() == 2);
            QTest::keyClick(cut, Qt::Key_Z);
            check("and back out", e.pieces()[2].zoom() == 1);
        }
        for (const QSize size : {QSize(1280, 760), QSize(1700, 900)}) {
            QTest::keyClick(cut, Qt::Key_Z);
            const QSize was = w->size();
            w->setSidebar(true);
            w->resize(size);
            waitFor([] { return false; }, 700);
            bool inside = true;
            for (QWidget *b : cut->findChildren<QAbstractButton *>())
                if (b->isVisible())
                    inside &= w->rect().contains(QRect(b->mapTo(w, QPoint()), b->size())) && b->visibleRegion().boundingRect().width() == b->width();
            std::printf("      window is %d x %d\n", w->width(), w->height());
            check("every button of the cut page is whole", inside && w->width() < size.width() + 60); // other fonts may need a little more
            shot(QStringLiteral("9-cut-%1").arg(size.width()));
            QTest::keyClick(cut, Qt::Key_Z);
            w->resize(was);
            waitFor([] { return false; }, 400);
        }
        // Playing across the hole, never showing what was removed.
        cut->seek(t0 + 5000);
        QElapsedTimer run;
        cut->setPlaying(true);
        run.start();
        bool inside = false;
        double worst = 0;
        int counted = 0;
        waitFor([&] {
            const qint64 t = cut->playhead();
            inside = inside || (t > t0 + 8000 && t < t0 + 20000);
            bool settled = run.elapsed() > 1500 && still();
            for (const Footage &f : all)
                settled = settled && !cut->video(f.channel)->isPaused();
            if (settled && std::abs(t - t0 - 8000) > 700 && t < t0 + 28000) {
                for (const Footage &f : all)
                    worst = std::max(worst, off(f.channel));
                ++counted;
            }
            return !cut->isPlaying();
        }, 25000);
        std::printf("      13 s played in %.1f s, cameras at most %.0f ms off (%d looks)\n", double(run.elapsed()) / 1000, worst, counted);
        check("plays to the end and skips the hole", !cut->isPlaying() && !inside && run.elapsed() > 12000 && run.elapsed() < 18000);
        check("cameras stay together", counted > 20 && worst < 700);
        const QString base = dir + QStringLiteral("/saved-") + QDateTime::currentDateTime().toString(QStringLiteral("HHmmss"));
        for (bool movie : {false, true}) {
            CutSave d(cut->plan(), movie, base, w);
            QString saved;
            QObject::connect(&d, &CutSave::saved, &d, [&](const QString &s) { saved = s; });
            d.titleEdit()->setText(QStringLiteral("Self test"));
            d.show();
            waitFor([] { return false; }, 300);
            d.grab().save(dir + (movie ? QStringLiteral("/9-save-movie.png") : QStringLiteral("/9-save-originals.png")));
            clock.restart();
            d.begin();
            check(movie ? "saves one video" : "saves the originals", waitFor([&] { return !saved.isEmpty(); }, 90000));
        }
        const auto files = QDir(base).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        const auto found = files.isEmpty() ? QStringList() : QDir(files.first().filePath()).entryList(QDir::Files);
        for (const QString &f : found)
            std::printf("      %s\n", qPrintable(f));
        check("all files are there", found.size() == 2 * all.size() + 1);
        for (const char *t : {"light", "dark"}) {
            w->setTheme(QString::fromLatin1(t));
            look(QStringLiteral("9-cut-") + QString::fromLatin1(t));
        }
        w->showLive();
        w->showCut();
        check("comes back as it was", cut->edit().pieces() == changed);
        }
        if (wants("look")) {
        w->showRecorder();
        check("the recorder says how it is", waitFor([&] { return w->recorder()->loaded() && !w->loadText().isEmpty(); }, 12000));
        waitFor([] { return false; }, 5000);
        QList<int> three;
        for (const Camera &c : w->cameras())
            if (c.online && three.size() < 3)
                three << c.channel;
        for (const char *t : {"light", "dark"}) {
            const QString name = QString::fromLatin1(t);
            w->setTheme(name);
            w->showRecorder();
            waitFor([] { return false; }, 400);
            shot(QStringLiteral("8-recorder-") + name);
            w->showPlayback(-1);
            pb->showCameras(three);
            clock.restart();
            pb->goTo(when);
            check("recordings in this look", waitFor([&] { return pb->playing() >= 2; }, 12000));
            waitFor([] { return false; }, 1500);
            check("and they keep playing", pb->playing() >= 2);
            shot(QStringLiteral("8-split-") + name);
            w->showLive();
            clock.restart();
            check("live in this look", waitFor([&] { return live->playing() >= online; }, 15000));
            shot(QStringLiteral("8-live-") + name);
        }
        }
        if (wants("save")) {
        w->showPlayback(ch);
        pb->goTo(when);

        SaveDialog d(w->cameras(), {ch}, when, when.addSecs(10), dir + QStringLiteral("/clips-") + QDateTime::currentDateTime().toString(QStringLiteral("HHmmss")), w);
        QString saved;
        QObject::connect(&d, &SaveDialog::saved, &d, [&](const QString &s, const QString &) { saved = s; });
        d.titleEdit()->setText(QStringLiteral("Self test"));
        d.show();
        waitFor([] { return false; }, 400);
        d.grab().save(dir + QStringLiteral("/4-save.png"));
        clock.restart();
        d.begin();
        check("saves a clip", waitFor([&] { return !saved.isEmpty(); }, 20000));
        check("live video is off while hidden", w->live()->playing() == 0);
        // Closing videos mid-frame has crashed graphics drivers, so do a lot of it.
        for (int i = 0; i < 24; ++i) {
            w->playback()->goTo(when.addSecs(i * 97));
            waitFor([] { return false; }, i % 3 ? 300 + i % 4 * 100 : 1800);
        }
        check("survives quick jumping", waitFor([&] { return w->playback()->hasPicture(); }, 10000));
        w->showLive();
        for (int i = 0; i < 12; ++i) {
            waitFor([] { return false; }, 500 + i % 3 * 300);
            w->live()->maximise(i % 2 ? -1 : w->cameras()[i / 2 % w->cameras().size()].channel);
        }
        check("live video comes back", waitFor([&] { return w->live()->playing() >= 1; }, 15000));
        }
        std::printf("%d failure(s)\n", failures);
        QApplication::exit(failures ? 1 : 0);
    });
}

#include "SelfTest.moc"
