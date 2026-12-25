#pragma once
#include "NvrHttp.h"
#include "Settings.h"
#include <QMainWindow>
#include <functional>

class AboutPage;
class CameraList;
class CutPage;
class DoorWatch;
class LiveView;
class PlaybackView;
class QLabel;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTimer;
class QToolButton;
class RecorderMonitor;
class RecorderPage;
class SettingsPage;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    MainWindow();
    void start();
    LiveView *live() const { return m_live; }
    PlaybackView *playback() const { return m_playback; }
    RecorderPage *recorder() const { return m_recorder; }
    CutPage *cut() const { return m_cut; }
    CameraList *cameraList() const { return m_list; }
    void showLive();
    void showPlayback(int channel);
    void showRecorder();
    void showSettings();
    void showAbout();
    SettingsPage *settingsPage() const { return m_setup; }
    void openCut(const QList<int> &channels, const QDateTime &from, const QDateTime &to);
    void showCut();
    void setTheme(const QString &name);
    void setFull(bool on);
    void setNames(bool on);
    DoorWatch *door() const { return m_door; }
    bool connected() const { return !m_cams.isEmpty(); }
    QString lastError() const { return m_error; }
    QString loadText() const;
    const bc::Endpoint &endpoint() const { return m_ep; }
    const QList<Camera> &cameras() const { return m_cams; }

protected:
    void resizeEvent(QResizeEvent *) override;
    void changeEvent(QEvent *) override;

private:
    void askForDevice(const QString &problem);
    void connectTo(const Settings &s, const QString &password, bool remember);
    void openSave(const QList<int> &channels, const QDateTime &from, const QDateTime &to);
    void note(const QString &text, const QString &action = {}, const std::function<void()> &run = {});
    void placeToast();
    void applyFull();
    void setIdle(bool on);
    void updateList();
    QWidget *programSettings();
    bool leaveSettings();
    void redrawNames();
    void askForPin(const std::function<void(const QString &)> &keep);
    void setBoxes(bool on);
    void doorbell(int channel);
    void answer(int channel);

private slots:
    void notified(uint id, const QString &action);

private:

    Settings m_settings;
    bc::Endpoint m_ep;
    QList<Camera> m_cams;
    QString m_error;
    QStackedWidget *m_pages;
    LiveView *m_live;
    PlaybackView *m_playback;
    RecorderPage *m_recorder;
    CutPage *m_cut;
    SettingsPage *m_setup;
    QLabel *m_folder, *m_device;
    QToolButton *m_setupButton, *m_aboutButton;
    AboutPage *m_about;
    QByteArray m_certificate;
    RecorderMonitor *m_monitor;
    DoorWatch *m_door;
    uint m_notice = 0;
    int m_noticeChannel = -1;
    CameraList *m_list;
    QPushButton *m_liveButton, *m_playbackButton, *m_cutButton, *m_card;
    QLabel *m_cardTitle, *m_cardText;
    QProgressBar *m_cardBar;
    QWidget *m_toast;
    QLabel *m_toastText;
    QPushButton *m_toastAction;
    QTimer *m_toastTimer, *m_mouseTimer;
    QWidget *m_side;
    QAction *m_names, *m_look;
    QLayout *m_content;
    QPushButton *m_leaveFull;
    QPoint m_mouse;
    int m_still = 0;
    bool m_full = false, m_idle = false;
    std::function<void()> m_toastRun;
};
