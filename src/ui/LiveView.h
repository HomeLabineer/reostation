// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Deter.h"
#include "Follow.h"
#include "Groups.h"
#include "Layouts.h"
#include "NvrHttp.h"
#include <QElapsedTimer>
#include <QWidget>
#include <functional>
#include <memory>

class LayoutEditor;
class Pager;
class MpvWidget;
class PtzPad;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QMenu;
class QTimer;
class QHBoxLayout;
class QProgressBar;
class QToolButton;
class Talker;
class Timeline;
class TimelinePreview;
class Filmstrip;

class LiveView : public QWidget
{
    Q_OBJECT
public:
    // alone: for one camera in a window of its own; it remembers nothing and has no layouts.
    explicit LiveView(QWidget *parent = nullptr, bool alone = false);
    ~LiveView() override;
    static inline QString statePath; // empty uses the settings folder

    void setCameras(const QList<Camera> &cams);
    void setActive(bool on);
    void hold(); // until the window has finished changing: each step would paint every picture anew
    void updateLabels(); // names, or the time with them, were turned on or off // streams only run while the page is on screen
    void maximise(int channel); // -1 returns to the layout
    int maximised() const { return m_single; }
    int playing() const;
    double shapeOf(int channel) const { return m_state.shapes.value(channel, 16.0 / 9); }
    void setReturn(int minutes); // back to all cameras when nobody touches anything for so long; 0 for never
    static inline int minuteMs = 60000, batteryMs = 180000; // for tests
    static inline int unseenMs = 60000; // so long after its window went out of sight, video nobody listens to pauses
    bool unseen() const { return m_unseen; }
    bool asleep(int channel) const; // a battery camera nobody has asked for
    Timeline *timeline() const { return m_strip; }
    TimelinePreview *preview() const { return m_preview; }
    Filmstrip *film() const { return m_film; }
    int eventsKnown() const { return int(m_stripEvents.size()); }
    bool showsNow(int channel) const; // it is on screen, not on another page
    void setOnline(int channel, bool on);
    QList<Camera> onScreen() const; // online ones
    bool clear() const { return m_state.singleClear; }
    QString describe() const; // for bug reports, without names
    int shown() const; // online cameras that should have a picture now
    void setBarVisible(bool on);
    bool escape(); // steps back out of editing, zoom, then a single camera

    void setFollow(bool on); // the large picture shows whichever camera sees something
    bool following() const { return m_state.follow; }
    int followed() const { return m_state.follow ? m_focus : -1; } // -1: nothing is going on
    void see(const alerts::Seen &what);
    int largest() const; // the camera in the largest place
    int pageCount() const;
    int pageAt() const { return m_page; }
    void setPage(int page); // goes round
    void setTurn(int seconds); // the next page by itself; 0 for never
    void setLayoutKey(const QString &key);
    QString layoutKey() const { return m_state.current; }
    void setGroups(const QList<CameraGroup> &all);
    void setGroup(int id); // only its cameras in the ready-made layouts; 0 for all
    int group() const { const CameraGroup *g = groupNow(); return g ? g->id : 0; }
    void setClear(bool on); // for a single camera; layouts always use the lighter streams
    void setSound(int channel); // -1 is silence; one camera at a time
    int sound() const { return m_sound; }
    void addTool(QAction *a); // next to the full-screen button
    void setBeside(QWidget *w); // whoever has the focus in there needs the arrow keys, not the camera
    void setFree(int right); // so much of the right edge is for something else than buttons
    QSet<int> around() const { return m_around; } // the cameras of this page, also while one of them is open alone
    bool active() const { return m_active; }
    void setBoxes(bool on); // what the camera recognised, on a single camera
    MpvWidget *view(int channel) const;
    void answer(int channel); // that camera alone, with its sound on
    // Fluent comes over Reolink's own protocol, all cameras of a device on one connection. RTSP takes a connection for
    // each, so it only steps in where that fails, and for second lenses. For tests: off tries RTSP first.
    static inline bool nativeFirst = true;
    static constexpr int stillMs = 8000; // without a new picture RTSP is taken for dead
    static inline int steadyMs = 3000; // RTSP has to have played for so long before a camera tries to come back from it
    bool native(int channel) const; // how that camera's Fluent comes now
    void setTalking(bool on); // to the camera that is open alone
    Talker *talker() const { return m_talker; }
    PtzPad *pad() const { return m_pad; }
    void setResting(bool on); // full screen and nobody moves the mouse

    void edit();
    LayoutEditor *editor() const { return m_editor; }
    bool saveEdit(const QString &name);
    void cancelEdit();

    struct Buttons { // light and siren: allowed here, and only with the PIN
        bool light = true, siren = true, lightPin = false, sirenPin = false;
        bool allLights = true, allSirens = true, allLightsPin = false, allSirensPin = false;
        QSet<int> noLight, noSiren; // cameras the buttons for all leave out
    };
    const QHash<int, deter::Able> &deterrents() const { return m_deter; }
    void setButtons(const Buttons &b);
    std::function<void(const QString &why, const std::function<void()> &run)> withPin; // runs it once the PIN was right
    std::function<int()> besideFull; // how much of the screen the open sidebars take in full screen

signals:
    void deterrentsKnown(); // which cameras have a light or siren
    void refused(int channel); // its device doesn't accept the password any more
    void maximisedChanged(int channel);
    void boxesChanged(bool on);
    void fullScreenRequested();
    void windowRequested(int channel); // for a window of its own
    void recordingRequested(int channel, const QDateTime &at);
    void lastRequested(int channel, int seconds); // to save what was recorded up to now
    void message(const QString &text);
    void followChanged(bool on);
    void groupsWanted(); // to change them
    void aroundChanged(); // or whether this is active
    void labelsMoved(); // MpvWidget::titlePlaces is different now

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    struct Tile;
    enum class Stream { None, Fluent, Clear };
    Tile *tile(int channel) const;
    QString freeName() const; // for a layout nobody named
    QList<QList<Placement>> pages(QSizeF area = {}) const; // ready-made ones for a page of this size; the one there is if empty
    QList<Placement> placements() const; // of the page on screen
    bool keepsAll() const; // the cameras of other pages run on, so turning is instant
    void showPager();
    void editPage(int page);
    void addEditPage();
    void fitTo(QSizeF area); // while customizing: arranges the cameras anew for a page of this shape
    QSizeF screenArea() const; // what a layout has in full screen
    void removeEditPage();
    QRect page() const; // the part of the canvas the layout uses
    void clearTiles();
    void sync();   // starts and stops streams to match what should be on screen
    void arrange();
    bool m_held = false, m_missed = false;
    void play(Tile &t);
    void lookIfSeen();
    void lookAfter(); // Fluent: messages while a device is away, and the way back from RTSP
    bool busy(const Tile &t) const; // someone listens to it or talks to it
    void fillLayouts();
    void fillGroups();
    const CameraGroup *groupNow() const; // none with a layout of one's own, or if its cameras aren't there
    bool inGroup(int channel) const;
    void updateBar();
    void updateTileBar(Tile &t);
    void updateEditPanel();
    void deleteLayout(); // the one of their own that is on screen, after a question
    void updateTalk();
    bool canTalk() const; // through the open camera. Also while nobody knows, so that no working button is missing
    void updatePad();
    void updateDeter(); // light, siren and messages
    void openHome(); // the part of the picture the open camera starts with
    void keepView();
    void rouse(Tile &t);
    void fillStrip();
    void showStrip();
    void leaveStrip();
    void comeBack();
    void askDeter(const QList<int> &channels);
    void switchLight();
    void askForSiren();
    void switchAllLights();
    void askForAllSirens();
    QList<int> withLight() const; // of those the buttons for all are about
    QList<int> withSiren() const;
    void sirens(const QList<int> &channels, bool on);
    // Does it on each camera, as far as they let us, and tells which said yes.
    void onEach(const QList<int> &channels, const std::function<void(NvrHttp &, int)> &what, const std::function<void(const QList<int> &)> &done);
    void sure(const QString &title, const QString &question, const QString &more, const QString &button, const std::function<void()> &run);
    QString namesOf(const QList<int> &channels) const;
    void showLabels(const QHash<int, QPointF> &places);
    void makeLarge(int channel);
    void lookAgain(); // whom to follow now
    void tellAround();
    void tellFocus();
    qint64 clock() const;
    void save();

    QList<Tile *> m_tiles;
    layouts::State m_state;
    QList<CameraGroup> m_groups;
    QSet<int> m_behind, m_around; // the page's cameras, and with the open one
    bool m_told = false; // that it was active
    QWidget *m_beside = nullptr;
    int m_free = 0;
    int m_single = -1, m_sound = -1, m_focus = -1;
    Follow m_follow;
    QTimer *m_followTimer;
    QToolButton *m_followButton;
    QLabel *m_followText;
    double m_editShape = 0;
    QSizeF m_editWindow; // the room there was before the editing tools took some
    QList<QList<Placement>> m_editFrom, m_editPages; // as it was before editing, and now
    int m_editAt = 0, m_page = 0;
    QTimer *m_turnTimer, *m_fluentTimer;
    Pager *m_pager, *m_pagerOver, *m_editPager;
    QToolButton *m_addPage, *m_removePage, *m_fit;
    QString m_editName;
    bool m_active = false, m_filling = false, m_boxes = false, m_unseen = false;
    QElapsedTimer m_hidden; // since its window can't be seen

    QWidget *m_canvas, *m_bar, *m_editPanel;
    LayoutEditor *m_editor;
    QComboBox *m_layouts;
    QToolButton *m_groupButton, *m_edit, *m_delete, *m_trash, *m_fluent, *m_clear, *m_quiet, *m_boxButton, *m_back;
    QToolButton *m_full;
    QWidget *m_quality;
    QLineEdit *m_name;
    QToolButton *m_add, *m_remove, *m_saveButton, *m_resetLabels;
    QCheckBox *m_keepShape;
    QList<QDoubleSpinBox *> m_numbers;
    QLabel *m_hint;
    Talker *m_talker;
    PtzPad *m_pad;
    QWidget *m_talkBar;
    QToolButton *m_talk, *m_say, *m_light, *m_siren, *m_allLights, *m_allSirens;
    QHash<int, deter::Able> m_deter; // by camera, once asked
    Buttons m_buttons;
    bool m_switching = false;
    bool m_deterAsked = false;
    QSet<int> m_sounding; // cameras whose siren is on, as far as we know
    QTimer *m_sirenOver;
    QProgressBar *m_level;
    bool m_resting = false;
    const bool m_alone;
    bool m_atHome = false; // the open camera shows the part it starts with
    QToolButton *m_own, *m_keep, *m_stripButton, *m_last;
    int m_returnAfter = 0;
    QTimer *m_idle, *m_stripTimer;
    Timeline *m_strip;
    TimelinePreview *m_preview;
    Filmstrip *m_film;
    QList<Span> m_stripFootage;
    struct Look; // a search for the strip that is under way
    std::shared_ptr<Look> m_look;
    int m_stripFor = -1;
    QDateTime m_stripUntil; // events are known up to here
    QList<Detection> m_stripEvents;
};
