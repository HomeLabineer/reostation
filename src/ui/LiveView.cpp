#include "LiveView.h"
#include "Async.h"
#include "Devices.h"
#include "LayoutEditor.h"
#include "MpvWidget.h"
#include "RecordingFeed.h"
#include "Report.h"
#include "PtzPad.h"
#include "Talker.h"
#include "Theme.h"
#include "Timeline.h"

#include <QActionGroup>
#include <QApplication>
#include <QKeyEvent>
#include <QProgressBar>
#include <QPushButton>
#include <QStyle>
#include <QButtonGroup>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

using layouts::Preset;

static const QString kCustom = QStringLiteral("custom:");

// "‹ 2 of 3 ›"
class Pager : public QWidget
{
public:
    QToolButton *back = new QToolButton, *next = new QToolButton;
    QToolButton *text = new QToolButton; // can carry a menu
    explicit Pager(bool onPicture, QWidget *parent = nullptr) : QWidget(parent)
    {
        auto *row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(0);
        back->setIcon(theme::icon(QStringLiteral("left"), onPicture ? QColor(Qt::white) : QColor()));
        next->setIcon(theme::icon(QStringLiteral("right"), onPicture ? QColor(Qt::white) : QColor()));
        back->setToolTip(LiveView::tr("The page before (Page Up)"));
        next->setToolTip(LiveView::tr("The next page (Page Down)"));
        text->setPopupMode(QToolButton::InstantPopup);
        for (QToolButton *b : {back, text, next}) {
            b->setMinimumHeight(30);
            if (b != text)
                b->setAccessibleName(b->toolTip());
            row->addWidget(b);
        }
        if (onPicture) {
            setObjectName(QStringLiteral("pagerOver"));
            setAttribute(Qt::WA_StyledBackground);
            setStyleSheet(QStringLiteral("#pagerOver{background:rgba(0,0,0,165);border-radius:10px}"
                                         "QToolButton{color:white;background:transparent;border:1px solid transparent;border-radius:8px;padding:5px 9px}"
                                         "QToolButton:hover{background:rgba(255,255,255,45)}QToolButton:focus{border-color:#f2a83b}"));
        }
    }
    void set(int page, int count) { text->setText(LiveView::tr("Page %1 of %2").arg(page + 1).arg(count)); }
};

struct LiveView::Tile {
    Camera cam;
    MpvWidget *view = nullptr;
    RecordingFeed *feed = nullptr; // full quality comes over the native protocol, with detection boxes
    QWidget *bar = nullptr;
    QToolButton *speaker = nullptr, *large = nullptr;
    QTimer *retry = nullptr;
    int failures = 0;
    bool noRtsp = false; // it is switched off there, so Fluent comes the other way
    Stream stream = Stream::None;
};

static QString stateFile()
{
    return LiveView::statePath.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/reoviewer/layouts.json")
        : LiveView::statePath;
}

LiveView::LiveView(QWidget *parent) : QWidget(parent)
{
    m_state = layouts::State::load(stateFile());
    MpvWidget::titlePlaces = m_state.labels;
    const auto button = [this](const QString &text, const QString &tip) {
        auto *b = new QToolButton;
        b->setText(text);
        b->setToolTip(tip);
        b->setMinimumHeight(30);
        return b;
    };

    m_bar = new QWidget;
    auto *bar = new QHBoxLayout(m_bar);
    bar->setContentsMargins(0, 0, 0, 0);
    m_back = button(tr("All cameras"), tr("Back to all cameras (Esc)"));
    m_back->setIcon(theme::icon(QStringLiteral("grid")));
    m_back->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(m_back, &QToolButton::clicked, this, [this] { maximise(-1); });
    bar->addWidget(m_back);
    m_layouts = new QComboBox;
    m_layouts->setAccessibleName(tr("Layout"));
    m_layouts->setMinimumWidth(190);
    m_layouts->setMaximumWidth(300);
    m_layouts->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    connect(m_layouts, &QComboBox::activated, this, [this] { setLayoutKey(m_layouts->currentData().toString()); });
    bar->addWidget(m_layouts);
    m_edit = button(tr("Customise…"), tr("Set every camera's size and position yourself"));
    connect(m_edit, &QToolButton::clicked, this, &LiveView::edit);
    bar->addWidget(m_edit);
    m_edit->setIcon(theme::icon(QStringLiteral("edit")));
    m_edit->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_delete = button(tr("Delete layout"), tr("Remove this layout of yours"));
    m_delete->setIcon(theme::icon(QStringLiteral("trash")));
    m_delete->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_delete->setObjectName(QStringLiteral("deleteLayout"));
    connect(m_delete, &QToolButton::clicked, this, [this] {
        const QString name = m_state.current.mid(kCustom.size());
        if (QMessageBox::question(this, tr("Delete layout"), tr("Delete the layout “%1”?").arg(name)) != QMessageBox::Yes)
            return;
        m_state.custom.removeIf([&](const Layout &l) { return l.name == name; });
        setLayoutKey(layouts::key(Preset::Fitted));
    });
    m_followButton = button(tr("Follow"), tr("The large picture shows whichever camera sees something: someone at the door first, then people, vehicles, animals and motion (A)"));
    m_followButton->setIcon(theme::icon(QStringLiteral("follow")));
    m_followButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_followButton->setCheckable(true);
    m_followButton->setShortcut(QKeySequence(Qt::Key_A));
    m_followButton->setObjectName(QStringLiteral("follow"));
    connect(m_followButton, &QToolButton::clicked, this, &LiveView::setFollow);
    auto *more = new QMenu(m_followButton);
    auto *motion = more->addAction(tr("Follow plain motion, too"));
    motion->setToolTip(tr("Without it, only what the cameras recognise counts"));
    motion->setCheckable(true);
    motion->setChecked(m_state.followMotion);
    m_follow.setMotion(m_state.followMotion);
    connect(motion, &QAction::toggled, this, [this](bool on) {
        m_state.followMotion = on;
        m_follow.setMotion(on);
        save();
        lookAgain();
    });
    m_followButton->setMenu(more);
    m_followButton->setPopupMode(QToolButton::MenuButtonPopup);
    bar->addWidget(m_followButton);
    m_followText = new QLabel;
    m_followText->setObjectName(QStringLiteral("followText"));
    m_followText->setTextFormat(Qt::PlainText);
    m_followText->setContentsMargins(6, 0, 0, 0);
    m_followText->setMinimumWidth(1); // the first to give way in a narrow window
    bar->addWidget(m_followText);
    m_pager = new Pager(false);
    m_pager->text->setToolTip(tr("Turn the pages by themselves"));
    auto *turns = new QMenu(m_pager);
    auto *turnGroup = new QActionGroup(turns);
    for (int s : {0, 10, 20, 30, 60}) {
        auto *a = turns->addAction(s ? tr("Next page every %1 seconds").arg(s) : tr("Turn pages by hand"), this, [this, s] { setTurn(s); });
        a->setCheckable(true);
        a->setChecked(s == m_state.turn);
        turnGroup->addAction(a);
    }
    m_pager->text->setMenu(turns);
    m_turnTimer = new QTimer(this);
    connect(m_turnTimer, &QTimer::timeout, this, [this] {
        // Not away from what someone looks at, or from what is going on.
        if (m_single < 0 && m_editor->isHidden() && m_focus < 0 && m_active)
            setPage(m_page + 1);
    });
    bar->addWidget(m_pager);
    for (const auto &[key, step] : {std::pair(Qt::Key_PageUp, -1), {Qt::Key_PageDown, 1}}) {
        auto *a = new QAction(this);
        a->setShortcut(key);
        connect(a, &QAction::triggered, this, [this, step] { setPage(m_page + step); });
        addAction(a);
    }
    m_followTimer = new QTimer(this);
    m_followTimer->setInterval(400);
    connect(m_followTimer, &QTimer::timeout, this, &LiveView::lookAgain);
    bar->addStretch();
    m_quiet = button(tr("Sound off"), tr("Stop listening"));
    connect(m_quiet, &QToolButton::clicked, this, [this] { setSound(-1); });
    bar->addWidget(m_quiet);
    m_boxButton = button({}, tr("Show what the camera recognised (B)"));
    m_boxButton->setIcon(theme::icon(QStringLiteral("boxes")));
    m_boxButton->setIconSize({20, 20});
    m_boxButton->setAccessibleName(m_boxButton->toolTip());
    m_boxButton->setCheckable(true);
    m_boxButton->setShortcut(QKeySequence(Qt::Key_B));
    connect(m_boxButton, &QToolButton::clicked, this, [this] {
        setBoxes(!m_boxes);
        emit boxesChanged(m_boxes);
    });
    bar->addWidget(m_boxButton);
    m_quality = new QWidget;
    m_quality->setObjectName(QStringLiteral("segment"));
    m_quality->setAttribute(Qt::WA_StyledBackground);
    auto *choices = new QHBoxLayout(m_quality);
    choices->setContentsMargins(0, 0, 0, 0);
    choices->setSpacing(0);
    bar->addWidget(m_quality);
    m_fluent = button(tr("Fluent"), tr("Lighter video"));
    m_clear = button(tr("Clear"), tr("Full quality"));
    auto *group = new QButtonGroup(this);
    for (auto *b : {m_fluent, m_clear}) {
        b->setCheckable(true);
        group->addButton(b);
        choices->addWidget(b);
    }
    connect(m_fluent, &QToolButton::clicked, this, [this] { setClear(false); });
    connect(m_clear, &QToolButton::clicked, this, [this] { setClear(true); });

    auto *full = button({}, tr("Full screen (F)"));
    full->setObjectName(QStringLiteral("fullScreen"));
    full->setIcon(theme::icon(QStringLiteral("full")));
    full->setIconSize({20, 20});
    full->setAccessibleName(full->toolTip());
    connect(full, &QToolButton::clicked, this, &LiveView::fullScreenRequested);
    bar->addWidget(full);
    m_full = full;

    m_editPanel = new QWidget;
    auto *panel = new QVBoxLayout(m_editPanel);
    panel->setContentsMargins(0, 0, 0, 0);
    auto *row1 = new QHBoxLayout, *row2 = new QHBoxLayout;
    m_name = new QLineEdit;
    m_name->setPlaceholderText(tr("Layout name"));
    m_name->setAccessibleName(tr("Layout name"));
    m_name->setMaximumWidth(240);
    row1->addWidget(m_name);
    m_saveButton = button(tr("Save layout"), tr("Keep it under this name"));
    connect(m_saveButton, &QToolButton::clicked, this, [this] { saveEdit(m_name->text()); });
    connect(m_name, &QLineEdit::returnPressed, m_saveButton, &QToolButton::click);
    m_saveButton->setObjectName(QStringLiteral("saveLayout"));
    m_saveButton->setProperty("primary", true);
    row1->addWidget(m_saveButton);
    auto *cancel = button(tr("Cancel"), tr("Leave the layout as it was (Esc)"));
    connect(cancel, &QToolButton::clicked, this, &LiveView::cancelEdit);
    row1->addWidget(cancel);
    row1->addSpacing(12);
    m_add = button(tr("Add camera"), tr("Put another camera in this layout"));
    m_add->setPopupMode(QToolButton::InstantPopup);
    m_add->setMenu(new QMenu(m_add));
    row1->addWidget(m_add);
    m_remove = button(tr("Remove"), tr("Take the selected camera out of this layout (Delete)"));
    row1->addWidget(m_remove);
    m_resetLabels = button(tr("Reset labels"), tr("Put every camera's name back at the top left"));
    row1->addWidget(m_resetLabels);
    row1->addStretch();
    row1->addWidget(m_delete);
    m_keepShape = new QCheckBox(tr("Keep camera shape"));
    m_keepShape->setToolTip(tr("Avoids black bars around the picture"));
    m_keepShape->setChecked(true);
    row2->addWidget(m_keepShape);
    row2->addSpacing(12);
    for (const QString &t : {tr("Left"), tr("Top"), tr("Width"), tr("Height")}) {
        auto *n = new QDoubleSpinBox;
        n->setRange(0, 100);
        n->setDecimals(1);
        n->setSuffix(QStringLiteral(" %"));
        n->setAccessibleName(t);
        n->setKeyboardTracking(false);
        n->setButtonSymbols(QAbstractSpinBox::NoButtons);
        row2->addWidget(new QLabel(t));
        row2->addWidget(n);
        m_numbers << n;
        connect(n, &QDoubleSpinBox::valueChanged, this, [this] {
            if (!m_filling)
                m_editor->setSelectedRect({m_numbers[0]->value() / 100, m_numbers[1]->value() / 100, m_numbers[2]->value() / 100, m_numbers[3]->value() / 100});
        });
    }
    row2->addStretch();
    m_hint = new QLabel(tr("Drag cameras, their edges or their labels. Alt turns snapping off."));
    row2->addWidget(m_hint);
    auto *row0 = new QHBoxLayout;
    m_editPager = new Pager(false);
    m_editPager->text->setEnabled(false);
    m_editPager->text->setStyleSheet(QStringLiteral("QToolButton:disabled{color:palette(text)}"));
    connect(m_editPager->back, &QToolButton::clicked, this, [this] { editPage(m_editAt - 1); });
    connect(m_editPager->next, &QToolButton::clicked, this, [this] { editPage(m_editAt + 1); });
    row0->addWidget(m_editPager);
    m_addPage = button(tr("Add page"), tr("Spread the cameras over several pages"));
    m_addPage->setObjectName(QStringLiteral("addPage"));
    connect(m_addPage, &QToolButton::clicked, this, &LiveView::addEditPage);
    row0->addWidget(m_addPage);
    m_removePage = button(tr("Remove page"), tr("Take this page out of the layout"));
    connect(m_removePage, &QToolButton::clicked, this, &LiveView::removeEditPage);
    row0->addWidget(m_removePage);
    row0->addStretch();
    panel->addLayout(row1);
    panel->addLayout(row0);
    panel->addLayout(row2);
    m_editPanel->hide();

    m_canvas = new QWidget;
    m_canvas->setMinimumSize(320, 180);
    m_canvas->setAutoFillBackground(true);
    m_canvas->setObjectName(QStringLiteral("stage"));
    m_canvas->setAttribute(Qt::WA_StyledBackground);
    m_canvas->setStyleSheet(QStringLiteral("#stage{background:#0b0c0f}"));
    m_canvas->installEventFilter(this);
    m_editor = new LayoutEditor(m_canvas);
    m_editor->hide();
    connect(m_editor, &LayoutEditor::changed, this, [this] {
        if (m_editor->isHidden())
            return;
        sync();
        updateEditPanel();
    });
    m_pagerOver = new Pager(true, m_canvas);
    m_pagerOver->hide();
    for (Pager *p : {m_pager, m_pagerOver}) {
        connect(p->back, &QToolButton::clicked, this, [this] { setPage(m_page - 1); });
        connect(p->next, &QToolButton::clicked, this, [this] { setPage(m_page + 1); });
    }
    // Talking happens only while the button or the key is held, so nobody is on the air by accident.
    m_talker = new Talker(this);
    m_talkBar = new QWidget(m_canvas);
    m_talkBar->setObjectName(QStringLiteral("talkBar"));
    m_talkBar->setAttribute(Qt::WA_StyledBackground);
    m_talkBar->setStyleSheet(QStringLiteral(
        "#talkBar{background:rgba(0,0,0,185);border-radius:12px}#talkBar[on=\"true\"]{background:#b3261e}"
        "QToolButton{color:white;background:transparent;border:1px solid transparent;border-radius:10px;padding:10px 16px;font-weight:600}"
        "QToolButton:hover{background:rgba(255,255,255,35)}QToolButton:focus{border-color:#f2a83b}QToolButton:disabled{color:#7c838d}"
        "QProgressBar{background:rgba(255,255,255,60);border:none;border-radius:3px}QProgressBar::chunk{background:white;border-radius:3px}"));
    auto *talkRow = new QHBoxLayout(m_talkBar);
    talkRow->setContentsMargins(2, 2, 2, 2);
    m_talk = new QToolButton;
    m_talk->setIcon(theme::icon(QStringLiteral("mic"), Qt::white));
    m_talk->setIconSize({20, 20});
    m_talk->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_talk->setToolTip(tr("Speak through this camera while you hold it (V)"));
    m_talk->setFocusPolicy(Qt::TabFocus);
    m_level = new QProgressBar;
    m_level->setTextVisible(false);
    m_level->setFixedSize(90, 6);
    m_level->setAccessibleName(tr("Microphone level"));
    m_light = new QToolButton;
    m_light->setObjectName(QStringLiteral("light"));
    m_light->setCheckable(true);
    m_siren = new QToolButton;
    m_siren->setObjectName(QStringLiteral("siren"));
    for (QToolButton *b : {m_light, m_siren}) {
        b->setIconSize({20, 20});
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setFocusPolicy(Qt::TabFocus);
        b->hide();
        talkRow->addWidget(b);
    }
    connect(m_light, &QToolButton::clicked, this, &LiveView::switchLight);
    connect(m_siren, &QToolButton::clicked, this, &LiveView::askForSiren);
    m_sirenOver = new QTimer(this);
    m_sirenOver->setSingleShot(true);
    connect(m_sirenOver, &QTimer::timeout, this, [this] {
        m_sounding = -1;
        updateDeter();
    });
    talkRow->addWidget(m_talk);
    talkRow->addWidget(m_level);
    talkRow->addSpacing(12);
    m_pad = new PtzPad(m_canvas);
    connect(m_pad, &PtzPad::changed, this, [this] { // it says so while a camera is being chosen, too
        QMetaObject::invokeMethod(this, &LiveView::updatePad, Qt::QueuedConnection);
    });
    connect(m_pad, &PtzPad::failed, this, &LiveView::message);
    connect(m_talk, &QToolButton::pressed, this, [this] { setTalking(true); });
    connect(m_talk, &QToolButton::released, this, [this] { setTalking(false); });
    connect(m_talker, &Talker::stateChanged, this, &LiveView::updateTalk);
    connect(m_talker, &Talker::level, m_level, &QProgressBar::setValue);
    connect(m_talker, &Talker::failed, this, &LiveView::message);
    connect(qApp, &QApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        if (s != Qt::ApplicationActive) {
            setTalking(false);
            m_pad->halt();
        }
    });
    qApp->installEventFilter(this);
    connect(m_editor, &LayoutEditor::labelsChanged, this, [this] { showLabels(m_editor->labels()); });
    connect(m_resetLabels, &QToolButton::clicked, this, [this] { m_editor->setLabels({}); });
    connect(m_remove, &QToolButton::clicked, m_editor, &LayoutEditor::removeSelected);
    connect(m_keepShape, &QCheckBox::toggled, m_editor, &LayoutEditor::setKeepShape);

    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(10);
    box->addWidget(m_bar);
    box->addWidget(m_editPanel);
    box->addWidget(m_canvas, 1);
    updateBar();
}

LiveView::~LiveView() { clearTiles(); }

void LiveView::clearTiles()
{
    const auto old = std::exchange(m_tiles, {}); // closing a view sends events that look through the list
    for (Tile *t : old) {
        t->view->removeEventFilter(this);
        t->view->disconnect(this);
        t->feed->stop();
        delete t->view;
        delete t;
    }
}

void LiveView::save()
{
    if (!m_state.save(stateFile()))
        emit message(tr("The layout could not be saved to disk"));
}

void LiveView::answer(int channel)
{
    maximise(channel);
    if (m_single == channel)
        setSound(channel);
}

void LiveView::setTalking(bool on)
{
    const Tile *t = tile(m_single);
    if (!on || !t || !t->cam.online || !m_active) {
        m_talker->stop();
        return;
    }
    if (m_talker->state() != Talker::State::Quiet)
        return;
    if (m_sound != m_single)
        setSound(m_single); // to hear the answer
    m_talker->start(devices::of(m_single).ep, m_single);
}

void LiveView::setResting(bool on)
{
    m_resting = on;
    updateTalk();
    showPager();
}

void LiveView::updatePad()
{
    const Tile *t = tile(m_single);
    m_pad->setChannel(t && m_active && t->cam.online ? m_single : -1);
    m_pad->setVisible(m_pad->usable() && (!m_resting || m_pad->moving()));
    m_pad->adjustSize();
    const QPoint at(m_canvas->width() - m_pad->width() - 18, m_canvas->height() - m_pad->height() - 18);
    const bool tight = m_talkBar->isVisibleTo(m_canvas) && at.x() < m_talkBar->geometry().right() + 12;
    m_pad->move(at.x(), tight ? m_talkBar->y() - m_pad->height() - 12 : at.y());
    m_pad->raise();
}

void LiveView::updateTalk()
{
    const Tile *t = tile(m_single);
    const auto state = m_talker->state();
    if (!t || !m_active || !t->cam.online)
        m_talker->close();
    // Its own voice would come back out of the loudspeakers here, and go round again.
    for (Tile *one : m_tiles)
        one->view->setAudioTrack(one->cam.channel == m_sound && state == Talker::State::Quiet);
    m_talkBar->setVisible(t && m_active && t->cam.online && (!m_resting || state != Talker::State::Quiet));
    m_talk->setText(state == Talker::State::Talking ? tr("Talking. Let go to listen") : state == Talker::State::Connecting ? tr("Connecting…") : tr("Hold to talk"));
    m_level->setVisible(state == Talker::State::Talking);
    m_talkBar->setProperty("on", state == Talker::State::Talking);
    m_talkBar->style()->polish(m_talkBar);
    updateDeter();
    m_talkBar->adjustSize();
    m_talkBar->move((m_canvas->width() - m_talkBar->width()) / 2, m_canvas->height() - m_talkBar->height() - 18);
    m_talkBar->raise();
    updatePad();
}

LiveView::Tile *LiveView::tile(int channel) const
{
    for (Tile *t : m_tiles)
        if (t->cam.channel == channel)
            return t;
    return nullptr;
}

MpvWidget *LiveView::view(int channel) const
{
    const Tile *t = tile(channel);
    return t ? t->view : nullptr;
}

void LiveView::setCameras(const QList<Camera> &cams)
{
    cancelEdit();
    m_talker->close();
    m_pad->reset();
    m_deter.clear();
    m_sounding = -1;
    clearTiles();
    m_single = m_sound = m_focus = -1;
    m_follow.reset();
    for (const Camera &c : cams) {
        if (!m_state.order.contains(c.channel))
            m_state.order << c.channel;
        auto *t = new Tile;
        t->cam = c;
        t->view = new MpvWidget(MpvWidget::Mode::Live, m_canvas);
        t->view->setMinimumSize(0, 0);
        t->view->setTitle(c.name, c.channel);
        t->view->installEventFilter(this);
        t->feed = new RecordingFeed(t->view);
        t->retry = new QTimer(t->view);
        t->retry->setSingleShot(true);

        t->bar = new QWidget(t->view);
        t->bar->setObjectName(QStringLiteral("tileBar"));
        t->bar->setStyleSheet(QStringLiteral(
            "#tileBar{background:rgba(0,0,0,165);border-radius:8px}"
            "QToolButton{color:white;background:transparent;border:1px solid transparent;border-radius:6px;padding:4px 7px}"
            "QToolButton:hover{background:rgba(255,255,255,45)}QToolButton:focus{border-color:#f2a83b}"
            "QToolButton:disabled{color:#8a8f96}"));
        auto *row = new QHBoxLayout(t->bar);
        row->setContentsMargins(2, 2, 2, 2);
        row->setSpacing(0);
        t->large = new QToolButton;
        t->large->setText(tr("Make large"));
        t->speaker = new QToolButton;
        for (auto *b : {t->large, t->speaker}) {
            b->setCursor(Qt::ArrowCursor);
            row->addWidget(b);
        }
        t->bar->hide();
        const int ch = c.channel;
        connect(t->large, &QToolButton::clicked, this, [this, ch] { makeLarge(ch); });
        connect(t->speaker, &QToolButton::clicked, this, [this, ch] { setSound(m_sound == ch ? -1 : ch); });
        connect(t->retry, &QTimer::timeout, this, [this, t] {
            if (t->stream != Stream::None)
                play(*t);
        });
        connect(t->view, &MpvWidget::started, this, [this, t] {
            t->failures = 0;
            updateTileBar(*t);
        });
        connect(t->view, &MpvWidget::positionChanged, this, [this, t](double s) {
            t->view->setBoxes(m_boxes && t->stream == Stream::Clear ? t->feed->boxesAt(s) : QList<Box>());
        });
        connect(t->view, &MpvWidget::ended, this, [this, t](const QString &why) {
            if (t->stream == Stream::None)
                return;
            logbook::add(QStringLiteral("live"), QStringLiteral("channel %1, %2%3: %4").arg(t->cam.channel + 1).arg(t->stream == Stream::Clear ? QStringLiteral("Clear") : QStringLiteral("Fluent"), t->noRtsp ? QStringLiteral(" without RTSP") : QString(), why.isEmpty() ? QStringLiteral("ended") : why));
            if (t->stream == Stream::Fluent && t->failures % 2 == 0) { // the other way at once, then take turns
                t->noRtsp = !t->noRtsp;
                ++t->failures;
                play(*t);
                return;
            }
            t->view->setMessage(tr("No picture. Trying again…"));
            t->retry->start(qMin(30, 2 << qMin(t->failures++, 4)) * 1000);
        });
        connect(t->view, &MpvWidget::videoSizeChanged, this, [this, t] {
            const QSize s = t->view->videoSize();
            const double shape = double(s.width()) / s.height();
            if (qAbs(m_state.shapes.value(t->cam.channel) - shape) < 0.01)
                return;
            m_state.shapes[t->cam.channel] = shape;
            m_editor->setShapes(m_state.shapes);
            save();
            arrange();
        });
        connect(t->view, &MpvWidget::doubleClicked, this, [this, ch] { maximise(m_single < 0 ? ch : -1); });
        m_tiles << t;
    }
    updateLabels();
    m_editor->setShapes(m_state.shapes);
    fillLayouts();
    sync();
}

void LiveView::play(Tile &t)
{
    t.retry->stop();
    t.feed->stop();
    t.view->setBoxes({});
    const bc::Endpoint ep = devices::of(t.cam.channel).ep;
    if (bc::rejected(ep)) { // asking again and again would only lock us out
        t.view->setMessage(tr("The password isn't accepted any more"));
        emit refused(t.cam.channel);
        return;
    }
    if (t.stream == Stream::Clear) {
        t.view->setMessage(t.view->hasPicture() ? QString() : tr("Connecting…"));
        t.view->setAudioTrack(t.cam.channel == m_sound);
        t.view->playQueue(t.feed->startLive(ep, t.cam, true));
        return;
    }
    if (t.noRtsp) {
        t.view->setMessage(tr("Connecting…"));
        t.view->setAudioTrack(t.cam.channel == m_sound);
        t.view->playQueue(t.feed->startLive(ep, t.cam, false));
        return;
    }
    QUrl url;
    url.setScheme(QStringLiteral("rtsp"));
    url.setHost(ep.host);
    url.setPort(ep.rtspPort);
    url.setUserName(ep.user, QUrl::DecodedMode);
    url.setPassword(ep.password, QUrl::DecodedMode);
    url.setPath(QStringLiteral("/Preview_%1_%2").arg(devices::wire(t.cam.channel) + 1, 2, 10, QLatin1Char('0')).arg(devices::secondLens(t.cam.channel) ? u"autotrack" : t.stream == Stream::Clear ? u"main" : u"sub"));
    t.view->setMessage(tr("Connecting…"));
    t.view->setAudioTrack(t.cam.channel == m_sound);
    t.view->playUrl(url.toString(QUrl::FullyEncoded));
}

void LiveView::setActive(bool on)
{
    if (on == m_active)
        return;
    m_active = on;
    if (!on)
        cancelEdit();
    lookAgain();
    sync();
}

QList<Placement> LiveView::placements() const
{
    const auto all = pages();
    QList<Placement> out = all.value(qBound(0, m_page, qMax(0, int(all.size()) - 1)));
    if (m_state.follow && m_focus >= 0 && m_single < 0 && m_editor->isHidden() && tile(m_focus) && m_state.current.startsWith(kCustom))
        out = layouts::enlarge(out, m_focus);
    return out;
}

int LiveView::pageCount() const { return int(pages().size()); }

QList<QList<Placement>> LiveView::pages() const
{
    if (m_single >= 0)
        return {{{m_single, QRectF(0, 0, 1, 1)}}};
    if (!m_editor->isHidden())
        return {m_editor->tiles()};
    const bool focus = m_state.follow && m_focus >= 0 && tile(m_focus);
    if (m_state.current.startsWith(kCustom))
        if (const Layout *l = m_state.find(m_state.current.mid(kCustom.size())))
            return l->pages();
    QList<int> channels;
    for (int c : m_state.order)
        if (tile(c))
            channels << c;
    if (const int n = layouts::perPage(m_state.current)) {
        QList<QList<Placement>> out;
        for (const auto &some : layouts::chunks(channels, n))
            out << layouts::arrange(Preset::Fitted, some, m_state.shapes, m_canvas->size());
        return out.isEmpty() ? QList<QList<Placement>>{{}} : out;
    }
    if (focus) // only the two of them change places
        channels.swapItemsAt(0, channels.indexOf(m_focus));
    for (Preset p : {Preset::Grid, Preset::OneLarge, Preset::TwoLarge})
        if (m_state.current == layouts::key(p))
            return {layouts::arrange(p, channels, m_state.shapes, m_canvas->size())};
    return {layouts::arrange(Preset::Fitted, channels, m_state.shapes, m_canvas->size())};
}

QRect LiveView::page() const
{
    double shape = 0;
    if (m_single >= 0)
        shape = 0;
    else if (!m_editor->isHidden())
        shape = m_editShape;
    else if (m_state.current.startsWith(kCustom))
        if (const Layout *l = m_state.find(m_state.current.mid(kCustom.size())))
            shape = l->shape;
    if (shape <= 0)
        return m_canvas->rect();
    const QSizeF s = QSizeF(shape, 1).scaled(m_canvas->size(), Qt::KeepAspectRatio);
    return QRectF((m_canvas->width() - s.width()) / 2, (m_canvas->height() - s.height()) / 2, s.width(), s.height()).toRect();
}

void LiveView::sync()
{
    m_page = qBound(0, m_page, qMax(0, pageCount() - 1));
    QList<Placement> places = placements();
    if (keepsAll())
        for (const auto &page : pages())
            places += page;
    for (Tile *t : m_tiles) {
        bool wanted = false;
        for (const Placement &p : places)
            wanted |= p.channel == t->cam.channel;
        const Stream s = !m_active || !wanted || !t->cam.online ? Stream::None : m_single >= 0 && m_state.singleClear ? Stream::Clear : Stream::Fluent;
        if (wanted && !t->cam.online)
            t->view->setMessage(tr("Offline"));
        if (s != t->stream) {
            t->stream = s;
            t->failures = 0;
            if (s == Stream::None) {
                t->retry->stop();
                t->feed->stop();
                t->view->setBoxes({});
                t->view->stop();
            } else {
                play(*t);
            }
        }
        t->view->setZoomable(m_single >= 0);
        updateTileBar(*t);
    }
    arrange();
    updateBar();
    updateTalk();
}

void LiveView::arrange()
{
    const auto places = placements();
    const QRect area = page();
    const double w = area.width(), h = area.height();
    for (Tile *t : m_tiles) {
        bool found = false;
        for (const Placement &p : places)
            found |= p.channel == t->cam.channel;
        // Those of other pages play on out of sight. A hidden picture would pile up its video, so it
        // shrinks to a dot under the others instead.
        const bool dot = !found && t->stream != Stream::None;
        if (dot) {
            t->view->setGeometry(0, 0, 2, 2);
            t->view->lower();
        }
        t->view->setVisible(found || dot);
    }
    for (const Placement &p : places) { // later ones lie on top
        Tile *t = tile(p.channel);
        if (!t)
            continue;
        const int left = qRound(p.rect.left() * w), top = qRound(p.rect.top() * h);
        const int gap = m_single >= 0 ? 0 : 1;
        t->view->setGeometry(QRect(left, top, qRound(p.rect.right() * w) - left, qRound(p.rect.bottom() * h) - top).adjusted(gap, gap, -gap, -gap).translated(area.topLeft()));
        t->view->raise();
    }
    m_editor->setGeometry(area);
    m_editor->raise();
    updateTalk();
}

bool LiveView::eventFilter(QObject *o, QEvent *e)
{
    if ((e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease) && m_single >= 0 && m_active) {
        const auto *k = static_cast<QKeyEvent *>(e);
        const bool typing = qobject_cast<QLineEdit *>(QApplication::focusWidget()) || QApplication::activeModalWidget();
        if (k->key() == Qt::Key_V && !(k->modifiers() & ~Qt::ShiftModifier) && !typing) {
            if (!k->isAutoRepeat())
                setTalking(e->type() == QEvent::KeyPress);
            return true;
        }
        // A release always counts, or the camera would go on turning.
        const bool down = e->type() == QEvent::KeyPress, free = !typing && !QApplication::activePopupWidget() && !(k->modifiers() & ~Qt::KeypadModifier);
        if (k->isAutoRepeat() ? free && m_pad->usable() && k->key() >= Qt::Key_Left && k->key() <= Qt::Key_PageDown : (free || !down) && m_pad->key(k->key(), down))
            return true;
    }
    if (o == m_canvas && e->type() == QEvent::Resize) {
        arrange();
    } else if (e->type() == QEvent::Enter || e->type() == QEvent::Leave || e->type() == QEvent::Resize) {
        for (Tile *t : m_tiles)
            if (t->view == o) {
                t->bar->setProperty("hover", e->type() == QEvent::Enter || (e->type() == QEvent::Resize && t->bar->property("hover").toBool()));
                updateTileBar(*t);
            }
    }
    return QWidget::eventFilter(o, e);
}

void LiveView::updateTileBar(Tile &t)
{
    const int ch = t.cam.channel;
    const bool on = m_sound == ch;
    const bool hasSound = !t.view->hasPicture() || t.view->hasSoundTrack();
    t.speaker->setIcon(theme::icon(on ? QStringLiteral("sound") : QStringLiteral("muted"), Qt::white));
    t.speaker->setIconSize({18, 18});
    t.speaker->setAccessibleName(on ? tr("Stop listening") : tr("Listen to this camera"));
    t.speaker->setEnabled(hasSound);
    t.speaker->setToolTip(!hasSound ? tr("This camera sends no sound") : on ? tr("Stop listening") : tr("Listen to this camera"));
    const bool big = m_single < 0 && (m_state.current == layouts::key(Preset::OneLarge) || m_state.current == layouts::key(Preset::TwoLarge));
    t.large->setVisible(big && largest() != ch);
    t.bar->setVisible((t.bar->property("hover").toBool() || on) && t.stream != Stream::None && m_editor->isHidden());
    t.bar->adjustSize();
    t.bar->move(qMax(0, t.view->width() - t.bar->width() - 6), 6);
}

void LiveView::updateBar()
{
    const bool single = m_single >= 0;
    m_quality->setVisible(single);
    m_boxButton->setEnabled(single);
    m_boxButton->setChecked(m_boxes && single);
    m_boxButton->setToolTip(single ? tr("Show what the camera recognised (B)") : tr("Open one camera to see what it recognised"));
    m_back->setVisible(single);
    m_layouts->setVisible(!single);
    m_edit->setVisible(!single);
    m_followButton->setVisible(!single);
    m_followButton->setChecked(m_state.follow);
    showPager();
    m_followButton->setEnabled(m_editor->isHidden() && m_tiles.size() > 1);
    tellFocus();
    (m_state.singleClear ? m_clear : m_fluent)->setChecked(true);
    const bool editing = !m_editor->isHidden();
    m_layouts->setEnabled(m_single < 0 && !editing);
    m_edit->setEnabled(m_single < 0 && !editing && !m_tiles.isEmpty());
    m_delete->setVisible(m_state.current.startsWith(kCustom)); // among the editing tools: only one that is saved can go
    const Tile *s = tile(m_sound);
    m_quiet->setVisible(s);
    if (s)
        m_quiet->setText(tr("Listening to %1  ×").arg(s->cam.name));
}

void LiveView::addTool(QAction *a)
{
    auto *b = new QToolButton;
    b->setDefaultAction(a);
    if (a->menu())
        b->setPopupMode(QToolButton::InstantPopup);
    b->setMinimumHeight(30);
    b->setIconSize({20, 20});
    auto *bar = static_cast<QHBoxLayout *>(m_bar->layout());
    bar->insertWidget(bar->indexOf(m_full), b);
}

void LiveView::setBarVisible(bool on)
{
    m_bar->setVisible(on);
    showPager();
}

bool LiveView::escape()
{
    if (!m_editor->isHidden()) {
        cancelEdit();
        return true;
    }
    bool zoomed = false;
    for (Tile *t : m_tiles)
        if (t->view->zoom() > 1) {
            t->view->resetZoom();
            zoomed = true;
        }
    if (zoomed)
        return true;
    if (m_single >= 0) {
        maximise(-1);
        return true;
    }
    return false;
}

void LiveView::maximise(int channel)
{
    if (channel == m_single || (channel >= 0 && !tile(channel)))
        return;
    cancelEdit();
    m_talker->close();
    m_single = channel;
    sync();
    emit maximisedChanged(channel);
}

QString LiveView::describe() const
{
    int shown = 0, noRtsp = 0;
    QString decoder;
    for (const Tile *t : m_tiles) {
        shown += t->view->hasPicture();
        noRtsp += t->noRtsp;
        if (t->view->hasPicture() && decoder.isEmpty())
            decoder = t->view->hwdec();
    }
    const QString layout = m_state.current.startsWith(kCustom) ? QStringLiteral("their own") : m_state.current;
    return QStringLiteral("Live: layout %1, %2 page(s), follow %3, %4 of %5 playing, decoder %6%7")
        .arg(layout).arg(pageCount()).arg(m_state.follow ? QStringLiteral("on") : QStringLiteral("off")).arg(shown).arg(m_tiles.size())
        .arg(decoder.isEmpty() ? QStringLiteral("unknown") : decoder, noRtsp ? QStringLiteral(", %1 without RTSP").arg(noRtsp) : QString());
}

bool LiveView::showsNow(int channel) const
{
    const auto places = placements();
    return m_active && std::any_of(places.begin(), places.end(), [channel](const Placement &p) { return p.channel == channel; });
}

QList<Camera> LiveView::onScreen() const
{
    QList<Camera> out;
    for (const Tile *t : m_tiles)
        if (t->cam.online && showsNow(t->cam.channel))
            out << t->cam;
    return out;
}

void LiveView::setOnline(int channel, bool on)
{
    for (Tile *t : m_tiles)
        if (t->cam.channel == channel || devices::firstLens(t->cam.channel) == channel) {
            t->cam.online = on;
            if (on)
                t->view->setMessage({});
        }
    sync();
}

// Light and siren, by hand

void LiveView::updateDeter()
{
    const Tile *t = tile(m_single);
    const int ch = t && t->cam.online && m_active ? devices::firstLens(m_single) : -1;
    if (ch >= 0 && !m_deter.contains(ch)) {
        m_deter[ch] = {}; // asked
        runAsync(this, [d = devices::of(ch), ch] {
            NvrHttp http(d.ep, d.cert);
            return deter::read(http, ch);
        }, [this, ch](const deter::Able &a) {
            m_deter[ch] = a;
            updateTalk();
        }, [this, ch](const QString &) { m_deter.remove(ch); });
    }
    const deter::Able a = m_deter.value(ch);
    static const QColor grey(0x7c, 0x83, 0x8d);
    const QString off = tr("Turned off in ReoViewer's settings");
    m_light->setVisible(a.light);
    m_light->setEnabled(m_buttons.light && !m_switching);
    m_light->setChecked(a.lit);
    m_light->setIcon(theme::icon(QStringLiteral("bulb"), !m_buttons.light ? grey : a.lit ? QColor(0xf2, 0xa8, 0x3b) : QColor(Qt::white)));
    m_light->setText(a.lit ? tr("Light on") : tr("Light"));
    m_light->setToolTip(!m_buttons.light ? off : a.lit ? tr("Turn the camera's light off") : tr("Turn the camera's light on"));
    const bool sounding = ch >= 0 && m_sounding == ch; // stopping it always works
    m_siren->setVisible(a.siren);
    m_siren->setEnabled(m_buttons.siren || sounding);
    m_siren->setIcon(theme::icon(QStringLiteral("siren"), m_siren->isEnabled() ? QColor(Qt::white) : grey));
    m_siren->setText(sounding ? tr("Stop siren") : tr("Siren"));
    m_siren->setToolTip(!m_siren->isEnabled() ? off : sounding ? tr("Stop it now") : m_buttons.sirenPin ? tr("Sound the camera's siren. It wants the PIN first") : tr("Sound the camera's siren. You are asked first"));
}

void LiveView::setButtons(const Buttons &b)
{
    m_buttons = b;
    updateTalk();
}

void LiveView::switchLight()
{
    const int ch = devices::firstLens(m_single);
    if (ch < 0 || !m_buttons.light)
        return;
    const auto run = [this, ch] {
        const bool on = !m_deter.value(ch).lit;
        m_switching = true;
        updateTalk();
        runAsync(this, [d = devices::of(ch), ch, on] {
            NvrHttp http(d.ep, d.cert);
            deter::setLight(http, ch, on);
            return true;
        }, [this, ch, on](bool) {
            m_switching = false;
            m_deter[ch].lit = on;
            updateTalk();
        }, [this](const QString &e) {
            m_switching = false;
            updateTalk();
            emit message(tr("The light didn't change: %1").arg(e));
        });
    };
    updateDeter(); // the click has checked it already
    m_buttons.lightPin && withPin ? withPin(tr("PIN for the light"), run) : run();
}

void LiveView::askForSiren()
{
    const Tile *t = tile(m_single);
    if (!t)
        return;
    const int ch = devices::firstLens(m_single);
    const auto send = [this, ch](bool on) {
        runAsync(this, [d = devices::of(ch), ch, on] {
            NvrHttp http(d.ep, d.cert);
            on ? deter::sound(http, ch) : deter::hush(http, ch);
            return true;
        }, [this, ch, on](bool) {
            m_sounding = on ? ch : -1;
            on ? m_sirenOver->start(20000) : m_sirenOver->stop();
            updateTalk();
        }, [this](const QString &e) { emit message(tr("The siren didn't answer: %1").arg(e)); });
    };
    if (m_sounding == ch) {
        send(false);
        return;
    }
    if (!m_buttons.siren)
        return;
    if (m_buttons.sirenPin && withPin) { // nobody types that by accident
        withPin(tr("PIN for the siren of %1").arg(t->cam.name), [send] { send(true); });
        return;
    }
    auto *box = new QMessageBox(QMessageBox::Warning, tr("Sound the siren?"), tr("Are you sure you want to sound the siren of %1?").arg(t->cam.name), QMessageBox::Cancel, this);
    box->setInformativeText(tr("It is loud, and everyone near the camera hears it. It stops by itself after a few times."));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setObjectName(QStringLiteral("sirenBox"));
    box->setTextFormat(Qt::PlainText);
    const QString yes = box->addButton(tr("Sound it"), QMessageBox::AcceptRole)->text();
    box->setDefaultButton(QMessageBox::Cancel);
    connect(box, &QMessageBox::buttonClicked, this, [send, yes](QAbstractButton *b) {
        if (b->text() == yes)
            send(true);
    });
    box->open();
}

int LiveView::playing() const
{
    int n = 0;
    const auto places = placements();
    for (const Tile *t : m_tiles)
        n += t->view->hasPicture() && std::any_of(places.begin(), places.end(), [&](const Placement &p) { return p.channel == t->cam.channel; });
    return n;
}

int LiveView::shown() const
{
    int n = 0;
    for (const Tile *t : m_tiles)
        n += t->stream != Stream::None;
    return n;
}

void LiveView::setClear(bool on)
{
    m_state.singleClear = on;
    save();
    if (!on && m_boxes) { // boxes only come with full quality
        m_boxes = false;
        emit boxesChanged(false);
    }
    sync();
}

void LiveView::setBoxes(bool on)
{
    if (on == m_boxes)
        return;
    m_boxes = on;
    if (on && !m_state.singleClear) {
        m_state.singleClear = true;
        save();
    }
    if (!on)
        for (Tile *t : m_tiles)
            t->view->setBoxes({});
    sync();
}

void LiveView::setSound(int channel)
{
    m_sound = tile(channel) ? channel : -1;
    for (Tile *t : m_tiles) {
        t->view->setAudioTrack(t->cam.channel == m_sound);
        updateTileBar(*t);
    }
    updateBar();
}

void LiveView::makeLarge(int channel)
{
    m_state.order.removeAll(channel);
    m_state.order.prepend(channel);
    if (m_state.follow) { // someone's own choice stays for a while
        m_follow.pin(channel, clock());
        m_focus = channel;
    }
    save();
    sync();
}

// Pages

bool LiveView::keepsAll() const
{
    if (m_single >= 0 || !m_editor->isHidden())
        return false;
    QSet<int> all;
    for (const auto &page : pages())
        for (const Placement &p : page)
            all << p.channel;
    return all.size() <= 9; // no more than one page could well have; beyond that, pages are there to save work
}

void LiveView::setPage(int page)
{
    const int n = pageCount();
    if (n < 2 || !m_editor->isHidden() || m_single >= 0)
        return;
    m_page = (page % n + n) % n;
    sync();
}

void LiveView::setTurn(int seconds)
{
    m_state.turn = seconds;
    save();
    showPager();
}

void LiveView::showPager()
{
    const int n = m_single < 0 && m_editor->isHidden() ? pageCount() : 1;
    m_pager->setVisible(n > 1);
    // With the bar gone, as in full screen, it lies on the picture while the mouse moves.
    m_pagerOver->setVisible(n > 1 && m_bar->isHidden() && !m_resting);
    for (Pager *p : {m_pager, m_pagerOver})
        p->set(m_page, n);
    m_pagerOver->adjustSize();
    m_pagerOver->move((m_canvas->width() - m_pagerOver->width()) / 2, m_canvas->height() - m_pagerOver->height() - 18);
    m_pagerOver->raise();
    const int wait = n > 1 && m_active ? m_state.turn * 1000 : 0;
    if (!wait)
        m_turnTimer->stop();
    else // a page turned by hand gets its full time, too
        m_turnTimer->start(wait);
}

void LiveView::editPage(int page)
{
    if (page < 0 || page >= m_editPages.size())
        return;
    if (m_editAt >= 0 && m_editAt < m_editPages.size())
        m_editPages[m_editAt] = m_editor->tiles();
    m_editAt = page;
    m_editor->setTiles(m_editPages[page]);
    sync();
    updateEditPanel();
}

void LiveView::addEditPage()
{
    m_editPages[m_editAt] = m_editor->tiles();
    // It begins with the cameras that have no place yet, or else with a single one.
    QList<int> left;
    for (int c : m_state.order)
        if (tile(c) && std::none_of(m_editPages.begin(), m_editPages.end(), [&](const auto &page) {
                return std::any_of(page.begin(), page.end(), [&](const Placement &p) { return p.channel == c; });
            }))
            left << c;
    if (left.isEmpty())
        left << m_tiles.first()->cam.channel;
    m_editPages.insert(m_editAt + 1, layouts::arrange(Preset::Fitted, left, m_state.shapes, page().size()));
    editPage(m_editAt + 1);
}

void LiveView::removeEditPage()
{
    if (m_editPages.size() < 2)
        return;
    m_editPages.remove(m_editAt);
    const int to = qMin(m_editAt, int(m_editPages.size()) - 1);
    m_editAt = -1; // what is in the editor goes
    editPage(to);
}

// Following

qint64 LiveView::clock() const
{
    static const QElapsedTimer t = [] { QElapsedTimer e; e.start(); return e; }();
    return t.elapsed();
}

int LiveView::largest() const
{
    int ch = -1;
    double most = 0;
    for (const Placement &p : placements())
        if (const double s = p.rect.width() * p.rect.height(); s > most * 1.001) {
            most = s;
            ch = p.channel;
        }
    return ch;
}

void LiveView::setFollow(bool on)
{
    if (on != m_state.follow) {
        m_state.follow = on;
        if (on && (layouts::perPage(m_state.current) || m_state.current == layouts::key(Preset::Fitted) || m_state.current == layouts::key(Preset::Grid))) {
            m_state.current = layouts::key(Preset::OneLarge);
            fillLayouts();
        }
        save();
        emit followChanged(on);
    }
    lookAgain();
    sync();
}

void LiveView::see(const alerts::Seen &what)
{
    if (const Tile *t = tile(what.channel); !t || !t->cam.online)
        return;
    m_follow.see(what, clock());
    if (m_followTimer->isActive())
        lookAgain();
}

void LiveView::lookAgain()
{
    const bool on = m_state.follow && m_active;
    if (!on) {
        m_followTimer->stop();
        m_focus = -1;
        tellFocus();
        return;
    }
    if (!m_followTimer->isActive())
        m_followTimer->start();
    const int was = m_focus;
    m_focus = m_follow.at(clock());
    // While someone looks at one camera or changes the layout, it only keeps count.
    if (m_focus != was && m_single < 0 && m_editor->isHidden())
        sync();
    tellFocus();
}

// Says which camera it is and why.
void LiveView::tellFocus()
{
    const Tile *t = tile(m_focus);
    const int kinds = t ? m_follow.kinds(m_focus, clock()) : 0;
    m_followText->setVisible(m_state.follow && m_single < 0 && m_editor->isHidden());
    m_followText->setText(!t ? tr("Nothing going on") : kinds ? QStringLiteral("%1: %2").arg(t->cam.name, Timeline::names(kinds)) : t->cam.name);
}

void LiveView::fillLayouts()
{
    m_layouts->clear();
    m_layouts->addItem(tr("Fit to camera shapes"), layouts::key(Preset::Fitted));
    m_layouts->addItem(tr("Even grid"), layouts::key(Preset::Grid));
    m_layouts->addItem(tr("One large"), layouts::key(Preset::OneLarge));
    m_layouts->addItem(tr("Two large"), layouts::key(Preset::TwoLarge));
    if (m_tiles.size() > 1) {
        m_layouts->insertSeparator(m_layouts->count());
        for (int n : {1, 2, 4, 6, 9})
            if (n < m_tiles.size())
                m_layouts->addItem(n == 1 ? tr("Pages: one by one") : tr("Pages: %1 at a time").arg(n), layouts::pagesKey(n));
    }
    if (!m_state.custom.isEmpty())
        m_layouts->insertSeparator(m_layouts->count());
    for (const Layout &l : m_state.custom)
        m_layouts->addItem(tr("Custom: %1").arg(l.name), kCustom + l.name);
    int at = m_layouts->findData(m_state.current);
    if (at < 0) {
        m_state.current = layouts::key(Preset::Fitted);
        at = 0;
    }
    m_layouts->setCurrentIndex(at);
}

void LiveView::setLayoutKey(const QString &k)
{
    cancelEdit();
    if (m_single >= 0)
        maximise(-1);
    m_state.current = k;
    m_page = 0;
    if (m_state.follow && (layouts::perPage(k) || k == layouts::key(Preset::Fitted) || k == layouts::key(Preset::Grid))) { // they have no large picture
        m_state.follow = false;
        lookAgain();
        emit followChanged(false);
    }
    fillLayouts();
    save();
    sync();
}

void LiveView::edit()
{
    if (m_single >= 0 || m_tiles.isEmpty())
        return;
    m_editFrom = m_editPages = pages();
    m_editAt = qBound(0, m_page, int(m_editPages.size()) - 1);
    const auto from = m_editPages[m_editAt]; // as saved, whomever the large place follows right now
    const QRect before = page(); // the editing tools take room, but must not change the proportions
    m_editShape = double(before.width()) / qMax(1, before.height());
    m_name->setText(m_state.current.startsWith(kCustom) ? m_state.current.mid(kCustom.size()) : freeName());
    m_editName = m_name->text();
    m_editPanel->show();
    m_editor->show();
    layout()->activate();
    m_editor->setGeometry(page());
    m_editor->setTiles(from);
    m_editor->setLabels(m_state.labels);
    m_editor->setFocus();
    sync();
}

void LiveView::updateEditPanel()
{
    m_filling = true;
    const QRectF r = m_editor->selectedRect();
    const bool any = m_editor->selected() >= 0;
    const double v[] = {r.x(), r.y(), r.width(), r.height()};
    for (int i = 0; i < 4; ++i) {
        m_numbers[i]->setEnabled(any);
        m_numbers[i]->setValue(v[i] * 100);
    }
    m_filling = false;
    m_editPager->setVisible(m_editPages.size() > 1);
    m_editPager->set(m_editAt, int(m_editPages.size()));
    m_editPager->back->setEnabled(m_editAt > 0);
    m_editPager->next->setEnabled(m_editAt + 1 < m_editPages.size());
    m_removePage->setVisible(m_editPages.size() > 1);
    m_remove->setEnabled(any && m_editor->tiles().size() > 1);
    m_add->menu()->clear();
    for (const Tile *t : std::as_const(m_tiles)) {
        bool in = false;
        for (const Placement &p : m_editor->tiles())
            in |= p.channel == t->cam.channel;
        const int ch = t->cam.channel;
        if (!in)
            m_add->menu()->addAction(t->cam.name, this, [this, ch] { m_editor->add(ch); });
    }
    m_add->setEnabled(!m_add->menu()->isEmpty());
}

QString LiveView::freeName() const
{
    QString name = tr("My layout");
    for (int i = 2; m_state.find(name); ++i)
        name = tr("My layout %1").arg(i);
    return name;
}

void LiveView::updateLabels()
{
    QHash<int, QString> texts; // as wide as they are on the pictures, or they would jump when put down
    for (const Tile *t : std::as_const(m_tiles))
        texts[t->cam.channel] = MpvWidget::labelText(MpvWidget::titles || !MpvWidget::clock ? t->cam.name : QString(), MpvWidget::clock ? QDateTime::currentDateTime() : QDateTime(), m_editor->fontMetrics(), 100000);
    m_editor->setNames(texts);
}

void LiveView::showLabels(const QHash<int, QPointF> &places)
{
    if (MpvWidget::titlePlaces == places)
        return;
    MpvWidget::titlePlaces = places;
    emit labelsMoved();
}

bool LiveView::saveEdit(const QString &wanted)
{
    const QString name = wanted.trimmed().isEmpty() ? freeName() : wanted.trimmed();
    if (m_editor->isHidden())
        return false;
    m_editPages[m_editAt] = m_editor->tiles();
    // Labels belong to the cameras, so moving only those needs no layout of its own.
    const auto sorted = [](QList<QList<Placement>> all) {
        for (auto &l : all)
            std::sort(l.begin(), l.end(), [](const Placement &a, const Placement &b) { return a.channel < b.channel; });
        return all;
    };
    if (m_editor->labels() != m_state.labels && name == m_editName && sorted(m_editPages) == sorted(m_editFrom)) {
        m_state.labels = m_editor->labels();
        save();
        cancelEdit();
        return true;
    }
    if (m_state.find(name) && m_state.current != kCustom + name
        && QMessageBox::question(this, tr("Replace layout"), tr("There already is a layout called “%1”. Replace it?").arg(name)) != QMessageBox::Yes)
        return false;
    m_state.labels = m_editor->labels();
    m_state.put({name, m_editPages.first(), m_editShape, m_editPages.mid(1)});
    const int page = m_editAt;
    setLayoutKey(kCustom + name);
    setPage(page);
    return true;
}

void LiveView::cancelEdit()
{
    if (m_editor->isHidden())
        return;
    m_editor->hide();
    m_editPanel->hide();
    showLabels(m_state.labels); // as saved
    sync();
}
