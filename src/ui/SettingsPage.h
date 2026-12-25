// Settings of the program, the recorder and each camera. Nothing reaches a device before Save.
#pragma once
#include "DeviceSettings.h"
#include <QWidget>

class QLabel;
class PinLock;
class QListWidget;
class QPushButton;
class QScrollArea;
class QTimer;
class QVBoxLayout;

class SettingsPage : public QWidget
{
    Q_OBJECT
public:
    explicit SettingsPage(QWidget *program, QWidget *parent = nullptr);
    void setDevice(const bc::Endpoint &ep, const QByteArray &cert, const QList<Camera> &cams);
    void open(int what); // a camera, or one of these
    enum { Program = -2, Recorder = -1 };
    bool ready() const { return !m_loading; }
    int changes() const;
    void setPin(const QString &sealed); // empty: no lock
    void lock();
    bool locked() const;
    bool leave(); // false: the user wants to stay with unsaved changes

signals:
    void message(const QString &text);
    void renamed(int channel, const QString &name);
    void picturesChanged(); // sizes or rates are different now

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void load();
    void show(const device::Page &page);
    void save();
    void updateBar();
    void say(const QString &text);
    QWidget *editor(int group, const device::Field &f);
    void change(int group, const device::Field &f, const QJsonValue &v);

    bc::Endpoint m_ep;
    QByteArray m_cert;
    QList<Camera> m_cams;
    device::Page m_page;
    QHash<int, device::Changes> m_changes; // by group
    int m_what = Program, m_request = 0;
    bool m_loading = false, m_saving = false, m_waiting = false;
    QString m_pin;
    PinLock *m_lock;
    QWidget *m_inside;
    QTimer *m_idle;
    QListWidget *m_list;
    QScrollArea *m_scroll;
    QWidget *m_program, *m_bar;
    QLabel *m_barText;
    QPushButton *m_save, *m_undo;
};
