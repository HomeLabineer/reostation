#pragma once
#include "NvrHttp.h"
#include "Settings.h"
#include <QMainWindow>

class LiveView;
class PlaybackView;
class QListWidget;
class QStackedWidget;
class QToolButton;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    MainWindow();
    void start();
    LiveView *live() const { return m_live; }
    PlaybackView *playback() const { return m_playback; }
    void showLive();
    void showPlayback(int channel);
    bool connected() const { return !m_cams.isEmpty(); }
    QString lastError() const { return m_error; }
    const bc::Endpoint &endpoint() const { return m_ep; }
    const QList<Camera> &cameras() const { return m_cams; }

private:
    void askForDevice(const QString &problem);
    void connectTo(const Settings &s, const QString &password, bool remember);
    void openSave(int channel, const QDateTime &from, const QDateTime &to);
    void note(const QString &text);

    Settings m_settings;
    bc::Endpoint m_ep;
    QList<Camera> m_cams;
    QString m_error;
    QStackedWidget *m_pages;
    LiveView *m_live;
    PlaybackView *m_playback;
    QListWidget *m_list;
    QToolButton *m_liveButton, *m_playbackButton;
};
