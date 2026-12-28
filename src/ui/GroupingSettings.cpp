// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "GroupingSettings.h"
#include "Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>

static QLabel *label(const QString &t, const char *kind = "muted")
{
    auto *l = new QLabel(t);
    l->setTextFormat(Qt::PlainText);
    l->setObjectName(QString::fromLatin1(kind));
    return l;
}

static QList<std::pair<int, QString>> kinds()
{
    return {{Detection::Person, GroupingSettings::tr("People")}, {Detection::Vehicle, GroupingSettings::tr("Vehicles")},
            {Detection::Animal, GroupingSettings::tr("Animals")}, {Detection::Motion, GroupingSettings::tr("Motion")}};
}

GroupingSettings::GroupingSettings(const alerts::Grouping &how, QWidget *parent) : QWidget(parent), m_how(how)
{
    auto *all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(10);
    m_on = new QCheckBox(tr("Group repeated alerts"));
    m_on->setObjectName(QStringLiteral("grouping"));
    all->addWidget(m_on);
    m_details = new QWidget;
    all->addWidget(m_details);
    auto *box = new QVBoxLayout(m_details);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(10);

    auto *line = new QHBoxLayout;
    line->setSpacing(22);
    for (const auto &[kind, name] : kinds()) {
        auto *b = m_all[kind] = new QCheckBox(name);
        b->setAccessibleName(tr("Group repeated alerts: %1").arg(name));
        connect(b, &QCheckBox::clicked, this, [this, k = kind](bool on) {
            m_how.kinds = on ? m_how.kinds | k : m_how.kinds & ~k;
            change();
        });
        line->addWidget(b);
    }
    line->addStretch();
    box->addLayout(line);

    m_pause = new QComboBox;
    m_pause->setObjectName(QStringLiteral("groupingPause"));
    m_pause->setAccessibleName(tr("Start a new row after a break of"));
    m_pause->setFocusPolicy(Qt::StrongFocus);
    m_pause->installEventFilter(this);
    const auto minutes = [](int m) { return m == 1 ? tr("1 minute") : m == 60 ? tr("1 hour") : tr("%1 minutes").arg(m); };
    for (int m : {1, 2, 5, 10, 30, 60})
        m_pause->addItem(minutes(m), m);
    if (m_pause->findData(m_how.pause) < 0)
        m_pause->addItem(minutes(m_how.pause), m_how.pause);
    connect(m_pause, &QComboBox::activated, this, [this] {
        m_how.pause = m_pause->currentData().toInt();
        change();
    });
    line = new QHBoxLayout;
    line->addWidget(label(tr("Start a new row after a break of")));
    line->addWidget(m_pause);
    line->addStretch();
    box->addLayout(line);

    m_advanced = new QPushButton(tr("Advanced: choose for each camera"));
    m_advanced->setObjectName(QStringLiteral("groupingAdvanced"));
    m_advanced->setCheckable(true);
    connect(m_advanced, &QPushButton::clicked, this, [this](bool on) {
        setOpen(on);
        if (on)
            QTimer::singleShot(0, this, [this] { // once it has its size
                for (QWidget *w = parentWidget(); w; w = w->parentWidget())
                    if (auto *area = qobject_cast<QScrollArea *>(w)) {
                        area->ensureWidgetVisible(m_more, 0, 20);
                        area->ensureWidgetVisible(m_advanced, 0, 20); // with many cameras, rather the first ones
                        break;
                    }
            });
    });
    m_note = label({});
    line = new QHBoxLayout;
    line->setSpacing(12);
    line->addWidget(m_advanced);
    line->addWidget(m_note);
    line->addStretch();
    box->addLayout(line);
    m_more = new QWidget;
    box->addWidget(m_more);
    auto *more = new QVBoxLayout(m_more);
    more->setContentsMargins(0, 0, 0, 0);
    more->setSpacing(10);
    m_resetAll = new QPushButton(tr("Reset all cameras"));
    m_resetAll->setObjectName(QStringLiteral("groupingResetAll"));
    more->addWidget(m_resetAll, 0, Qt::AlignLeft);
    connect(m_resetAll, &QPushButton::clicked, this, [this] {
        m_how.cameras.clear();
        change();
    });
    connect(m_on, &QCheckBox::clicked, this, [this](bool on) {
        m_how.on = on;
        change();
    });
    fill();
    setOpen(false);
}

bool GroupingSettings::eventFilter(QObject *, QEvent *e) // scrolling past must not change it
{
    if (e->type() != QEvent::Wheel)
        return false;
    e->ignore();
    return true;
}

void GroupingSettings::setCameras(const QList<Camera> &cams, const QHash<int, int> &able)
{
    m_cams = cams;
    m_able = able;
    fill();
}

void GroupingSettings::setOpen(bool on)
{
    m_advanced->setChecked(on);
    m_advanced->setIcon(theme::icon(on ? QStringLiteral("down") : QStringLiteral("right")));
    m_advanced->setAccessibleDescription(on ? tr("open") : tr("closed"));
    m_more->setVisible(on);
}

void GroupingSettings::put(int channel, int kind, bool on)
{
    const int had = m_how.of(channel), now = on ? had | kind : had & ~kind;
    // Only what the camera has a box for counts, or it could never be the same again.
    int offered = 0;
    for (const auto &[k, name] : kinds())
        offered |= box(channel, k) ? k : 0;
    if ((now & offered) == (m_how.kinds & offered))
        m_how.cameras.remove(channel);
    else
        m_how.cameras[channel] = now;
    change();
}

void GroupingSettings::change()
{
    showChoices();
    emit changed(m_how);
}

QString GroupingSettings::note() const
{
    const auto n = std::ranges::count_if(m_cams, [this](const Camera &c) { return m_how.cameras.contains(c.channel); });
    return n == 0 ? QString() : n == 1 ? tr("1 camera has its own choices") : tr("%1 cameras have their own choices").arg(n);
}

void GroupingSettings::showChoices()
{
    m_on->setChecked(m_how.on);
    m_details->setEnabled(m_how.on);
    m_pause->setCurrentIndex(m_pause->findData(m_how.pause));
    for (const auto &[kind, name] : kinds())
        m_all[kind]->setChecked(m_how.kinds & kind);
    for (auto i = m_boxes.cbegin(); i != m_boxes.cend(); ++i)
        i.value()->setChecked(m_how.of(i.key().first) & i.key().second);
    for (const Camera &c : std::as_const(m_cams)) {
        const bool own = m_how.cameras.contains(c.channel);
        if (!own && m_resets[c.channel]->hasFocus()) // it goes away; the next Tab goes on from here
            for (const auto &[kind, name] : kinds())
                if (auto *b = box(c.channel, kind))
                    b->setFocus();
        m_resets[c.channel]->setVisible(own);
        m_same[c.channel]->setVisible(!own);
    }
    m_resetAll->setEnabled(!m_how.cameras.isEmpty());
    m_note->setText(note());
    m_advanced->setEnabled(!m_cams.isEmpty());
}

void GroupingSettings::fill()
{
    delete m_table;
    m_boxes.clear();
    m_resets.clear();
    m_same.clear();
    m_table = new QWidget;
    auto *grid = new QGridLayout(m_table);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(22);
    grid->setVerticalSpacing(4);
    int column = 1, row = 1;
    for (const auto &[kind, name] : kinds())
        grid->addWidget(label(name), 0, column++, Qt::AlignHCenter);
    bool blind = false;
    for (const Camera &c : std::as_const(m_cams)) { // also those that are offline: what they saw before is still in the lists
        const int ch = c.channel;
        grid->addWidget(label(c.name, "name"), row, 0);
        column = 1;
        for (const auto &[kind, name] : kinds()) {
            const int at = column++;
            if (kind != Detection::Motion && m_able.contains(ch) && !(m_able.value(ch) & kind)) {
                blind = true;
                auto *none = label(QStringLiteral("–"));
                none->setToolTip(theme::tip(tr("%1 can't detect this type of activity").arg(c.name)));
                grid->addWidget(none, row, at, Qt::AlignHCenter);
                continue;
            }
            auto *b = m_boxes[{ch, kind}] = new QCheckBox;
            b->setAccessibleName(QStringLiteral("%1: %2").arg(c.name, name));
            connect(b, &QCheckBox::clicked, this, [this, ch, k = kind](bool on) { put(ch, k, on); });
            grid->addWidget(b, row, at, Qt::AlignHCenter);
        }
        auto *back = m_resets[ch] = new QPushButton(tr("Reset"));
        back->setAccessibleName(tr("Reset %1").arg(c.name));
        back->setToolTip(theme::tip(tr("Use the choices above again")));
        connect(back, &QPushButton::clicked, this, [this, ch] {
            m_how.cameras.remove(ch);
            change();
        });
        grid->addWidget(back, row, 5, Qt::AlignLeft | Qt::AlignVCenter);
        grid->addWidget(m_same[ch] = label(tr("Same as above")), row, 5, Qt::AlignLeft | Qt::AlignVCenter);
        grid->setRowMinimumHeight(row++, back->sizeHint().height()); // so nothing moves when it comes
    }
    if (blind) {
        auto *l = label(tr("A dash (–) means the camera can't detect that type of activity."));
        l->setWordWrap(true);
        grid->addWidget(l, row, 0, 1, 7);
    }
    grid->setColumnStretch(6, 1);
    static_cast<QVBoxLayout *>(m_more->layout())->insertWidget(0, m_table);
    showChoices();
}
