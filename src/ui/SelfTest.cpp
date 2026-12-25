#include "SelfTest.h"
#include "CameraList.h"
#include "CutPage.h"
#include "CutSave.h"
#include "LiveView.h"
#include "LayoutEditor.h"
#include "MainWindow.h"
#include "MpvWidget.h"
#include "PlaybackView.h"
#include "PtzPad.h"
#include "RecorderPage.h"
#include "SaveDialog.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLineEdit>
#include <QTimer>
#include <QToolButton>
#include <QImage>
#include <QLineF>
#include <QWheelEvent>
#include <QtTest>
#include <cstdio>
#include <ctime>
#include <functional>

static bool waitFor(const std::function<bool()> &done, int ms)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms && !qApp->property("ending").toBool()) {
        QEventLoop l;
        QTimer::singleShot(50, &l, &QEventLoop::quit);
        l.exec();
    }
    return done();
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
        check("connects", waitFor([&] { return w->connected(); }, 15000));
        if (!w->connected()) {
            std::printf("      %s\n", qPrintable(w->lastError()));
            QApplication::exit(1);
            return;
        }
        int online = 0;
        for (const Camera &c : w->cameras())
            online += c.online;
        check("every online camera shows live video", waitFor([&] { return w->live()->playing() >= online; }, 20000));
        waitFor([] { return false; }, 1500);
        shot(QStringLiteral("1-live"));
        const QDateTime when = QDateTime::fromString(at, Qt::ISODate);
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
        live->findChild<QToolButton *>(QStringLiteral("fullScreen"))->click();
        check("full screen", waitFor([&] { return w->isFullScreen() && !w->cameraList()->isVisible(); }, 3000));
        waitFor([] { return false; }, 1000);
        shot(QStringLiteral("live-full"));
        check("every camera keeps playing", live->playing() >= online);
        waitFor([] { return false; }, 3500);
        shot(QStringLiteral("live-full-idle"));
        w->setFull(false);
        check("and back", waitFor([&] { return !w->isFullScreen() && w->cameraList()->isVisible(); }, 3000));
        clock.restart();
        w->live()->maximise(w->cameras().first().channel);
        check("one camera in full quality", waitFor([&] { return w->live()->playing() == 1; }, 5000));
        waitFor([] { return false; }, 3500);
        shot(QStringLiteral("2-single"));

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
        for (int s : {-3600, 1800, -7200}) { // the clock only moves once pictures arrive
            const QDateTime t = when.addSecs(s);
            w->playback()->goTo(t);
            check("jumps to another time", waitFor([&] { const auto d = t.msecsTo(w->playback()->now()); return d > 300 && d < 9000; }, 10000));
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

        SaveDialog d(w->endpoint(), w->cameras(), {ch}, when, when.addSecs(10), dir + QStringLiteral("/clips-") + QDateTime::currentDateTime().toString(QStringLiteral("HHmmss")), w);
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
