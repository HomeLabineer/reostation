// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "CameraPick.h"
#include "Devices.h"
#include "Theme.h"
#include "Timeline.h"

#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QStyleOptionToolButton>
#include <QStylePainter>

// A menu of check boxes that stays open while they are clicked.
class Checklist : public QMenu
{
public:
    using QMenu::QMenu;

protected:
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        QAction *a = actionAt(e->position().toPoint());
        a && a->isCheckable() && a->isEnabled() ? a->trigger() : QMenu::mouseReleaseEvent(e);
    }
    void keyPressEvent(QKeyEvent *e) override
    {
        QAction *a = activeAction();
        a && a->isCheckable() && (e->key() == Qt::Key_Space || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) ? a->trigger() : QMenu::keyPressEvent(e);
    }
};

// What an entry stands for: a camera by its number, a group counted down from Groups, or one of these. See also CameraPick::Kinds.
enum { Everyone = -1, SaveGroup = -2, EditGroups = -3, OnScreen = -4, Grouped = -5, Groups = -10 };

// A second lens goes with its camera.
static QSet<int> firstLenses(const QSet<int> &cameras)
{
    QSet<int> out;
    for (int ch : cameras)
        out << devices::firstLens(ch);
    return out;
}

static QString plain(QString t) { return t.replace(u'&', QStringLiteral("&&")); } // no keyboard shortcut

// On: filled. Off: an empty ring, so it isn't only another colour.
static void light(QPainter &p, QPointF at, double r, int kind, bool on, QColor off)
{
    off.setAlphaF(0.6f);
    p.setPen(on ? QPen(Qt::NoPen) : QPen(off, r * 0.3));
    p.setBrush(on ? QBrush(Timeline::colour(kind)) : QBrush(Qt::NoBrush));
    p.drawEllipse(at, on ? r : r * 0.85, on ? r : r * 0.85);
}

static QIcon light(int kind, bool on, const QColor &off)
{
    QPixmap out(48, 48);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);
    light(p, {24, 24}, 13, kind, on, off);
    return out;
}

CameraPick::CameraPick(const QString &name, QWidget *parent) : QToolButton(parent)
{
    m_menu = new Checklist(this);
    m_menu->setObjectName(name);
    setObjectName(name + QStringLiteral("Button"));
    setIcon(theme::icon(QStringLiteral("camera"), this));
    setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    setPopupMode(QToolButton::InstantPopup);
    setMenu(m_menu);
    setFocusPolicy(Qt::TabFocus);
    setProperty("chip", true);
}

QSet<int> CameraPick::known(const QSet<int> &chosen, const QList<Camera> &cams)
{
    QSet<int> out;
    for (const Camera &c : cams)
        if (chosen.contains(c.channel))
            out << c.channel;
    return out.size() == cams.size() ? QSet<int>() : out;
}

QSet<int> CameraPick::toggled(const QSet<int> &chosen, const QList<Camera> &cams, int channel)
{
    auto some = known(chosen, cams).isEmpty() ? QSet<int>() : chosen; // with those of a recorder that is off just now
    if (!some.remove(channel))
        some << channel;
    return known(some, cams).isEmpty() ? QSet<int>() : some;
}

void CameraPick::offerKinds(const QList<std::pair<int, QString>> &kinds)
{
    m_kinds = kinds;
    setIcon({}); // the lights say enough, and it is narrow
    setToolButtonStyle(Qt::ToolButtonTextOnly);
}

void CameraPick::setKinds(int on)
{
    m_on = on;
    for (QAction *a : m_menu->actions())
        if (const int kind = a->data().toInt() - Kinds; !a->isSeparator() && kind > 0) {
            a->setChecked(m_on & kind);
            a->setIcon(light(kind, m_on & kind, theme::of(this).muted));
        }
    say();
    update();
}

void CameraPick::setGrouped(bool on)
{
    m_grouped = on;
    for (QAction *a : m_menu->actions())
        if (!a->isSeparator() && a->data().toInt() == Grouped)
            a->setChecked(on);
}

// For whoever can't tell the lights apart.
void CameraPick::say()
{
    QStringList on;
    for (const auto &[kind, name] : std::as_const(m_kinds))
        if (m_on & kind)
            on << name;
    const QString kinds = m_kinds.isEmpty() ? QString() : tr("Showing: %1").arg(on.isEmpty() ? tr("nothing") : on.join(QStringLiteral(", ")));
    setToolTip(theme::tip(kinds.isEmpty() ? m_whose : kinds + u'\n' + m_whose));
    setAccessibleName(kinds.isEmpty() ? QStringLiteral("%1. %2").arg(m_what, m_whose) : QStringLiteral("%1. %2. %3").arg(m_what, kinds, m_whose));
}

// With lights: whose on the left, as much of it as fits, and the lights on the right.
void CameraPick::paintEvent(QPaintEvent *e)
{
    if (m_kinds.isEmpty()) {
        QToolButton::paintEvent(e);
        return;
    }
    QStylePainter p(this);
    QStyleOptionToolButton o;
    initStyleOption(&o);
    o.text.clear();
    p.drawComplexControl(QStyle::CC_ToolButton, o);
    p.setRenderHint(QPainter::Antialiasing);
    const double first = width() - 14 - 12.0 * double(m_kinds.size() - 1);
    const auto &c = theme::of(this);
    p.setPen(c.text);
    const QString arrow = QStringLiteral("  ▾");
    const int room = int(first) - 12 - 12 - fontMetrics().horizontalAdvance(arrow);
    p.drawText(QRect(12, 0, int(first), height()), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, fontMetrics().elidedText(m_what, Qt::ElideRight, room) + arrow);
    double x = first;
    for (const auto &[kind, name] : std::as_const(m_kinds)) {
        light(p, {x, height() / 2.0}, 4, kind, m_on & kind, c.muted);
        x += 12;
    }
}

void CameraPick::changeEvent(QEvent *e)
{
    QToolButton::changeEvent(e);
    if (e->type() == QEvent::StyleChange && !m_kinds.isEmpty()) // the lights in the menu are pictures
        setKinds(m_on);
}

void CameraPick::pick(int what)
{
    if (what >= Kinds) {
        const int kind = what - Kinds;
        setKinds(m_on ^ kind);
        emit kindToggled(kind, m_on & kind);
    } else if (what >= 0 && m_exact) {
        emit toggleWanted(what);
    } else if (what >= 0) {
        emit chosen(toggled(m_onScreen ? QSet<int>() : m_chosen, m_cams, what));
    } else if (what == Everyone) {
        emit chosen({});
    } else if (what == Grouped) {
        setGrouped(!m_grouped);
        emit groupedToggled(m_grouped);
    } else if (what == OnScreen) {
        emit onScreenChosen();
    } else if (what == SaveGroup) {
        emit groupWanted(firstLenses(m_chosen), groups::named(m_groups, m_picked) ? m_picked : QString());
    } else if (what == EditGroups) {
        emit groupsWanted();
    } else if (const CameraGroup *g = groups::find(m_groups, Groups - what)) {
        m_picked = g->name;
        emit chosen(QSet<int>(g->cameras)); // choosing may change the list
    }
}

void CameraPick::fill(const QList<Camera> &cams, const QList<CameraGroup> &all, const QSet<int> &channels, bool onScreen)
{
    m_cams = cams;
    m_groups = all;
    m_chosen = channels;
    m_onScreen = onScreen && m_offers;
    auto some = m_onScreen ? QSet<int>() : known(m_chosen, m_cams);
    if (m_exact)
        for (const Camera &c : std::as_const(m_cams))
            if (m_chosen.contains(c.channel))
                some << c.channel;
    const bool every = !m_onScreen && (m_exact ? some.size() == m_cams.size() : some.isEmpty());
    QStringList names;
    for (const Camera &c : std::as_const(m_cams))
        if (some.contains(c.channel))
            names << c.name;
    const CameraGroup *group = nullptr;
    for (const CameraGroup &g : std::as_const(m_groups))
        if (!group && !every && !some.isEmpty() && groups::there(g, m_cams) == firstLenses(some))
            group = &g;
    const QString what = m_onScreen ? tr("Cameras on screen") : every ? tr("All cameras") : group ? group->name : names.size() == 1 ? names.first() : tr("%1 cameras").arg(names.size());
    setText(plain(fontMetrics().elidedText(what, Qt::ElideRight, m_kinds.isEmpty() ? 150 : 100)) + QStringLiteral("  ▾"));
    m_what = what;
    m_whose = names.size() > 1 ? (m_exact ? tr("On screen: %1") : tr("Events from: %1")).arg(names.join(QStringLiteral(", "))) : m_exact ? tr("Choose which cameras to show") : tr("Choose which cameras to show events from");
    say();
    // The menu can be open while this runs, so its entries stay unless the cameras are others now.
    QList<int> now;
    for (const auto &[kind, name] : std::as_const(m_kinds))
        now << Kinds + kind;
    const qsizetype grouped = now.size();
    if (m_groupable)
        now << Grouped;
    const qsizetype whose = now.size();
    if (m_offers)
        now << OnScreen;
    now << Everyone;
    const qsizetype first = now.size();
    for (const CameraGroup &g : std::as_const(m_groups))
        now << Groups - g.id;
    const qsizetype cameras = now.size();
    for (const Camera &c : std::as_const(m_cams))
        now << c.channel;
    const qsizetype tools = now.size();
    now << SaveGroup;
    if (!m_groups.isEmpty())
        now << EditGroups;
    QList<int> before;
    for (const QAction *a : m_menu->actions())
        if (!a->isSeparator())
            before << a->data().toInt();
    if (now != before) {
        m_menu->clear();
        for (qsizetype i = 0; i < now.size(); ++i) {
            if ((i > 0 && (i == grouped || i == whose)) || i == first || i == cameras || i == tools)
                m_menu->addSeparator(); // two in a row look like one
            const int entry = now[i];
            auto *a = m_menu->addAction(QString());
            a->setCheckable(entry >= 0 || entry == Everyone || entry == OnScreen || entry == Grouped || entry <= Groups);
            a->setData(entry);
            connect(a, &QAction::triggered, this, [this, entry] { pick(entry); });
        }
    }
    for (QAction *a : m_menu->actions()) {
        if (a->isSeparator())
            continue;
        const int entry = a->data().toInt();
        if (entry >= Kinds) {
            for (const auto &[kind, name] : std::as_const(m_kinds))
                if (entry == Kinds + kind) {
                    a->setText(name);
                    a->setIcon(light(kind, m_on & kind, theme::of(this).muted)); // in the place of the check mark
                }
            a->setChecked(m_on & (entry - Kinds));
        } else if (entry == Grouped) {
            a->setText(tr("Group repeated alerts"));
            a->setChecked(m_grouped);
        } else if (entry == OnScreen) {
            a->setText(tr("Cameras on screen"));
            a->setChecked(m_onScreen);
        } else if (entry == Everyone) {
            a->setText(tr("All cameras"));
            a->setChecked(every);
        } else if (entry == SaveGroup) {
            a->setText(tr("Save as group…"));
            a->setEnabled(!every && !some.isEmpty());
            a->setToolTip(tr("Choose some of the cameras first"));
        } else if (entry == EditGroups) {
            a->setText(tr("Edit groups…"));
        } else if (entry <= Groups) {
            const CameraGroup *g = groups::find(m_groups, Groups - entry);
            a->setText(plain(g->name));
            a->setChecked(group && group->id == g->id);
            a->setEnabled(!groups::there(*g, m_cams).isEmpty());
        } else {
            a->setChecked(some.contains(entry));
            for (const Camera &c : std::as_const(m_cams))
                if (c.channel == entry)
                    a->setText(plain(c.online ? c.name : tr("%1 (offline)").arg(c.name)));
        }
    }
}
