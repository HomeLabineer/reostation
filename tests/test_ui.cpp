#include "CutLanes.h"
#include "LayoutEditor.h"
#include "PinLock.h"
#include <QLineEdit>
#include <QTemporaryDir>
#include "SaveDialog.h"
#include "Timeline.h"
#include <QSignalSpy>
#include <QWheelEvent>
#include <QtTest>

class TestUi : public QObject
{
    Q_OBJECT
    const QDate day{2025, 3, 12};
private slots:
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
