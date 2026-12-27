// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "AlertSettings.h"
#include "Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimeEdit>

static QLabel *label(const QString &t, const char *kind = "muted")
{
    auto *l = new QLabel(t);
    l->setTextFormat(Qt::PlainText);
    l->setObjectName(QString::fromLatin1(kind));
    return l;
}

AlertSettings::AlertSettings(const alerts::Rules &rules, QWidget *parent) : QWidget(parent), m_rules(rules)
{
    auto *all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(10);
    m_on = new QCheckBox(tr("Alert me when a camera detects activity"));
    all->addWidget(m_on);
    m_details = new QWidget;
    auto *box = new QVBoxLayout(m_details);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(10);
    all->addWidget(m_details);

    auto *line = new QHBoxLayout;
    line->addWidget(label(tr("Repeat alerts for the same activity on one camera at most once every")));
    m_gap = new QComboBox;
    m_gap->setAccessibleName(tr("Time between alerts"));
    for (int s : {30, 60, 120, 300, 900, 1800, 3600})
        m_gap->addItem(s < 60 ? tr("%1 seconds").arg(s) : s == 60 ? tr("minute") : s == 3600 ? tr("hour") : tr("%1 minutes").arg(s / 60), s);
    line->addWidget(m_gap);
    line->addStretch();
    box->addLayout(line);

    line = new QHBoxLayout;
    m_quiet = new QCheckBox(tr("No alerts from"));
    m_from = new QTimeEdit;
    m_to = new QTimeEdit;
    line->addWidget(m_quiet);
    line->addWidget(m_from);
    line->addWidget(label(tr("to")));
    line->addWidget(m_to);
    line->addStretch();
    auto *example = new QPushButton(tr("Show a sample alert"));
    line->addWidget(example);
    box->addLayout(line);
    m_from->setAccessibleName(tr("Quiet hours start"));
    m_to->setAccessibleName(tr("Quiet hours end"));
    for (QTimeEdit *t : {m_from, m_to})
        t->setDisplayFormat(QStringLiteral("HH:mm"));
    // Scrolling past must not change them.
    for (QWidget *w : std::initializer_list<QWidget *>{m_gap, m_from, m_to}) {
        w->setFocusPolicy(Qt::StrongFocus);
        w->installEventFilter(this);
    }
    m_special = new QCheckBox(tr("Include packages, and any lines or zones set up on a camera"));
    box->insertWidget(0, m_special);
    connect(m_special, &QCheckBox::clicked, this, [this](bool on) {
        m_rules.special = on;
        emit changed(m_rules);
    });
    connect(example, &QPushButton::clicked, this, &AlertSettings::tryRequested);
    connect(m_on, &QCheckBox::clicked, this, [this](bool on) {
        m_rules.on = on;
        enable();
        emit changed(m_rules);
    });
    connect(m_quiet, &QCheckBox::clicked, this, [this](bool on) {
        m_rules.quiet = on;
        enable();
        emit changed(m_rules);
    });
    connect(m_gap, &QComboBox::activated, this, [this] {
        m_rules.gap = m_gap->currentData().toInt();
        emit changed(m_rules);
    });
    connect(m_from, &QTimeEdit::timeChanged, this, [this](const QTime &t) {
        m_rules.from = t;
        emit changed(m_rules);
    });
    connect(m_to, &QTimeEdit::timeChanged, this, [this](const QTime &t) {
        m_rules.to = t;
        emit changed(m_rules);
    });
    setRules(rules);
}

bool AlertSettings::eventFilter(QObject *, QEvent *e)
{
    if (e->type() != QEvent::Wheel)
        return false;
    e->ignore();
    return true;
}

void AlertSettings::setRules(const alerts::Rules &rules)
{
    m_rules = rules;
    const QSignalBlocker a(m_from), b(m_to);
    m_on->setChecked(rules.on);
    m_quiet->setChecked(rules.quiet);
    m_special->setChecked(rules.special);
    if (m_gap->findData(rules.gap) < 0)
        m_gap->addItem(tr("%1 seconds").arg(rules.gap), rules.gap);
    m_gap->setCurrentIndex(m_gap->findData(rules.gap));
    m_from->setTime(rules.from);
    m_to->setTime(rules.to);
    fill();
}

void AlertSettings::setCameras(const QList<Camera> &cams, const QHash<int, int> &able)
{
    m_cams = cams;
    m_able = able;
    fill();
}

void AlertSettings::fill()
{
    delete m_table;
    m_boxes.clear();
    m_table = new QWidget;
    auto *grid = new QGridLayout(m_table);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(22);
    grid->setVerticalSpacing(8);
    const std::pair<int, QString> kinds[] = {{Detection::Person, tr("People")}, {Detection::Vehicle, tr("Vehicles")},
                                             {Detection::Animal, tr("Animals")}, {Detection::Motion, tr("Any motion")}};
    int column = 1, row = 1;
    for (const auto &k : kinds)
        grid->addWidget(label(k.second), 0, column++, Qt::AlignHCenter);
    bool blind = false;
    for (const Camera &c : std::as_const(m_cams)) {
        if (!c.online)
            continue;
        grid->addWidget(label(c.name, "name"), row, 0);
        column = 1;
        for (const auto &[kind, name] : kinds) {
            const int at = column++;
            const bool can = kind == Detection::Motion || !m_able.contains(c.channel) || (m_able.value(c.channel) & kind);
            if (!can) {
                blind = true;
                auto *none = label(QStringLiteral("–"));
                none->setToolTip(theme::tip(tr("%1 can't detect this type of activity").arg(c.name)));
                grid->addWidget(none, row, at, Qt::AlignHCenter);
                continue;
            }
            auto *b = new QCheckBox;
            b->setAccessibleName(QStringLiteral("%1: %2").arg(c.name, name));
            b->setChecked(m_rules.wanted(c.channel) & kind);
            connect(b, &QCheckBox::clicked, this, [this, ch = c.channel, k = kind](bool on) {
                m_rules.kinds[ch] = on ? m_rules.wanted(ch) | k : m_rules.wanted(ch) & ~k;
                emit changed(m_rules);
            });
            grid->addWidget(b, row, at, Qt::AlignHCenter);
            m_boxes[{c.channel, kind}] = b;
        }
        ++row;
    }
    if (blind) {
        auto *l = label(tr("A dash (–) means the camera can't detect that type of activity. Any motion works on every camera, but wind and rain can trigger it too."));
        l->setWordWrap(true);
        grid->addWidget(l, row, 0, 1, 6);
    }
    grid->setColumnStretch(5, 1);
    static_cast<QVBoxLayout *>(m_details->layout())->insertWidget(0, m_table);
    enable();
}

void AlertSettings::enable()
{
    m_details->setEnabled(m_rules.on);
    m_from->setEnabled(m_rules.on && m_rules.quiet);
    m_to->setEnabled(m_rules.on && m_rules.quiet);
}
