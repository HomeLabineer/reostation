#pragma once
#include "Layouts.h"
#include "NvrHttp.h"
#include <QWidget>

class LayoutEditor;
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

    void setCameras(const bc::Endpoint &ep, const QList<Camera> &cams, const QByteArray &certificate = {});
    void setActive(bool on); // streams only run while the page is on screen
    void maximise(int channel); // -1 returns to the layout
    int maximised() const { return m_single; }
    int playing() const;
    int shown() const; // online cameras that should have a picture now
    void setBarVisible(bool on);
    bool escape(); // steps back out of editing, zoom, then a single camera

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

signals:
    void maximisedChanged(int channel);
    void boxesChanged(bool on);
    void fullScreenRequested();
    void message(const QString &text);
    void labelsMoved(); // MpvWidget::titlePlaces is different now

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    struct Tile;
    enum class Stream { None, Fluent, Clear };
    Tile *tile(int channel) const;
    QString freeName() const; // for a layout nobody named
    QList<Placement> placements() const;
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
    void showLabels(const QHash<int, QPointF> &places);
    void makeLarge(int channel);
    void save();

    bc::Endpoint m_ep;
    QList<Tile *> m_tiles;
    layouts::State m_state;
    int m_single = -1, m_sound = -1;
    double m_editShape = 0;
    QList<Placement> m_editFrom; // as it was before editing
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
    QToolButton *m_talk;
    QProgressBar *m_level;
    bool m_resting = false;
};
