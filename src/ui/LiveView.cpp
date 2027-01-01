// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "LiveView.h"
#include "Async.h"
#include "Devices.h"
#include "LayoutEditor.h"
#include "LiveLine.h"
#include "MpvWidget.h"
#include "RecordingFeed.h"
#include "Report.h"
#include "PtzPad.h"
#include "Talker.h"
#include "Theme.h"
#include "Timeline.h"
#include "Filmstrip.h"
#include "Volumes.h"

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
#include <QMap>
#include <QMenu>
#include <QMessageBox>
#include <QSlider>
#include <QStandardPaths>
#include <QMutex>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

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
        back->setIcon(onPicture ? theme::icon(QStringLiteral("left"), Qt::white) : theme::icon(QStringLiteral("left"), back));
        next->setIcon(onPicture ? theme::icon(QStringLiteral("right"), Qt::white) : theme::icon(QStringLiteral("right"), next));
        back->setToolTip(LiveView::tr("Previous page (Page Up)"));
        next->setToolTip(LiveView::tr("Next page (Page Down)"));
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
    RecordingFeed *feed = nullptr; // Clear comes over a connection of its own, with detection boxes
    std::unique_ptr<liveline::Playing> fluent;
    std::unique_ptr<liveline::Playing> next; // on its way to take over from RTSP, once it has a picture
    bool waits = false; // for its device to be back
    QWidget *bar = nullptr;
    QToolButton *speaker = nullptr, *large = nullptr, *own = nullptr;
    QSlider *volume = nullptr;
    QTimer *retry = nullptr;
    QTimer *doze = nullptr; // running: a battery camera that may stay awake
    bool dozed = false; // and it was
    int failures = 0;
    bool native = false; // Fluent comes over Reolink's own protocol, not RTSP
    QElapsedTimer since; // the picture has been there
    QElapsedTimer moved; // and changed the last time
    // Only RTSP is known to have the second lens live.
    bool nativeFirst(bool anyway = false) const { return LiveView::nativeFirst && !devices::secondLens(cam.channel) && liveline::ready(devices::of(cam.channel).ep, cam, anyway); }
    void halt()
    {
        fluent.reset();
        next.reset();
        waits = false;
        feed->stop();
    }
    Stream stream = Stream::None;
};

static QString stateFile()
{
    return LiveView::statePath.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/reostation/layouts.json")
        : LiveView::statePath;
}

LiveView::LiveView(QWidget *parent, bool alone) : QWidget(parent), m_alone(alone)
{
    m_state = layouts::State::load(stateFile());
    if (alone) {
        m_state.follow = m_state.timeline = false;
        m_state.singleClear = false; // it is a small window; one click away
    } else {
        MpvWidget::titlePlaces = m_state.labels;
    }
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
    m_trash = button({}, tr("Delete this custom layout")); // the same next to the list, where people look for it
    m_trash->setObjectName(QStringLiteral("trashLayout"));
    m_trash->setAccessibleName(tr("Delete layout"));
    m_trash->setIcon(theme::icon(QStringLiteral("trash")));
    m_trash->setIconSize({20, 20});
    connect(m_trash, &QToolButton::clicked, this, &LiveView::deleteLayout);
    bar->addWidget(m_trash);
    m_groupButton = button(tr("All cameras"), tr("Show all cameras or only a group"));
    m_groupButton->setObjectName(QStringLiteral("liveGroup"));
    m_groupButton->setIcon(theme::icon(QStringLiteral("camera")));
    m_groupButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_groupButton->setPopupMode(QToolButton::InstantPopup);
    m_groupButton->setMenu(new QMenu(m_groupButton));
    bar->addWidget(m_groupButton);
    m_edit = button(tr("Customize…"), tr("Choose the size and position of each camera"));
    connect(m_edit, &QToolButton::clicked, this, &LiveView::edit);
    bar->addWidget(m_edit);
    m_edit->setIcon(theme::icon(QStringLiteral("edit")));
    m_edit->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_delete = button(tr("Delete layout"), tr("Delete this custom layout"));
    m_delete->setIcon(theme::icon(QStringLiteral("trash")));
    m_delete->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_delete->setObjectName(QStringLiteral("deleteLayout"));
    connect(m_delete, &QToolButton::clicked, this, &LiveView::deleteLayout);
    m_followButton = button(tr("Follow"), tr("Show the camera with activity in the largest view. Priority: doorbell, people, vehicles, animals, motion (A)"));
    m_followButton->setIcon(theme::icon(QStringLiteral("follow")));
    m_followButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_followButton->setCheckable(true);
    m_followButton->setShortcut(QKeySequence(Qt::Key_A));
    m_followButton->setObjectName(QStringLiteral("follow"));
    connect(m_followButton, &QToolButton::clicked, this, &LiveView::setFollow);
    auto *more = new QMenu(m_followButton);
    auto *motion = more->addAction(tr("Include unidentified motion"));
    motion->setToolTip(tr("Turn off to ignore motion the cameras can't identify"));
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
    m_pager->text->setToolTip(tr("Change pages automatically"));
    auto *turns = new QMenu(m_pager);
    auto *turnGroup = new QActionGroup(turns);
    for (int s : {0, 10, 20, 30, 60}) {
        auto *a = turns->addAction(s ? tr("Change page every %1 seconds").arg(s) : tr("Change pages manually"), this, [this, s] { setTurn(s); });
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
    m_fluentTimer = new QTimer(this);
    connect(m_fluentTimer, &QTimer::timeout, this, &LiveView::lookAfter);
    m_fluentTimer->start(250);
    m_followTimer = new QTimer(this);
    m_followTimer->setInterval(400);
    connect(m_followTimer, &QTimer::timeout, this, &LiveView::lookAgain);
    bar->addStretch();
    m_quiet = button(tr("Sound off"), tr("Stop listening"));
    connect(m_quiet, &QToolButton::clicked, this, [this] { setSound(-1); });
    bar->addWidget(m_quiet);
    m_allLights = button({}, {});
    m_allLights->setObjectName(QStringLiteral("allLights"));
    m_allLights->setAccessibleName(tr("All floodlights"));
    m_allLights->setCheckable(true);
    m_allSirens = button({}, {});
    m_allSirens->setObjectName(QStringLiteral("allSirens"));
    m_allSirens->setAccessibleName(tr("All sirens"));
    m_allSirens->setCheckable(true);
    for (QToolButton *b : {m_allLights, m_allSirens}) {
        b->setIconSize({20, 20});
        bar->addWidget(b);
    }
    connect(m_allLights, &QToolButton::clicked, this, &LiveView::switchAllLights);
    connect(m_allSirens, &QToolButton::clicked, this, &LiveView::askForAllSirens);
    m_boxButton = button({}, tr("Show detection boxes (B)"));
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
    m_keep = button({}, {});
    m_keep->setObjectName(QStringLiteral("keepView"));
    m_keep->setIcon(theme::icon(QStringLiteral("pin")));
    m_keep->setAccessibleName(tr("Save default zoom"));
    m_keep->setCheckable(true);
    connect(m_keep, &QToolButton::clicked, this, &LiveView::keepView);
    m_stripButton = button({}, tr("Show the last four hours on a timeline"));
    m_stripButton->setObjectName(QStringLiteral("stripButton"));
    m_stripButton->setIcon(theme::icon(QStringLiteral("strip")));
    m_stripButton->setAccessibleName(m_stripButton->toolTip());
    m_stripButton->setCheckable(true);
    connect(m_stripButton, &QToolButton::clicked, this, [this](bool on) {
        m_state.timeline = on;
        save();
        showStrip();
    });
    m_last = button({}, tr("Save the last few minutes as a clip"));
    m_last->setObjectName(QStringLiteral("saveLast"));
    m_last->setIcon(theme::icon(QStringLiteral("save")));
    m_last->setAccessibleName(m_last->toolTip());
    m_last->setPopupMode(QToolButton::InstantPopup);
    m_last->setMenu(new QMenu(m_last));
    for (const auto &[seconds, text] : {std::pair(30, tr("Last 30 seconds")), {120, tr("Last 2 minutes")}, {300, tr("Last 5 minutes")}, {900, tr("Last 15 minutes")}})
        m_last->menu()->addAction(text, this, [this, seconds] { emit lastRequested(m_single, seconds); });
    m_own = button({}, tr("Open this camera in a separate window (W)"));
    m_own->setObjectName(QStringLiteral("ownWindow"));
    m_own->setIcon(theme::icon(QStringLiteral("window")));
    m_own->setAccessibleName(m_own->toolTip());
    m_own->setShortcut(QKeySequence(Qt::Key_W));
    connect(m_own, &QToolButton::clicked, this, [this] { emit windowRequested(m_single); });
    for (QToolButton *b : {m_keep, m_stripButton, m_last, m_own}) {
        b->setIconSize({20, 20});
        bar->addWidget(b);
    }
    m_quality = new QWidget;
    m_quality->setObjectName(QStringLiteral("segment"));
    m_quality->setAttribute(Qt::WA_StyledBackground);
    auto *choices = new QHBoxLayout(m_quality);
    choices->setContentsMargins(0, 0, 0, 0);
    choices->setSpacing(0);
    bar->addWidget(m_quality);
    m_fluent = button(tr("Fluent"), tr("Uses less bandwidth"));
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
    m_saveButton = button(tr("Save layout"), tr("Save the layout with this name"));
    connect(m_saveButton, &QToolButton::clicked, this, [this] { saveEdit(m_name->text()); });
    connect(m_name, &QLineEdit::returnPressed, m_saveButton, &QToolButton::click);
    m_saveButton->setObjectName(QStringLiteral("saveLayout"));
    m_saveButton->setProperty("primary", true);
    row1->addWidget(m_saveButton);
    auto *cancel = button(tr("Cancel"), tr("Discard layout changes (Esc)"));
    connect(cancel, &QToolButton::clicked, this, &LiveView::cancelEdit);
    row1->addWidget(cancel);
    row1->addSpacing(12);
    m_add = button(tr("Add camera"), tr("Add another camera to this layout"));
    m_add->setPopupMode(QToolButton::InstantPopup);
    m_add->setMenu(new QMenu(m_add));
    row1->addWidget(m_add);
    m_remove = button(tr("Remove"), tr("Remove the selected camera from this layout (Delete)"));
    row1->addWidget(m_remove);
    m_resetLabels = button(tr("Reset labels"), tr("Move all camera names back to the top left"));
    row1->addWidget(m_resetLabels);
    row1->addStretch();
    row1->addWidget(m_delete);
    m_keepShape = new QCheckBox(tr("Keep video proportions"));
    m_keepShape->setToolTip(tr("Resize without adding black bars"));
    m_keepShape->setObjectName(QStringLiteral("keepShape"));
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
    m_hint = new QLabel(tr("Drag a camera to move it, an edge to resize it, or its label to reposition it. Hold Alt to turn off snapping."));
    row2->addWidget(m_hint);
    auto *row0 = new QHBoxLayout;
    m_editPager = new Pager(false);
    m_editPager->text->setEnabled(false);
    m_editPager->text->setStyleSheet(QStringLiteral("QToolButton:disabled{color:palette(text)}"));
    connect(m_editPager->back, &QToolButton::clicked, this, [this] { editPage(m_editAt - 1); });
    connect(m_editPager->next, &QToolButton::clicked, this, [this] { editPage(m_editAt + 1); });
    row0->addWidget(m_editPager);
    m_addPage = button(tr("Add page"), tr("Add another page of cameras"));
    m_addPage->setObjectName(QStringLiteral("addPage"));
    connect(m_addPage, &QToolButton::clicked, this, &LiveView::addEditPage);
    row0->addWidget(m_addPage);
    m_removePage = button(tr("Remove page"), tr("Remove this page from the layout"));
    connect(m_removePage, &QToolButton::clicked, this, &LiveView::removeEditPage);
    row0->addWidget(m_removePage);
    m_fit = button(tr("Fit to…"), tr("Rearrange the cameras for your screen, your window or another shape. Nothing changes until you save."));
    m_fit->setObjectName(QStringLiteral("fitTo"));
    m_fit->setPopupMode(QToolButton::InstantPopup);
    m_fit->setMenu(new QMenu(m_fit));
    m_fit->menu()->setToolTipsVisible(true);
    connect(m_fit->menu(), &QMenu::aboutToShow, this, [this] {
        QMenu *menu = m_fit->menu();
        menu->clear();
        const auto add = [&](const QString &name, const QSizeF &area) {
            QAction *a = menu->addAction(name, this, [this, area] { fitTo(area); });
            a->setCheckable(true); // the shape it has now; two of them can be the same
            a->setChecked(area.height() > 0 && qAbs(m_editShape * area.height() / area.width() - 1) < 0.01);
            return a;
        };
        add(tr("This screen, for full screen"), screenArea())
            ->setToolTip(tr("Leaves room for the sidebars you keep open in full screen.\nTo change them, press F, open or close them, press F again, then pick this."));
        add(tr("This window"), m_editWindow)->setToolTip(tr("Leaves room for the sidebars that are open now."));
        menu->addSeparator();
        for (const auto &[w, h] : {std::pair(4, 3), {3, 2}, {16, 10}, {16, 9}, {21, 9}, {9, 16}})
            add(w < h ? tr("%1:%2, upright").arg(w).arg(h) : QStringLiteral("%1:%2").arg(w).arg(h), QSizeF(w, h) * 100);
    });
    row0->addWidget(m_fit);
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
    m_talk->setObjectName(QStringLiteral("talk"));
    m_talk->setIcon(theme::icon(QStringLiteral("mic"), Qt::white));
    m_talk->setIconSize({20, 20});
    m_talk->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_talk->setToolTip(tr("Hold to talk through this camera (V)"));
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
    m_say = new QToolButton;
    m_say->setObjectName(QStringLiteral("say"));
    m_say->setIcon(theme::icon(QStringLiteral("say"), Qt::white));
    m_say->setText(tr("Message"));
    m_say->setToolTip(tr("Play a recorded message at the door"));
    m_say->setPopupMode(QToolButton::InstantPopup);
    m_say->setMenu(new QMenu(m_say));
    for (QToolButton *b : {m_light, m_siren, m_say}) {
        b->setIconSize({20, 20});
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setFocusPolicy(Qt::TabFocus);
        b->hide();
        if (b != m_say)
            talkRow->addWidget(b);
    }
    connect(m_light, &QToolButton::clicked, this, &LiveView::switchLight);
    connect(m_siren, &QToolButton::clicked, this, &LiveView::askForSiren);
    m_sirenOver = new QTimer(this);
    m_sirenOver->setSingleShot(true);
    connect(m_sirenOver, &QTimer::timeout, this, [this] {
        m_sounding.clear();
        updateDeter();
    });
    talkRow->addWidget(m_say);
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
    auto *pictures = new QVBoxLayout;
    pictures->setSpacing(10);
    pictures->addWidget(m_canvas, 1);
    m_strip = new Timeline;
    m_strip->hide();
    m_preview = new TimelinePreview(m_strip, this);
    m_film = new Filmstrip(m_strip, m_preview);
    m_film->hide();
    m_preview->setAbove(m_film);
    auto *below = new QVBoxLayout;
    below->setSpacing(0);
    below->addWidget(m_film);
    below->addWidget(m_strip);
    pictures->addLayout(below);
    box->addLayout(pictures, 1);
    const auto open = [this](const QDateTime &at) {
        if (m_single >= 0 && at < devices::now(m_single).addSecs(-5))
            emit recordingRequested(m_single, at);
    };
    connect(m_strip, &Timeline::timePicked, this, open);
    connect(m_film, &Filmstrip::picked, this, open);
    m_preview->source = [this]() -> std::optional<TimelinePreview::Source> {
        const Tile *t = tile(m_single);
        if (!t || m_stripFor < 0)
            return {};
        Camera cam = t->cam;
        cam.channel = m_stripFor; // the timeline is about the first lens
        return TimelinePreview::Source{cam, m_stripFootage};
    };
    m_preview->ready = [this] {
        const Tile *t = tile(m_single);
        return t && t->view->hasPicture();
    };
    m_stripTimer = new QTimer(this);
    m_stripTimer->setInterval(10000);
    connect(m_stripTimer, &QTimer::timeout, this, &LiveView::fillStrip);
    m_idle = new QTimer(this);
    m_idle->setSingleShot(true);
    connect(m_idle, &QTimer::timeout, this, &LiveView::comeBack);
    connect(&Volumes::all(), &Volumes::changed, this, [this] {
        for (Tile *t : std::as_const(m_tiles))
            updateTileBar(*t);
    });
    updateBar();
}

LiveView::~LiveView()
{
    leaveStrip();
    clearTiles();
}

void LiveView::clearTiles()
{
    const auto old = std::exchange(m_tiles, {}); // closing a view sends events that look through the list
    for (Tile *t : old) {
        t->view->removeEventFilter(this);
        t->view->disconnect(this);
        t->halt();
        delete t->view;
        delete t;
    }
}

void LiveView::save()
{
    if (!m_alone && !m_state.save(stateFile()))
        emit message(tr("Couldn't save the layout"));
}

void LiveView::answer(int channel)
{
    maximise(channel);
    if (m_single == channel)
        setSound(channel);
}

bool LiveView::canTalk() const { return m_deter.value(devices::firstLens(m_single)).talks.value_or(true); }

void LiveView::setTalking(bool on)
{
    const Tile *t = tile(m_single);
    if (!on || !t || !t->cam.online || !m_active || !canTalk()) {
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
    m_talk->setText(state == Talker::State::Talking ? tr("Talking. Release to listen") : state == Talker::State::Connecting ? tr("Connecting…") : tr("Hold to talk"));
    m_level->setVisible(state == Talker::State::Talking);
    m_talkBar->setProperty("on", state == Talker::State::Talking);
    m_talkBar->style()->polish(m_talkBar);
    updateDeter();
    m_talk->setVisible(canTalk() || state != Talker::State::Quiet); // not away from under someone's finger
    const bool any = !m_talk->isHidden() || !m_light->isHidden() || !m_siren->isHidden() || !m_say->isHidden();
    m_talkBar->setVisible(any && t && m_active && t->cam.online && (!m_resting || state != Talker::State::Quiet));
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

bool LiveView::native(int channel) const
{
    const Tile *t = tile(channel);
    return t && t->native;
}

void LiveView::setCameras(const QList<Camera> &cams)
{
    cancelEdit();
    m_talker->close();
    m_pad->reset();
    m_deter.clear();
    m_deterAsked = false;
    m_sounding.clear();
    clearTiles();
    m_single = m_alone && !cams.isEmpty() ? cams.first().channel : -1;
    m_sound = m_focus = -1;
    m_atHome = false;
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
        t->large->setText(tr("Enlarge"));
        t->speaker = new QToolButton;
        t->own = new QToolButton;
        t->own->setIcon(theme::icon(QStringLiteral("window"), Qt::white));
        t->own->setIconSize({18, 18});
        t->own->setToolTip(tr("Open in a separate window"));
        t->own->setAccessibleName(t->own->toolTip());
        t->volume = Volumes::slider(c.channel);
        for (QWidget *b : std::initializer_list<QWidget *>{t->large, t->own, t->volume, t->speaker}) {
            b->setCursor(Qt::ArrowCursor);
            row->addWidget(b);
        }
        t->doze = new QTimer(t->view);
        t->doze->setSingleShot(true);
        connect(t->doze, &QTimer::timeout, this, [this, t] {
            t->dozed = true;
            sync();
        });
        connect(t->view, &MpvWidget::clicked, this, [this, t] {
            if (t->cam.battery && t->cam.online) {
                rouse(*t);
                sync();
            }
        });
        connect(t->view, &MpvWidget::zoomed, this, [this] {
            m_atHome = false;
            updateBar();
        });
        t->bar->hide();
        const int ch = c.channel;
        connect(t->own, &QToolButton::clicked, this, [this, ch] { emit windowRequested(ch); });
        connect(t->large, &QToolButton::clicked, this, [this, ch] { makeLarge(ch); });
        connect(t->speaker, &QToolButton::clicked, this, [this, ch] { setSound(m_sound == ch ? -1 : ch); });
        connect(t->retry, &QTimer::timeout, this, [this, t] {
            if (t->stream == Stream::None)
                return;
            t->native = t->nativeFirst(); // both ways again
            play(*t);
        });
        connect(t->view, &MpvWidget::started, this, [this, t] {
            t->failures = 0;
            t->since.start();
            updateTileBar(*t);
        });
        connect(t->view, &MpvWidget::soundTrackChanged, this, [this, t] { updateTileBar(*t); });
        connect(t->view, &MpvWidget::positionChanged, this, [this, t](double s) {
            t->moved.start();
            t->view->setBoxes(m_boxes && t->stream == Stream::Clear ? t->feed->boxesAt(s) : QList<Box>());
        });
        connect(t->view, &MpvWidget::ended, this, [this, t](const QString &why) {
            if (t->stream == Stream::None)
                return;
            logbook::add(QStringLiteral("live"), QStringLiteral("channel %1, %2%3: %4").arg(t->cam.channel + 1).arg(t->stream == Stream::Clear ? QStringLiteral("Clear") : QStringLiteral("Fluent"), t->stream == Stream::Fluent && !t->native ? QStringLiteral(" over RTSP") : QString(), why.isEmpty() ? QStringLiteral("ended") : why));
            // What has worked for a while was only cut off, so it goes on the same way.
            const bool worked = t->since.isValid() && t->since.hasExpired(10000);
            if (t->stream == Stream::Fluent && worked) {
                // Unless that way has just been given up. Where RTSP ends the whole network may be gone, and the shared
                // connection waits for it to be back, for all cameras at once.
                t->native = t->nativeFirst(!t->native);
                play(*t);
                return;
            }
            if (t->stream == Stream::Fluent && t->failures % 2 == 0) { // the other way at once
                t->native = !t->native;
                ++t->failures;
                play(*t);
                return;
            }
            t->view->setMessage(tr("No video. Reconnecting…"));
            t->retry->start(qMin(30, 2 << qMin(t->failures++, 4)) * 1000);
        });
        connect(t->view, &MpvWidget::videoSizeChanged, this, [this, t] {
            if (m_atHome && t->cam.channel == m_single)
                openHome();
            const QSize s = t->view->videoSize();
            const double shape = double(s.width()) / s.height();
            if (qAbs(m_state.shapes.value(t->cam.channel) - shape) < 0.01)
                return;
            m_state.shapes[t->cam.channel] = shape;
            m_editor->setShapes(m_state.shapes);
            save();
            arrange();
        });
        connect(t->view, &MpvWidget::doubleClicked, this, [this, ch] { m_alone ? emit fullScreenRequested() : maximise(m_single < 0 ? ch : -1); });
        m_tiles << t;
    }
    updateLabels();
    m_editor->setShapes(m_state.shapes);
    fillLayouts();
    fillGroups();
    if (Tile *t = tile(m_single)) { // alone
        rouse(*t);
        sync();
        openHome();
        return;
    }
    sync();
}

void LiveView::play(Tile &t)
{
    t.retry->stop();
    t.since.invalidate();
    t.moved.invalidate();
    t.halt();
    t.view->setBoxes({});
    const bc::Endpoint ep = devices::of(t.cam.channel).ep;
    if (bc::rejected(ep)) { // asking again and again would only lock us out
        t.view->setMessage(tr("The device rejected the saved password"));
        emit refused(t.cam.channel);
        return;
    }
    if (t.stream == Stream::Clear) {
        t.view->setMessage(t.view->hasPicture() ? QString() : tr("Connecting…"));
        t.view->setAudioTrack(t.cam.channel == m_sound);
        t.view->playQueue(t.feed->startLive(ep, t.cam));
        return;
    }
    if (t.native) {
        t.view->setMessage(t.view->hasPicture() ? QString() : tr("Connecting…"));
        t.view->setAudioTrack(t.cam.channel == m_sound);
        t.fluent = liveline::play(ep, t.cam);
        t.view->playQueue(t.fluent->queue);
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

bool LiveView::busy(const Tile &t) const
{
    return t.cam.channel == m_sound || (t.cam.channel == m_single && m_talker->state() != Talker::State::Quiet);
}

void LiveView::lookAfter()
{
    using State = liveline::Playing::State;
    if (!m_active)
        return;
    lookIfSeen();
    for (Tile *t : std::as_const(m_tiles)) {
        if (t->stream != Stream::Fluent)
            continue;
        if (t->fluent) {
            const State now = t->fluent->state();
            if (const bool waits = now == State::Waiting; now != State::Over && waits != t->waits) {
                t->waits = waits;
                t->view->setMessage(waits ? tr("No video. Reconnecting…") : t->view->hasPicture() ? QString() : tr("Connecting…"));
            }
            continue;
        }
        // It comes over RTSP. The player takes long to notice when that is dead.
        if (t->since.isValid() && t->moved.isValid() && t->moved.hasExpired(stillMs)) {
            logbook::add(QStringLiteral("live"), QStringLiteral("channel %1, Fluent over RTSP: no picture for %2 seconds").arg(t->cam.channel + 1).arg(t->moved.elapsed() / 1000));
            t->native = t->nativeFirst(true);
            play(*t);
            continue;
        }
        // The other way starts beside it, and takes its place only once it has a picture. Not while
        // someone listens or talks: the sound would skip.
        if (t->next) {
            const State now = t->next->state();
            if (now == State::Over || now == State::Waiting || busy(*t) || !t->view->hasPicture()) {
                t->next.reset();
            } else if (now == State::Playing) {
                logbook::add(QStringLiteral("live"), QStringLiteral("channel %1, Fluent: back from RTSP").arg(t->cam.channel + 1));
                t->fluent = std::move(t->next);
                t->native = true;
                t->since.invalidate();
                t->view->playQueue(t->fluent->queue);
            }
        } else if (LiveView::nativeFirst && !devices::secondLens(t->cam.channel) && t->since.isValid() && t->since.hasExpired(steadyMs) && t->view->hasPicture() && !busy(*t)) {
            if (const bc::Endpoint ep = devices::of(t->cam.channel).ep; liveline::invites(ep, t->cam))
                t->next = liveline::play(ep, t->cam);
        }
    }
}

// Minimized, on another workspace or behind other windows, as far as the desktop says so. A short look at something
// else doesn't count, or the video would have to start again each time.
void LiveView::lookIfSeen()
{
    const QWidget *w = window();
    if (!w->isMinimized() && (!w->windowHandle() || w->windowHandle()->isExposed()))
        m_hidden.invalidate();
    else if (!m_hidden.isValid())
        m_hidden.start();
    const bool now = m_hidden.isValid() && m_hidden.hasExpired(unseenMs);
    // Also when the sound was turned off, or a talk ended, meanwhile.
    const bool over = now && std::any_of(m_tiles.cbegin(), m_tiles.cend(), [this](const Tile *t) { return t->stream != Stream::None && !busy(*t); });
    if (now != m_unseen || over) {
        m_unseen = now;
        sync();
    }
}

void LiveView::setActive(bool on)
{
    if (on == m_active)
        return;
    m_active = on;
    m_unseen = false;
    m_hidden.invalidate();
    if (!on)
        cancelEdit();
    if (Tile *t = tile(m_single); on && t)
        rouse(*t);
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

QSizeF LiveView::screenArea() const
{
    const QSizeF all = screen()->size();
    return {qMax(double(m_canvas->minimumWidth()), all.width() - (besideFull ? besideFull() : 0)), all.height()};
}

QList<QList<Placement>> LiveView::pages(QSizeF area) const
{
    if (area.isEmpty())
        area = m_canvas->size();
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
        if (tile(c) && inGroup(c))
            channels << c;
    if (const int n = layouts::perPage(m_state.current)) {
        QList<QList<Placement>> out;
        for (const auto &some : layouts::chunks(channels, n))
            out << layouts::arrange(Preset::Fitted, some, m_state.shapes, area);
        return out.isEmpty() ? QList<QList<Placement>>{{}} : out;
    }
    if (focus && channels.contains(m_focus)) // only the two of them change places
        channels.swapItemsAt(0, channels.indexOf(m_focus));
    for (Preset p : {Preset::Grid, Preset::OneLarge, Preset::TwoLarge})
        if (m_state.current == layouts::key(p))
            return {layouts::arrange(p, channels, m_state.shapes, area)};
    return {layouts::arrange(Preset::Fitted, channels, m_state.shapes, area)};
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
        const bool resting = asleep(t->cam.channel);
        const bool paused = m_unseen && !busy(*t); // someone may still listen
        const Stream s = !m_active || !wanted || !t->cam.online || resting || paused ? Stream::None : m_single >= 0 && m_state.singleClear ? Stream::Clear : Stream::Fluent;
        if (wanted && !t->cam.online)
            t->view->setMessage(tr("Offline"));
        if (s != t->stream) {
            t->stream = s;
            t->failures = 0;
            if (s == Stream::None) {
                t->retry->stop();
                t->halt();
                t->view->setBoxes({});
                t->view->stop();
            } else {
                t->native = t->nativeFirst();
                play(*t);
            }
        }
        if (wanted && t->cam.online && resting)
            t->view->setMessage(t->dozed ? tr("Paused to save battery. Click to resume") : tr("Battery-powered camera. Click to watch"));
        else if (wanted && t->cam.online && paused && m_active)
            t->view->setMessage(tr("Paused while out of sight"));
        t->view->setZoomable(m_single >= 0);
        updateTileBar(*t);
    }
    arrange();
    updateBar();
    updateTalk();
    showStrip();
    tellAround();
}

void LiveView::hold()
{
    if (std::exchange(m_held, true))
        return;
    QMetaObject::invokeMethod(this, [this] {
        m_held = false;
        if (!std::exchange(m_missed, false))
            return;
        arrange();
        if (m_atHome) // it depends on the size
            openHome();
    }, Qt::QueuedConnection);
}

void LiveView::arrange()
{
    if (m_held) {
        m_missed = true;
        return;
    }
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
    if (m_returnAfter && m_single >= 0)
        switch (e->type()) {
        case QEvent::MouseMove: case QEvent::MouseButtonPress: case QEvent::Wheel: case QEvent::NativeGesture: case QEvent::KeyPress: case QEvent::TouchBegin:
            m_idle->start(m_returnAfter * minuteMs);
            break;
        default:
            break;
        }
    if ((e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease) && m_single >= 0 && m_active && (e->type() == QEvent::KeyRelease || isActiveWindow())) {
        const auto *k = static_cast<QKeyEvent *>(e);
        const bool typing = qobject_cast<QLineEdit *>(QApplication::focusWidget()) || QApplication::activeModalWidget();
        if (k->key() == Qt::Key_V && !(k->modifiers() & ~Qt::ShiftModifier) && !typing) {
            if (!k->isAutoRepeat())
                setTalking(e->type() == QEvent::KeyPress);
            return true;
        }
        // A release always counts, or the camera would go on turning.
        const bool down = e->type() == QEvent::KeyPress, free = !typing && !(m_beside && m_beside->isAncestorOf(QApplication::focusWidget())) && !QApplication::activePopupWidget() && !(k->modifiers() & ~Qt::KeypadModifier);
        if (k->isAutoRepeat() ? free && m_pad->usable() && k->key() >= Qt::Key_Left && k->key() <= Qt::Key_PageDown : (free || !down) && m_pad->key(k->key(), down))
            return true;
    }
    if (o == m_canvas && e->type() == QEvent::Resize) {
        arrange();
        if (m_atHome && !m_held)
            openHome();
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
    t.speaker->setToolTip(!hasSound ? tr("This camera has no sound") : on ? tr("Stop listening") : tr("Listen to this camera"));
    const bool big = m_single < 0 && (m_state.current == layouts::key(Preset::OneLarge) || m_state.current == layouts::key(Preset::TwoLarge));
    t.large->setVisible(big && largest() != ch);
    t.own->setVisible(!m_alone && m_single < 0 && t.bar->property("hover").toBool());
    t.volume->setVisible(Volumes::all().on() && on && hasSound);
    t.bar->setVisible((t.bar->property("hover").toBool() || on) && t.stream != Stream::None && m_editor->isHidden());
    t.bar->adjustSize();
    const int free = t.view->geometry().right() >= m_canvas->width() - 2 ? m_free : 0;
    t.bar->move(qMax(0, t.view->width() - t.bar->width() - 6 - free), 6);
}

void LiveView::updateBar()
{
    const bool single = m_single >= 0;
    // What goes, goes first: with both kinds in the bar for a moment, the window would grow and stay so.
    for (QWidget *w : single ? QList<QWidget *>{m_layouts, m_trash, m_groupButton, m_edit, m_followButton, m_followText, m_pager} : QList<QWidget *>{m_back, m_own, m_last, m_stripButton, m_keep, m_quality})
        w->hide();
    m_quality->setVisible(single);
    m_boxButton->setEnabled(single);
    m_boxButton->setChecked(m_boxes && single);
    m_boxButton->setToolTip(single ? tr("Show detection boxes (B)") : tr("Open a single camera to see detection boxes"));
    m_back->setVisible(single && !m_alone);
    const Tile *open = tile(m_single);
    m_own->setVisible(single && !m_alone);
    m_stripButton->setVisible(single && !m_alone);
    m_stripButton->setChecked(m_state.timeline);
    m_last->setVisible(single && !m_alone);
    m_keep->setVisible(single && !m_alone);
    const bool kept = m_state.zooms.contains(m_single), zoomed = open && open->view->zoom() > 1;
    m_keep->setChecked(kept && m_atHome);
    m_keep->setEnabled(kept || zoomed);
    m_keep->setToolTip(kept && (m_atHome || !zoomed) ? tr("Clear this camera's saved zoom") : zoomed ? tr("Save this zoom as the camera's default view") : tr("Zoom in first, then save that view here"));
    m_layouts->setVisible(!single);
    const CameraGroup *g = groupNow();
    const QString all = g ? fontMetrics().elidedText(g->name, Qt::ElideRight, 150).replace(u'&', QStringLiteral("&&")) : tr("All cameras");
    m_groupButton->setVisible(!single && !m_groups.isEmpty() && !m_state.current.startsWith(kCustom));
    m_groupButton->setEnabled(m_editor->isHidden());
    m_groupButton->setText(all + QStringLiteral("  ▾"));
    m_groupButton->setToolTip(g ? tr("Showing the group “%1”").arg(g->name) : tr("Show all cameras or only a group"));
    m_back->setText(all);
    m_back->setToolTip(g ? tr("Back to %1 (Esc)").arg(g->name) : tr("Back to all cameras (Esc)"));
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
    // Only one that is saved can go. While editing, the button is among the editing tools.
    m_delete->setVisible(m_state.current.startsWith(kCustom));
    m_trash->setVisible(!single && !editing && m_state.current.startsWith(kCustom));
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

void LiveView::setBeside(QWidget *w) { m_beside = w; }

void LiveView::setFree(int right)
{
    if (std::exchange(m_free, right) != right)
        for (Tile *t : std::as_const(m_tiles))
            updateTileBar(*t);
}

// Which cameras these are doesn't change while one is open or the layout is edited.
void LiveView::tellAround()
{
    if (m_single < 0 && m_editor->isHidden()) {
        m_behind.clear();
        for (const Placement &p : placements())
            m_behind << devices::firstLens(p.channel);
    }
    QSet<int> now = m_behind;
    if (m_single >= 0)
        now << devices::firstLens(m_single); // it can be from another page
    if (now == m_around && m_told == m_active)
        return;
    m_around = now;
    m_told = m_active;
    emit aroundChanged();
}

void LiveView::setBarVisible(bool on)
{
    m_bar->setVisible(on);
    showStrip();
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
            if (m_atHome) // as it opens; there is nothing to step back from
                continue;
            t->view->resetZoom();
            zoomed = true;
        }
    if (zoomed) {
        updateBar();
        return true;
    }
    if (m_single >= 0 && !m_alone) {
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
    m_atHome = false;
    if (Tile *t = tile(channel))
        rouse(*t);
    m_returnAfter && channel >= 0 ? m_idle->start(m_returnAfter * minuteMs) : m_idle->stop();
    if (channel >= 0 && m_active) // someone else may have switched its light
        askDeter({devices::firstLens(channel)});
    sync();
    openHome();
    showStrip();
    emit maximisedChanged(channel);
}

// Battery cameras

bool LiveView::asleep(int channel) const
{
    const Tile *t = tile(channel);
    return t && t->cam.battery && !t->doze->isActive();
}

void LiveView::rouse(Tile &t)
{
    if (t.cam.battery && m_active)
        t.doze->start(batteryMs);
}

// The part of the picture a camera opens with

void LiveView::openHome()
{
    const Tile *t = tile(m_single);
    const QRectF part = m_state.zooms.value(m_single);
    if (!t || part.isEmpty())
        return;
    t->view->setVisiblePart(part);
    m_atHome = true;
    updateBar();
}

void LiveView::keepView()
{
    const Tile *t = tile(m_single);
    if (!t)
        return;
    if (m_state.zooms.contains(m_single) && (m_atHome || t->view->zoom() <= 1)) {
        m_state.zooms.remove(m_single);
        m_atHome = false;
        emit message(tr("Cleared the saved zoom for %1").arg(t->cam.name));
    } else if (t->view->zoom() > 1) {
        m_state.zooms[m_single] = t->view->partAround();
        m_atHome = true;
        emit message(tr("Saved this zoom as the default for %1").arg(t->cam.name));
    }
    save();
    updateBar();
}

// Back to all cameras when nobody is there

void LiveView::setReturn(int minutes)
{
    m_returnAfter = minutes;
    minutes && m_single >= 0 ? m_idle->start(minutes * minuteMs) : m_idle->stop();
}

void LiveView::comeBack()
{
    if (!m_returnAfter || m_single < 0 || m_alone)
        return;
    // Not while someone listens, talks or is in the middle of something.
    if (m_sound >= 0 || m_talker->state() != Talker::State::Quiet || !m_sounding.isEmpty() || m_pad->moving() || QApplication::activeModalWidget() || QApplication::activePopupWidget()) {
        m_idle->start(m_returnAfter * minuteMs);
        return;
    }
    maximise(-1);
}

// The last hours, below the open camera

struct LiveView::Look {
    QMutex mutex;
    bc::Session *session = nullptr;
    bool stopped = false;
};

void LiveView::leaveStrip()
{
    if (const auto look = std::exchange(m_look, nullptr)) {
        QMutexLocker lock(&look->mutex);
        look->stopped = true;
        if (look->session)
            look->session->cancel();
    }
}

void LiveView::showStrip()
{
    const Tile *t = tile(m_single);
    const bool on = m_state.timeline && t && t->cam.online && m_active && !m_bar->isHidden();
    m_strip->setVisible(on);
    m_film->setVisible(on);
    if (!on) {
        m_stripTimer->stop();
        leaveStrip();
        m_preview->leave();
        m_stripFor = -1;
        return;
    }
    if (m_stripFor != devices::firstLens(m_single)) {
        leaveStrip();
        m_preview->drop();
        m_stripFootage.clear();
        m_stripFor = devices::firstLens(m_single);
        m_stripUntil = {};
        m_stripEvents.clear();
        m_strip->setDay(devices::now(m_single).date());
    }
    if (!m_stripTimer->isActive()) {
        m_stripTimer->start();
        fillStrip();
    }
}

void LiveView::fillStrip()
{
    static constexpr int kHours = 4;
    const QDateTime now = devices::now(m_stripFor), dawn = now.date().startOfDay(); // what is on it has the times of the recorder
    if (m_stripUntil.isValid() && (m_stripUntil.date() != now.date() || m_stripUntil > now.addSecs(5))) { // midnight, or its clock was set back
        m_stripUntil = {};
        m_stripEvents.clear();
        m_stripFootage.clear();
        m_preview->drop();
        m_strip->setDay(now.date());
    }
    m_strip->setNow(now);
    if (!m_strip->touched())
        m_strip->showAround(now.addSecs(900 - kHours * 1800), kHours * 3600);
    if (m_look || (m_stripUntil.isValid() && m_stripUntil.secsTo(now) < 60))
        return;
    const Tile *t = tile(m_single);
    if (!t)
        return;
    Camera cam = t->cam;
    cam.channel = m_stripFor;
    const auto look = m_look = std::make_shared<Look>();
    // The hours on screen first, then the rest of the day; later only what is new.
    const bool first = !m_stripUntil.isValid();
    const QDateTime near = first ? qMax(dawn, now.addSecs(-kHours * 3600)) : m_stripUntil.addSecs(-120);
    struct Got {
        QList<Span> footage;
        QList<Detection> events;
    };
    const auto ask = [look, cam](const QDateTime &from, const QDateTime &to, bool footage) {
        const Device d = devices::of(cam.channel);
        Got g;
        if (footage)
            g.footage = NvrHttp(d.ep, d.cert).footage(cam.channel, to.date());
        bc::Session s(d.ep);
        struct In {
            Look *look;
            In(Look *l, bc::Session *s) : look(l)
            {
                QMutexLocker lock(&l->mutex);
                if (l->stopped)
                    throw bc::Cancelled();
                l->session = s;
            }
            ~In()
            {
                QMutexLocker lock(&look->mutex);
                look->session = nullptr;
            }
        } in(look.get(), &s);
        s.login();
        g.events = recordings::detections(s, cam, from, to);
        return g;
    };
    const auto take = [this](const Got &g) {
        if (!g.footage.isEmpty())
            m_strip->setFootage(m_stripFootage = g.footage);
        for (const Detection &e : g.events) { // one that was still going on comes again, longer
            m_stripEvents.removeIf([&](const Detection &x) { return x.start == e.start; });
            m_stripEvents << e;
        }
        m_strip->setDetections(m_stripEvents);
    };
    const auto over = [this, look](const QString &) {
        if (m_look == look)
            m_look = nullptr; // the next tick tries again
    };
    runAsync(this, [=] { return ask(near, now, true); }, [=, this](const Got &g) {
        if (m_look != look)
            return;
        take(g);
        m_stripUntil = now;
        if (!first || near <= dawn) {
            m_look = nullptr;
            return;
        }
        runAsync(this, [=] { return ask(dawn, near, false); }, [=, this](const Got &rest) {
            if (m_look != look)
                return;
            take(rest);
            m_look = nullptr;
        }, over);
    }, over);
}

QString LiveView::describe() const
{
    int shown = 0, rtsp = 0;
    QString decoder;
    for (const Tile *t : m_tiles) {
        shown += t->view->hasPicture();
        rtsp += t->stream == Stream::Fluent && !t->native;
        if (t->view->hasPicture() && decoder.isEmpty())
            decoder = t->view->hwdec();
    }
    const QString layout = m_state.current.startsWith(kCustom) ? QStringLiteral("their own") : groupNow() ? m_state.current + QStringLiteral(" with a group") : m_state.current;
    return QStringLiteral("Live: layout %1, %2 page(s), follow %3, %4 of %5 playing, decoder %6%7")
        .arg(layout).arg(pageCount()).arg(m_state.follow ? QStringLiteral("on") : QStringLiteral("off")).arg(shown).arg(m_tiles.size())
        .arg(decoder.isEmpty() ? QStringLiteral("unknown") : decoder, rtsp ? QStringLiteral(", %1 over RTSP").arg(rtsp) : QString());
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
        if (t->cam.online && !asleep(t->cam.channel) && showsNow(t->cam.channel))
            out << t->cam;
    return out;
}

void LiveView::setOnline(int channel, bool on)
{
    for (Tile *t : m_tiles)
        if (t->cam.channel == channel || devices::firstLens(t->cam.channel) == channel) {
            t->cam.online = on;
            if (on) {
                t->view->setMessage({});
                if (!m_deter.contains(channel))
                    m_deterAsked = false;
            }
        }
    sync();
}

// Light and siren, by hand

void LiveView::askDeter(const QList<int> &channels)
{
    QMap<int, QList<int>> by;
    for (int ch : channels)
        by[devices::numberOf(ch)] << ch;
    for (auto i = by.cbegin(); i != by.cend(); ++i)
        runAsync(this, [d = devices::get(i.key()), some = *i] {
            NvrHttp http(d.ep, d.cert);
            return deter::readAll(http, some);
        }, [this](const QHash<int, deter::Able> &all) {
            for (auto a = all.cbegin(); a != all.cend(); ++a)
                m_deter[a.key()] = *a;
            updateTalk();
            emit deterrentsKnown();
        }, [](const QString &) {}); // then there are no buttons
}

QList<int> LiveView::withLight() const
{
    QList<int> out;
    for (const Tile *t : m_tiles)
        if (const int ch = t->cam.channel; t->cam.online && m_deter.value(ch).light && !m_buttons.noLight.contains(ch))
            out << ch;
    return out;
}

QList<int> LiveView::withSiren() const
{
    QList<int> out;
    for (const Tile *t : m_tiles)
        if (const int ch = t->cam.channel; t->cam.online && m_deter.value(ch).siren && !m_buttons.noSiren.contains(ch))
            out << ch;
    return out;
}

void LiveView::updateDeter()
{
    if (m_active && !m_deterAsked && !m_tiles.isEmpty()) {
        m_deterAsked = true;
        QList<int> all;
        for (const Tile *t : std::as_const(m_tiles))
            if (t->cam.online && !devices::secondLens(t->cam.channel))
                all << t->cam.channel;
        askDeter(all);
    }
    static const QColor grey(0x7c, 0x83, 0x8d), amber(0xf2, 0xa8, 0x3b);
    const QString off = tr("Turned off in ReoStation's settings"), nobody = tr("No cameras are selected for this. Check ReoStation's settings");
    // On the open camera
    const Tile *t = tile(m_single);
    const int ch = t && t->cam.online && m_active ? devices::firstLens(m_single) : -1;
    const deter::Able a = m_deter.value(ch);
    m_light->setVisible(a.light);
    m_light->setEnabled(m_buttons.light && !m_switching);
    m_light->setChecked(a.lit);
    m_light->setIcon(theme::icon(QStringLiteral("bulb"), !m_buttons.light ? grey : a.lit ? amber : QColor(Qt::white)));
    m_light->setText(a.lit ? tr("Light on") : tr("Light"));
    m_light->setToolTip(!m_buttons.light ? off : a.lit ? tr("Turn off this camera's floodlight") : tr("Turn on this camera's floodlight"));
    const bool sounding = m_sounding.contains(ch); // stopping it always works
    m_siren->setVisible(a.siren);
    m_siren->setEnabled(m_buttons.siren || sounding);
    m_siren->setIcon(theme::icon(QStringLiteral("siren"), m_siren->isEnabled() ? QColor(Qt::white) : grey));
    m_siren->setText(sounding ? tr("Stop siren") : tr("Siren"));
    m_siren->setToolTip(!m_siren->isEnabled() ? off : sounding ? tr("Stop the siren now") : m_buttons.sirenPin ? tr("Sound the camera's siren (asks for your PIN)") : tr("Sound the camera's siren (asks you to confirm)"));
    m_say->setVisible(a.speaks);
    if (a.speaks && m_say->property("for").toInt() != ch + 1) {
        m_say->setProperty("for", ch + 1);
        m_say->menu()->clear();
        for (const auto &[id, name] : a.messages)
            m_say->menu()->addAction(name.isEmpty() ? tr("Message %1").arg(id + 1) : name, this, [this, ch, id = id, name = name] {
                onEach({ch}, [id](NvrHttp &h, int c) { deter::say(h, c, id); }, [this, name](const QList<int> &good) {
                    emit message(good.isEmpty() ? tr("Couldn't play the message. Check the doorbell's connection.") : tr("Playing “%1” at the door").arg(name));
                });
            });
        if (a.messages.isEmpty())
            m_say->menu()->addAction(tr("No messages yet. Record them in the Reolink app"))->setEnabled(false);
    }
    // For all of them. They are there if any camera could; grey if they may not.
    const bool several = m_single < 0 && m_editor->isHidden();
    const bool anyLight = std::any_of(m_deter.cbegin(), m_deter.cend(), [](const auto &x) { return x.light; }), anySiren = std::any_of(m_deter.cbegin(), m_deter.cend(), [](const auto &x) { return x.siren; });
    const auto lights = withLight(), sirens = withSiren();
    const bool mayLight = m_buttons.light && m_buttons.allLights, maySiren = m_buttons.siren && m_buttons.allSirens, loud = !m_sounding.isEmpty();
    const bool lit = std::any_of(lights.begin(), lights.end(), [this](int c) { return m_deter.value(c).lit; });
    m_allLights->setVisible(several && anyLight);
    m_allLights->setEnabled(mayLight && !lights.isEmpty() && !m_switching);
    m_allLights->setChecked(lit && mayLight);
    m_allLights->setIcon(theme::icon(QStringLiteral("bulbs"), !m_allLights->isEnabled() ? grey : QColor()));
    m_allLights->setToolTip(!mayLight ? off : lights.isEmpty() ? nobody : lit ? tr("Turn all floodlights off") : theme::tip(tr("Turn on all floodlights: %1").arg(namesOf(lights))));
    m_allSirens->setVisible(several && (anySiren || loud));
    m_allSirens->setEnabled(loud || (maySiren && !sirens.isEmpty()));
    m_allSirens->setChecked(loud);
    m_allSirens->setIcon(theme::icon(QStringLiteral("sirens"), !m_allSirens->isEnabled() ? grey : QColor()));
    m_allSirens->setToolTip(loud ? tr("Stop all sirens now") : !maySiren ? off : sirens.isEmpty() ? nobody : theme::tip(tr("Sound all sirens: %1").arg(namesOf(sirens))));
}

void LiveView::setButtons(const Buttons &b)
{
    m_buttons = b;
    updateTalk();
}

QString LiveView::namesOf(const QList<int> &channels) const
{
    QStringList out;
    for (int ch : channels)
        if (const Tile *t = tile(ch))
            out << t->cam.name;
    return out.join(QStringLiteral(", "));
}

void LiveView::onEach(const QList<int> &channels, const std::function<void(NvrHttp &, int)> &what, const std::function<void(const QList<int> &)> &done)
{
    runAsync(this, [channels, what] {
        QList<int> good;
        for (int ch : channels)
            try {
                const Device d = devices::of(ch);
                NvrHttp http(d.ep, d.cert);
                what(http, ch);
                good << ch;
            } catch (const bc::Error &) { // the others shall do it all the same
            }
        return good;
    }, done, [this, done](const QString &e) {
        emit message(e);
        done({});
    });
}

void LiveView::sure(const QString &title, const QString &question, const QString &more, const QString &button, const std::function<void()> &run)
{
    auto *box = new QMessageBox(QMessageBox::Warning, title, question, QMessageBox::Cancel, this);
    box->setInformativeText(more);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setObjectName(QStringLiteral("sureBox"));
    box->setTextFormat(Qt::PlainText);
    const QString yes = box->addButton(button, QMessageBox::AcceptRole)->text();
    box->setDefaultButton(QMessageBox::Cancel);
    connect(box, &QMessageBox::buttonClicked, this, [run, yes](QAbstractButton *b) {
        if (b->text() == yes)
            run();
    });
    box->open();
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
        onEach({ch}, [on](NvrHttp &h, int c) { deter::setLight(h, c, on); }, [this, ch, on](const QList<int> &good) {
            m_switching = false;
            if (good.isEmpty())
                emit message(tr("Couldn't switch the floodlight. Check the camera's connection."));
            else
                m_deter[ch].lit = on;
            updateTalk();
        });
    };
    updateDeter(); // the click has checked it already
    m_buttons.lightPin && withPin ? withPin(tr("PIN for the floodlight"), run) : run();
}

void LiveView::switchAllLights()
{
    updateDeter();
    if (!m_buttons.light || !m_buttons.allLights || m_switching)
        return;
    const auto all = withLight();
    const bool on = std::none_of(all.begin(), all.end(), [this](int c) { return m_deter.value(c).lit; });
    const auto run = [this, all, on] {
        m_switching = true;
        updateTalk();
        onEach(all, [on](NvrHttp &h, int c) { deter::setLight(h, c, on); }, [this, all, on](const QList<int> &good) {
            m_switching = false;
            for (int ch : good)
                m_deter[ch].lit = on;
            updateTalk();
            if (good.size() < all.size())
                emit message(tr("Only %1 of %2 floodlights responded. Check the others.").arg(good.size()).arg(all.size()));
        });
    };
    if ((m_buttons.allLightsPin || m_buttons.lightPin) && withPin) // not a way round the PIN of a single one
        withPin(tr("PIN for all floodlights"), run);
    else if (on)
        sure(tr("Turn on all floodlights?"), tr("Turn on %1 floodlights?").arg(all.size()), namesOf(all), tr("Turn on all"), run);
    else
        run();
}

void LiveView::sirens(const QList<int> &channels, bool on)
{
    onEach(channels, [on](NvrHttp &h, int c) { on ? deter::sound(h, c) : deter::hush(h, c); }, [this, channels, on](const QList<int> &good) {
        for (int ch : good)
            on ? void(m_sounding << ch) : void(m_sounding.remove(ch));
        if (on && !good.isEmpty())
            m_sirenOver->start(20000);
        updateTalk();
        if (good.size() < channels.size())
            emit message(channels.size() == 1 ? tr("Couldn't confirm that the siren responded. Check the camera.") : tr("Only %1 of %2 sirens responded. Check the others.").arg(good.size()).arg(channels.size()));
    });
}

void LiveView::askForSiren()
{
    const Tile *t = tile(m_single);
    if (!t)
        return;
    const int ch = devices::firstLens(m_single);
    if (m_sounding.contains(ch)) {
        sirens({ch}, false);
        return;
    }
    if (!m_buttons.siren)
        return;
    const auto run = [this, ch] { sirens({ch}, true); };
    if (m_buttons.sirenPin && withPin) // nobody types that by accident
        withPin(tr("PIN for the siren on %1").arg(t->cam.name), run);
    else
        sure(tr("Sound the siren?"), tr("Sound the siren on %1?").arg(t->cam.name), tr("It's loud, and everyone near the camera will hear it. It sounds three times, then stops on its own."), tr("Sound siren"), run);
}

void LiveView::askForAllSirens()
{
    updateDeter(); // the click has checked it already
    if (!m_sounding.isEmpty()) {
        sirens(m_sounding.values(), false);
        return;
    }
    const auto all = withSiren();
    if (!m_buttons.siren || !m_buttons.allSirens || all.isEmpty())
        return;
    const auto run = [this, all] { sirens(all, true); };
    if ((m_buttons.allSirensPin || m_buttons.sirenPin) && withPin)
        withPin(tr("PIN for all sirens"), run);
    else
        sure(tr("Sound all sirens?"), tr("Sound %1 sirens at the same time?").arg(all.size()), tr("%1. They're loud, and your neighbors will hear them too. Each one sounds three times, then stops on its own.").arg(namesOf(all)), tr("Sound all sirens"), run);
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

void LiveView::fitTo(QSizeF area)
{
    if (m_editor->isHidden() || area.isEmpty())
        return;
    m_editPages[m_editAt] = m_editor->tiles();
    m_editShape = area.width() / area.height();
    for (auto &p : m_editPages)
        p = layouts::refit(p, m_state.shapes, area);
    m_editor->setTiles(m_editPages[m_editAt]);
    sync();
    updateEditPanel();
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
    if (const Tile *t = tile(what.channel); !t || !t->cam.online || !inGroup(what.channel))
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
    if (!inGroup(m_focus)) // seen before the group was picked
        m_focus = -1;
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
    m_followText->setText(!t ? tr("No activity detected") : kinds ? QStringLiteral("%1: %2").arg(t->cam.name, Timeline::names(kinds)) : t->cam.name);
}

void LiveView::fillLayouts()
{
    m_layouts->clear();
    m_layouts->addItem(tr("Fit to video proportions"), layouts::key(Preset::Fitted));
    m_layouts->addItem(tr("Even grid"), layouts::key(Preset::Grid));
    m_layouts->addItem(tr("One large view"), layouts::key(Preset::OneLarge));
    m_layouts->addItem(tr("Two large views"), layouts::key(Preset::TwoLarge));
    if (m_tiles.size() > 1) {
        m_layouts->insertSeparator(m_layouts->count());
        for (int n : {1, 2, 4, 6, 9})
            if (n < m_tiles.size())
                m_layouts->addItem(n == 1 ? tr("Pages: 1 camera per page") : tr("Pages: %1 cameras per page").arg(n), layouts::pagesKey(n));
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

const CameraGroup *LiveView::groupNow() const
{
    if (m_state.current.startsWith(kCustom))
        return nullptr;
    const CameraGroup *g = groups::find(m_groups, m_state.group);
    return g && std::any_of(m_tiles.begin(), m_tiles.end(), [g](const Tile *t) { return g->cameras.contains(devices::firstLens(t->cam.channel)); }) ? g : nullptr;
}

bool LiveView::inGroup(int channel) const
{
    const CameraGroup *g = groupNow();
    return !g || g->cameras.contains(devices::firstLens(channel));
}

void LiveView::setGroups(const QList<CameraGroup> &all)
{
    m_groups = all;
    if (m_state.group && !groups::find(all, m_state.group)) {
        m_state.group = 0;
        save();
    }
    fillGroups();
    lookAgain();
    sync();
}

void LiveView::setGroup(int id)
{
    m_state.group = id;
    m_page = 0;
    fillGroups();
    save();
    lookAgain();
    sync();
}

void LiveView::fillGroups()
{
    QMenu *menu = m_groupButton->menu();
    menu->clear();
    const CameraGroup *now = groupNow();
    QList<Camera> cams;
    for (const Tile *t : std::as_const(m_tiles))
        cams << t->cam;
    const auto add = [&](const QString &text, int id) {
        QAction *a = menu->addAction(QString(text).replace(u'&', QStringLiteral("&&")));
        a->setData(id);
        a->setCheckable(true);
        a->setChecked(id == (now ? now->id : 0));
        connect(a, &QAction::triggered, this, [this, id] { setGroup(id); });
        return a;
    };
    add(tr("All cameras"), 0);
    menu->addSeparator();
    for (const CameraGroup &g : std::as_const(m_groups))
        add(g.name, g.id)->setEnabled(!groups::there(g, cams).isEmpty());
    menu->addSeparator();
    connect(menu->addAction(tr("Edit groups…")), &QAction::triggered, this, &LiveView::groupsWanted);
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
    fillGroups(); // a layout of one's own has none
    save();
    sync();
}

void LiveView::edit()
{
    if (m_single >= 0 || m_tiles.isEmpty())
        return;
    // One's own keeps its proportions. A new one gets those of the full screen, whatever the window looks like right now.
    const bool own = m_state.current.startsWith(kCustom) && m_state.find(m_state.current.mid(kCustom.size()));
    const QSizeF area = own ? QSizeF(page().size()) : screenArea(); // the editing tools take room, but must not change the proportions
    m_editWindow = m_canvas->size();
    m_editFrom = m_editPages = pages(area);
    m_editAt = qBound(0, m_page, int(m_editPages.size()) - 1);
    const auto from = m_editPages[m_editAt]; // as saved, whomever the large place follows right now
    m_editShape = area.width() / qMax(1.0, area.height());
    m_name->setText(m_state.current.startsWith(kCustom) ? m_state.current.mid(kCustom.size()) : freeName());
    m_editName = m_name->text();
    m_keepShape->setChecked(true); // every time: turned off, it is for this once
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

void LiveView::deleteLayout()
{
    if (!m_state.current.startsWith(kCustom)) // the ready-made ones stay
        return;
    const QString name = m_state.current.mid(kCustom.size());
    if (QMessageBox::question(this, tr("Delete layout"), tr("Delete the layout “%1”?").arg(name)) != QMessageBox::Yes)
        return;
    m_state.custom.removeIf([&](const Layout &l) { return l.name == name; });
    setLayoutKey(layouts::key(Preset::Fitted));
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
        && QMessageBox::question(this, tr("Replace layout"), tr("A layout called “%1” already exists. Replace it?").arg(name)) != QMessageBox::Yes)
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
