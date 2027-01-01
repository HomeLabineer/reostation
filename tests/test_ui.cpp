// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "AlertList.h"
#include "AlertSettings.h"
#include "CutLanes.h"
#include "Help.h"
#include "OnlyOne.h"
#include <QCheckBox>
#include "EventList.h"
#include "EventStore.h"
#include "RecentAlerts.h"
#include "Sidebar.h"
#include "CameraPick.h"
#include <QMenu>
#include "LayoutEditor.h"
#include "DayCalendar.h"
#include "PinLock.h"
#include "SettingsPage.h"
#include <QLineEdit>
#include <QTemporaryDir>
#include "SaveDialog.h"
#include "PastPictures.h"
#include "Theme.h"
#include "Timeline.h"
#include "Autostart.h"
#include "GroupingSettings.h"
#include "Groups.h"
#include "Settings.h"
#include "Devices.h"
#include "WeekEditor.h"
#include "ZoneEditor.h"
#include <QScrollBar>
#include <QSignalSpy>
#include <QHBoxLayout>
#include <QPushButton>
#include <QToolButton>
#include "DoorWatch.h"
#include "RecorderPage.h"
#include "RecordingFeed.h"
#include "Talker.h"
#include <QTcpServer>
#include <QThreadPool>
#ifdef Q_OS_WIN
#include <winsock2.h>
#undef near // names from the days of 16 bits
#undef far
#undef small
#else
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <QLocalSocket>
#include <QWheelEvent>
#include <QtTest>
#include <thread>

// An address where connecting never gets an answer, like that of a device that is switched off: a full
// queue on this computer, from which nobody is ever taken.
struct Unreachable {
    QList<int> fds;
    bc::Endpoint ep;
#ifdef Q_OS_WIN // refuses at once when the queue is full, so an address that belongs to nobody
    Unreachable()
    {
        ep.host = QStringLiteral("192.0.2.1");
        ep.port = 9000;
        ep.password = QStringLiteral("demo");
    }
#else
    Unreachable()
    {
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t n = sizeof a;
        fds << ::socket(AF_INET, SOCK_STREAM, 0);
        ::bind(fds[0], reinterpret_cast<sockaddr *>(&a), n);
        ::listen(fds[0], 0);
        ::getsockname(fds[0], reinterpret_cast<sockaddr *>(&a), &n);
        for (int i = 0; i < 4; ++i) {
            fds << ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
            ::connect(fds.last(), reinterpret_cast<sockaddr *>(&a), n);
        }
        ep.host = QStringLiteral("127.0.0.1");
        ep.port = ntohs(a.sin_port);
        ep.password = QStringLiteral("demo");
    }
    ~Unreachable() { for (int fd : fds) ::close(fd); }
#endif
};

#ifdef Q_OS_WIN
static void hangUp(qintptr s) { ::closesocket(SOCKET(s)); }
static bool hungUp(qintptr s) // by the other side
{
    char b[256];
    u_long now = 1;
    ::ioctlsocket(SOCKET(s), FIONBIO, &now);
    int n;
    while ((n = ::recv(SOCKET(s), b, sizeof b, 0)) > 0) { }
    return n == 0 || ::WSAGetLastError() != WSAEWOULDBLOCK;
}
#else
static void hangUp(qintptr s) { ::close(int(s)); }
static bool hungUp(qintptr s)
{
    char b[256];
    ssize_t n;
    while ((n = ::recv(int(s), b, sizeof b, MSG_DONTWAIT)) > 0) { }
    return n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK);
}
#endif

// Takes every connection and never says a word. Counts how many were open at the same time.
class Silent : public QTcpServer
{
public:
    QList<qintptr> open;
    int most = 0, all = 0;
    bc::Endpoint ep;
    Silent()
    {
        listen(QHostAddress::LocalHost);
        ep.host = QStringLiteral("127.0.0.1");
        ep.port = serverPort();
        ep.password = QStringLiteral("demo");
    }
    ~Silent() override { for (qintptr s : open) hangUp(s); }
    int count()
    {
        open.removeIf([](qintptr s) {
            const bool gone = hungUp(s);
            if (gone)
                hangUp(s);
            return gone;
        });
        return int(open.size());
    }

protected:
    void incomingConnection(qintptr fd) override
    {
        count();
        open << fd;
        ++all;
        most = qMax(most, int(open.size()));
    }
};

// Each of these has a connection of its own, and is stopped on the window's thread.
static QList<std::pair<const char *, std::function<std::shared_ptr<void>(const bc::Endpoint &)>>> connected()
{
    return {
        {"load", [](const auto &ep) { auto m = std::make_shared<RecorderMonitor>(); m->start(ep); return m; }},
        {"events", [](const auto &ep) { auto d = std::make_shared<DoorWatch>(); d->start(ep); return d; }},
        {"talk", [](const auto &ep) { auto t = std::make_shared<Talker>(); t->start(ep, 0); return t; }},
        {"video", [](const auto &ep) { auto f = std::make_shared<RecordingFeed>(); f->startLive(ep, Camera{0, "Door", {}, true}); return f; }},
    };
}

class TestUi : public QObject
{
    Q_OBJECT
    const QDate day{2025, 3, 12};
private slots:
    void groupsOfCameras()
    {
        QList<CameraGroup> all;
        const int front = groups::put(all, "  Front of   house ", {0, 1, 1002}), back = groups::put(all, "Back & yard", {3});
        QVERIFY(front != back && all.size() == 2 && all[0].name == "Front of house");
        QCOMPARE(groups::put(all, "FRONT of house", {0, 1}), front); // the same one, with other cameras
        QVERIFY(all.size() == 2 && all[0].name == "FRONT of house" && all[0].cameras == (QSet<int>{0, 1}));
        groups::put(all, "front of house", {0, 1, 1002, 1003});
        QVERIFY(groups::named(all, " front of house ") && !groups::named(all, "front"));

        // Only what is there now counts, and a second lens goes with its camera.
        Camera a, b, lens;
        a.channel = 0;
        b.channel = 3;
        lens.channel = devices::Lens;
        QCOMPARE(groups::there(all[0], {a, b, lens}), QSet<int>{0});
        QVERIFY(groups::there(all[0], {b}).isEmpty());

        // Kept in the settings, whatever the names have in them.
        QTemporaryDir dir;
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        Settings s = Settings::load();
        QVERIFY(s.groups.isEmpty());
        all[1].name = "Back, yard; \"100%\" / 2 = é";
        s.groups = all;
        s.save();
        QCOMPARE(Settings::load().groups, all);
        s.groups.removeFirst();
        s.save();
        QVERIFY(Settings::load().groups.size() == 1 && Settings::load().groups[0].id == back);

        QVERIFY(s.previews && s.dayColumn);
        s.previews = s.dayColumn = false;
        s.save();
        QVERIFY(!Settings::load().previews && !Settings::load().dayColumn);

        // Clocks that are wrong, as on a dial: also where summer time begins or ends on the way.
        const QDateTime noon(QDate(2026, 7, 10), QTime(12, 0));
        QCOMPARE(devices::moved(noon, 0), noon);
        QCOMPARE(devices::moved(noon, -190 * 86400), QDateTime(QDate(2026, 1, 1), QTime(12, 0)));
        QCOMPARE(devices::moved(QDateTime(QDate(2026, 1, 1), QTime(12, 0)), 190 * 86400), noon);

        // A report leaves names out also while the cameras they belong to can't be reached, and after they were changed.
        s.remember({"Front Porch", "Barn", ""});
        s.remember({"Barn", "Old Mill"});
        QCOMPARE(s.reportNames, QStringList({"Front Porch", "Barn", "Old Mill"}));
        s.save();
        QCOMPARE(Settings::load().reportNames, s.reportNames);
        for (int i = 0; i < 400; ++i)
            s.remember({QString("Camera %1").arg(i)});
        QVERIFY(s.reportNames.size() == 300 && s.reportNames.last() == "Camera 399");

        // A recorder is removed.
        groups::forget(all, 1);
        QVERIFY(all.size() == 2 && all[0].cameras == (QSet<int>{0, 1}));
        groups::forget(all, 0);
        QVERIFY(all.isEmpty());

        layouts::State l;
        l.group = 7;
        QVERIFY(l.save(dir.filePath("layouts.json")));
        QCOMPARE(layouts::State::load(dir.filePath("layouts.json")).group, 7);
    }

    // The help, from the files themselves: what the app can't read, nobody would see.
    void versionButton() // tools/badges.py was run after the version changed
    {
        QFile f(QStringLiteral(SOURCE_DIR "/docs/images/badges/version.svg")), made(QStringLiteral(SOURCE_DIR "/CMakeLists.txt"));
        QVERIFY(f.open(QIODevice::ReadOnly) && made.open(QIODevice::ReadOnly));
        const auto m = QRegularExpression(QStringLiteral("project\\(reostation VERSION ([\\d.]+)")).match(QString::fromUtf8(made.readAll()));
        QVERIFY(m.hasMatch() && f.readAll().contains("version: " + m.captured(1).toUtf8() + ' '));
    }
    void helpFiles()
    {
        const QString folder = QStringLiteral(SOURCE_DIR "/docs/help/");
        const auto text = [&](const QString &name) { QFile f(folder + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        QStringList listed;
        for (const auto &g : help::readGroups(text("README.md")))
            listed << g.topics;
        QStringList there = QDir(folder).entryList({"*.md"}, QDir::Files);
        there.removeAll("README.md");
        QStringList names = listed;
        for (QString &n : names)
            n += ".md";
        names.sort();
        there.sort();
        QCOMPARE(names, there); // each in the list, once
        static const QRegularExpression link("\\]\\(([^)]+)\\)");
        for (const QString &id : std::as_const(listed)) {
            const QString all = text(id + ".md");
            const help::Topic t = help::read(id, all);
            QVERIFY2(!t.title.isEmpty() && !t.summary.isEmpty() && !t.brief.isEmpty(), qPrintable(id));
            const auto count = [&](help::Block::Kind k) { return std::count_if(t.brief.begin(), t.brief.end(), [k](const auto &b) { return b.kind == k; }); };
            QVERIFY2(count(help::Block::Step) <= 6 && count(help::Block::Point) <= 4, qPrintable(id + " is too long for the panel"));
            for (auto m = link.globalMatch(all); m.hasNext();) {
                const QString to = m.next().captured(1);
                QVERIFY2(QFile::exists(folder + to), qPrintable(id + " links to " + to));
            }
            QVERIFY2(all.count("**") % 2 == 0 && all.count('`') % 2 == 0, qPrintable(id));
        }
        QCOMPARE(help::html("Click **Save & go** or `Ctrl+S`, see [Clips](clips.md) <x>"),
                 QString("Click <b>Save &amp; go</b> or <b>Ctrl+S</b>, see <a href=\"clips\">Clips</a> &lt;x&gt;"));
        QCOMPARE(help::plain("**A** [b](c.md) `d`"), QString("A b d"));
    }

    void labelsStayInTheirCorner()
    {
        const QSize label(100, 20);
        for (const QSize &s : {QSize(400, 200), QSize(1600, 900)}) {
            QCOMPARE(layouts::labelRect(s, label, {0, 0}).topLeft(), QPoint(8, 8));
            const QRect r = layouts::labelRect(s, label, {1, 1});
            QCOMPARE(s.width() - r.x() - 100, 8);
            QCOMPARE(s.height() - r.y() - 20, 8);
            QCOMPARE(layouts::labelRect(s, label, layouts::labelPlace(s, label, {60, 90})).topLeft(), QPoint(60, 90));
        }
        QCOMPARE(layouts::labelRect({50, 10}, label, {1, 1}).topLeft(), QPoint(8, 8)); // no room at all
        QTemporaryDir dir;
        layouts::State s;
        s.labels[3] = {0.25, 1};
        QVERIFY(s.save(dir.filePath("l.json")));
        QCOMPARE(layouts::State::load(dir.filePath("l.json")).labels, s.labels);
    }
    void layoutsCanHavePages()
    {
        QCOMPARE(layouts::perPage(layouts::pagesKey(4)), 4);
        QCOMPARE(layouts::perPage("grid"), 0);
        QCOMPARE(layouts::perPage("pages-x"), 0);
        QCOMPARE(layouts::chunks({1, 2, 3, 4, 5}, 2), (QList<QList<int>>{{1, 2}, {3, 4}, {5}}));
        QTemporaryDir dir;
        layouts::State s;
        s.turn = 20;
        s.timeline = true;
        s.zooms = {{3, QRectF(0.25, 0.5, 0.5, 0.5)}, {4, QRectF(0.9, 0, 0.5, 0.5)}}; // the second one makes no sense
        s.put({"Mine", {{1, QRectF(0, 0, 1, 1)}}, 1.5, {{{2, QRectF(0, 0, 0.5, 1)}, {3, QRectF(0.5, 0, 0.5, 1)}}, {{1, QRectF(0, 0, 0.5, 0.5)}}}});
        s.put({"Plain", {{1, QRectF(0, 0, 1, 1)}}, 0});
        QVERIFY(s.save(dir.filePath("l.json")));
        const auto t = layouts::State::load(dir.filePath("l.json"));
        QCOMPARE(t.turn, 20);
        QVERIFY(t.timeline);
        QCOMPARE(t.zooms, (QHash<int, QRectF>{{3, QRectF(0.25, 0.5, 0.5, 0.5)}}));
        QCOMPARE(t.find("Mine")->pages(), s.find("Mine")->pages());
        QCOMPARE(t.find("Mine")->pages().size(), 3);
        QCOMPARE(t.find("Plain")->pages().size(), 1);
    }
    void largestPlaceGoesToOne()
    {
        const QList<Placement> page{{1, QRectF(0, 0, 0.3, 0.3)}, {2, QRectF(0.3, 0, 0.7, 0.7)}, {3, QRectF(0, 0.3, 0.3, 0.3)}};
        auto now = layouts::enlarge(page, 3);
        QCOMPARE(now, (QList<Placement>{{1, page[0].rect}, {3, page[1].rect}, {2, page[2].rect}}));
        QCOMPARE(layouts::enlarge(page, 2), page);
        now = layouts::enlarge(page, 9); // isn't in this layout
        QCOMPARE(now, (QList<Placement>{{1, page[0].rect}, {9, page[1].rect}, {3, page[2].rect}}));
        QVERIFY(layouts::enlarge({}, 1).isEmpty());
    }
    void labelsCanBeDragged()
    {
        LayoutEditor e;
        e.resize(1000, 500);
        e.setNames({{1, "Porch"}, {2, "Drive"}});
        e.setTiles({{1, QRectF(0, 0, 0.5, 0.5)}, {2, QRectF(0.5, 0, 0.5, 0.5)}});
        const auto before = e.tiles();
        QSignalSpy moved(&e, &LayoutEditor::labelsChanged);
        const auto drag = [&](int ch, QPointF by, Qt::KeyboardModifiers m = {}) {
            const QPointF a = e.labelRect(ch).center(), b = a + by;
            QTest::mousePress(&e, Qt::LeftButton, m, a.toPoint());
            QMouseEvent move(QEvent::MouseMove, b, e.mapToGlobal(b), Qt::NoButton, Qt::LeftButton, m);
            QCoreApplication::sendEvent(&e, &move);
            QTest::mouseRelease(&e, Qt::LeftButton, m, b.toPoint());
        };
        drag(2, {900, 900}); // stops at its own picture's corner
        QCOMPARE(e.labels().value(2), QPointF(1, 1));
        QVERIFY(QRectF(500, 0, 500, 250).contains(e.labelRect(2)));
        drag(1, {30, 40}, Qt::AltModifier);
        QVERIFY(qAbs(e.labelRect(1).x() - 39) < 2 && qAbs(e.labelRect(1).y() - 49) < 2);
        drag(1, {-25, -35}); // near the corner again: snaps to it
        QCOMPARE(e.labels().value(1), QPointF(0, 0));
        QCOMPARE(moved.size(), 3);
        for (const Placement &p : before)
            QVERIFY(e.tiles().contains(p)); // the cameras stayed
    }
    void pinOpensTheSettings()
    {
        QVERIFY(pin::valid("1234") && !pin::valid("123") && !pin::valid("12a4") && !pin::valid("1234567890123"));
        const QString s = pin::seal("4711");
        QVERIFY(!s.contains("4711") && s != pin::seal("4711"));
        QVERIFY(pin::fits("4711", s) && !pin::fits("4712", s) && !pin::fits("", s) && !pin::fits("4711", ""));
        PinLock l;
        l.setSealed(s);
        l.setPassword("recorder");
        QSignalSpy open(&l, &PinLock::opened);
        auto *e = l.findChild<QLineEdit *>();
        const auto type = [&](const char *t) { e->setText(t); QTest::keyClick(e, Qt::Key_Return); };
        type("");
        type("0000");
        QCOMPARE(open.size(), 0);
        type("4711");
        type("recorder");
        QCOMPARE(open.size(), 2);
        for (int i = 0; i < 5; ++i)
            type("0000");
        QVERIFY(!e->isEnabled()); // has to wait now
        l.reset();
        type("4711");
        QCOMPARE(open.size(), 2);
    }
    void lockedSettingsKeepTheirPage()
    {
        devices::set({0, {QStringLiteral("127.0.0.1"), 9, QStringLiteral("admin"), QStringLiteral("x"), 9}, {}, QStringLiteral("Recorder")});
        const auto undo = qScopeGuard([] { devices::remove(0); });
        QPointer<QWidget> program = new QWidget;
        SettingsPage page(program);
        page.setPin(pin::seal("4711"));
        Camera c;
        c.channel = 0;
        c.name = QStringLiteral("Porch");
        c.online = true;
        page.setCameras({c});
        page.lock();
        page.open(0); // from the camera's menu
        QCOMPARE(page.opened(), 0);
        QVERIFY(page.leave()); // without the PIN
        QVERIFY(program);
        page.open(SettingsPage::Program);
        QVERIFY(page.leave() && program);
    }
    void calendarsReachToday()
    {
        DayCalendar c;
        QCOMPARE(c.maximumDate(), QDate::currentDate());
        QSignalSpy asked(&c, &QCalendarWidget::currentPageChanged);
        c.setMaximumDate(QDate::currentDate().addDays(-1)); // as if left open since yesterday
        c.show();
        QCOMPARE(c.maximumDate(), QDate::currentDate());
        QVERIFY(!asked.isEmpty());
    }
    void daysAreChosen()
    {
        const QDate d(2026, 12, 10);
        const auto days = [&](std::initializer_list<int> of) { QList<QDate> out; for (int i : of) out << d.addDays(i); return out; };
        constexpr auto ctrl = Qt::ControlModifier, shift = Qt::ShiftModifier;
        DayChoice c({d});
        QVERIFY(c.click(d.addDays(2), ctrl) && c.click(d.addDays(-3), ctrl));
        QCOMPARE(c.days, days({2, 0, -3}));
        QVERIFY(c.click(d, ctrl));
        QCOMPARE(c.days, days({2, -3}));
        QVERIFY(c.click(d.addDays(5), {})); // a plain click is that day alone
        QCOMPARE(c.days, days({5}));
        QVERIFY(c.click(d.addDays(5), ctrl)); // one there has to be
        QCOMPARE(c.days, days({5}));
        // A range starts at the day clicked last without Shift, either way.
        QVERIFY(c.click(d.addDays(3), shift));
        QCOMPARE(c.days, days({5, 4, 3}));
        QVERIFY(c.click(d.addDays(6), shift));
        QCOMPARE(c.days, days({6, 5}));
        QVERIFY(c.click(d, ctrl) && c.click(d.addDays(1), ctrl | shift)); // and with Ctrl it comes on top
        QCOMPARE(c.days, days({6, 5, 1, 0}));
        // No more than there can be, and then nothing changes.
        const auto before = c.days;
        QVERIFY(!c.click(d.addDays(-DayChoice::Most), shift) && !c.click(d.addDays(-DayChoice::Most + 1), ctrl | shift));
        QCOMPARE(c.days, before);
        QVERIFY(c.click(d.addDays(-DayChoice::Most + 1), shift));
        QCOMPARE(c.days.size(), DayChoice::Most);
        QVERIFY(!c.click(d.addDays(1), ctrl) && c.days.size() == DayChoice::Most);
        QVERIFY(c.click(d, ctrl) && c.click(d.addDays(1), ctrl)); // one less, one more
        QCOMPARE(DayChoice(days({0, 3, 0, 1})).days, days({3, 1, 0}));

        const auto name = [&](std::initializer_list<int> of) { return DayChoice(days(of)).name(d); };
        QCOMPARE(name({0}), QString("Today"));
        QCOMPARE(name({-1}), QString("Yesterday"));
        QCOMPARE(name({-2}), QString("Tue 8 Dec 2026"));
        QCOMPARE(name({0, -1, -2}), QStringLiteral("8 – 10 Dec"));
        QCOMPARE(name({-9, -10}), QStringLiteral("30 Nov – 1 Dec"));
        QCOMPARE(name({0, -2, -3}), QString("3 days"));
        QCOMPARE(DayChoice({QDate(2025, 12, 31), QDate(2026, 1, 1)}).name(d), QStringLiteral("31 Dec – 1 Jan"));
        QCOMPARE(DayChoice({QDate(2025, 12, 30), QDate(2025, 12, 31)}).name(d), QStringLiteral("30 – 31 Dec 2025"));
        QCOMPARE(DayChoice(days({0, -2})).list(), QString("Thu 10 Dec, Tue 8 Dec"));
    }
    void calendarPicksDays()
    {
        const QDate today = QDate::currentDate(), last = QDate(today.year(), today.month(), 1).addDays(-1); // a month that is over
        const auto on = [&](int d) { return QDate(last.year(), last.month(), d); };
        DayCalendar c;
        auto *view = c.findChild<QAbstractItemView *>();
        const auto click = [&](int day, Qt::KeyboardModifiers held) {
            const auto *m = view->model();
            bool inside = false;
            for (int r = 1; r < m->rowCount(); ++r)
                for (int k = 0; k < m->columnCount(); ++k) {
                    const int d = m->index(r, k).data().toInt();
                    inside |= d == 1;
                    if (inside && d == day) {
                        QTest::mouseClick(view->viewport(), Qt::LeftButton, held, view->visualRect(m->index(r, k)).center());
                        return;
                    }
                }
        };
        c.resize(300, 220);
        c.show();
        QSignalSpy picked(&c, &DayCalendar::picked), many(&c, &DayCalendar::tooMany), clicked(&c, &QCalendarWidget::clicked);
        // Without several days it is a plain calendar, as on the Recordings page.
        c.setSelectedDate(on(3));
        click(9, Qt::ControlModifier);
        QVERIFY(clicked.size() == 1 && picked.isEmpty() && c.selectedDate() == on(9));
        QTest::keyClick(view, Qt::Key_Space);
        QVERIFY(picked.isEmpty());

        c.setChosen({on(9)});
        QCOMPARE(c.selectedDate(), on(9));
        click(12, {});
        QCOMPARE(picked.takeFirst(), QVariantList({QVariant::fromValue(QList<QDate>{on(12)}), false}));
        click(10, Qt::ControlModifier);
        QCOMPARE(picked.takeFirst(), QVariantList({QVariant::fromValue(QList<QDate>{on(12), on(10)}), true}));
        click(8, Qt::ShiftModifier);
        QCOMPARE(picked.takeFirst(), QVariantList({QVariant::fromValue(QList<QDate>{on(10), on(9), on(8)}), true}));
        QVERIFY(view->accessibleDescription().contains(on(9).toString("ddd d MMM")));
        const auto colour = [&](int day) { // beside the number, inside the cell
            const auto *m = view->model();
            for (int r = 2; r < m->rowCount(); ++r)
                for (int k = 0; k < m->columnCount(); ++k)
                    if (m->index(r, k).data().toInt() == day && r < 5) {
                        const QImage seen = view->viewport()->grab().toImage();
                        return seen.pixelColor((view->visualRect(m->index(r, k)).topLeft() + QPoint(6, 6)) * seen.devicePixelRatio());
                    }
            return QColor();
        };
        QVERIFY(colour(9) == theme::now().accent && colour(10) == colour(9) && colour(12) != colour(9));
        // The month stays while days are picked, and what comes back from the page changes nothing.
        c.showPreviousMonth();
        c.setChosen(c.chosen().days);
        QVERIFY(c.monthShown() != last.month());
        c.showNextMonth();
        // Too many
        click(28, Qt::ShiftModifier);
        QVERIFY(colour(9) == theme::now().accent && colour(12) != theme::now().accent);
        QVERIFY(many.size() == 1 && picked.isEmpty() && c.chosen().days.size() == 3);
        // The keyboard does the same.
        c.setChosen({on(15)});
        view->setFocus();
        QTest::keyClick(view, Qt::Key_Right);
        QVERIFY(colour(16) != theme::now().accent); // the keyboard is there, but it isn't picked
        QVERIFY(picked.isEmpty() && c.selectedDate() == on(16) && c.chosen().days == QList{on(15)});
        QTest::keyClick(view, Qt::Key_Space, Qt::ControlModifier);
        QCOMPARE(picked.takeFirst()[0].value<QList<QDate>>(), (QList{on(16), on(15)}));
        QTest::keyClick(view, Qt::Key_Down);
        QTest::keyClick(view, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(picked.takeFirst()[0].value<QList<QDate>>().size(), 8);
        QTest::keyClick(view, Qt::Key_Enter);
        QCOMPARE(picked.takeFirst(), QVariantList({QVariant::fromValue(QList<QDate>{on(23)}), false}));
    }
    void tooltipsAreNoHtml()
    {
        QCOMPARE(theme::tip("Porch & yard"), QString("Porch & yard"));
        QVERIFY(!theme::tip("<img src=\"/x.png\">").contains("<img"));
    }
    void lanesFoldAndDrag()
    {
        Edit e({0, 60000}, {10000, 50000}, Edit::All);
        CutLanes w;
        w.resize(1000, w.sizeHint().height());
        CutLanes::Lane a, b;
        a.channel = 3;
        b.channel = 5;
        a.usable = b.usable = b.sound = true;
        w.setLanes({a, b});
        w.setEdit(&e);
        for (qint64 t : {0, 10000, 33000, 59000})
            QVERIFY(qAbs(w.timeAt(w.xOf(t)) - t) < 5);
        QSignalSpy clicks(&w, &CutLanes::clicked), folds(&w, &CutLanes::unfold), sounds(&w, &CutLanes::soundToggled);
        const auto at = [&](qint64 t, int row) { return QPoint(int(w.xOf(t)), int(w.laneRect(row).center().y())); };
        QTest::mouseClick(&w, Qt::LeftButton, {}, at(30000, 1));
        QCOMPARE(clicks.size(), 1);
        QCOMPARE(clicks[0][0].toInt(), 0);
        QCOMPARE(clicks[0][1].toInt(), 5);
        QTest::mouseClick(&w, Qt::LeftButton, {}, at(30000, -1));
        QCOMPARE(clicks[1][1].toInt(), int(Edit::All));
        QTest::mouseClick(&w, Qt::LeftButton, {}, QPoint(int(w.laneRect(1).left()) - 24, int(w.laneRect(1).center().y())));
        QCOMPARE(sounds.size(), 1);
        e.split(20000);
        e.split(40000);
        e.setRemoved(1, true);
        w.setEdit(&e);
        QVERIFY(w.xOf(40000) - w.xOf(20000) < 25); // closed up
        QTest::mouseClick(&w, Qt::LeftButton, {}, at(30000, 0));
        QCOMPARE(folds.size(), 1);
        QCOMPARE(folds[0][0].toInt(), 1);
        // Dragging the end moves it as far as the pointer went.
        connect(&w, &CutLanes::edgeMoved, &w, [&](int edge, qint64 t, bool last) { e.moveEdge(edge, t, last); w.setEdit(&e); });
        const double perPx = 10000.0 / (w.xOf(50000) - w.xOf(40000));
        const QPoint from = at(50000, 0), to = from - QPoint(60, 0);
        QTest::mousePress(&w, Qt::LeftButton, {}, from);
        for (int i = 1; i <= 6; ++i) {
            QMouseEvent m(QEvent::MouseMove, QPointF(from - QPoint(10 * i, 0)), w.mapToGlobal(QPointF(from)), Qt::NoButton, Qt::LeftButton, {});
            QCoreApplication::sendEvent(&w, &m);
        }
        QTest::mouseRelease(&w, Qt::LeftButton, {}, to);
        QVERIFY(qAbs(double(e.pieces().last().to) - (50000 - 60 * perPx)) < 60);
        e.undo();
        QCOMPARE(e.pieces().last().to, 50000);
        w.setEdit(&e);
        w.zoom(8, w.xOf(45000));
        QVERIFY(qAbs(w.timeAt(w.xOf(45000)) - 45000) < 5);
        w.grab();
    }
    void clickPicksTheTime()
    {
        Timeline t;
        t.resize(864, 104); // 100 seconds a pixel
        t.setDay(day);
        QSignalSpy spy(&t, &Timeline::timePicked);
        QTest::mouseClick(&t, Qt::LeftButton, {}, {432, 50});
        QCOMPARE(spy.size(), 1);
        QCOMPARE(spy[0][0].toDateTime(), QDateTime(day, QTime(12, 0)));
    }
    void shiftDragSelects()
    {
        Timeline t;
        t.resize(864, 104);
        t.setDay(day);
        QSignalSpy picked(&t, &Timeline::timePicked);
        QTest::mousePress(&t, Qt::LeftButton, Qt::ShiftModifier, {360, 50});
        QTest::mouseMove(&t, {72, 50});
        QTest::mouseRelease(&t, Qt::LeftButton, Qt::ShiftModifier, {72, 50});
        QVERIFY(t.hasSelection());
        QCOMPARE(t.selectionStart(), QDateTime(day, QTime(2, 0)));
        QCOMPARE(t.selectionEnd(), QDateTime(day, QTime(10, 0)));
        QCOMPARE(picked.size(), 0);
    }
    void wheelZoomsAroundThePointer()
    {
        Timeline t;
        t.resize(864, 104);
        t.setDay(day);
        for (int i = 0; i < 12; ++i) {
            QWheelEvent e({432, 50}, t.mapToGlobal(QPointF(432, 50)), {}, {0, 120}, Qt::NoButton, {}, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(&t, &e);
        }
        QSignalSpy spy(&t, &Timeline::timePicked);
        QTest::mouseClick(&t, Qt::LeftButton, {}, {432, 50});
        QVERIFY(qAbs(spy[0][0].toDateTime().secsTo(QDateTime(day, QTime(12, 0)))) <= 1);
        QTest::mouseClick(&t, Qt::LeftButton, {}, {863, 50});
        QVERIFY(spy[1][0].toDateTime() < QDateTime(day, QTime(13, 0)));
    }
    void presetsFitWithoutOverlap()
    {
        using namespace layouts;
        const QHash<int, double> shapes{{0, 2.67}, {1, 1.33}, {2, 2.67}, {4, 2.67}, {5, 1.33}, {6, 2.67}, {7, 1.33}, {8, 0.56}};
        for (int n : {1, 2, 3, 7, 16, 36})
            for (const QSizeF area : {QSizeF(1100, 780), QSizeF(2560, 1200), QSizeF(500, 1400)})
                for (Preset p : {Preset::Fitted, Preset::Grid, Preset::OneLarge, Preset::TwoLarge}) {
                    QList<int> ch;
                    for (int i = 0; i < n; ++i)
                        ch << i;
                    const auto t = arrange(p, ch, shapes, area);
                    QCOMPARE(t.size(), n);
                    for (int i = 0; i < n; ++i) {
                        QVERIFY(QRectF(-1e-6, -1e-6, 1 + 2e-6, 1 + 2e-6).contains(t[i].rect));
                        QVERIFY(t[i].rect.width() > 0.01 && t[i].rect.height() > 0.01);
                        if (p != Preset::Grid) { // no black bars
                            const double shape = t[i].rect.width() * area.width() / (t[i].rect.height() * area.height());
                            QVERIFY(qAbs(shape - shapes.value(i, 16.0 / 9)) < 0.01);
                        }
                        for (int j = 0; j < i; ++j) {
                            const QRectF o = t[i].rect.intersected(t[j].rect);
                            QVERIFY(o.width() < 1e-6 || o.height() < 1e-6);
                        }
                    }
                    if (p == Preset::OneLarge && n > 2)
                        for (int i = 1; i < n; ++i)
                            QVERIFY(t[0].rect.width() * t[0].rect.height() > t[i].rect.width() * t[i].rect.height());
                }
    }
    void largeAndSmallStayTogether()
    {
        using namespace layouts;
        const QHash<int, double> shapes{{0, 0.75}, {1, 1.78}, {2, 3.56}, {3, 1.78}, {4, 0.56}, {5, 2.67}};
        for (const QSizeF area : {QSizeF(1300, 640), QSizeF(3440, 1440), QSizeF(1920, 1080), QSizeF(1500, 1000), QSizeF(1080, 1920)})
            for (int big : {1, 2})
                for (const QList<int> &ch : {QList<int>{0, 1, 2}, {0, 1, 2, 3}, {1, 0, 2, 3}, {4, 5, 1, 3, 2}, {5, 1, 3, 2}}) {
                    const auto t = arrange(big == 1 ? Preset::OneLarge : Preset::TwoLarge, ch, shapes, area);
                    QRectF a, b;
                    for (int i = 0; i < t.size(); ++i)
                        (i < big ? a : b) |= t[i].rect;
                    QVERIFY2(qAbs(a.right() - b.left()) < 1e-6 || qAbs(a.bottom() - b.top()) < 1e-6, qPrintable(QStringLiteral("%1 x %2, %3 large").arg(area.width()).arg(area.height()).arg(big)));
                    const QPointF middle = (a | b).center();
                    QVERIFY(qAbs(middle.x() - 0.5) < 1e-6 && qAbs(middle.y() - 0.5) < 1e-6);
                }
    }
    void layoutsMoveToAnotherScreen()
    {
        using namespace layouts;
        const QHash<int, double> shapes{{0, 2.67}, {1, 1.33}, {2, 2.67}, {3, 1.33}, {4, 1.33}, {5, 2.67}};
        const QSizeF laptop(1500, 1000), wide(3440, 1440), upright(1080, 1920);
        const auto channels = [](const QList<Placement> &t) {
            QList<int> c;
            for (const Placement &p : t)
                c << p.channel;
            return c;
        };
        const auto covered = [](const QList<Placement> &t) {
            double all = 0;
            for (const Placement &p : t)
                all += p.rect.width() * p.rect.height();
            return all;
        };
        const QList<int> order{3, 0, 5, 1, 4, 2};
        for (const QSizeF &to : {wide, upright, laptop})
            for (Preset p : {Preset::Fitted, Preset::OneLarge, Preset::TwoLarge}) {
                const auto now = refit(arrange(p, order, shapes, laptop), shapes, to);
                QCOMPARE(now.size(), order.size());
                QVERIFY(covered(now) > 0.5);
                QCOMPARE(channels(now).first(), 3);
                if (p == Preset::Fitted)
                    QCOMPARE(channels(now), order);
                for (const Placement &t : now) { // no black bars
                    const double shape = t.rect.width() * to.width() / (t.rect.height() * to.height());
                    QVERIFY(qAbs(shape - shapes[t.channel]) < 0.01);
                }
            }
        // Put down by hand: not quite in line, drawn in another order, and the large one at the bottom.
        const QList<Placement> mine{{2, QRectF(0.5, 0.01, 0.5, 0.3)}, {1, QRectF(0, 0.32, 1, 0.68)}, {0, QRectF(0, 0, 0.5, 0.3)}};
        const auto now = refit(mine, shapes, wide);
        QCOMPARE(channels(now), (QList<int>{1, 0, 2}));
        QVERIFY(now[0].rect.height() > 1.3 * now[1].rect.height());
        QVERIFY(refit({}, shapes, wide).isEmpty());
        QCOMPARE(refit({{4, QRectF(0.2, 0.2, 0.1, 0.1)}}, shapes, laptop).size(), 1);
    }
    void layoutsSurviveSaving()
    {
        QTemporaryDir dir;
        layouts::State s;
        s.current = "custom:Night";
        s.order = {4, 0, 1};
        s.singleClear = false;
        s.shapes[4] = 2.5;
        s.put({"Night", {{4, QRectF(0, 0, 0.5, 0.5)}, {1, QRectF(0.5, 0.25, 0.25, 0.5)}}, 1.5});
        QVERIFY(s.save(dir.filePath("a/layouts.json")));
        const auto r = layouts::State::load(dir.filePath("a/layouts.json"));
        QCOMPARE(r.current, s.current);
        QCOMPARE(r.order, s.order);
        QCOMPARE(r.singleClear, false);
        QCOMPARE(r.shapes, s.shapes);
        QVERIFY(r.find("Night") && r.find("Night")->shape == 1.5 && r.find("Night")->tiles == s.custom[0].tiles);
        QFile bad(dir.filePath("bad.json"));
        QVERIFY(bad.open(QIODevice::WriteOnly) && bad.write("{\"custom\":[{\"name\":\"x\",\"tiles\":[{\"x\":9,\"w\":-3}]}]}") > 0);
        bad.close();
        QVERIFY(layouts::State::load(bad.fileName()).custom.isEmpty());
    }
    void editorMovesResizesAndSnaps()
    {
        LayoutEditor e;
        e.resize(1000, 500);
        e.setShapes({{1, 2.0}, {2, 2.0}});
        e.setTiles({{1, QRectF(0, 0, 0.4, 0.4)}, {2, QRectF(0.5, 0.5, 0.2, 0.2)}});
        const auto drag = [&](QPoint a, QPoint b, Qt::KeyboardModifiers m = {}) {
            QTest::mousePress(&e, Qt::LeftButton, m, a);
            QMouseEvent move(QEvent::MouseMove, b, e.mapToGlobal(QPointF(b)), Qt::NoButton, Qt::LeftButton, m);
            QCoreApplication::sendEvent(&e, &move);
            QTest::mouseRelease(&e, Qt::LeftButton, m, b);
        };
        const auto near = [](QRectF a, QRectF b) {
            return qAbs(a.x() - b.x()) < 1e-6 && qAbs(a.y() - b.y()) < 1e-6 && qAbs(a.width() - b.width()) < 1e-6 && qAbs(a.height() - b.height()) < 1e-6;
        };
        drag({600, 300}, {504, 53}); // ends 4 px from camera 1's right edge and 3 px from the top
        QCOMPARE(e.selected(), 2);
        QVERIFY(near(e.selectedRect(), QRectF(0.4, 0, 0.2, 0.2)));
        drag({500, 50}, {504, 53}, Qt::AltModifier); // free placement
        QVERIFY(near(e.selectedRect(), QRectF(0.404, 0.006, 0.2, 0.2)));
        drag({602, 101}, {802, 101}); // bottom right corner, shape kept
        QVERIFY(near(e.selectedRect(), QRectF(0.404, 0.006, 0.4, 0.4)));
        drag({600, 100}, {5000, 5000}); // cannot leave the page
        QVERIFY(QRectF(0, 0, 1, 1).contains(e.selectedRect()));
        e.setKeepShape(false);
        e.setSelectedRect(QRectF(0.1, 0.1, 0.5, 0.9));
        QVERIFY(near(e.selectedRect(), QRectF(0.1, 0.1, 0.5, 0.9)));
        e.removeSelected();
        QCOMPARE(e.tiles().size(), 1);
        e.add(2);
        QCOMPARE(e.tiles().size(), 2);
    }
    void eventsOpenAndRemember()
    {
        QTemporaryDir dir;
        const auto image = [](QRgb c) { QImage i(480, 270, QImage::Format_RGB32); i.fill(c); return i; };
        QList<EventList::Item> items;
        for (int i = 0; i < 2000; ++i) {
            const QDateTime t(day, QTime(23, 0).addSecs(-i * 30));
            items << EventList::Item{{t, t.addSecs(20), i % 2 ? Detection::Person : Detection::Animal}, i % 3, QStringLiteral("Porch")};
        }
        EventStore store(dir.path());
        EventList list(&store);
        list.resize(800, 600);
        list.show();
        list.setItems(items);
        const QString first = EventStore::key(0, items[0].what);
        // What is on screen is asked for, from the top, and no more of it once it failed.
        auto w = list.wanted();
        QVERIFY(w && !w->seconds && w->item.what.start == items[0].what.start);
        for (int k = 0; k < 3; ++k)
            store.add(first, EventStore::Role(k), k * 100, image(qRgb(200, 60 * k, 0)));
        w = list.wanted();
        QVERIFY(w && w->item.what.start == items[1].what.start);
        store.fail(EventStore::key(1, items[1].what));
        w = list.wanted();
        QVERIFY(w && w->item.what.start == items[2].what.start);
        // A click on a picture plays from its moment, one on the arrow opens the row.
        QSignalSpy picked(&list, &EventList::picked);
        const auto click = [&](const QRect &r) { QTest::mouseClick(list.viewport(), Qt::LeftButton, {}, r.center()); };
        click(list.pictureRect(0, 1));
        QCOMPARE(picked.takeFirst(), QVariantList({0, 100}));
        QCOMPARE(list.selected(), 0);
        const int below = list.pictureRect(1, 0).y();
        click(list.arrowRect(0));
        QVERIFY(list.isOpen(0) && picked.isEmpty() && list.pictureRect(1, 0).y() > below);
        w = list.wanted();
        QVERIFY(w && w->seconds);
        QCOMPARE(list.secondCount(0), 21); // expected, before there are any
        for (int s = 0; s <= 20; ++s)
            store.add(first, EventStore::Role::Second, s * 10 + s % 3 - 1, image(qRgb(0, 10 * s, 90)));
        store.finish(first);
        QCOMPARE(list.secondCount(0), 21);
        list.setStep(5);
        QCOMPARE(list.secondCount(0), 5);
        QVERIFY(list.viewport()->rect().contains(list.secondRect(0, 2)));
        click(list.secondRect(0, 2));
        QCOMPARE(picked.takeFirst(), QVariantList({0, 100}));
        list.setPlaying(104);
        const QImage seen = list.grab().toImage();
        const QPoint at = list.secondRect(0, 2).center();
        QVERIFY(qBlue(seen.pixel(at * seen.devicePixelRatio())) > 60 && qRed(seen.pixel(at * seen.devicePixelRatio())) < 30);
        // New events at the top don't move what someone is looking at.
        list.select(900, false);
        const int y = list.pictureRect(900, 0).y();
        const QDateTime t(day, QTime(23, 30));
        auto more = items;
        more.prepend({{t, t.addSecs(9), Detection::Person}, 0, QStringLiteral("Porch")});
        list.setItems(more);
        QCOMPARE(list.selected(), 901);
        QCOMPARE(list.pictureRect(901, 0).y(), y);
        QVERIFY(list.isOpen(1));
        QTest::keyClick(&list, Qt::Key_Down);
        QCOMPARE(picked.takeFirst(), QVariantList({902, 0}));
    }
    void eventsHaveHeadings()
    {
        EventStore store;
        EventList list(&store);
        QList<EventList::Item> items;
        for (int back : {0, 2})
            for (int i = 0; i < 20; ++i) {
                const QDateTime t(day.addDays(-back), QTime(20, 0).addSecs(-i * 60));
                items << EventList::Item{{t, t.addSecs(20), Detection::Person}, 0, QStringLiteral("Porch")};
            }
        list.resize(800, 600);
        list.show();
        list.setItems(items);
        const int plain = list.pictureRect(0, 0).y(), next = list.pictureRect(1, 0).y() - plain;
        const QList<EventList::Head> heads{{"Today", "20 events", 20}, {"Yesterday", "No events", 0}, {"Tuesday", "20 events", 20}};
        list.setItems(items, heads);
        const int head = list.headRect(0).height();
        QVERIFY(list.headRect(0).y() == 0 && list.pictureRect(0, 0).y() == plain + head && list.pictureRect(1, 0).y() == plain + head + next);
        QCOMPARE(list.pictureRect(20, 0).y(), plain + 3 * head + 20 * next); // two headings before it, also the empty one
        // A heading stays while its rows go by, and what it covers can't be clicked.
        auto *bar = list.verticalScrollBar();
        bar->setValue(5 * next);
        QCOMPARE(list.headRect(0).y(), 0);
        QSignalSpy picked(&list, &EventList::picked);
        QTest::mouseClick(list.viewport(), Qt::LeftButton, {}, {200, 10});
        QVERIFY(picked.isEmpty());
        list.select(3, false); // comes out from below it
        QVERIFY(list.pictureRect(3, 0).y() >= head);
        list.select(20, false);
        QVERIFY(list.viewport()->rect().contains(list.pictureRect(20, 0)));
        bar->setValue(20 * next + 2 * head + 20);
        QVERIFY(list.headRect(2).y() == 0 && list.headRect(0).bottom() < 0);
        const auto w = list.wanted(); // nothing for the day that has gone by
        QVERIFY(w && w->item.what.start.date() == day.addDays(-2));
        // An older day that comes in below moves nothing.
        const int y = list.pictureRect(25, 0).y();
        auto more = items;
        const QDateTime t(day.addDays(-3), QTime(20, 0));
        more << EventList::Item{{t, t.addSecs(20), Detection::Person}, 0, QStringLiteral("Porch")};
        list.setItems(more, heads + QList<EventList::Head>{{"Monday", "1 event", 1}});
        QCOMPARE(list.pictureRect(25, 0).y(), y);
        // A day without any still has its heading.
        list.setItems({}, {{"Today", "Looking", 0}, {"Yesterday", "Looking", 0}});
        QVERIFY(list.headRect(1).y() == head && !list.wanted());
        list.grab();
    }
    // Many cameras in columns and lines: what is out of sight sideways comes in, and has no pictures fetched before.
    void eventsAsCards()
    {
        EventStore store;
        EventList list(&store);
        QList<EventList::Item> items;
        QList<EventList::Head> heads;
        for (int c = 0; c < 12; ++c) {
            for (int i = 0; i < 9; ++i) {
                const QDateTime t(day, QTime(20, 0).addSecs(-i * 600 - c));
                items << EventList::Item{{t, t.addSecs(20), Detection::Person}, c, QStringLiteral("Camera %1").arg(c)};
            }
            heads << EventList::Head{items.last().camera, "9 events", 9, c};
        }
        list.resize(800, 600);
        list.show();
        for (const auto shape : {EventList::Shape::Columns, EventList::Shape::Lines}) {
            const bool columns = shape == EventList::Shape::Columns;
            list.setShape(shape);
            list.setItems(items, heads);
            auto *side = list.horizontalScrollBar();
            QVERIFY(side->maximum() > 0 && list.verticalScrollBar()->maximum() > 0);
            const QRect view = list.viewport()->rect();
            for (int i : {107, 0, 50, 8, 99}) {
                list.select(i, false);
                QVERIFY2(view.contains(list.pictureRect(i, 0)), qPrintable(QString::number(i)));
            }
            list.select(0, false);
            QSignalSpy picked(&list, &EventList::picked);
            QTest::keyClick(&list, columns ? Qt::Key_Down : Qt::Key_Right);
            QTest::keyClick(&list, columns ? Qt::Key_Right : Qt::Key_Down);
            QCOMPARE(picked.value(0).value(0).toInt(), 1);
            QCOMPARE(picked.value(1).value(0).toInt(), 10);
            QSignalSpy moved(&list, &EventList::moved);
            QTest::keyClick(&list, Qt::Key_Up, Qt::ControlModifier); // from the second place to the first
            QCOMPARE(moved.takeFirst(), QVariantList({1, 0, false}));
            QTest::keyClick(&list, Qt::Key_Right, Qt::ControlModifier);
            QCOMPARE(moved.takeFirst(), QVariantList({1, 2, true}));
            list.verticalScrollBar()->setValue(0);
            side->setValue(side->maximum());
            const auto w = list.wanted();
            QVERIFY(w && !w->seconds && (columns ? w->item.channel > 5 : w->item.what.start < items[2].what.start));
            const int old = side->value();
            QWheelEvent turn({300, 300}, list.viewport()->mapToGlobal(QPointF(300, 300)), {}, {0, 120}, Qt::NoButton, Qt::ShiftModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(list.viewport(), &turn);
            QVERIFY(side->value() < old);
            list.grab();
        }
        list.setShape(EventList::Shape::Rows);
        list.setItems(items);
        QCOMPARE(list.horizontalScrollBar()->maximum(), 0);
        list.setShape(EventList::Shape::Columns);
        list.setItems({});
        QVERIFY(!list.wanted());
        list.grab();
    }
    // A row that is selected or open stays so while its event goes on.
    void eventsGrow()
    {
        EventStore store;
        EventList list(&store);
        const QDateTime t(day, QTime(9, 0));
        list.setItems({{{t, t.addSecs(20), Detection::Person}, 1, "Porch"}, {{t, t.addSecs(20), Detection::Person}, 0, "Drive"}});
        list.select(1, false);
        list.setOpen(1, true);
        list.setItems({{{t.addSecs(9), t.addSecs(12), Detection::Person}, 0, "Drive"}, {{t, t.addSecs(20), Detection::Person}, 1, "Porch"}, {{t, t.addSecs(55), Detection::Person}, 0, "Drive"}});
        QVERIFY(list.selected() == 2 && list.isOpen(2) && !list.isOpen(0) && !list.isOpen(1));
    }
    void daysAreLearnt()
    {
        EventStore store;
        const QDateTime noon(day, QTime(12, 0));
        const auto at = [&](int s, int length) { return Detection{noon.addSecs(s), noon.addSecs(s + length), Detection::Person}; };
        QVERIFY(!store.found(3, day) && recent::stale(store.found(3, day), day, noon));
        store.learn(3, day, day.startOfDay(), noon, {at(-3000, 10), at(-700, 690), at(-60, 50)});
        QVERIFY(store.found(3, day)->all.size() == 3 && !store.found(4, day) && !store.found(3, day.addDays(-1)));
        // Later only the last minutes: one that went on is longer now, one isn't there any more, and one is new.
        store.learn(3, day, noon.addSecs(-600), noon.addSecs(100), {at(-700, 750), at(20, 5)});
        const auto *f = store.found(3, day);
        QCOMPARE(f->all.size(), 3);
        QVERIFY(std::any_of(f->all.begin(), f->all.end(), [&](const Detection &d) { return d.start == noon.addSecs(-700) && d.end == noon.addSecs(50); }));
        // When to ask again.
        QVERIFY(!recent::stale(f, day, noon.addSecs(160)) && recent::stale(f, day, noon.addSecs(300)));
        QVERIFY(recent::stale(f, day, noon.addSecs(-3600))); // the clock was set back
        QVERIFY(recent::stale(f, day, noon.addDays(1))); // the evening is missing
        store.learn(3, day, noon, day.addDays(1).startOfDay().addSecs(30), {});
        QVERIFY(!recent::stale(store.found(3, day), day, day.addDays(1).startOfDay().addSecs(50)) && recent::stale(store.found(3, day), day, day.addDays(1).startOfDay().addSecs(95)));
        store.learn(3, day, noon, day.addDays(1).startOfDay().addSecs(95), {});
        QVERIFY(!recent::stale(store.found(3, day), day, noon.addDays(3))); // that day is over
        // Days long ago go when another one is learnt, unless they are on screen.
        const QDate old = day.addDays(-40);
        for (int i : {0, 1, 2}) {
            store.keep(i ? QList{old, old.addDays(1), old.addDays(2)} : QList<QDate>{});
            store.learn(3, old.addDays(i), old.addDays(i).startOfDay(), noon, {});
        }
        QVERIFY(store.found(3, old) && store.found(3, old.addDays(1)));
        store.keep({});
        store.learn(3, day, noon, noon.addDays(4), {});
        QVERIFY(!store.found(3, old));
        QVERIFY(recent::pause(1) == 15 && recent::pause(2) == 30 && recent::pause(50) == 600);
    }
    void latestAlerts()
    {
        using D = Detection;
        constexpr int all = D::Person | D::Vehicle | D::Animal | D::Motion;
        QVERIFY(recent::shown(D::Person | D::Motion, D::Person) && !recent::shown(D::Person | D::Motion, D::Motion) && recent::shown(D::Motion, D::Motion));
        QVERIFY(recent::shown(D::Visitor, D::Person) && !recent::shown(D::Visitor, D::Vehicle));
        QVERIFY(recent::shown(D::Package, D::Vehicle) && !recent::shown(D::Package, 0) && !recent::shown(D::Person | D::Zone, D::Vehicle));
        QVERIFY(recent::shown(D::Other, D::Motion) && !recent::shown(D::Other, recent::Usual));

        const QDateTime now(day, QTime(0, 10)); // just after midnight
        const auto text = [&](qint64 s) { return recent::when(now.addSecs(-s), now); };
        QCOMPARE(text(-20), QString("Just now"));
        QCOMPARE(text(59), QString("Just now"));
        QCOMPARE(text(125), QString("2 min ago"));
        QCOMPARE(text(1200), QString("20 min ago")); // yesterday, but only by the calendar
        QCOMPARE(text(2 * 3600), QString("Yesterday 22:10"));
        QCOMPARE(recent::when(now.addDays(-3), now), now.addDays(-3).toString("ddd HH:mm"));
        QCOMPARE(recent::when(now, now.addSecs(7200)), QString("00:10"));

        EventStore store;
        Camera porch, drive;
        porch.name = "Porch";
        drive.channel = 1;
        drive.name = "Drive";
        const QDateTime late(day.addDays(-1), QTime(23, 59, 50));
        store.learn(0, day, day.startOfDay(), now, {{late, late.addSecs(30), D::Person}, {now.addSecs(-60), now.addSecs(-50), D::Person}, {now.addSecs(-120), now.addSecs(-110), D::Motion}});
        store.learn(0, day.addDays(-1), late.addSecs(-3600), now, {{late, late.addSecs(30), D::Person}}); // it is in both days
        store.learn(1, day, day.startOfDay(), now, {{now.addSecs(-90), now.addSecs(-80), D::Vehicle}, {now.addSecs(3600), now.addSecs(3610), D::Vehicle}});
        store.learn(1, day.addDays(-recent::Days), day.addDays(-recent::Days).startOfDay(), now, {{now.addDays(-recent::Days), now.addDays(-recent::Days), D::Person}}); // too long ago
        const auto names = [&](const QList<Camera> &cams, int buttons, int most = recent::Most) {
            QStringList out;
            for (const auto &i : recent::latest(store, cams, buttons, now, most))
                out << i.camera + ' ' + i.what.start.toString("HH:mm:ss");
            return out;
        };
        QCOMPARE(names({porch, drive}, recent::Usual), QStringList({"Porch 00:09:00", "Drive 00:08:30", "Porch 23:59:50"}));
        QCOMPARE(names({porch, drive}, all).size(), 4);
        QCOMPARE(names({drive}, all), QStringList("Drive 00:08:30"));
        QCOMPARE(names({porch, drive}, all, 2), QStringList({"Porch 00:09:00", "Drive 00:08:30"}));
        QVERIFY(names({porch, drive}, 0).isEmpty() && names({}, all).isEmpty());
        // A recorder whose clock is three hours ahead: in the order things really happened.
        Camera barn;
        barn.channel = devices::Span;
        barn.name = "Barn";
        devices::setAhead(1, 3 * 3600);
        store.learn(barn.channel, day, day.startOfDay(), now.addSecs(3 * 3600), {{now.addSecs(3 * 3600 - 300), now.addSecs(3 * 3600 - 290), D::Person}, {now.addSecs(3 * 3600 - 2400), now.addSecs(3 * 3600 - 2390), D::Person}});
        QCOMPARE(names({porch, barn}, recent::Usual), QStringList({"Porch 00:09:00", "Barn 03:05:00", "Porch 23:59:50", "Barn 02:30:00"}));
        QVERIFY(store.found(barn.channel, day));
        store.clockSetBack(0, now);
        QVERIFY(store.found(barn.channel, day) && store.found(0, day)); // up to now is fine
        store.clockSetBack(1, now.addSecs(60));
        QVERIFY(!store.found(barn.channel, day) && store.found(0, day));
        store.learn(barn.channel, day, day.startOfDay(), now, {{now.addSecs(3 * 3600 - 300), now.addSecs(3 * 3600 - 290), D::Person}});
        devices::remove(1);
        QCOMPARE(names({barn}, recent::Usual), QStringList()); // or it would be hours from now
        // A busy day doesn't take long, and the longer one of two that began together counts.
        EventStore busy;
        QList<D> many;
        const QDateTime night(day, QTime(23, 59));
        for (int s = 0; s < 20'000; ++s)
            many << D{day.startOfDay().addSecs(s * 4), day.startOfDay().addSecs(s * 4 + 1), D::Person} << D{day.startOfDay().addSecs(s * 4), day.startOfDay().addSecs(s * 4 + 2), D::Person};
        busy.learn(0, day, day.startOfDay(), night, many);
        QElapsedTimer took;
        took.start();
        const auto some = recent::latest(busy, {porch}, all, night, 100'000, {.on = false});
        QVERIFY2(took.elapsed() < 2000, qPrintable(QString::number(took.elapsed())));
        QCOMPARE(some.size(), 20'000);
        QVERIFY(some.first().what.start.secsTo(some.first().what.end) == 2 && some.last().what.start.secsTo(some.last().what.end) == 2);
    }
    void aVisitIsOneAlert()
    {
        using D = Detection;
        const QDateTime now(day, QTime(0, 40));
        EventStore store;
        Camera yard, porch;
        yard.name = "Yard";
        porch.channel = 1;
        porch.name = "Porch";
        const auto at = [&](int minute, int seconds, int kinds) { const auto t = day.startOfDay().addSecs(60 * minute); return D{t, t.addSecs(seconds), kinds}; };
        // In and out around midnight, a break of more than five minutes, and someone who comes by meanwhile.
        store.learn(0, day.addDays(-1), day.addDays(-1).startOfDay(), now, {at(-9, 30, D::Animal), at(-5, 30, D::Animal | D::Motion), at(-1, 90, D::Animal)});
        store.learn(0, day, day.startOfDay(), now, {at(-1, 90, D::Animal), at(4, 20, D::Animal), at(5, 20, D::Person), at(6, 20, D::Animal | D::Person), at(7, 20, D::Animal), at(8, 20, D::Vehicle), at(9, 20, D::Vehicle),
                                                    at(20, 20, D::Animal), at(25, 20, D::Animal), at(30, 20, D::Person), at(32, 20, D::Person | D::Motion), at(33, 20, D::Visitor | D::Person), at(38, 20, D::Person)});
        store.learn(1, day, day.startOfDay(), now, {at(6, 20, D::Animal)});
        const auto rows = [&](int buttons, int most = recent::Most) {
            QStringList out;
            for (const auto &i : recent::latest(store, {yard, porch}, buttons, now, most))
                out << QStringLiteral("%1 %2 %3 %4").arg(i.camera, Timeline::names(i.what.kinds).section(u',', 0, 0), recent::during(i.what.start, i.last, now)).arg(qMax(1, int(i.each.size())));
            return out;
        };
        QCOMPARE(rows(recent::Usual), QStringList({"Yard Person 00:38 1", "Yard Doorbell 00:33 1", "Yard Person 00:30–00:32 2", "Yard Animal 00:20–00:25 2", "Yard Vehicle 00:08–00:09 2", "Porch Animal 00:06 1", "Yard Person 00:05–00:06 2", "Yard Animal Yesterday 23:51–00:07 5"}));
        QCOMPARE(rows(D::Person).size(), 4);
        QCOMPARE(rows(recent::Usual, 2).size(), 2);
        // As someone wants it: not at all, not these, or after another break.
        const auto how = [&](const alerts::Grouping &g) { QStringList out; for (const auto &i : recent::latest(store, {yard}, D::Animal, now, recent::Most, g)) out << QStringLiteral("%1 %2").arg(i.what.start.toString("HH:mm")).arg(qMax(1, int(i.each.size()))); return out; };
        QCOMPARE(how({}), QStringList({"00:20 2", "00:06 1", "23:51 5"}));
        QCOMPARE(how({.on = false}).size(), 8);
        QCOMPARE(how({.kinds = D::Person | D::Motion}).size(), 8);
        QCOMPARE(how({.pause = 30}), QStringList({"00:06 1", "23:51 7"}));
        QCOMPARE(how({.pause = 1}).size(), 8);
        QCOMPARE(how({.cameras = {{0, D::Person}}}).size(), 8); // this camera has its own choices
        QCOMPARE(how({.kinds = 0, .cameras = {{0, D::Animal}}}).size(), 3);
        QCOMPARE(how({.cameras = {{1, 0}}}).size(), 3); // and this is another
        // One that has just begun, and one that goes on: the same row with the same picture.
        AlertList list(&store);
        list.resize(220, 500);
        QList<EventList::Item> items = EventList::visits({{at(38, 20, D::Animal), 0, "Yard"}});
        list.setItems(items, now);
        QCOMPARE(list.item(0)->text(), QString("2 min ago"));
        QImage red(480, 270, QImage::Format_RGB32);
        red.fill(Qt::red);
        store.add(EventStore::key(0, items[0].what), EventStore::Role::Best, 5, red);
        const QListWidgetItem *row = list.item(0);
        items = EventList::visits({{at(39, 20, D::Animal), 0, "Yard"}, {at(38, 20, D::Animal), 0, "Yard"}});
        list.setItems(items, now);
        QVERIFY(list.count() == 1 && list.item(0) == row && !list.picture(0).isNull());
        QCOMPARE(row->data(Qt::AccessibleTextRole).toString(), QString("Animal, Yard, 00:38–00:39, 2 sightings, closed"));
        QVERIFY(row->toolTip().contains("00:38:00–00:39:20") && row->toolTip().contains("2 sightings"));
    }
    void groupingCanDifferByCamera()
    {
        using D = Detection;
        GroupingSettings set({});
        QSignalSpy changed(&set, &GroupingSettings::changed);
        Camera a, b;
        a.name = "Porch";
        b.channel = 1;
        b.name = "Yard";
        set.setCameras({a, b}, {{0, D::Person | D::Vehicle}}); // the porch can't tell animals
        QVERIFY(!set.box(0, D::Animal) && set.box(0, D::Motion) && set.box(1, D::Animal)->isChecked() && set.reset(1)->isHidden());
        set.box(0, D::Person)->click();
        QCOMPARE(set.grouping().of(0), D::Vehicle | D::Animal | D::Motion);
        QCOMPARE(set.grouping().of(1), alerts::Grouping::All);
        QVERIFY(!set.reset(0)->isHidden() && set.box(D::Person)->isChecked() && set.note().startsWith("1 camera"));
        // The others follow what is chosen for all; the one with its own doesn't.
        set.box(D::Vehicle)->click();
        QVERIFY(!set.box(1, D::Vehicle)->isChecked() && set.box(0, D::Vehicle)->isChecked());
        // One that is as all others again has none of its own, whatever it has no box for.
        set.box(D::Animal)->click();
        set.box(0, D::Vehicle)->click();
        set.box(0, D::Person)->click();
        QVERIFY(set.grouping().cameras.isEmpty() && set.reset(0)->isHidden() && set.note().isEmpty());
        set.box(0, D::Person)->click();
        set.box(1, D::Person)->click();
        QVERIFY(set.note().startsWith("2 cameras"));
        set.reset(1)->click();
        QVERIFY(set.box(1, D::Person)->isChecked() && set.grouping().cameras.keys() == QList<int>{0});
        set.findChild<QPushButton *>(QStringLiteral("groupingResetAll"))->click();
        QVERIFY(set.grouping().cameras.isEmpty() && set.box(0, D::Person)->isChecked());
        QCOMPARE(changed.size(), 9);
        // It stays when the cameras are listed anew.
        set.box(1, D::Motion)->click();
        set.setCameras({a, b}, {});
        QVERIFY(!set.box(1, D::Motion)->isChecked() && set.box(0, D::Motion)->isChecked());
    }
    void aVisitIsOneEvent()
    {
        using D = Detection;
        const auto at = [&](int minute, int kinds) { const auto t = day.startOfDay().addSecs(60 * minute); return EventList::Item{{t, t.addSecs(20), kinds}, 0, QStringLiteral("Yard")}; };
        EventStore store;
        EventList list(&store);
        list.resize(800, 700);
        list.show();
        const auto rows = [&] { QStringList out; for (const auto &i : list.items()) out << i.what.start.toString("HH:mm") + (i.inside ? "*" : i.each.isEmpty() ? "" : i.open ? "-" : "+"); return out; };
        const QList<EventList::Item> today = EventList::visits({at(700, D::Animal), at(609, D::Animal), at(606, D::Animal), at(604, D::Person), at(603, D::Animal), at(600, D::Animal)});
        const QList<EventList::Item> before = EventList::visits({at(500, D::Person), at(499, D::Person)});
        const QList<EventList::Head> heads{{"Today", "6 events", 3}, {"Yesterday", "2 events", 1}};
        list.setItems(today + before, heads);
        QCOMPARE(rows(), QStringList({"11:40", "10:04", "10:00+", "08:19+"}));
        // The pictures of a visit are those of the first, a middle and the last one, and each is played from its own start.
        QSignalSpy picked(&list, &EventList::picked);
        const auto click = [&](const QRect &r) { QTest::mouseClick(list.viewport(), Qt::LeftButton, {}, r.center()); };
        click(list.pictureRect(2, 1));
        QCOMPARE(picked.takeFirst(), QVariantList({2, 6 * 600}));
        click(list.pictureRect(2, 2));
        QCOMPARE(picked.takeFirst(), QVariantList({2, 9 * 600}));
        QCOMPARE(list.selected(), 2);
        click(list.pictureRect(3, 2)); // there were only two
        QVERIFY(picked.isEmpty() && list.isOpen(3));
        QCOMPARE(rows(), QStringList({"11:40", "10:04", "10:00+", "08:19-", "08:20*", "08:19*"}));
        list.setOpen(2, true);
        QCOMPARE(rows(), QStringList({"11:40", "10:04", "10:00-", "10:09*", "10:06*", "10:03*", "10:00*", "08:19-", "08:20*", "08:19*"}));
        QCOMPARE(list.heads()[0].rows, 7);
        QCOMPARE(list.heads()[1].rows, 3);
        QCOMPARE(list.selected(), 2);
        // Those inside are rows like any other.
        list.verticalScrollBar()->setValue(0);
        list.setOpen(3, true);
        QVERIFY(list.isOpen(3) && list.secondRect(3, 0).x() > list.arrowRect(2).x() + 20 && list.secondRect(3, list.secondCount(3) - 1).right() < list.viewport()->width());
        list.setOpen(3, false);
        list.select(4, false);
        QTest::keyClick(&list, Qt::Key_Return);
        QCOMPARE(picked.takeFirst(), QVariantList({4, 0}));
        // Left goes to the visit, and then closes it.
        QTest::keyClick(&list, Qt::Key_Left);
        QCOMPARE(list.selected(), 2);
        QTest::keyClick(&list, Qt::Key_Left);
        QCOMPARE(rows(), QStringList({"11:40", "10:04", "10:00+", "08:19-", "08:20*", "08:19*"}));
        // Closed around the selected one, and opened for one that is asked for.
        list.reveal(0, at(603, 0).what.start);
        list.select(5, false);
        QCOMPARE(list.items()[5].what.start, at(603, 0).what.start);
        list.setOpen(2, false);
        QCOMPARE(list.selected(), 2);
        // One that was seen once comes back: the row stays the selected one.
        list.select(0, false);
        list.setItems(EventList::visits({at(703, D::Animal), at(700, D::Animal), at(604, D::Person)}));
        QCOMPARE(rows(), QStringList({"11:40+", "10:04"}));
        QCOMPARE(list.selected(), 0);
    }
    void aVisitOpens()
    {
        using D = Detection;
        const QDateTime now(day, QTime(12, 0));
        const auto at = [&](int minute) { const auto t = day.startOfDay().addSecs(60 * minute); return D{t, t.addSecs(20), D::Animal}; };
        EventStore store;
        Camera yard;
        yard.name = "Yard";
        yard.online = false; // so it isn't asked
        store.learn(0, day, day.startOfDay(), now, {at(600), at(603), at(606), at(700)});
        RecentAlerts side(&store);
        RecentAlerts::clock = [&] { return now; };
        side.setCameras({yard});
        side.choose(false, {});
        side.setActive(true);
        QSignalSpy picked(&side, &RecentAlerts::picked);
        AlertList *list = side.list();
        const auto texts = [&] { QStringList out; for (int i = 0; i < list->count(); ++i) out << list->item(i)->text(); return out; };
        const QStringList closed{"20 min ago", "10:00–10:06"}, open{"20 min ago", "10:00–10:06", "10:06:00", "10:03:00", "10:00:00"};
        QCOMPARE(texts(), closed);
        list->setCurrentRow(1);
        QTest::keyClick(list, Qt::Key_Return);
        QCOMPARE(texts(), open);
        QVERIFY(picked.isEmpty() && list->currentRow() == 1);
        // It stays open while it goes on, and each one can be played.
        store.learn(0, day, day.startOfDay(), now, {at(600), at(603), at(606), at(610), at(700)});
        side.setButtons(recent::Usual);
        QCOMPARE(texts(), QStringList({"20 min ago", "10:00–10:10", "10:10:00", "10:06:00", "10:03:00", "10:00:00"}));
        QVERIFY(list->currentRow() == 1);
        list->setCurrentRow(4);
        QTest::keyClick(list, Qt::Key_Return);
        QCOMPARE(picked.size(), 1);
        QCOMPARE(picked[0][0].value<EventList::Item>().what.start, at(603).start);
        list->setCurrentRow(1);
        QTest::keyClick(list, Qt::Key_Return);
        QCOMPARE(list->count(), 2);
        side.setGrouping({.on = false});
        QCOMPARE(texts(), QStringList({"20 min ago", "10:10", "10:06", "10:03", "10:00"}));
        side.setGrouping({});
        QCOMPARE(list->count(), 2);
        for (auto *a : side.findChild<QMenu *>(QStringLiteral("recentCameras"))->actions())
            if (a->text() == u"Group repeated alerts") { // for now, whatever is set
                a->trigger();
                QVERIFY(!a->isChecked() && list->count() == 5);
                side.setGrouping({});
                QVERIFY(a->isChecked() && list->count() == 2);
            }
        RecentAlerts::clock = {};
    }
    void alertListKeepsItsPlace()
    {
        EventStore store;
        AlertList list(&store);
        list.resize(220, 500);
        list.show();
        const QDateTime now(day, QTime(12, 0));
        QList<EventList::Item> items;
        for (int i = 0; i < 30; ++i)
            items << EventList::Item{{now.addSecs(-i * 100 - 100), now.addSecs(-i * 100 - 90), Detection::Person}, i % 2, "Porch"};
        list.setItems(items, now);
        QCOMPARE(list.count(), 30);
        QCOMPARE(list.item(1)->data(Qt::AccessibleTextRole).toString(), QString("Person, Porch, 3 min ago"));
        list.setCurrentRow(12);
        list.verticalScrollBar()->setValue(list.verticalScrollBar()->maximum() / 2);
        const int first = list.rowsInView().first, y = list.visualItemRect(list.item(first)).y();
        QVERIFY(first > 3 && list.rowsInView().second > first);
        // Two new ones, and one that goes away.
        auto more = items;
        more.removeAt(2);
        more.prepend({{now.addSecs(-10), now, Detection::Animal}, 0, "Porch"});
        more.prepend({{now.addSecs(-5), now, Detection::Vehicle}, 1, "Drive"});
        list.setItems(more, now);
        QCOMPARE(list.currentRow(), 13);
        QCOMPARE(list.visualItemRect(list.item(first + 1)).y(), y);
        QCOMPARE(list.at(0).camera, QString("Drive"));
        // At the top, new ones come into view.
        list.verticalScrollBar()->setValue(0);
        list.setItems(items, now);
        QVERIFY(list.count() == 30 && list.verticalScrollBar()->value() == 0);
        // An event that goes on keeps its row, and its picture until there is another.
        QImage red(480, 270, QImage::Format_RGB32);
        red.fill(Qt::red);
        store.add(EventStore::key(0, items[0].what), EventStore::Role::Best, 5, red);
        QVERIFY(!list.picture(0).isNull() && list.picture(1).isNull());
        list.setCurrentRow(0);
        QListWidgetItem *row = list.item(0);
        items[0].what.end = now;
        list.setItems(items, now);
        QVERIFY(list.item(0) == row && list.currentRow() == 0 && !list.picture(0).isNull());
        QVERIFY(qRed(list.grab().toImage().pixel(100, 40)) > 200);
        // Opened with a click or a key.
        QSignalSpy picked(&list, &AlertList::picked);
        QTest::mouseClick(list.viewport(), Qt::LeftButton, {}, list.visualItemRect(list.item(1)).center());
        QTest::keyClick(&list, Qt::Key_Down);
        QTest::keyClick(&list, Qt::Key_Return);
        QCOMPARE(picked, (QList<QVariantList>{{1}, {2}}));
    }
    void nightIsDarkInAnyTheme()
    {
        const auto before = theme::mode();
        theme::setMode(theme::Mode::Light);
        QWidget all;
        auto *in = new QToolButton(&all), *other = new QToolButton;
        const QScopedPointer<QToolButton> gone(other);
        const auto ink = [](const QToolButton *b) {
            const QImage i = theme::icon(QStringLiteral("sidebar"), b).pixmap(24, 24).toImage();
            int most = -1;
            for (int y = 0; y < i.height(); ++y)
                for (int x = 0; x < i.width(); ++x)
                    if (i.pixelColor(x, y).alpha() == 255)
                        most = qMax(most, qGray(i.pixel(x, y)));
            return most;
        };
        QVERIFY(!theme::of(in).dark && ink(in) < 60);
        theme::setNight(&all, true);
        QVERIFY(theme::of(in).dark && !theme::of(other).dark && ink(in) > 200 && ink(other) < 60);
        theme::setMode(theme::Mode::Dark);
        theme::setMode(theme::Mode::Light);
        QVERIFY(theme::of(in).dark && all.styleSheet().contains(theme::of(in).surface.name()));
        theme::setNight(&all, false);
        QVERIFY(!theme::of(in).dark && all.styleSheet().isEmpty() && ink(in) < 60);
        theme::setMode(before);
    }
    void sidebarsAreMirrored()
    {
        QWidget page;
        page.resize(1000, 600);
        auto *panel = new QWidget(&page);
        panel->setObjectName(QStringLiteral("one"));
        auto *head = new QHBoxLayout(panel);
        head->addWidget(new QLabel(QStringLiteral("Title")), 1);
        Sidebar bar(panel, head, QStringLiteral("Show it (X)"), QStringLiteral("Hide it (X)"), &page);
        QSignalSpy wanted(&bar, &Sidebar::wanted);
        const auto at = [&](Qt::Edge e, bool full) {
            bar.setEdge(e);
            bar.place(full);
            head->activate();
            return std::pair(bar.handle()->geometry(), bar.hideButton()->x());
        };
        panel->resize(Sidebar::Width, 600);
        const auto [left, inner] = at(Qt::LeftEdge, false);
        const auto [right, outer] = at(Qt::RightEdge, false);
        QCOMPARE(left, QRect(0, 268, Sidebar::Handle, 64));
        QCOMPARE(right, QRect(1000 - Sidebar::Handle, 268, Sidebar::Handle, 64));
        QCOMPARE(inner + bar.hideButton()->width() + outer, Sidebar::Width);
        QVERIFY(inner > outer);
        QCOMPARE(at(Qt::RightEdge, true).first.width(), Sidebar::HandleFull);
        bar.show(false, true);
        QVERIFY(!bar.open() && bar.width() == 0 && bar.handleWidth() == Sidebar::HandleFull);
        QVERIFY(bar.show(true, false) && !bar.show(true, false) && bar.open() && bar.width() == Sidebar::Width && bar.handleWidth() == 0);
        QCOMPARE(bar.handle()->accessibleName(), QStringLiteral("Show it (X)"));
        bar.handle()->click();
        bar.hideButton()->click();
        QCOMPARE(wanted, (QList<QVariantList>{{true}, {false}}));
    }
    void recentAlertsAreRemembered()
    {
        QTemporaryDir dir;
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        Settings s = Settings::load();
        QVERIFY(!s.recent && s.recentKinds == recent::Usual && s.eventCameras.isEmpty() && !s.eventsByCamera);
        s.eventsByCamera = true;
        s.eventsShape = 2;
        s.eventsOrder = {1003, 0, 2};
        s.recent = true;
        s.recentKinds = Detection::Animal | Detection::Motion;
        QVERIFY(s.recentOnScreen && s.recentCameras.isEmpty());
        s.recentOnScreen = false;
        s.recentCameras = {2, 1003};
        s.save();
        QVERIFY(Settings::load().eventsByCamera && Settings::load().eventsShape == 2);
        QCOMPARE(Settings::load().eventsOrder, (QList<int>{1003, 0, 2}));
        QVERIFY(Settings::load().recent && !Settings::load().recentFull); // full screen has its own
        {   // but it was one setting for both before
            QSettings f(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("reostation"), QStringLiteral("reostation"));
            QVERIFY(f.contains(QStringLiteral("recent/full")));
            f.remove(QStringLiteral("recent/full"));
        }
        QVERIFY(Settings::load().recentFull && !Settings::load().swapped);
        s.swapped = true;
        s.save();
        QVERIFY(Settings::load().swapped);
        QVERIFY(!Settings::load().recentOnScreen && Settings::load().recentCameras == s.recentCameras);
        QVERIFY(Settings::load().recent && Settings::load().recentKinds == s.recentKinds);
        QVERIFY(Settings::load().grouping == alerts::Grouping{} && s.grouping.wants(0, Detection::Motion));
        s.grouping = {.on = false, .kinds = Detection::Animal, .pause = 30, .cameras = {{0, 0}, {1003, Detection::Person | Detection::Motion}}};
        s.groups = {{1, QStringLiteral("Front"), {0, 1}}}; // both are saved
        s.save();
        s.save();
        QVERIFY(Settings::load().grouping == s.grouping && Settings::load().groups.size() == 1);

        EventStore store;
        RecentAlerts side(&store);
        QSignalSpy changed(&side, &RecentAlerts::buttonsChanged);
        side.setButtons(s.recentKinds);
        QVERIFY(changed.isEmpty());
        for (auto *a : side.findChild<QMenu *>(QStringLiteral("recentCameras"))->actions())
            if (const int kind = a->data().toInt() - CameraPick::Kinds; kind > 0) {
                QCOMPARE(a->isChecked(), bool(s.recentKinds & kind));
                if (kind == Detection::Person)
                    a->trigger();
            }
        QCOMPARE(changed, (QList<QVariantList>{{Detection::Animal | Detection::Motion | Detection::Person}}));
        // Nothing is asked for without a device, or for cameras that sleep.
        Camera cam;
        cam.online = cam.battery = true;
        side.setCameras({cam});
        side.follow({0});
        side.setActive(true);
        QTest::qWait(400);
        QVERIFY(side.asked() == 0 && side.stateText().startsWith("Battery cameras"));
    }
    void camerasArePicked()
    {
        QList<Camera> cams;
        for (int ch : {0, 1, 2}) {
            Camera c;
            c.channel = ch;
            c.name = QStringLiteral("Camera %1").arg(ch);
            c.online = true;
            cams << c;
        }
        using P = CameraPick;
        QCOMPARE(P::known({0, 7}, cams), QSet<int>({0})); // 7 isn't there right now
        QVERIFY(P::known({7}, cams).isEmpty() && P::known({0, 1, 2}, cams).isEmpty());
        QCOMPARE(P::toggled({}, cams, 1), QSet<int>({1}));
        QCOMPARE(P::toggled({0, 7}, cams, 1), QSet<int>({0, 1, 7})); // and it isn't forgotten
        QVERIFY(P::toggled({1}, cams, 1).isEmpty() && P::toggled({0, 1}, cams, 2).isEmpty()); // none and all are the same
        P pick(QStringLiteral("x"));
        pick.offerOnScreen();
        QSignalSpy chosen(&pick, &P::chosen);
        pick.fill(cams, {{4, QStringLiteral("Front & side"), {0, 1}}}, {0, 1}, true);
        QCOMPARE(pick.text(), QString("Cameras on screen  ▾"));
        const auto entry = [&](int what) { for (auto *a : pick.menu()->actions()) if (!a->isSeparator() && a->data().toInt() == what) return a; return (QAction *)nullptr; };
        entry(2)->trigger();
        QCOMPARE(chosen.takeFirst().first().value<QSet<int>>(), QSet<int>({2})); // begins anew
        pick.fill(cams, {{4, QStringLiteral("Front & side"), {0, 1}}}, {0, 1});
        QVERIFY(pick.text().startsWith("Front && side") && entry(-14)->isChecked() && entry(0)->isChecked() && !entry(2)->isChecked());
        entry(2)->trigger();
        QVERIFY(chosen.takeFirst().first().value<QSet<int>>().isEmpty()); // that's all of them
    }
    void camerasOnScreenArePicked()
    {
        QList<Camera> cams;
        for (int ch : {0, 1, 2, devices::Lens + 2}) {
            Camera c;
            c.channel = ch;
            c.name = QStringLiteral("Camera %1").arg(ch);
            c.online = ch != 1;
            cams << c;
        }
        const QList<CameraGroup> all{{4, QStringLiteral("Front"), {0, 2}}, {5, QStringLiteral("Cabin"), {1003}}, {6, QStringLiteral("Both"), {1, 1003}}};
        CameraPick pick(QStringLiteral("x"));
        pick.setExact();
        QSignalSpy chosen(&pick, &CameraPick::chosen), flipped(&pick, &CameraPick::toggleWanted), saved(&pick, &CameraPick::groupWanted);
        const auto entry = [&](const QString &text) { for (auto *a : pick.menu()->actions()) if (a->text() == text) return a; return (QAction *)nullptr; };
        const auto checked = [&] { QStringList out; for (auto *a : pick.menu()->actions()) if (a->isChecked()) out << a->text(); return out; };
        const QString save = QStringLiteral("Save as group…");

        // All of them: each has its mark, so that a click takes that one out.
        pick.fill(cams, all, {0, 1, 2, 502});
        QCOMPARE(checked(), QStringList({"All cameras", "Camera 0", "Camera 1 (offline)", "Camera 2", "Camera 502"}));
        QVERIFY(pick.text().startsWith("All cameras") && !entry(save)->isEnabled());
        entry("Camera 2")->trigger();
        QVERIFY(chosen.isEmpty() && flipped.takeFirst().first().toInt() == 2);

        // One, and then none is still that one.
        pick.fill(cams, all, {1});
        QVERIFY(pick.text().startsWith("Both") && checked() == QStringList({"Both", "Camera 1 (offline)"})); // the rest of the group isn't there
        entry(save)->trigger();
        QCOMPARE(saved.takeFirst().first().value<QSet<int>>(), QSet<int>({1}));
        entry("Camera 1 (offline)")->trigger();
        QVERIFY(chosen.isEmpty() && flipped.takeFirst().first().toInt() == 1);

        // A second lens goes with its camera, and what isn't there is saved again.
        pick.fill(cams, all, {0, 2, 502, 1003});
        QVERIFY(pick.text().startsWith("Front") && entry("Camera 502")->isChecked());
        QVERIFY(pick.toolTip().contains("On screen: Camera 0, Camera 2, Camera 502"));
        entry(save)->trigger();
        QCOMPARE(saved.takeFirst().first().value<QSet<int>>(), QSet<int>({0, 2, 1003}));
        pick.fill(cams, all, {0, 2}); // without the lens they are still the same cameras
        QVERIFY(pick.text().startsWith("Front"));
        entry("Front")->trigger();
        QCOMPARE(chosen.takeFirst().first().value<QSet<int>>(), QSet<int>({0, 2}));
        entry("All cameras")->trigger();
        QVERIFY(chosen.takeFirst().first().value<QSet<int>>().isEmpty());
        QVERIFY(!entry("Cabin")->isEnabled());
    }
    void eventPicturesAreKept()
    {
        QTemporaryDir dir;
        const QString folder = dir.filePath("events");
        const Detection d{QDateTime(day, QTime(1, 2, 3)), QDateTime(day, QTime(1, 2, 33)), Detection::Person};
        const QString key = EventStore::key(4, d);
        EventStore store(folder);
        QImage i(480, 270, QImage::Format_RGB32);
        i.fill(Qt::red);
        for (int k = 0; k < 3; ++k)
            EventStore::save(folder, key, EventStore::Role(k), k * 50 - 7, i);
        for (int s : {100, -5, 10, 95})
            EventStore::save(folder, key, EventStore::Role::Second, s, i);
        QFile other(folder + "/20250312-notes.jpg"); // not one of ours
        QVERIFY(other.open(QIODevice::WriteOnly));
        store.loadDay(day);
        QVERIFY(store.entry(key).ready() && !store.entry(key).all);
        QCOMPARE(store.entry(key).main[0], -7);
        QCOMPARE(store.entry(key).seconds, QList<int>({-5, 10, 95, 100}));
        QCOMPARE(store.picture(key, EventStore::Role::Second, -5).size(), QSize(480, 270));
        QVERIFY(store.picture(key, EventStore::Role::Second, 7).isNull());
        EventStore::saveFinished(folder, key);
        EventStore again(folder);
        again.loadDay(day.addDays(1));
        QVERIFY(!again.entry(key).ready());
        again.loadDay(day);
        QVERIFY(again.entry(key).all);
        EventStore::prune(folder, 1);
        QCOMPARE(QDir(folder).entryList(QDir::Files), QStringList("20250312-notes.jpg")); // empty, so it takes no room
        // Room is made while it runs, too.
        const QString base = dir.filePath("all"), recorder = base + "/one";
        QVERIFY(QDir().mkpath(recorder));
        const qint64 before = EventStore::often;
        const auto back = qScopeGuard([before] { EventStore::often = before; });
        QFile large(recorder + "/20250101000000-1-1-a0.jpg");
        QVERIFY(large.open(QIODevice::WriteOnly) && large.resize(EventStore::Most + 1) && large.setFileTime(QDateTime(day, QTime(0, 0)).addYears(-1), QFileDevice::FileModificationTime));
        large.close();
        EventStore::often = 1'000'000'000;
        EventStore::save(recorder, key, EventStore::Role::Begin, 0, i);
        QVERIFY(large.exists());
        EventStore::often = 1;
        EventStore::save(recorder, key, EventStore::Role::Best, 5, i);
        QVERIFY(!large.exists());
        QCOMPARE(QDir(recorder).entryList(QDir::Files).size(), 2);
        // Out of sight they needn't be in memory.
        EventStore few(recorder);
        few.loadDay(day);
        QCOMPARE(few.entry(key).main.size(), 2);
        const auto shown = [&] { return !few.picture(key, EventStore::Role::Best, 5).isNull(); };
        few.add(key, EventStore::Role::End, 9, i); // that one never reached the disk
        QVERIFY(shown() && few.entry(key).ready());
        few.rest();
        QVERIFY(!few.picture(key, EventStore::Role::End, 9).isNull());
        QVERIFY(QFile::remove(recorder + '/' + key + "-b5.jpg"));
        QVERIFY(!shown()); // so it wasn't in memory any more
        // What had to go is fetched again when the day is opened the next time.
        few.loadDay(day);
        QVERIFY(!few.entry(key).ready() && few.entry(key).main.size() == 1);
        EventStore::save(recorder, key, EventStore::Role::Best, 5, i);
        few.loadDay(day);
        QVERIFY(few.entry(key).main.size() == 2 && shown());
    }
    void alertsAreChosenPerCamera()
    {
        AlertSettings s({});
        QSignalSpy changed(&s, &AlertSettings::changed);
        s.setCameras({{0, "Porch", {}, true}, {1, "Drive", {}, true}, {2, "Shed", {}, false}}, {{0, Detection::Person | Detection::Animal}, {1, 0}});
        QVERIFY(s.box(0, Detection::Person)->isChecked() && !s.box(0, Detection::Motion)->isChecked());
        QVERIFY(!s.box(0, Detection::Vehicle) && !s.box(1, Detection::Person) && s.box(1, Detection::Motion) && !s.box(2, Detection::Motion));
        QVERIFY(!s.box(1, Detection::Motion)->isEnabled()); // all of it is off
        alerts::Rules r;
        r.on = true;
        s.setRules(r);
        QVERIFY(changed.isEmpty());
        s.box(1, Detection::Motion)->click();
        s.box(0, Detection::Animal)->click();
        s.box(0, Detection::Person)->click();
        QCOMPARE(changed.size(), 3);
        QCOMPARE(s.rules().wanted(0), int(Detection::Animal));
        QVERIFY(s.rules().wanted(1) & Detection::Motion);
    }
    void secondStartWakesTheFirst()
    {
        QTemporaryDir dir;
        const QString name = dir.filePath("one");
        QVERIFY(!OnlyOne::wake(name, {}));
        QByteArray got = "nothing";
        for (int round = 0; round < 2; ++round) { // the second over a socket left behind
            auto *one = new OnlyOne;
            QVERIFY(one->claim(name, [&](const QByteArray &t) { got = t; }));
            bool woke = false;
            std::thread other([&] { woke = OnlyOne::wake(name, "token"); });
            QTRY_COMPARE(got, QByteArray("token"));
            QTest::qWait(100);
            other.join();
            QVERIFY(woke);
            got.clear();
            delete one;
            QFile left(name); // as after a crash
            QVERIFY(left.open(QIODevice::WriteOnly));
        }
    }
    void nobodyWakesOneThatIsLeaving()
    {
        QTemporaryDir dir;
        const QString name = dir.filePath("one");
        OnlyOne one;
        int calls = 0;
        QVERIFY(one.claim(name, [&](const QByteArray &) { ++calls; }));
        QLocalSocket late; // got in just before, and asks only afterwards
        late.connectToServer(name);
        QVERIFY(late.waitForConnected(500));
        QTest::qWait(50);
        one.release();
        late.write("show token\n");
        late.flush();
        QVERIFY(!OnlyOne::wake(name, "token"));
        QTest::qWait(200);
        QCOMPARE(calls, 0);
        OnlyOne next;
        QVERIFY(next.claim(name, [&](const QByteArray &) { calls += 10; }));
        bool woke = false;
        std::thread other([&] { woke = OnlyOne::wake(name, {}); });
        QTRY_COMPARE(calls, 10);
        QTest::qWait(100);
        other.join();
        QVERIFY(woke);
    }
    void clocksChange()
    {
        qputenv("TZ", "America/Chicago");
        tzset();
        const auto back = qScopeGuard([] { qunsetenv("TZ"); tzset(); });
        Timeline t;
        t.resize(2400, 120);
        for (const QDate day : {QDate(2026, 3, 8), QDate(2026, 11, 1), QDate(2026, 12, 24)}) {
            t.setDay(day);
            QSignalSpy picked(&t, &Timeline::timePicked);
            const double length = double(day.startOfDay().secsTo(day.addDays(1).startOfDay()));
            const QDateTime noon(day, QTime(12, 0)), late(day, QTime(23, 30));
            for (const QDateTime &when : {noon, late}) {
                const QPoint at(int(double(day.startOfDay().secsTo(when)) / length * 2400), 40);
                QTest::mouseClick(&t, Qt::LeftButton, {}, at);
                QVERIFY(!picked.isEmpty());
                QVERIFY2(qAbs(picked.last()[0].toDateTime().secsTo(when)) < 60, qPrintable(picked.last()[0].toDateTime().toString()));
            }
        }
    }
    void startsWithTheDesktop()
    {
        QStandardPaths::setTestModeEnabled(true);
        const auto back = qScopeGuard([] { autostart::set(false); QStandardPaths::setTestModeEnabled(false); });
        QVERIFY(autostart::set(false) && !autostart::on());
        QVERIFY(autostart::set(true) && autostart::on());
#ifndef Q_OS_WIN
        QFile f(autostart::path());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray t = f.readAll();
        QVERIFY(t.startsWith("[Desktop Entry]\n") && t.contains("--hidden\n") && t.contains("Exec=\"/"));
        if (QFile::exists("/run/systemd/system") && !autostart::sandboxed()) { // it is started again after a crash
            QFile r(autostart::restartPath());
            QVERIFY(r.open(QIODevice::ReadOnly) && r.readAll().contains("\nRestart=on-failure\n"));
            r.close();
            QVERIFY(r.open(QIODevice::WriteOnly) && r.write("mine") == 4); // what someone changed stays
            r.close();
            autostart::update();
            QVERIFY(r.open(QIODevice::ReadOnly) && r.readAll() == "mine");
            QVERIFY(r.remove());
            autostart::update(); // of an entry from before this existed
            QVERIFY(r.exists() && autostart::set(false) && !QFileInfo::exists(QFileInfo(r).path()));
            autostart::update();
            QVERIFY(!r.exists() && autostart::set(true));
        }
#endif
        QVERIFY(autostart::set(false) && !autostart::on());
    }
    void weeksArePainted()
    {
        for (int first : {1, 7}) { // the table begins with Monday, or with Sunday
            WeekGrid g(first);
            g.resize(760, 300);
            int saturday = 0;
            for (int row = 0; row < 7; ++row)
                if ((int(QLocale().firstDayOfWeek()) - 1 + row) % 7 + 1 == 6)
                    saturday = row;
            QTest::mouseClick(&g, Qt::LeftButton, {}, g.dayName(saturday).center().toPoint());
            QCOMPARE(g.table(), QString((first == 1 ? 5 : 6) * 24, '0') + QString(24, '1') + QString((first == 1 ? 1 : 0) * 24, '0'));
            QTest::mouseClick(&g, Qt::LeftButton, {}, g.dayName(saturday).center().toPoint());
            QVERIFY(!g.table().contains('1'));
            const auto drag = [&](QPoint a, QPoint b) {
                QTest::mousePress(&g, Qt::LeftButton, {}, a);
                QMouseEvent move(QEvent::MouseMove, QPointF(b), g.mapToGlobal(QPointF(b)), Qt::NoButton, Qt::LeftButton, {});
                QCoreApplication::sendEvent(&g, &move);
                QTest::mouseRelease(&g, Qt::LeftButton, {}, b);
            };
            drag(g.cell(1, 8).center().toPoint(), g.cell(3, 16).center().toPoint());
            QCOMPARE(g.table().count('1'), 27);
            QCOMPARE(g.table()[g.dayOf(2) * 24 + 12], QChar('1'));
            QTest::mouseClick(&g, Qt::LeftButton, {}, QPoint(int(g.cell(0, 12).center().x()), 8)); // that hour, every day
            QCOMPARE(g.table().count('1'), 31);
        }
    }
    void zonesAreDrawn()
    {
        ZoneCanvas c;
        c.resize(960, 540);
        QImage p(1600, 900, QImage::Format_RGB32);
        p.fill(QColor(120, 160, 120));
        c.setPicture(p);
        c.setGrid(80, 60, {});
        QCOMPARE(c.cells().count('1'), 4800);
        const auto drag = [&](QPointF a, QPointF b) {
            const QRectF r = c.area();
            const auto at = [&](QPointF f) { return QPoint(qRound(r.x() + f.x() * r.width()), qRound(r.y() + f.y() * r.height())); };
            QTest::mousePress(&c, Qt::LeftButton, {}, at(a));
            QMouseEvent move(QEvent::MouseMove, QPointF(at(b)), c.mapToGlobal(QPointF(at(b))), Qt::NoButton, Qt::LeftButton, {});
            QCoreApplication::sendEvent(&c, &move);
            QTest::mouseRelease(&c, Qt::LeftButton, {}, at(b));
        };
        drag({0.501, 0.001}, {0.999, 0.499}); // ignore the upper right quarter
        const QString quarter = c.cells();
        QCOMPARE(quarter.count('0'), 1200);
        QVERIFY(quarter[79] == '0' && quarter[39] == '1' && quarter[40] == '0' && quarter[29 * 80 + 40] == '0' && quarter[30 * 80 + 40] == '1');
        const QImage seen = c.grab().toImage();
        const double dpr = seen.devicePixelRatio();
        QVERIFY(qGray(seen.pixel(QPoint(int(700 * dpr), int(100 * dpr)))) < 110 && qGray(seen.pixel(QPoint(int(200 * dpr), int(100 * dpr)))) > 130);
        c.setWatching(true);
        c.setBrush(true);
        drag({0.6, 0.25}, {0.9, 0.25}); // one quick stroke, without holes
        for (int x = 49; x < 72; ++x)
            QCOMPARE(c.cells()[15 * 80 + x], QChar('1'));
        c.undo();
        QCOMPARE(c.cells(), quarter);
        QTest::mouseClick(&c, Qt::LeftButton, {}, QPoint(3000, 3000));
        c.setBrush(false);
        drag({0.2, 0.2}, {0.2, 0.2}); // only a click
        QCOMPARE(c.cells(), quarter);
        QVERIFY(c.canUndo());
        c.undo();
        QVERIFY(!c.canUndo() && !c.cells().contains('0'));

        c.setMost(2);
        c.setBoxes({});
        drag({0.1, 0.1}, {0.3, 0.4});
        QCOMPARE(c.boxes().size(), 1);
        QVERIFY(qAbs(c.boxes()[0].width() - 0.2) < 0.01 && c.selected() == 0);
        drag({0.2, 0.2}, {-3, 0.2}); // moved, and stops at the edge
        QVERIFY(qAbs(c.boxes()[0].left()) < 1e-9 && qAbs(c.boxes()[0].width() - 0.2) < 0.01);
        drag({c.boxes()[0].right(), c.boxes()[0].bottom()}, {0.5, 0.8});
        QVERIFY(qAbs(c.boxes()[0].right() - 0.5) < 0.01 && qAbs(c.boxes()[0].bottom() - 0.8) < 0.01);
        drag({0.7, 0.7}, {0.9, 0.9});
        QCOMPARE(c.boxes().size(), 2);
        QSignalSpy refused(&c, &ZoneCanvas::refused);
        drag({0.6, 0.1}, {0.8, 0.2});
        QCOMPARE(refused.size(), 1);
        QCOMPARE(c.boxes().size(), 2);
        drag({0.8, 0.8}, {0.8, 0.8});
        QTest::keyClick(&c, Qt::Key_Delete);
        QCOMPARE(c.boxes().size(), 1);
        c.undo();
        QCOMPARE(c.boxes().size(), 2);
        device::Field f;
        f.kind = device::Field::Zone;
        QCOMPARE(ZoneEditor::summary(f, QString(4800, '1')), QString("The whole picture"));
        QCOMPARE(ZoneEditor::summary(f, quarter), QString("75% of the picture"));
        QCOMPARE(ZoneEditor::summary(f, QString(4799, '1') + '0'), QString("99% of the picture"));
    }
    void stoppingNeverWaits()
    {
        const Unreachable off;
        Silent mute;
        for (const bc::Endpoint &ep : {off.ep, mute.ep})
            for (const auto &[name, start] : connected()) {
                auto one = start(ep);
                QTest::qWait(300);
                QElapsedTimer t;
                t.start();
                one.reset();
                const double ms = double(t.nsecsElapsed()) / 1e6;
                // What is left behind ends soon, too, so the program can.
                const bool ended = QThreadPool::globalInstance()->waitForDone(4000);
                std::printf("      %s, %s: stopped in %.2f ms, gone after %.0f ms\n", name, ep.port == off.ep.port ? "no connection" : "no answer", ms, double(t.nsecsElapsed()) / 1e6);
                QVERIFY2(ms < 50, name);
                QVERIFY2(ended, name);
            }
        QCOMPARE(mute.count(), 0);
    }
    void neverMoreConnectionsThanBefore()
    {
        for (const auto &[name, start] : connected()) {
            Silent mute;
            for (int i = 0; i < 6; ++i) { // also from one that takes the place of another
                const auto one = start(mute.ep);
                QTest::qWait(i % 2 ? 120 : 20);
            }
            const auto last = start(mute.ep);
            QTRY_COMPARE_WITH_TIMEOUT(mute.count(), 1, 5000);
            std::printf("      %s: %d connections, at most %d at once\n", name, mute.all, mute.most);
            QVERIFY2(mute.most == 1, name);
        }
        QVERIFY(QThreadPool::globalInstance()->waitForDone(4000));
    }
    void nothingComesAfterStopping()
    {
        int heard = 0;
        std::atomic<bool> told{false};
        LongJob job;
        job.start("test", [&](LongJob::Run &run) {
            run.tell([&] { ++heard; });
            told = true;
            while (run.rest(1000)) { }
        });
        while (!told)
            QThread::msleep(1);
        job.stop(); // it has said something that hasn't arrived yet
        QTest::qWait(50);
        QCOMPARE(heard, 0);
        job.start("test", [&](LongJob::Run &run) { run.tell([&] { ++heard; }); });
        QTRY_COMPARE(heard, 1);
    }
    void momentsOnTheTimeline()
    {
        const QDate day(2026, 12, 24);
        const auto t = [&](int h, int m, int s = 0) { return QDateTime(day, QTime(h, m, s)); };
        const QList<Span> all{{t(1, 0), t(3, 0)}, {t(10, 4, 7), t(10, 4, 40)}, {t(12, 0), t(12, 0, 2)}};
        // The whole day on a page of 1200 pixels: every ten minutes. Closer up it gets finer.
        QCOMPARE(PastPictures::moment(all, t(1, 27, 13), 72), t(1, 20));
        QCOMPARE(PastPictures::moment(all, t(1, 27, 13), 12), t(1, 26));
        QCOMPARE(PastPictures::moment(all, t(1, 27, 13), 0.05), t(1, 27, 10));
        // Never outside of the recording it points at, or the recorder would refuse and hang up.
        QCOMPARE(PastPictures::moment(all, t(10, 4, 20), 72), t(10, 4, 7));
        QCOMPARE(PastPictures::moment(all, t(2, 59, 59), 0.05), t(2, 59, 50));
        QCOMPARE(PastPictures::moment(all, t(10, 4, 39), 0.05), t(10, 4, 30));
        QCOMPARE(PastPictures::moment(all, t(12, 0, 1), 72), t(12, 0));
        for (const QDateTime &gap : {t(0, 59, 59), t(3, 0), t(9, 0), t(10, 4, 50), t(23, 0)})
            QVERIFY(!PastPictures::moment(all, gap, 72));
        QVERIFY(!PastPictures::moment({}, t(1, 0), 72));
    }
    void namesStayInsideTheFolder()
    {
        QCOMPARE(SaveDialog::folderName("Fence blew over", day), QString("2025-03-12 Fence blew over"));
        QVERIFY(!SaveDialog::folderName("../../etc/x", day).contains('/'));
        QCOMPARE(SaveDialog::folderName(" .. ", day), QString());
        const Camera c{0, "a/../b", {}, true};
        const QDateTime a(day, QTime(1, 2, 3));
        QCOMPARE(SaveDialog::fileName(c, a, a.addSecs(5)), QString("a-..-b-20250312010203-20250312010208.mp4"));
    }
};
QTEST_MAIN(TestUi)
#include "test_ui.moc"
