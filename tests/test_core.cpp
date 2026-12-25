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

class TestCore : public QObject
{
    Q_OBJECT
private slots:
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
