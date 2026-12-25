// The few things only the recorder's web API answers: cameras, and which days have footage.
// Blocking; call from a worker thread. Sends read commands only.
#pragma once
#include "BcSession.h"
#include <QDate>
#include <QDateTime>
#include <QJsonObject>
#include <QList>

struct Camera {
    int channel = 0;
    QString name;
    QString uid;
    bool online = false;
};

struct Span {
    QDateTime start, end;
};

class NvrHttp
{
public:
    // An empty pinnedCert trusts the certificate seen first; certificate() then returns it to remember.
    NvrHttp(const bc::Endpoint &ep, const QByteArray &pinnedCert);
    ~NvrHttp();

    QString model();
    QList<Camera> cameras();
    QList<int> daysWithFootage(int channel, int year, int month);
    QList<Span> footage(int channel, const QDate &day);
    QByteArray certificate() const { return m_cert; }

private:
    QJsonObject call(const QString &command, const QJsonObject &param, int action = 0);
    QJsonObject post(const QString &command, const QJsonObject &param, int action);
    void login();

    bc::Endpoint m_ep;
    QByteArray m_cert;
    QString m_token;
};
