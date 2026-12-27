// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Talker.h"
#include "LongJob.h"
#include "Talk.h"

#include <QDeadlineTimer>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMutex>
#include <QPointer>
#include <QThreadPool>
#include <QWaitCondition>
#include <QtEndian>
#include <pulse/error.h>
#include <pulse/pulseaudio.h>
#include <pulse/simple.h>

static constexpr int kIdle = 30000, kLongest = 120000;

// The name of what would be recorded; empty if the sound service doesn't say in time.
static QByteArray defaultSource()
{
    QByteArray name;
    pa_mainloop *loop = pa_mainloop_new();
    pa_context *c = pa_context_new(pa_mainloop_get_api(loop), "ReoStation");
    bool done = false;
    struct Answer {
        QByteArray *name;
        bool *done;
    } answer{&name, &done};
    if (pa_context_connect(c, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) >= 0) {
        bool asked = false;
        for (QDeadlineTimer deadline(2000); !done && !deadline.hasExpired();) {
            pa_mainloop_prepare(loop, 100000);
            pa_mainloop_poll(loop);
            pa_mainloop_dispatch(loop);
            const auto state = pa_context_get_state(c);
            if (!PA_CONTEXT_IS_GOOD(state))
                break;
            if (state == PA_CONTEXT_READY && !asked) {
                asked = true;
                pa_operation_unref(pa_context_get_server_info(c, [](pa_context *, const pa_server_info *i, void *to) {
                    auto *a = static_cast<Answer *>(to);
                    *a->name = i ? i->default_source_name : nullptr;
                    *a->done = true;
                }, &answer));
            }
        }
        pa_context_disconnect(c);
    }
    pa_context_unref(c);
    pa_mainloop_free(loop);
    return name;
}

bool Talker::isMicrophone(const QByteArray &source) { return !source.endsWith(".monitor"); }

// PulseAudio's own interface, which PipeWire answers too, so it works on nearly every desktop.
std::function<Talker::Read(int, int)> Talker::microphone = [](int rate, int bytes) -> Read {
    if (!isMicrophone(defaultSource())) // what the computer plays would go out through the camera
        throw bc::Error(Talker::tr("Connect a microphone to talk through the camera."));
    const pa_sample_spec spec{PA_SAMPLE_S16LE, uint32_t(rate), 1};
    pa_buffer_attr buffer{uint32_t(-1), uint32_t(-1), uint32_t(-1), uint32_t(-1), uint32_t(bytes)};
    int error = 0;
    std::shared_ptr<pa_simple> in(pa_simple_new(nullptr, "ReoStation", PA_STREAM_RECORD, nullptr, "Talking through a camera", &spec, nullptr, &buffer, &error),
                                  [](pa_simple *p) { if (p) pa_simple_free(p); });
    if (!in)
        throw bc::Error(Talker::tr("Couldn't use the microphone. Check your sound settings. %1").arg(QString::fromUtf8(pa_strerror(error))));
    return [in](QByteArray &to) {
        int e = 0;
        if (pa_simple_read(in.get(), to.data(), size_t(to.size()), &e) < 0)
            throw bc::Error(Talker::tr("The microphone stopped working. %1").arg(QString::fromUtf8(pa_strerror(e))));
    };
};

struct Talker::Job {
    bc::Endpoint ep;
    int channel = 0;
    QPointer<Talker> owner;
    QMutex mutex;
    QWaitCondition wake;
    bool wanted = false, closed = false, ended = false;
    bc::Session *session = nullptr;
    QSemaphore over;
    bool on()
    {
        QMutexLocker lock(&mutex);
        return wanted && !closed;
    }
};

static QString placeOf(const bc::Endpoint &ep) { return QStringLiteral("talk %1:%2").arg(ep.host).arg(ep.port); }

Talker::Talker(QObject *parent) : QObject(parent) {}

Talker::~Talker() { close(); }

void Talker::set(State s)
{
    if (s == m_state)
        return;
    m_state = s;
    emit stateChanged();
}

void Talker::start(const bc::Endpoint &ep, int channel)
{
    if (m_job) {
        QMutexLocker lock(&m_job->mutex);
        if (!m_job->ended && m_job->channel == channel) {
            m_job->wanted = true;
            m_job->wake.wakeAll();
            lock.unlock();
            if (m_state == State::Quiet)
                set(State::Connecting);
            return;
        }
    }
    close();
    m_job = std::make_shared<Job>();
    m_job->ep = ep;
    m_job->channel = channel;
    m_job->owner = this;
    m_job->wanted = true;
    // In the pool, which the program waits for before it ends, so the camera still hears that it's over.
    QThreadPool::globalInstance()->start([job = m_job, before = closing::at(placeOf(ep))] {
        closing::wait(before, 6000); // not longer: a sound service that hangs holds the last one up for good
        run(job);
        job->over.release();
    });
    set(State::Connecting);
}

void Talker::stop()
{
    if (m_job) {
        QMutexLocker lock(&m_job->mutex);
        m_job->wanted = false;
        m_job->wake.wakeAll();
    }
    set(State::Quiet);
}

void Talker::close()
{
    if (const auto job = std::exchange(m_job, nullptr)) {
        {
            QMutexLocker lock(&job->mutex);
            job->closed = true;
            job->wanted = false;
            if (job->session)
                job->session->cancel();
            job->wake.wakeAll();
        }
        closing::add(placeOf(job->ep), closing::Over(job, &job->over));
    }
    set(State::Quiet);
}

void Talker::run(const std::shared_ptr<Job> &job)
{
    const auto tell = [&](auto what) {
        QMetaObject::invokeMethod(QCoreApplication::instance(), [job, what] {
            if (job->owner && job->owner->m_job == job)
                what(job->owner.data());
        }, Qt::QueuedConnection);
    };
    try {
        bc::Session s(job->ep);
        struct Register {
            Job *job;
            Register(Job *j, bc::Session *s) : job(j)
            {
                QMutexLocker lock(&j->mutex);
                if (j->closed)
                    throw bc::Cancelled();
                j->session = s;
            }
            ~Register() { QMutexLocker lock(&job->mutex); job->session = nullptr; }
        } reg(job.get(), &s);
        s.login();
        const talk::Ability a = talk::readAbility(s.request(10, job->channel, {}, 5000));
        for (;;) {
            {
                QMutexLocker lock(&job->mutex);
                while (!job->wanted && !job->closed)
                    if (!job->wake.wait(&job->mutex, kIdle) && !job->wanted)
                        job->closed = true;
                if (job->closed) {
                    job->ended = true;
                    return;
                }
            }
            const Read read = microphone(a.rate, a.samples * 2);
            if (!dry) {
                try {
                    s.requestAnyway(201, job->channel, talk::startMessage(job->channel, a), 5000);
                } catch (const bc::Refused &) {
                    throw bc::Error(tr("You can't talk through this camera right now. Someone else may be using it. Try again in a moment."));
                }
            }
            // From here on the camera must be told when it's over, whatever happens.
            struct Over {
                std::function<void()> run;
                ~Over() { run(); }
            } over{[&] {
                if (!dry)
                    s.goodbye(11, job->channel, {});
            }};
            tell([](Talker *t) {
                if (t->m_state == State::Connecting)
                    t->set(State::Talking);
            });
            talk::Encoder encoder(a.samples);
            QByteArray sound(a.samples * 2, 0);
            QElapsedTimer clock;
            clock.start();
            while (job->on()) {
                if (clock.hasExpired(kLongest))
                    throw bc::Error(tr("Talking is limited to two minutes at a time. Hold to talk again"));
                read(sound);
                if (!job->on()) // let go meanwhile
                    break;
                int loudest = 0;
                for (qsizetype i = 0; i < sound.size(); i += 2)
                    loudest = qMax(loudest, qAbs(int(qFromLittleEndian<qint16>(sound.constData() + i))));
                tell([percent = qMin(100, loudest * 140 / 32768)](Talker *t) { emit t->level(percent); });
                for (const QByteArray &block : encoder.feed(sound))
                    if (!dry)
                        s.sendBinary(202, job->channel, talk::packet(block));
            }
        }
    } catch (const std::exception &e) {
        {
            QMutexLocker lock(&job->mutex);
            job->ended = true;
        }
        tell([why = QString::fromUtf8(e.what())](Talker *t) {
            t->set(State::Quiet);
            emit t->failed(why);
        });
    }
}
