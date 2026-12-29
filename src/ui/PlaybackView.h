// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Recordings of one or more cameras at the same moment, on one timeline.
#pragma once
#include "Groups.h"
#include "Recordings.h"
#include <QDate>
#include <QElapsedTimer>
#include <QHash>
#include <QWidget>
#include <memory>

class MpvWidget;
class TimelinePreview;
class Filmstrip;
class CameraPick;
class DayCalendar;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QListWidget;
class QPushButton;
class QTimer;
class QToolButton;
class Timeline;

class PlaybackView : public QWidget
{
    Q_OBJECT
public:
    explicit PlaybackView(QWidget *parent = nullptr);
    ~PlaybackView() override;
    void setCameras(const QList<Camera> &cams);
    void showCameras(const QList<int> &channels); // in this order; at least one
    void toggleCamera(int channel); // one more, or one less, but never none
    void setGroups(const QList<CameraGroup> &all);
    QList<int> channels() const { return m_shown; }
    void enlarge(int channel); // one of several fills the page; -1 goes back
    int enlarged() const { return m_single; }
    bool escape(); // out of zoom, then back to several
    void goTo(const QDateTime &t);
    void leave(); // stops the download when the page is hidden
    void setClear(bool on);
    void addTool(QAction *a); // next to the full-screen button
    void setBoxes(bool on);
    TimelinePreview *preview() const { return m_preview; }
    Filmstrip *film() const { return m_film; }
    void setLargeOnly(bool on); // only the pictures, for full screen
    QWidget *side() const { return m_side; } // calendar and detections
    QHBoxLayout *sideHead() const { return m_sideHead; }
    void setSideEdge(Qt::Edge e);
    DayCalendar *dayPicker() const { return m_dayPick; }
    void setFree(int right); // so much of the right edge is for something else than buttons

    QDateTime now() const { return m_now; }
    QDateTime now(int channel) const;
    int detectionCount() const { return int(m_events.size()); }
    bool hasPicture() const;
    int playing() const; // cameras with a picture
    bool audible() const;
    bool audible(int channel) const;
    void toggleMute();
    void setMuted(int channel, bool on);
    MpvWidget *video() const; // the first camera on screen
    MpvWidget *video(int channel) const;
    void clipRange(QDateTime &from, QDateTime &to) const;
    void selectRange(const QDateTime &a, const QDateTime &b);

    struct Still {
        MpvWidget *view = nullptr;
        QString name;
        QDateTime when;
    };
    QList<Still> stills() const; // what is on screen

signals:
    void saveRequested(const QList<int> &channels, const QDateTime &from, const QDateTime &to);
    void cutRequested(const QList<int> &channels, const QDateTime &from, const QDateTime &to);
    void message(const QString &text);
    void boxesChanged(bool on);
    void fullScreenRequested();
    void sideWanted(); // or not, by the keyboard
    void enlargedChanged();
    void channelsChanged();
    void groupWanted(const QSet<int> &cameras, const QString &name); // see CameraPick
    void groupsWanted();

protected:
    void keyPressEvent(QKeyEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    void changeEvent(QEvent *e) override;

private:
    struct Pane;
    struct Search;
    struct Event {
        Detection what;
        int channel = 0;
    };
    Pane *pane(int channel) const;
    QList<Pane *> onScreen() const;
    Pane *leader() const; // the others follow its clock
    void choose(const QSet<int> &cameras); // a group by its first lenses, or none for all
    void fillCameras();
    bool explain(Pane *p); // whether it's worth a message, too
    Pane *addPane(const Camera &cam);
    void removePane(Pane *p);
    void startPane(Pane *p, const QDateTime &t);
    void restart();
    void arrange();
    void keepTogether();
    void picturesFirst();
    void applySound();
    void applySpeed();
    void updateControls();
    void foldControls();
    void updateBar(Pane *p);
    void moved(Pane *p, double seconds);
    void loadDay(const QDate &day);
    void lookUp();
    void loadDetections(const Camera &cam);
    void cancelSearch();
    void paintMonth();
    QString monthKey(int channel) const;
    void mergeDay();
    void fillEvents();
    void setPaused(bool on);
    void step(int seconds);
    void jumpEvent(int direction);
    int kindMask() const;
    QString nameOf(int channel) const;

    QList<Camera> m_cams;
    QList<int> m_shown;
    QList<CameraGroup> m_groups;
    QSet<int> m_away; // of the group on screen, but not there now; saved with it again
    int m_single = -1;
    QList<Pane *> m_panes;
    int m_free = 0;
    QDate m_day;
    QDateTime m_now, m_markIn;
    QHash<int, QList<Detection>> m_detections; // of the day, by camera
    QHash<int, QList<Span>> m_footage;
    QList<Event> m_events;
    QHash<int, qint64> m_lookedAt;
    QHash<QString, QList<int>> m_months; // days with footage
    QSet<QString> m_monthFailed; // no telling which days have some
    QTimer *m_lookLater;
    std::shared_ptr<Search> m_search; // set while a search for detections is running
    bool m_looking = false; // the web API is busy for us
    bool m_paused = false, m_muted = false, m_clear = false, m_boxes = false;

    QWidget *m_canvas, *m_controls, *m_side, *m_quality, *m_timelineCard;
    QWidget *m_transport, *m_options, *m_actions; // its parts
    bool m_folded = false;
    Timeline *m_timeline;
    TimelinePreview *m_preview;
    Filmstrip *m_film;
    QTimer *m_sync;
    DayCalendar *m_calendar, *m_dayPick; // beside the picture, and behind the date below it
    QHBoxLayout *m_sideHead;
    QElapsedTimer m_opened; // this day or these cameras
    QListWidget *m_list;
    QLabel *m_eventTitle, *m_empty;
    QToolButton *m_clock;
    QToolButton *m_play, *m_mute, *m_fluentButton, *m_clearButton, *m_boxButton, *m_back;
    CameraPick *m_pick;
    QComboBox *m_speed;
    QPushButton *m_save, *m_cut;
    QList<QToolButton *> m_filters;
};
