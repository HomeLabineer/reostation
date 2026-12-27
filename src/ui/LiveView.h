#pragma once
#include "Deter.h"
#include "Follow.h"
#include "Layouts.h"
#include "NvrHttp.h"
#include <QWidget>
#include <functional>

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
class QProgressBar;
class QToolButton;
class Talker;

class LiveView : public QWidget
{
    Q_OBJECT
public:
    explicit LiveView(QWidget *parent = nullptr);
    ~LiveView() override;
    static inline QString statePath; // empty uses the settings folder

    void setCameras(const QList<Camera> &cams);
    void setActive(bool on);
    void updateLabels(); // names, or the time with them, were turned on or off // streams only run while the page is on screen
    void maximise(int channel); // -1 returns to the layout
    int maximised() const { return m_single; }
    int playing() const;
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
    void setClear(bool on); // for a single camera; layouts always use the lighter streams
    void setSound(int channel); // -1 is silence; one camera at a time
    int sound() const { return m_sound; }
    void addTool(QAction *a); // next to the full-screen button
    void setBoxes(bool on); // what the camera recognised, on a single camera
    MpvWidget *view(int channel) const;
    void answer(int channel); // that camera alone, with its sound on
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
    };
    void setButtons(const Buttons &b);
    std::function<void(const QString &why, const std::function<void()> &run)> withPin; // runs it once the PIN was right

signals:
    void refused(int channel); // its device doesn't accept the password any more
    void maximisedChanged(int channel);
    void boxesChanged(bool on);
    void fullScreenRequested();
    void message(const QString &text);
    void followChanged(bool on);
    void labelsMoved(); // MpvWidget::titlePlaces is different now

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    struct Tile;
    enum class Stream { None, Fluent, Clear };
    Tile *tile(int channel) const;
    QString freeName() const; // for a layout nobody named
    QList<QList<Placement>> pages() const;
    QList<Placement> placements() const; // of the page on screen
    bool keepsAll() const; // the cameras of other pages run on, so turning is instant
    void showPager();
    void editPage(int page);
    void addEditPage();
    void removeEditPage();
    QRect page() const; // the part of the canvas the layout uses
    void clearTiles();
    void sync();   // starts and stops streams to match what should be on screen
    void arrange();
    void play(Tile &t);
    void fillLayouts();
    void updateBar();
    void updateTileBar(Tile &t);
    void updateEditPanel();
    void updateTalk();
    void updatePad();
    void updateDeter(); // light and siren
    void switchLight();
    void askForSiren();
    void showLabels(const QHash<int, QPointF> &places);
    void makeLarge(int channel);
    void lookAgain(); // whom to follow now
    void tellFocus();
    qint64 clock() const;
    void save();

    QList<Tile *> m_tiles;
    layouts::State m_state;
    int m_single = -1, m_sound = -1, m_focus = -1;
    Follow m_follow;
    QTimer *m_followTimer;
    QToolButton *m_followButton;
    QLabel *m_followText;
    double m_editShape = 0;
    QList<QList<Placement>> m_editFrom, m_editPages; // as it was before editing, and now
    int m_editAt = 0, m_page = 0;
    QTimer *m_turnTimer;
    Pager *m_pager, *m_pagerOver, *m_editPager;
    QToolButton *m_addPage, *m_removePage;
    QString m_editName;
    bool m_active = false, m_filling = false, m_boxes = false;

    QWidget *m_canvas, *m_bar, *m_editPanel;
    LayoutEditor *m_editor;
    QComboBox *m_layouts;
    QToolButton *m_edit, *m_delete, *m_fluent, *m_clear, *m_quiet, *m_boxButton, *m_back;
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
    QToolButton *m_talk, *m_light, *m_siren;
    QHash<int, deter::Able> m_deter; // by camera, once asked
    Buttons m_buttons;
    bool m_switching = false;
    int m_sounding = -1; // the camera whose siren is on, as far as we know
    QTimer *m_sirenOver;
    QProgressBar *m_level;
    bool m_resting = false;
};
