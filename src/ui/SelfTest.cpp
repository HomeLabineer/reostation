#include "SelfTest.h"
#include "LiveView.h"
#include "LayoutEditor.h"
#include "MainWindow.h"
#include "MpvWidget.h"
#include "PlaybackView.h"
#include "SaveDialog.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLineEdit>
#include <QTimer>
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
    while (!done() && t.elapsed() < ms) {
        QEventLoop l;
        QTimer::singleShot(50, &l, &QEventLoop::quit);
        l.exec();
    }
    return done();
}

void runSelfTest(MainWindow *w, const QString &dir, const QString &at)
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
        // Live page: sound, quality, layouts.
        LiveView *live = w->live();
        const int first = w->cameras().first().channel, second = w->cameras()[1].channel;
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
        check("saves an own layout", live->saveEdit(QStringLiteral("Mine")) && live->layoutKey() == QStringLiteral("custom:Mine"));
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

        clock.restart();
        w->live()->maximise(w->cameras().first().channel);
        check("one camera in full quality", waitFor([&] { return w->live()->playing() == 1; }, 5000));
        waitFor([] { return false; }, 3500);
        shot(QStringLiteral("2-single"));

        const QDateTime when = QDateTime::fromString(at, Qt::ISODate);
        const int ch = w->cameras().size() > 3 ? w->cameras()[3].channel : w->cameras().first().channel;
        w->showPlayback(ch);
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
            const auto difference = [&] { // per pixel, 0..255, over the middle of the widget
                waitFor([] { return false; }, 500);
                const QImage after = v->grabFramebuffer().convertToFormat(QImage::Format_Grayscale8);
                const QPointF o = v->pictureToWidget({0, 0}), c = v->pictureToWidget({1, 1});
                const QSizeF fit = QSizeF(v->videoSize()).scaled(v->size(), Qt::KeepAspectRatio);
                const QPointF fo((v->width() - fit.width()) / 2, (v->height() - fit.height()) / 2);
                double sum = 0;
                int n = 0;
                for (int y = 60; y < v->height() - 60; y += 3)
                    for (int x = 60; x < v->width() - 60; x += 3) {
                        const double px = (x - o.x()) / (c.x() - o.x()), py = (y - o.y()) / (c.y() - o.y());
                        if (px < 0.01 || px > 0.99 || py < 0.01 || py > 0.99)
                            continue;
                        const QPoint was(int((fo.x() + px * fit.width()) * dpr), int((fo.y() + py * fit.height()) * dpr));
                        sum += qAbs(qGray(after.pixel(int(x * dpr), int(y * dpr))) - qGray(before.pixel(was)));
                        ++n;
                    }
                return n ? sum / n : 255.0;
            };
            const QPointF at(v->width() * 0.3, v->height() * 0.45);
            const QPointF o0 = v->pictureToWidget({0, 0}), c0 = v->pictureToWidget({1, 1});
            const QPointF spot((at.x() - o0.x()) / (c0.x() - o0.x()), (at.y() - o0.y()) / (c0.y() - o0.y()));
            clock.restart();
            wheel(at, 5);
            const double d1 = difference(), miss = QLineF(v->pictureToWidget(spot), at).length();
            std::printf("      zoom %.2f, pointer drifted %.1f px, picture differs by %.1f\n", v->zoom(), miss, d1);
            check("wheel zooms to the pointer", v->zoom() > 2.9 && miss < 2 && d1 < 8);
            shot(QStringLiteral("5-zoomed"));
            const QPointF o1 = v->pictureToWidget({0, 0});
            const QPoint a(v->width() / 2, v->height() / 2), b = a + QPoint(-120, 0);
            QTest::mousePress(v, Qt::LeftButton, {}, a);
            for (QPoint p : {a + QPoint(-40, 0), b}) {
                QMouseEvent m(QEvent::MouseMove, p, v->mapToGlobal(QPointF(p)), Qt::NoButton, Qt::LeftButton, {});
                QCoreApplication::sendEvent(v, &m);
            }
            QTest::mouseRelease(v, Qt::LeftButton, {}, b);
            const double d2 = difference();
            std::printf("      dragged %.0f px, picture differs by %.1f\n", v->pictureToWidget({0, 0}).x() - o1.x(), d2);
            check("dragging moves it without a click", qAbs(v->pictureToWidget({0, 0}).x() - o1.x() + 120) < 2 && d2 < 8 && v->isPaused());
            wheel(at, -20);
            check("zooms back out", v->zoom() == 1 && difference() < 3);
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

        SaveDialog d(w->endpoint(), w->cameras(), ch, when, when.addSecs(10), dir + QStringLiteral("/clips-") + QDateTime::currentDateTime().toString(QStringLiteral("HHmmss")), w);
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
        std::printf("%d failure(s)\n", failures);
        QApplication::exit(failures ? 1 : 0);
    });
}
