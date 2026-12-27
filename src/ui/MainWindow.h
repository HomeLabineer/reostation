#pragma once
#include "Devices.h"
#include "NvrHttp.h"
#include "Settings.h"
#include <QMainWindow>
#include <QMap>
#include <QSet>
#include <functional>

class AboutPage;
class CameraList;
class CutPage;
class DoorWatch;
class AlertSettings;
class EventsPage;
class LiveView;
class PlaybackView;
class QDialog;
class QLabel;
class QPushButton;
class QStackedWidget;
class QSystemTrayIcon;
class QTimer;
class QToolButton;
class QCheckBox;
class RecorderCard;
class QVBoxLayout;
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
    void showEvents();
    EventsPage *events() const { return m_events; }
    void showRecorder(int number = -1); // -1: the first
    void showSettings();
    void toFront(); // from the tray, or when ReoViewer is started again
    void quit();
    AlertSettings *alertSettings() const { return m_alertSettings; }
    void setTray(bool on); // here and in the settings
    bool toastShown() const;
    QString toastText() const;
    void showAbout();
    void startHidden(); // in the tray, instead of show()
    void takePicture(); // of what is on screen, into files
    static inline int presenceMs = 60000; // for tests
    QString lastTold() const { return m_lastTold; } // about who is there, in the window or on the desktop
    void report();
    SettingsPage *settingsPage() const { return m_setup; }
    void openCut(const QList<int> &channels, const QDateTime &from, const QDateTime &to);
    void showCut();
    void setTheme(const QString &name);
    void setFull(bool on);
    void setNames(bool on);
    void setClock(bool on);
    void setSidebar(bool on); // here: windowed and full screen each remember their own
    bool sidebar() const { return m_full ? m_settings.sidebarFull : m_settings.sidebar; }
    DoorWatch *door() const { return m_doors.isEmpty() ? nullptr : m_doors.first(); } // of the first recorder
    bool connected() const { return !m_cams.isEmpty(); }
    QString lastError() const { return m_error; }
    QString loadText() const;
    bc::Endpoint endpoint() const { return devices::all().value(0).ep; } // of the first recorder
    QStringList unreachable() const; // recorders that don't answer
    const QList<Camera> &cameras() const { return m_cams; }

protected:
    void resizeEvent(QResizeEvent *) override;
    void changeEvent(QEvent *) override;
    void closeEvent(QCloseEvent *) override;

private:
    // The dialog for a new recorder, or for one there is.
    void askForDevice(const Settings::Recorder &r, const QString &problem);
    // asked: from that dialog, which comes back if it doesn't work.
    void connectTo(Settings::Recorder r, const QString &password, bool asked, int attempt = 0);
    void askForWeb(const Settings::Recorder &r, const QString &password);
    void unlock(const Settings::Recorder &r); // gets the password and connects
    void settle(bool now); // shows the cameras once every recorder has answered or had its time
    void apply();
    void gather(); // all cameras in reach, into m_cams
    void removeDevice(int number);
    void fillRecorders();
    void retry();
    bool isCurrent(int number, int attempt) const;
    void refusedBy(int number); // its password isn't accepted any more
    void lookAround(); // who is online
    void heard(int number, const QHash<int, bool> &online);
    void missed(int number);
    void tellPresence(int key, const QString &title, const QString &text);
    void setAutostart(bool on);
    void askPin(const QString &why, const std::function<void()> &run); // for the PIN that is set
    void applyButtons(); // light and siren
    QDialog *m_pinDialog = nullptr;
    std::function<void()> m_afterPin;
    void openSave(const QList<int> &channels, const QDateTime &from, const QDateTime &to);
    void note(const QString &text, const QString &action = {}, const std::function<void()> &run = {});
    void placeToast();
    void applyFull();
    void applySidebar();
    void setIdle(bool on);
    void updateList();
    QWidget *programSettings();
    bool leaveSettings();
    void redrawNames();
    void askForPin(const std::function<void(const QString &)> &keep);
    void setBoxes(bool on);
    void doorbell(int channel);
    void answer(int channel);
    void noticed(const alerts::Seen &what);
    void tell(int channel, int kinds);
    void look(int channel); // what an alert is about
    void updateWatch();
    void readLabels();
    void tellLabels(int names, int times, int of); // cameras that write them into the picture; of < 0: not known
    void wake();
    void rest(); // everything that asks the recorder for something, but for the alerts
    // A message of the desktop's; one with the same key takes its place.
    void notify(int key, const QString &title, const QString &text, const QString &button, int milliseconds, const std::function<void()> &run);
    QString cameraName(int channel) const;

private slots:
    void notified(uint id, const QString &action);
    void allowed(uint id, const QString &token); // the desktop lets the click bring us to the front

private:

    Settings m_settings;
    // What came of connecting to a recorder.
    struct Link {
        bool waiting = false, ready = false;
        QString model, error;
        bool single = false; // a camera without a recorder
        bool needsUser = false; // a password is wrong or missing: trying again won't help
        int attempt = 0; // answers to an older one don't count
        int misses = 0; // how often it didn't answer in a row
        bool away = false; // and the user knows
        QHash<int, int> gone; // cameras: how often offline in a row; -1 when the user knows
        QList<Camera> cams; // numbered as in Devices
    };
    QMap<int, Link> m_links;
    QTimer *m_settle, *m_retry;
    int m_attempts = 0;
    QSet<int> m_applied; // recorders whose cameras are shown
    QStringList m_missing; // told about
    QString m_lastTold;
    QTimer *m_presence;
    bool m_applyLater = false, m_shown = false, m_hidden = false;
    QList<Camera> m_cams;
    QString m_error;
    QStackedWidget *m_pages;
    LiveView *m_live;
    PlaybackView *m_playback;
    RecorderPage *m_recorder;
    CutPage *m_cut;
    EventsPage *m_events;
    SettingsPage *m_setup;
    QLabel *m_folder, *m_section;
    QVBoxLayout *m_recorderRows, *m_cardBox;
    QList<RecorderCard *> m_cards;
    QToolButton *m_setupButton, *m_aboutButton;
    AboutPage *m_about;
    QMap<int, DoorWatch *> m_doors; // by recorder
    struct Notice {
        uint id = 0;
        std::function<void()> run;
    };
    QHash<uint, QString> m_tokens;
    QHash<int, Notice> m_notices;
    alerts::Judge m_judge;
    AlertSettings *m_alertSettings;
    QSystemTrayIcon *m_tray = nullptr;
    QCheckBox *m_trayBox, *m_autoBox;
    QHash<int, int> m_able;
    bool m_quitting = false, m_resting = false;
    CameraList *m_list;
    QPushButton *m_liveButton, *m_playbackButton, *m_eventsButton, *m_cutButton;
    QWidget *m_toast;
    QLabel *m_toastText;
    QPushButton *m_toastAction;
    QTimer *m_toastTimer, *m_mouseTimer;
    QWidget *m_side;
    QPushButton *m_sideHandle;
    QAction *m_names, *m_clock, *m_labels, *m_look;
    QAction *m_camerasWrite; // in the menu: how many write it themselves
    QLabel *m_labelNote;
    QLayout *m_content;
    QPushButton *m_leaveFull;
    QPoint m_mouse;
    int m_still = 0;
    bool m_full = false, m_idle = false;
    std::function<void()> m_toastRun;
};
