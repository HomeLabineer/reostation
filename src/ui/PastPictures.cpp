// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "PastPictures.h"
#include "EventStore.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QMutex>
#include <QPointer>
#include <QSaveFile>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <QWaitCondition>

static constexpr int kHoldMs = 20000, kPauseMs = 150; // how long the line stays open; between two pictures

struct PastPictures::Line {
    struct Wish {
        Camera cam;
        bc::Endpoint ep;
        QDateTime at;
        QString name;
    };
    QMutex mutex;
    QWaitCondition news;
    std::optional<Wish> wish; // only the newest
    QList<Wish> rest; // when there is no wish
    bc::Session *session = nullptr;
    bool over = false;
};

PastPictures::PastPictures(QObject *parent) : QObject(parent), m_folder(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/events/hover")) {}

PastPictures::~PastPictures()
{
    leave();
    if (m_thread) // it was called off, so this is short
        m_thread->wait(3000);
}

std::optional<QDateTime> PastPictures::moment(const QList<Span> &footage, const QDateTime &t, double secondsPerPixel)
{
    int step = 600;
    for (int s : {10, 30, 60, 120, 300})
        if (s >= secondsPerPixel * 8) {
            step = s;
            break;
        }
    for (const Span &s : footage) {
        if (t < s.start || t >= s.end)
            continue;
        // Counted from midnight as the clock shows it, so the days on which it is changed need nothing special.
        const int second = t.time().msecsSinceStartOfDay() / 1000;
        QDateTime at = t.addSecs(-(second % step)).addMSecs(-t.time().msec());
        if (at > s.end.addSecs(-6)) // a picture takes a little video, see eventpictures::past()
            at = s.end.addSecs(-6);
        if (at < s.start)
            at = s.start;
        return at;
    }
    return {};
}

QString PastPictures::name(const Camera &cam, const QDateTime &at) const
{
    // Addresses aren't for others to read. The offset tells the two hours apart when the clock is set back.
    const QByteArray who = devices::of(cam.channel).ep.host.toUtf8() + ' ' + QByteArray::number(cam.channel % devices::Span) + ' ' + cam.uid.toUtf8();
    return QStringLiteral("%1-%2-%3.jpg").arg(QString::fromLatin1(QCryptographicHash::hash(who, QCryptographicHash::Sha256).toHex().left(16)),
                                              at.toString(QStringLiteral("yyyyMMddHHmmss"))).arg(at.offsetFromUtc() / 60);
}

QImage PastPictures::known(const Camera &cam, const QDateTime &at)
{
    const QString n = name(cam, at);
    if (const QImage *p = m_near.object(n))
        return *p;
    const QImage p(m_folder + u'/' + n);
    if (!p.isNull())
        m_near.insert(n, new QImage(p));
    return p;
}

std::shared_ptr<PastPictures::Line> PastPictures::line()
{
    if (!m_line) {
        m_line = std::make_shared<Line>();
        // The session lives and dies on this thread; from here it is only ever called off.
        auto *t = QThread::create([line = m_line, self = QPointer(this)] {
            std::unique_ptr<bc::Session> s;
            bc::Endpoint on;
            const auto hangUp = [&] {
                {
                    QMutexLocker lock(&line->mutex);
                    line->session = nullptr;
                }
                s.reset();
            };
            for (;;) {
                Line::Wish w;
                {
                    QMutexLocker lock(&line->mutex);
                    while (!line->wish && line->rest.isEmpty() && !line->over)
                        if (!line->news.wait(&line->mutex, s ? QDeadlineTimer(kHoldMs) : QDeadlineTimer(QDeadlineTimer::Forever)) && !line->wish && line->rest.isEmpty() && !line->over) {
                            lock.unlock();
                            hangUp();
                            lock.relock();
                        }
                    if (line->over)
                        break;
                    w = line->wish ? *std::exchange(line->wish, std::nullopt) : line->rest.takeFirst();
                }
                QImage image;
                bool rejected = false, ours = true;
                try {
                    if (!s || on.host != w.ep.host || on.port != w.ep.port || on.user != w.ep.user || on.password != w.ep.password) {
                        hangUp();
                        s = std::make_unique<bc::Session>(w.ep);
                        on = w.ep;
                        {
                            QMutexLocker lock(&line->mutex);
                            if (line->over)
                                break;
                            line->session = s.get();
                        }
                        s->login();
                    }
                    image = EventStore::image(eventpictures::past(*s, w.cam, w.at, PastPictures::Width));
                } catch (const bc::Cancelled &) {
                    ours = false;
                    hangUp();
                } catch (const std::exception &e) { // a refusal ends the connection, too
                    rejected = dynamic_cast<const bc::Rejected *>(&e);
                    hangUp();
                }
                if (ours)
                    QMetaObject::invokeMethod(QCoreApplication::instance(), [self, line, w, image, rejected] {
                        if (self && self->m_line == line)
                            self->taken(w.cam.channel, w.name, w.at, image, rejected);
                    }, Qt::QueuedConnection);
                QThread::msleep(kPauseMs);
            }
            hangUp();
        });
        connect(t, &QThread::finished, t, &QObject::deleteLater);
        t->start();
        m_thread = t;
    }
    return m_line;
}

void PastPictures::want(const Camera &cam, const QDateTime &at)
{
    const Device d = devices::of(cam.channel);
    if (resting() || !d.valid())
        return;
    const auto l = line();
    QMutexLocker lock(&l->mutex);
    l->wish = Line::Wish{cam, d.ep, at, name(cam, at)};
    l->news.wakeAll();
}

void PastPictures::fill(const Camera &cam, const QList<QDateTime> &all)
{
    const Device d = devices::of(cam.channel);
    if (all.isEmpty() || resting() || !d.valid()) {
        if (m_line) {
            QMutexLocker lock(&m_line->mutex);
            m_line->rest.clear();
        }
        return;
    }
    const auto l = line();
    QMutexLocker lock(&l->mutex);
    l->rest.clear();
    for (const QDateTime &at : all)
        l->rest << Line::Wish{cam, d.ep, at, name(cam, at)};
    l->news.wakeAll();
}

void PastPictures::taken(int channel, const QString &name, const QDateTime &at, const QImage &image, bool rejected)
{
    const auto over = qScopeGuard([this] {
        if (m_line) {
            QMutexLocker lock(&m_line->mutex);
            if (!m_line->rest.isEmpty())
                return;
        }
        emit filled();
    });
    if (image.isNull()) {
        m_failures = rejected ? 3 : m_failures + 1;
        if (resting())
            fill({}, {});
        return;
    }
    m_failures = 0;
    m_near.insert(name, new QImage(image));
    if (at.secsTo(QDateTime::currentDateTime()) > 60) // what is still being written may yet change
        QThreadPool::globalInstance()->start([folder = m_folder, name, image, tidy = ++m_saved % 300 == 0] {
            QDir().mkpath(folder);
            QSaveFile f(folder + u'/' + name);
            if (f.open(QIODevice::WriteOnly) && image.save(&f, "JPEG", 78))
                f.commit();
            if (tidy)
                EventStore::prune(QFileInfo(folder).path(), EventStore::Most);
        });
    emit got(channel, at, image);
}

void PastPictures::leave()
{
    m_failures = 0;
    if (!m_line)
        return;
    QMutexLocker lock(&m_line->mutex);
    m_line->over = true;
    if (m_line->session)
        m_line->session->cancel();
    m_line->news.wakeAll();
    lock.unlock();
    m_line.reset(); // the thread has the other half
}
