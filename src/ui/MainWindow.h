// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Devices.h"
#include "NvrHttp.h"
#include "Settings.h"
#include <QDeadlineTimer>
#include <QMainWindow>
#include <QMap>
#include <QPointer>
#include <QSet>
#include <functional>

class EditorStart;
class AboutPage;
class HelpPage;
class HelpPanel;
class CameraList;
class CameraWindow;
class KeepAwake;
class QImage;
class QFormLayout;
class QLineEdit;
class CutPage;
class DoorWatch;
class AlertSettings;
class GroupingSettings;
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
class RecentAlerts;
class Sidebar;
class RecorderPage;
class SettingsPage;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;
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
    void setRecent(bool on); // the latest alerts beside live video; like setSidebar()
    bool recentOn() const { return m_full ? m_settings.recentFull : m_settings.recent; }
    RecentAlerts *recent() const { return m_recent; }
    Sidebar *navigation() const { return m_nav; }
    Sidebar *alerts() const { return m_alerts; } // with recent() in it
    void toFront(); // from the tray, or when ReoStation is started again
    void quit();
    AlertSettings *alertSettings() const { return m_alertSettings; }
    GroupingSettings *groupingSettings() const { return m_groupingSettings; }
    void setTray(bool on); // here and in the settings
    bool toastShown() const;
    QString toastText() const;
    void showAbout();
    void showHelp(const QString &topic = {}); // the page with everything
    void setHelp(bool on); // the panel beside the page
    HelpPanel *helpPanel() const { return m_help; }
    HelpPage *helpPage() const { return m_helpPage; }
    AboutPage *about() const { return m_about; }
    void startHidden(); // in the tray, instead of show()
    void startFull(); // in full screen, perhaps with nobody there to answer questions
    void startedAgain(const QByteArray &how); // by somebody, or by the desktop; what OnlyOne::wake() was given
    void takePicture(); // of what is on screen, into files
    static inline int presenceMs = 60000; // for tests
    QString lastNotice() const { return m_lastNotice; } // on the desktop
    QString lastTold() const { return m_lastTold; } // about who is there, in the window or on the desktop
    void report();
    QStringList reportNames() const { return m_settings.reportNames; }
    Sidebar *dayColumn() const { return m_dayColumn; }
    CameraWindow *openWindow(int channel); // of its own; there is one for each camera at most
    void showMoment(int channel, const QDateTime &at); // in the recordings, from a little earlier
    static inline int freshMs = 30000; // so long an alert is about what is happening now; for tests
    SettingsPage *settingsPage() const { return m_setup; }
    void openCut(const QList<int> &channels, const QDateTime &from, const QDateTime &to);
    void showCut();
    void setTheme(const QString &name);
    void showLook(); // what it looks like now, on the theme button
    void setFull(bool on);
    void setNames(bool on);
    void setClock(bool on);
    void setSidebar(bool on); // here: windowed and full screen each remember their own
    bool sidebar() const { return m_full ? m_settings.sidebarFull : m_settings.sidebar; }
    void setSwapped(bool on); // the sidebars, each to the edge of the other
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
    bool eventFilter(QObject *o, QEvent *e) override;
    bool focusNextPrevChild(bool next) override;

private:
    // The dialog for a new recorder, or for one there is.
    void askForDevice(const Settings::Recorder &r, const QString &problem);
    // asked: from that dialog, which comes back if it doesn't work.
    void connectTo(Settings::Recorder r, const QString &password, bool asked, int attempt = 0);
    void askForWeb(const Settings::Recorder &r, const QString &password);
    void unlock(const Settings::Recorder &r); // gets the password and connects
    void settle(bool now); // shows the cameras once every recorder has answered or had its time
    void apply();
    void askClock(int number);
    void clockSeen(int number, qint64 ahead);
    void tellClocks();
    void gather(); // all cameras in reach, into m_cams
    void removeDevice(int number);
    void saveGroup(const QSet<int> &cameras, const QString &name);
    void editGroups();
    void setGroups(const QList<CameraGroup> &all);
    void fillRecorders();
    void retry();
    bool isCurrent(int number, int attempt) const;
    void refusedBy(int number); // its password isn't accepted any more
    void lookAround(); // who is online
    void heard(int number, const QHash<int, bool> &online);
    void missed(int number);
    void tellPresence(int key, const QString &title, const QString &text);
    void setAutostart(bool on);
    QString helpTopic() const; // for what is on screen
    void placeHelp();
    void autostartChanged(bool on);
    void askPin(const QString &why, const std::function<void()> &run); // for the PIN that is set
    void applyButtons(); // light and siren
    void fillDeterrents();
    QVBoxLayout *m_deterBox;
    QDialog *m_pinDialog = nullptr;
    std::function<void()> m_afterPin;
    void openSave(const QList<int> &channels, const QDateTime &from, const QDateTime &to);
    void saveLast(int channel, int seconds);
    void offerSave(const QList<Camera> &offered, const QList<int> &channels, const QDateTime &from, const QDateTime &to, const QDeadlineTimer &ready, const QString &name);
    void note(const QString &text, const QString &action = {}, const std::function<void()> &run = {});
    void placeToast();
    void firstWindow();
    void applyFull();
    void applySidebars(); // shows what is wanted, as far as there is room
    void applyNight();
    bool helpOpen() const;
    void feedRecent();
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
    bool inFront() const;
    void wake();
    void rest(); // everything that asks the recorder for something, but for the alerts
    // A message of the desktop's; one with the same key takes its place.
    void notify(int key, const QString &title, const QString &text, const QString &button, int milliseconds, const std::function<void()> &run);
    // About something a camera has seen just now: a click shows it live, or once it is over, its recording.
    void notifySeen(int key, int channel, int kinds, const QString &title, const QString &text, const QString &live, int fresh, int milliseconds, const std::function<void()> &run);
    void send(int key, const QImage &picture);
    // The line for an address, with a button that looks for devices, and what it found.
    QLineEdit *addAddress(QFormLayout *form, QDialog *dialog, const QString &host);
    void findDevices(QWidget *dialog);
    void lookForUpdate();
    QTimer *m_updateTimer;
    void restartCamera(int channel);
    void restartItself(const Camera &c);
    QString cameraName(int channel) const;

private slots:
    void notified(uint id, const QString &action);
    void closed(uint id, uint why);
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
    QHash<int, qint64> m_clocks; // recorders whose clock is off, still to be told
    QSet<QString> m_clocksAsked, m_clocksTold; // by address, once each
    QHash<int, int> m_clockLooks; // how often one that is off was asked again
    QSet<int> m_applied; // recorders whose cameras are shown
    QStringList m_missing; // told about
    QString m_lastTold, m_lastNotice;
    QTimer *m_presence;
    bool m_applyLater = false, m_shown = false, m_hidden = false;
    bool m_alone = false; // started in full screen: maybe nobody is there
    bool m_openedFull = false; // and was never anything else
    bool m_leaving = false; // full screen, because someone wants it
    QList<Camera> m_cams;
    QString m_error;
    QStackedWidget *m_pages;
    LiveView *m_live;
    PlaybackView *m_playback;
    RecorderPage *m_recorder;
    CutPage *m_cut;
    EventsPage *m_events;
    RecentAlerts *m_recent;
    QAction *m_recentOn, *m_swap;
    SettingsPage *m_setup;
    QLabel *m_folder, *m_section;
    QVBoxLayout *m_recorderRows, *m_cardBox;
    QList<RecorderCard *> m_cards;
    QToolButton *m_setupButton, *m_aboutButton;
    AboutPage *m_about;
    QMap<int, DoorWatch *> m_doors; // by recorder
    struct Notice {
        uint id = 0;
        QString title, text;
        struct Button {
            QString key, text;
            std::function<void()> run;
        };
        QList<Button> buttons;
        std::function<void()> run; // for a click on the rest of it
        int milliseconds = -1;
        int serial = 0; // of the event it is about
        bool closed = false;
    };
    QHash<uint, QString> m_tokens;
    QHash<int, Notice> m_notices;
    int m_serial = 0;
    QMap<int, QPointer<CameraWindow>> m_windows;
    KeepAwake *m_awake;
    alerts::Judge m_judge;
    AlertSettings *m_alertSettings;
    GroupingSettings *m_groupingSettings;
    QSystemTrayIcon *m_tray = nullptr;
    int m_shownNotice = -1; // on Windows: the one a click on the tray's message belongs to
    QSystemTrayIcon *m_noticeIcon = nullptr; // for messages while there is no icon in the tray
    QTimer *m_noticeGone = nullptr;
    void noticeClicked();
    QCheckBox *m_trayBox, *m_autoBox, *m_fullBox;
    QHash<int, int> m_able;
    bool m_quitting = false, m_resting = false;
    CameraList *m_list;
    QPushButton *m_liveButton, *m_playbackButton, *m_eventsButton, *m_cutButton;
    QWidget *m_toast;
    QLabel *m_toastText;
    QPushButton *m_toastAction;
    QTimer *m_toastTimer, *m_mouseTimer;
    EditorStart *m_editorStart;
    void resumeCut();
    Sidebar *m_dayColumn = nullptr; // of Recordings, inside of the page
    Sidebar *m_nav, *m_alerts = nullptr;
    int m_helpRoom = 0; // what the page leaves to the help panel
    Sidebar *m_kept = nullptr; // the one that stays where there is no room for both
    QAction *m_names, *m_clock, *m_labels, *m_look;
    QAction *m_camerasWrite; // in the menu: how many write it themselves
    QLabel *m_labelNote;
    QLayout *m_content;
    QPushButton *m_leaveFull;
    QPoint m_mouse;
    int m_still = 0;
    bool m_full = false, m_idle = false;
    HelpPanel *m_help = nullptr;
    HelpPage *m_helpPage = nullptr;
    QToolButton *m_helpButton = nullptr;
    QTimer *m_helpTimer = nullptr;
    QString m_helpFor; // what was on screen when the panel last changed by itself
    std::function<void()> m_toastRun;
};
