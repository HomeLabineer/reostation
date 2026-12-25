#include "Talker.h"
#include "Talk.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMutex>
#include <QPointer>
#include <QWaitCondition>
#include <QtEndian>
#include <pulse/error.h>
#include <pulse/simple.h>
#include <thread>

static constexpr int kIdle = 30000, kLongest = 120000;

// PulseAudio's own interface, which PipeWire answers too, so it works on nearly every desktop.
std::function<Talker::Read(int, int)> Talker::microphone = [](int rate, int bytes) -> Read {
    const pa_sample_spec spec{PA_SAMPLE_S16LE, uint32_t(rate), 1};
    pa_buffer_attr buffer{uint32_t(-1), uint32_t(-1), uint32_t(-1), uint32_t(-1), uint32_t(bytes)};
    int error = 0;
    std::shared_ptr<pa_simple> in(pa_simple_new(nullptr, "ReoViewer", PA_STREAM_RECORD, nullptr, "Talking through a camera", &spec, nullptr, &buffer, &error),
                                  [](pa_simple *p) { if (p) pa_simple_free(p); });
    if (!in)
        throw bc::Error(Talker::tr("No microphone: %1").arg(QString::fromUtf8(pa_strerror(error))));
    return [in](QByteArray &to) {
        int e = 0;
        if (pa_simple_read(in.get(), to.data(), size_t(to.size()), &e) < 0)
            throw bc::Error(Talker::tr("The microphone stopped: %1").arg(QString::fromUtf8(pa_strerror(e))));
    };
};

struct Talker::Job {
    bc::Endpoint ep;
    int channel = 0;
    QPointer<Talker> owner;
    QMutex mutex;
    QWaitCondition wake;
    bool wanted = false, closed = false, ended = false;
    std::thread thread;
    bool on()
    {
        QMutexLocker lock(&mutex);
        return wanted && !closed;
    }
};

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
    m_job->thread = std::thread([job = m_job] { run(job); });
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
            job->wake.wakeAll();
        }
        job->thread.join(); // so the camera has heard that it's over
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
                    s.request(201, job->channel, talk::startMessage(job->channel, a), 5000);
                } catch (const bc::Refused &) {
                    throw bc::Error(tr("The camera won't let you talk right now. Someone else may be talking through it."));
                }
            }
            // From here on the camera must be told when it's over, whatever happens.
            struct Over {
                std::function<void()> run;
                ~Over() { run(); }
            } over{[&] {
                try {
                    if (!dry)
                        s.request(11, job->channel, {}, 2000);
                } catch (const std::exception &) {
                }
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
                    throw bc::Error(tr("Stopped talking after two minutes"));
                read(sound);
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
