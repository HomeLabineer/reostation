// Listens to the recorder for someone pressing a doorbell.
#pragma once
#include "BcSession.h"
#include <QObject>
#include <memory>

class DoorWatch : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~DoorWatch() override;
    void start(const bc::Endpoint &ep);
    void stop();
    void take(const QByteArray &events); // what the recorder sent

signals:
    void rang(int channel);

private:
    struct Job;
    std::shared_ptr<Job> m_job;
    QList<int> m_ringing;
};
