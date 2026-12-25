#include "StreamClock.h"
#include "Movie.h"
#include "Boxes.h"
#include "BcCodec.h"
#include "MediaParser.h"
#include "Recordings.h"
#include <QRandomGenerator>
#include <QtEndian>
#include <QtTest>

static QByteArray le32(quint32 v) { QByteArray b(4, 0); qToLittleEndian(v, b.data()); return b; }
static QByteArray videoFrame(bool key, quint32 us, const QByteArray &data)
{
    QByteArray f = QByteArray(key ? "00dc" : "01dc") + "H264" + le32(quint32(data.size())) + le32(0) + le32(us) + le32(0) + data;
    while (f.size() % 8) f += '\0';
    return f;
}

extern "C" {
#include <libavutil/frame.h>
}
static void fill(AVFrame *a, int y)
{
    for (int p = 0; p < 3; ++p)
        memset(a->data[p], p ? 128 : y, size_t(a->linesize[p]) * size_t(p ? a->height / 2 : a->height));
}
static int middle(const AVFrame *a, int x = 160, int y = 90) { return a->data[0][y * a->linesize[0] + x]; }

class TestCore : public QObject
{
    Q_OBJECT
private slots:
    void clockFindsTheMoment()
    {
        StreamClock c;
        QVERIFY(!c.at(0));
        // Truly begins at 700.35 s; key frames 4.05 s apart; after 600 s a file begins 1.4 s later.
        const auto truth = [](qint64 us) { return 700350 + us / 1000 + (us >= 600'000'000 ? 1400 : 0); };
        for (qint64 us = 0; us < 900'000'000; us += 4'050'000)
            c.add(us, truth(us) / 1000 * 1000);
        for (qint64 us = 0; us < 900'000'000; us += 1'234'567)
            if (us < 595'000'000 || us > 605'000'000)
                QVERIFY2(qAbs(*c.at(us) - truth(us)) < 60, qPrintable(QStringLiteral("%1: %2 ms off").arg(us).arg(*c.at(us) - truth(us))));
        // Exactly 4 s apart says nothing about the fraction: never more than half a second off.
        StreamClock d;
        for (qint64 us = 0; us < 60'000'000; us += 4'000'000)
            d.add(us, 900000 + us / 1000);
        QVERIFY(qAbs(*d.at(30'000'000) - 930500) <= 500);
        // A gap of hours.
        d.add(64'000'000, 30'000'000);
        QVERIFY(qAbs(*d.at(64'000'000) - 30'000'500) <= 500);
        QVERIFY(*d.at(63'000'000) < 1'000'000);
    }
    void clockWorksBothWays()
    {
        StreamClock c;
        for (qint64 us = 0; us < 40'000'000; us += 2'000'000) // from 20 s on, ten minutes later
            c.add(us, (1'000'300 + us / 1000 + (us >= 20'000'000 ? 600'000 : 0)) / 1000 * 1000);
        for (qint64 us : {0LL, 7'000'000LL, 25'000'000LL, 39'000'000LL})
            QVERIFY(qAbs(*c.find(*c.at(us), 40'000'000) - us) < 2000);
        QVERIFY(!c.find(1'300'000, 40'000'000)); // in the hole
        QVERIFY(!c.find(900'000, 40'000'000));
    }
    void editing()
    {
        Edit e({0, 60000}, {10000, 50000}, Edit::All);
        QCOMPARE(e.length(), 40000);
        QVERIFY(e.split(20000) && e.split(30000));
        QVERIFY(!e.split(30050)); // too close
        QVERIFY(e.setRemoved(1, true));
        QCOMPARE(e.length(), 30000);
        QCOMPARE(e.kept().size(), 2);
        QCOMPARE(*e.nextKept(25000), 30000);
        QVERIFY(!e.nextKept(50000));
        QVERIFY(e.show(0, 4));
        QVERIFY(!e.show(0, 4));
        const auto before = e.pieces();
        for (qint64 t : {31000, 35000, 90000})
            e.moveEdge(3, t, false);
        e.moveEdge(3, 90000);
        QCOMPARE(e.pieces().last().to, 60000);
        e.undo(); // the whole drag
        QCOMPARE(e.pieces(), before);
        e.redo();
        QCOMPARE(e.pieces().last().to, 60000);
        const auto copy = Edit::fromJson(e.toJson());
        QVERIFY(copy);
        QCOMPARE(copy->pieces(), e.pieces());
        QVERIFY(e.setRemoved(0, true));
        QVERIFY(!e.setRemoved(2, true)); // something has to stay
        QVERIFY(e.begin(35000));
        QCOMPARE(e.pieces().size(), 1);
        QVERIFY(e.end(40000));
        QCOMPARE(e.length(), 5000);
        while (e.canUndo())
            e.undo();
        QCOMPARE(e.length(), 40000);
        QVERIFY(!Edit::fromJson({}));
        auto bad = e.toJson();
        bad["to"] = 20000;
        QVERIFY(!Edit::fromJson(bad));
    }
    void moviesAreCutExactly()
    {
        // Two cameras of ten seconds, 20 pictures a second; brightness tells the time, and the
        // second is brighter. The second hums from second 5 on.
        QTemporaryDir dir;
        QList<Footage> cams;
        for (int c = 0; c < 2; ++c) {
            Footage f;
            f.channel = c;
            f.path = dir.filePath(QString::number(c) + ".mp4");
            f.size = {320, 180};
            f.fps = 20;
            f.seconds = 10;
            f.sound = c == 1;
            for (int s = 0; s < 10; ++s)
                f.clock.add(s * 1'000'000, 1'000'000 + s * 1000 + (s % 2 ? 0 : 0));
            f.clock.setStretches({{0, 1'000'000, 1'000'000}});
            MovieWriter w(f.path, f.size, 20, f.sound);
            for (int i = 0; i < 200; ++i) {
                AVFrame *a = w.canvas();
                fill(a, i / 2 + 20 + c * 110);
                w.picture();
                std::vector<float> hum(2400 * 2);
                for (int k = 0; k < 2400; ++k)
                    hum[size_t(k) * 2] = hum[size_t(k) * 2 + 1] = i < 100 ? 0.f : 0.5f * float(std::sin((i * 2400 + k) * 0.06));
                w.sound(hum.data(), 2400);
            }
            w.finish();
            cams << f;
        }
        const auto quiet = [](double) { return true; };
        movie::Plan p;
        p.cameras = cams;
        p.edit = Edit({1'000'000, 1'010'000}, {1'000'000, 1'010'000}, 0);
        QVERIFY(p.edit.split(1'002'000) && p.edit.split(1'006'000));
        QVERIFY(p.edit.setRemoved(1, true) && p.edit.show(2, 1));
        p.size = {320, 180};
        p.fps = 20;
        const QString out = dir.filePath("movie.mp4");
        QCOMPARE(movie::render(p, out, quiet), 6.0);
        VideoSource v(out);
        for (double s : {0.0, 1.0, 1.95, 2.0, 2.05, 4.5, 5.95, 0.5}) { // the last goes back
            const double at = s < 2 ? s : s + 4;
            const int want = int(at * 20 + 0.01) / 2 + 20 + (s < 2 ? 0 : 110);
            const AVFrame *a = v.at(qint64(s * 1e6));
            QVERIFY(a);
            QVERIFY2(qAbs(middle(a) - want) <= 1, qPrintable(QString("%1 s: %2, not %3").arg(s).arg(middle(a)).arg(want)));
        }
        const auto loud = [&](double s) {
            AudioSource a(out);
            std::vector<float> b(9600, 0.f);
            a.mix(qint64(s * 1e6), b.data(), 4800, 1);
            float top = 0;
            for (float x : b)
                top = std::max(top, std::abs(x));
            return top;
        };
        QVERIFY(loud(1.0) < 0.05f);
        QVERIFY(loud(3.0) > 0.4f);
        p.edit.setMuted(1, true);
        movie::render(p, dir.filePath("mute.mp4"), quiet);
        QVERIFY(!VideoSource(dir.filePath("mute.mp4")).hasSound());
        // Side by side.
        p.edit = Edit({1'000'000, 1'010'000}, {1'000'000, 1'001'000}, Edit::All);
        p.places = {QRectF(0, 0, 0.5, 1), QRectF(0.5, 0, 0.5, 1)};
        movie::render(p, dir.filePath("both.mp4"), quiet);
        VideoSource both(dir.filePath("both.mp4"));
        const AVFrame *a = both.at(0);
        QVERIFY(a);
        QVERIFY(qAbs(middle(a, 80) - 20) <= 1 && qAbs(middle(a, 240) - 130) <= 1 && qAbs(middle(a, 80, 10) - 16) <= 1);
        // An original starts on the key frame before and is not re-encoded.
        const double secs = movie::copyPart(cams[1].path, dir.filePath("part.mp4"), 5'000'000, 7'000'000, quiet);
        QVERIFY2(secs > 1.94 && secs < 4.06, qPrintable(QString::number(secs)));
        VideoSource part(dir.filePath("part.mp4"));
        QVERIFY(qAbs(middle(part.at(0)) - int((7 - secs) * 10 + 130.01)) <= 1);
        QVERIFY(qAbs(middle(part.at(qint64(secs * 1e6) - 50'000)) - (69 + 130)) <= 1);
        QVERIFY(part.hasSound());
        VideoSource again(cams[0].path, true);
        const auto pic = movie::thumbnail(again, 4'500'000, 90);
        QCOMPARE(pic.height, 90);
        QCOMPARE(pic.rgb.size(), pic.width * 90 * 3);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, movie::render(p, dir.filePath("no.mp4"), [](double) { return false; }));
    }
    void aesRoundTrip()
    {
        const QByteArray key(16, 'k'), text = "<?xml version=\"1.0\"?><body>caf\xc3\xa9</body>";
        const QByteArray e = bc::aesCrypt(text, key, true);
        QCOMPARE(e.size(), text.size());
        QVERIFY(e != text);
        QCOMPARE(bc::aesCrypt(e, key, false), text);
    }
    void xorIsItsOwnInverse()
    {
        const QByteArray text(1000, 'x');
        QCOMPARE(bc::xorCrypt(bc::xorCrypt(text, 250), 250), text);
    }
    void boxesFromAFrameHeader()
    {
        const auto rec = [](char tag, const QByteArray &v) { return QByteArray(1, tag) + char(v.size() & 255) + char(v.size() >> 8) + v; };
        const auto num = [](std::initializer_list<int> l) { QByteArray b; for (int v : l) { b += char(v & 255); b += char(v >> 8); } return b; };
        const QByteArray time = rec(1, QByteArray::fromHex("a086010000000000")); // 100000
        const QByteArray person = rec(1, time + rec(3, num({200, 100})) + rec(4, num({20, 10, 60, 90, 88})));
        const QByteArray plain = rec(1, person + rec(3, time + rec(3, num({200, 100}))));
        const auto wrap = [&](const QByteArray &block, bool raw) {
            const quint32 n = quint32(block.size()) | (raw ? 0x80000000u : 0);
            QByteArray f = QByteArray::fromHex("04224d186040") + char(0);
            for (int i = 0; i < 4; ++i) f += char(n >> (8 * i));
            f += block + QByteArray(4, 0);
            return rec(char(0xff), rec(1, rec(1, QByteArray::fromHex("f049020000000000"))) + rec(2, rec(1, "lz4 ") + rec(2, f)));
        };
        const auto b = boxes::parse(wrap(plain, true), false);
        QVERIFY(b.known);
        QCOMPARE(b.lagUs, 50000);
        QCOMPARE(b.boxes.size(), 1);
        QCOMPARE(b.boxes[0].kind, int(Detection::Person));
        QCOMPARE(b.boxes[0].confidence, 88);
        QVERIFY(qAbs(b.boxes[0].rect.x() - 0.1) < 1e-9 && qAbs(b.boxes[0].rect.bottom() - 0.9) < 1e-9);
        QCOMPARE(boxes::parse(QByteArray(8, 1) + wrap(plain, true), true).boxes.size(), 1);
        // "abcabcabcabc!" packed: three letters, a copy that overlaps itself, a last letter.
        const QByteArray packed = QByteArray::fromHex("35") + "abc" + QByteArray::fromHex("0300") + QByteArray::fromHex("10") + "!";
        QCOMPARE(boxes::unpackLz4(QByteArray::fromHex("04224d18604000") + QByteArray::fromHex("08000000") + packed + QByteArray(4, 0)), QByteArray("abcabcabcabc!"));
        // Damaged data must neither crash nor invent a box outside the picture.
        QRandomGenerator rng(7);
        const QByteArray good = wrap(plain, true);
        for (int i = 0; i < 20000; ++i) {
            QByteArray bad = good.left(rng.bounded(int(good.size()) + 1));
            for (int k = 0; k < 3 && !bad.isEmpty(); ++k)
                bad[rng.bounded(int(bad.size()))] = char(rng.bounded(256));
            if (i % 2 && bad.size() > 37)
                bad[36] = char(quint8(bad[36]) & 0x7f); // read it as packed rather than plain
            for (const Box &x : boxes::parse(bad, i % 3 == 0).boxes)
                QVERIFY(QRectF(0, 0, 1, 1).contains(x.rect));
        }
    }
    void headerRejectsHostileLengths()
    {
        bc::Header h;
        QByteArray f = bc::frame(1, 2, "ab", "cd");
        QCOMPARE(int(bc::parseHeader(f, h)), int(bc::Parse::Ok));
        QCOMPARE(h.bodyLength, 4u);
        QCOMPARE(h.payloadOffset, 2u);
        for (int n = 0; n < 24; ++n)
            QCOMPARE(int(bc::parseHeader(f.left(n), h)), int(bc::Parse::NeedMore));
        QByteArray big = f; qToLittleEndian<quint32>(0xffffffff, big.data() + 8);
        QCOMPARE(int(bc::parseHeader(big, h)), int(bc::Parse::Invalid));
        QByteArray off = f; qToLittleEndian<quint32>(5, off.data() + 20);
        QCOMPARE(int(bc::parseHeader(off, h)), int(bc::Parse::Invalid));
    }
    void framesSurviveAnySplit()
    {
        const QByteArray s = "junk" + videoFrame(true, 0xfffffff0u, "KEYFRAME!") + videoFrame(false, 0x0000c340u, "p");
        for (int step : {1, 3, 7, 64, 4096}) {
            QList<MediaFrame> got;
            MediaParser p([&](MediaFrame &&f) { got << f; });
            for (qsizetype i = 0; i < s.size(); i += step)
                p.feed(s.mid(i, step));
            QCOMPARE(got.size(), 2);
            QCOMPARE(got[0].data, QByteArray("KEYFRAME!"));
            QVERIFY(got[0].key);
            QCOMPARE(got[1].us, qint64(0xc350)); // the clock wrapped between the two
        }
    }
    void garbageNeverCrashes()
    {
        QRandomGenerator rng(42);
        const QList<QByteArray> marks{"00dc", "01dc", "05wb", "1001", "01wb"};
        for (int i = 0; i < 3000; ++i) {
            QByteArray d;
            for (int j = 0; j < 20; ++j) {
                d += marks[rng.bounded(marks.size())];
                for (int k = rng.bounded(40); k > 0; --k) d += char(rng.bounded(256));
            }
            MediaParser p([](MediaFrame &&) {});
            for (qsizetype at = 0; at < d.size(); at += 13) p.feed(d.mid(at, 13));
            bc::Header h;
            bc::parseHeader(d, h);
        }
    }
    void readsDetections()
    {
        const QByteArray t = "<year>2025</year><month>3</month><day>9</day><hour>14</hour><minute>5</minute>";
        bool done = false;
        const auto list = recordings::parseDetections("<?xml version=\"1.0\"?><body><alarmVideoInfo><bFinished>0</bFinished><alarmVideoList>"
            "<alarmVideo><fileName>x</fileName><startTime>" + t + "<second>39</second></startTime><endTime>" + t
            + "<second>49</second></endTime><alarmType>md, people</alarmType></alarmVideo></alarmVideoList></alarmVideoInfo></body>", &done);
        QVERIFY(!done);
        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].kinds, int(Detection::Motion | Detection::Person));
        QCOMPARE(list[0].start, QDateTime(QDate(2025, 3, 9), QTime(14, 5, 39)));
    }
};
QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
