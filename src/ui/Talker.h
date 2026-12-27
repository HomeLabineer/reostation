// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Speaks through a camera while asked to. Stays signed in for a moment afterwards, so the next word goes out sooner.
#pragma once
#include "BcSession.h"
#include <QObject>
#include <memory>

class Talker : public QObject
{
    Q_OBJECT
public:
    enum class State { Quiet, Connecting, Talking };
    // Opens the microphone; what it returns fills the array with sound, or throws.
    using Read = std::function<void(QByteArray &)>;
    static std::function<Read(int rate, int bytes)> microphone;
    static bool isMicrophone(const QByteArray &source); // and not what the speakers play
    static inline bool dry = false; // for tests: everything but making a sound

    explicit Talker(QObject *parent = nullptr);
    ~Talker() override;
    void start(const bc::Endpoint &ep, int channel);
    void stop();
    void close(); // stops and signs off
    State state() const { return m_state; }

signals:
    void stateChanged();
    void level(int percent);
    void failed(const QString &why);

private:
    struct Job;
    static void run(const std::shared_ptr<Job> &job);
    void set(State s);
    std::shared_ptr<Job> m_job;
    State m_state = State::Quiet;
};
