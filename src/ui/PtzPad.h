// The controls for a camera that turns, drawn over its picture.
#pragma once
#include "Ptz.h"
#include <QHash>
#include <QWidget>
#include <memory>

class QMenu;
class QToolButton;

class PtzPad : public QWidget
{
    Q_OBJECT
public:
    explicit PtzPad(QWidget *parent = nullptr);
    ~PtzPad() override;
    void setDevice(const bc::Endpoint &ep, const QByteArray &certificate);
    void setChannel(int channel); // -1: none
    bool usable() const;
    bool moving() const;
    void hold(const QString &op); // until halt()
    void halt();
    bool key(int key, bool down); // true if it is one of ours

signals:
    void changed(); // whether there is anything to control
    void failed(const QString &why);

private:
    struct Motor;
    void ask(int channel);
    void pump(const std::shared_ptr<Motor> &m);
    void once(const std::function<void(NvrHttp &, int)> &what, bool reread = false);
    void refresh();
    void fillMenu();
    int speed() const;

    bc::Endpoint m_ep;
    QByteArray m_cert;
    int m_channel = -1, m_pace = 1;
    int m_x = 0, m_y = 0, m_z = 0; // keys held down
    QHash<int, ptz::Able> m_able;
    QHash<int, std::shared_ptr<Motor>> m_motors;
    QList<QToolButton *> m_arrows;
    QToolButton *m_more, *m_in, *m_out;
    QMenu *m_menu;
};
