// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// What the cameras recognised on a day or on several, with pictures, and a player beside the list.
#pragma once
#include "EventList.h"
#include "EventStore.h"
#include "Groups.h"
#include <QDate>
#include <QSet>
#include <QWidget>
#include <memory>

class CameraPick;
class EventBar;
class EventJob;
class MpvWidget;
class DayCalendar;
class QAction;
class QComboBox;
class QLabel;
class QMenu;
class QPushButton;
class QTimer;
class QToolButton;
class RecordingFeed;

class EventsPage : public QWidget
{
    Q_OBJECT
public:
    static inline QString root; // where the pictures go; for tests
    explicit EventsPage(QWidget *parent = nullptr);
    ~EventsPage() override;
    void setCameras(const QList<Camera> &cams);
    void setOnline(int channel, bool on);
    QString cameraShown() const { return m_event ? m_event->camera : QString(); }
    void enter(); // the page is shown
    void leave(); // and hidden: nothing is fetched or played
    // Goes to exactly this event and plays it once the page is shown. It is in the list even if the buttons or the
    // chosen cameras would leave it out; those stay as they are, and touching them ends the exception.
    void openEvent(const EventList::Item &event);
    void clockSetBack(int number); // of that recorder: some of what it was asked has to be asked again
    void setDay(const QDate &day) { setDays({day}); }
    void setDays(const QList<QDate> &days); // in any order; only until today, and no more than DayChoice::Most
    QDate day() const { return m_days.first(); } // the newest one
    const QList<QDate> &days() const { return m_days; } // the newest first
    void choose(const QSet<int> &channels); // whose events to show; empty for all
    void setCamera(int channel) { choose(channel < 0 ? QSet<int>() : QSet<int>{channel}); }
    void toggleCamera(int channel); // one more, or one less
    QSet<int> chosen() const; // of those that are there; empty for all
    // One camera after the other, or all of them by time; and how those of a camera are laid out.
    void setByCamera(bool on, EventList::Shape shape);
    void setOrder(const QList<int> &cameras); // others come after these, in their usual order
    void setGroups(const QList<CameraGroup> &all);
    void setRecognises(const QHash<int, int> &able); // what each camera can, as far as that is known
    void setBoxes(bool on) { m_boxes = on; }
    void setGrouping(const alerts::Grouping &how); // as it is set; the menu can turn it on or off for now
    QPushButton *saveAll() const { return m_saveAll; }
    void play(int index, int offset); // tenths of a second from the start of the event
    void setPaused(bool on);
    bool playerOpen() const { return m_event.has_value(); }
    bool escape(); // closes the player

    EventList *list() const { return m_list; }
    MpvWidget *video() const { return m_video; }
    const EventStore &store() const { return m_store; }
    EventStore *shared() { return &m_store; } // with the alerts beside live video
    QDateTime now() const { return m_now; }
    bool loaded() const; // the events of every camera are known

signals:
    void openRequested(int channel, const QDateTime &at, const QDateTime &from, const QDateTime &to);
    void saveRequested(const QList<int> &channels, const QDateTime &from, const QDateTime &to);
    void cameraChanged();
    void chosenByHand(const QSet<int> &channels); // to remember
    void arranged(bool byCamera, EventList::Shape shape); // to remember
    void ordered(const QList<int> &cameras);
    void groupWanted(const QSet<int> &cameras, const QString &name); // to save them; the name it may well get
    void groupsWanted(); // to change them
    void message(const QString &text);

protected:
    void keyPressEvent(QKeyEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

private:
    void next(); // gets whatever is needed most, one thing at a time
    void findEvents(const Camera &cam, const QDate &day);
    void getPictures(const EventList::Wanted &w);
    void cancel();
    void fill();
    void nameDay(); // "Today" is another day after midnight
    void hint(); // below the calendar
    bool loaded(const QDate &day) const;
    int kindMask() const;
    bool shows(int channel) const;
    void fillCameras();
    void markDays(); // in the calendar, and looks up what is missing while it is open
    QString monthKey(int channel) const;
    void shape();
    void showPlayer();
    void findVisit(); // that the event in the player is part of
    void stopPlayer();
    void playAsked();
    int askedAt() const; // in the list
    bool takeKnown();

    QList<Camera> m_cams;
    QList<QDate> m_days{QDate::currentDate()}; // never empty, the newest first
    QDate m_today;
    QList<Camera> inOrder() const;
    void arrange(); // after a change by hand
    void move(int channel, int beside, bool after);
    QList<int> m_order; // may name cameras that aren't there right now
    EventList::Shape m_shape = EventList::Shape::Rows; // by camera
    QList<QAction *> m_shapes;
    QAction *m_usual;
    QSet<int> m_chosen; // may name cameras that aren't there right now
    QList<CameraGroup> m_groups;
    QHash<std::pair<int, QDate>, EventStore::Found> m_found; // on these days, by camera
    QHash<int, int> m_able;
    QHash<QString, QList<int>> m_months; // days with recordings, by camera and month
    QSet<QString> m_monthFailed; // not asked again until the calendar is opened again
    bool m_monthBusy = false, m_monthWanted = false; // the calendar was opened, or turned to another month
    EventStore m_store;
    std::shared_ptr<EventJob> m_job;
    QDate m_jobDay;
    bool m_active = false, m_boxes = false;
    alerts::Grouping m_how;

    std::optional<EventList::Item> m_event; // in the player
    std::optional<EventList::Item> m_visit; // it is part of this one
    std::optional<EventList::Item> m_asked; // see openEvent()
    bool m_toPlay = false, m_inView = false;
    QDateTime m_now, m_wentTo;
    bool m_paused = false, m_over = false, m_muted = false;

    EventList *m_list;
    MpvWidget *m_video;
    RecordingFeed *m_feed;
    EventBar *m_bar;
    DayCalendar *m_calendar;
    QToolButton *m_dayButton, *m_later, *m_play, *m_sound, *m_byCamera;
    CameraPick *m_cameraButton;
    QComboBox *m_step;
    QList<QToolButton *> m_kinds;
    QLabel *m_hint, *m_count, *m_clock, *m_title, *m_about;
    QWidget *m_side, *m_controls;
    QPushButton *m_open, *m_save, *m_saveAll;
    QTimer *m_again, *m_soon;
};
