// What the cameras recognised on a day, with pictures, and a player beside the list.
#pragma once
#include "EventList.h"
#include "EventStore.h"
#include <QDate>
#include <QWidget>
#include <memory>

class EventBar;
class MpvWidget;
class QCalendarWidget;
class QComboBox;
class QLabel;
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
    void setDay(const QDate &day);
    QDate day() const { return m_day; }
    void setCamera(int channel); // -1 for all
    int camera() const { return m_camera; }
    void setRecognises(const QHash<int, int> &able); // what each camera can, as far as that is known
    void setBoxes(bool on) { m_boxes = on; }
    void play(int index, int offset); // tenths of a second from the start of the event
    void setPaused(bool on);

    EventList *list() const { return m_list; }
    MpvWidget *video() const { return m_video; }
    const EventStore &store() const { return m_store; }
    QDateTime now() const { return m_now; }
    bool loaded() const; // the events of every camera are known

signals:
    void openRequested(int channel, const QDateTime &at, const QDateTime &from, const QDateTime &to);
    void saveRequested(const QList<int> &channels, const QDateTime &from, const QDateTime &to);
    void cameraChanged();
    void message(const QString &text);

protected:
    void keyPressEvent(QKeyEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

private:
    struct Job;
    void next(); // gets whatever is needed most, one thing at a time
    void findEvents(const Camera &cam);
    void getPictures(const EventList::Wanted &w);
    void cancel();
    void fill();
    int kindMask() const;
    void shape();
    void showPlayer();
    void stopPlayer();

    QList<Camera> m_cams;
    QDate m_day;
    int m_camera = -1;
    QHash<int, QList<Detection>> m_found; // of the day, by camera
    QHash<int, qint64> m_foundAt;
    QHash<int, int> m_able;
    EventStore m_store;
    std::shared_ptr<Job> m_job;
    bool m_active = false, m_boxes = false;

    std::optional<EventList::Item> m_event; // in the player
    QDateTime m_now, m_wentTo;
    bool m_paused = false, m_over = false, m_muted = false;

    EventList *m_list;
    MpvWidget *m_video;
    RecordingFeed *m_feed;
    EventBar *m_bar;
    QCalendarWidget *m_calendar;
    QToolButton *m_dayButton, *m_later, *m_play, *m_sound;
    QComboBox *m_cameraBox, *m_step;
    QList<QToolButton *> m_kinds;
    QLabel *m_count, *m_clock, *m_title, *m_about;
    QWidget *m_side, *m_controls;
    QPushButton *m_open, *m_save;
    QTimer *m_again, *m_soon;
};
