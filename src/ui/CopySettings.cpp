// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "CopySettings.h"
#include "Async.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

using device::Field;

static QString shown(const Field &f)
{
    switch (f.kind) {
    case Field::Switch:
        return f.value.toInt() || f.value.toBool() ? CopySettings::tr("On") : CopySettings::tr("Off");
    case Field::Choice:
        for (const auto &c : f.choices)
            if (c.first == f.value)
                return c.second;
        return f.value.toString();
    case Field::Hours: {
        const QString h = f.value.toString();
        return h.isEmpty() ? CopySettings::tr("Never") : h == u"0-24" ? CopySettings::tr("All day") : h.size() > 5 || h == u"days" ? CopySettings::tr("Custom daily schedule")
            : QStringLiteral("%1:00–%2:00").arg(h.section(u'-', 0, 0), h.section(u'-', 1));
    }
    default:
        return QString::number(f.value.toInt());
    }
}

static QLabel *text(const QString &t, const char *kind)
{
    auto *l = new QLabel(t);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    l->setObjectName(QString::fromLatin1(kind));
    return l;
}

static QString amp(const QString &t) { return QString(t).replace(u'&', QStringLiteral("&&")); } // no shortcut

CopySettings::CopySettings(const Camera &from, const device::Page &page, const QList<Camera> &others, QWidget *parent) : QDialog(parent), m_from(from)
{
    setWindowTitle(tr("Copy settings"));
    resize(860, 620);
    const auto column = [](QWidget *&body) {
        body = new QWidget;
        body->setObjectName(QStringLiteral("scrollBody"));
        auto *box = new QVBoxLayout(body);
        box->setContentsMargins(4, 4, 12, 4);
        box->setSpacing(6);
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->viewport()->setAutoFillBackground(false);
        scroll->setWidget(body);
        return std::pair(box, scroll);
    };
    const auto [left, leftScroll] = column(m_left);
    const auto [right, rightScroll] = column(m_right);

    QString title;
    for (const auto &g : page.groups)
        for (const Field &f : g.fields) {
            // One that can't be copied to a camera just like this can't be copied at all.
            if (!device::accepts(g, f, g, f))
                continue;
            if (g.title != title) {
                if (!title.isEmpty())
                    left->addSpacing(8);
                title = g.title;
                left->addWidget(text(title, "title"));
            }
            auto *line = new QHBoxLayout;
            auto *box = new QCheckBox(amp(f.label));
            box->setObjectName(g.command + g.aiType + u'.' + f.path);
            box->setAccessibleName(f.label);
            auto *value = new QLabel(shown(f));
            value->setObjectName(QStringLiteral("muted"));
            line->addWidget(box, 1);
            line->addWidget(value);
            left->addLayout(line);
            m_settings << Setting{g, f, box};
            connect(box, &QCheckBox::toggled, this, [this] { look(); });
        }
    left->addStretch();

    for (const Camera &c : others) {
        if (c.channel == from.channel || devices::secondLens(c.channel))
            continue;
        const Device d = devices::of(c.channel);
        auto *box = new QCheckBox(amp(devices::all().size() > 1 && !d.single ? QStringLiteral("%1  ·  %2").arg(c.name, d.name) : c.name));
        box->setObjectName(QStringLiteral("to%1").arg(c.channel));
        box->setAccessibleName(c.name);
        auto *note = text({}, "muted");
        note->setContentsMargins(24, 0, 0, 6);
        note->hide();
        right->addWidget(box);
        right->addWidget(note);
        m_targets << Target{c, box, note, {}, {}, {}, {}};
        connect(box, &QCheckBox::toggled, this, [this] { look(); });
    }
    right->addStretch();

    auto *columns = new QHBoxLayout;
    columns->setSpacing(18);
    const auto side = [&](const QString &heading, QWidget *what, int share) {
        auto *box = new QVBoxLayout;
        box->addWidget(text(heading, "heading"));
        box->addWidget(what, 1);
        columns->addLayout(box, share);
    };
    side(tr("From %1").arg(from.name), leftScroll, 3);
    side(tr("To"), rightScroll, 2);
    m_status = text({}, "muted");
    auto *buttons = new QDialogButtonBox;
    m_close = buttons->addButton(QDialogButtonBox::Cancel);
    m_go = buttons->addButton(tr("Copy"), QDialogButtonBox::ActionRole);
    m_go->setObjectName(QStringLiteral("copy"));
    m_go->setProperty("primary", true);
    m_go->setAutoDefault(false); // not by Enter, it changes other cameras
    connect(m_go, &QPushButton::clicked, this, &CopySettings::start);
    connect(buttons, &QDialogButtonBox::rejected, this, &CopySettings::reject);
    auto *all = new QVBoxLayout(this);
    all->setContentsMargins(20, 18, 20, 18);
    all->setSpacing(12);
    all->addLayout(columns, 1);
    all->addWidget(m_status);
    all->addWidget(buttons);
    refresh();
}

QList<const CopySettings::Setting *> CopySettings::chosen() const
{
    QList<const Setting *> out;
    for (const Setting &s : m_settings)
        if (s.box->isChecked())
            out << &s;
    return out;
}

device::Place CopySettings::place(const Target &t, const Setting &s) const
{
    const auto page = t.read.constFind(device::idOf(s.group));
    if (page == t.read.constEnd())
        return {};
    const device::Place p = device::counterpart(*page, s.group, s.field);
    return p.field && device::accepts(s.group, s.field, *p.group, *p.field) ? p : device::Place();
}

void CopySettings::look()
{
    refresh();
    if (m_looking || m_copying || m_over)
        return;
    // One recorder at a time, and only for what is ticked. Asking could wake a battery camera, so those
    // are asked once they are ticked themselves.
    QSet<QString> ids;
    for (const Setting *s : chosen())
        ids << device::idOf(s->group);
    struct Ask {
        int channel;
        QSet<QString> ids;
    };
    QList<Ask> asks;
    int number = -1;
    for (Target &t : m_targets) {
        if (!t.cam.online || !t.error.isEmpty() || (t.cam.battery && !t.box->isChecked()) || (number >= 0 && devices::numberOf(t.cam.channel) != number))
            continue;
        QSet<QString> missing = ids;
        for (auto i = t.read.keyBegin(); i != t.read.keyEnd(); ++i)
            missing.remove(*i);
        if (missing.isEmpty())
            continue;
        number = devices::numberOf(t.cam.channel);
        t.asked = missing;
        asks << Ask{t.cam.channel, missing};
    }
    if (asks.isEmpty())
        return;
    m_looking = true;
    struct Got {
        QHash<int, device::Page> pages;
        QString error;
    };
    runAsync(this, [asks, d = devices::get(number)] {
        Got got;
        try {
            NvrHttp http(d.ep, d.cert);
            const QJsonArray abilities = http.allAbilities();
            for (const Ask &a : asks)
                got.pages[a.channel] = device::load(http, a.channel, a.channel, d.single, a.ids, abilities.at(devices::wire(a.channel)).toObject());
        } catch (const bc::Error &e) {
            got.error = QString::fromUtf8(e.what());
        }
        return got;
    }, [this, asks](const Got &got) {
        m_looking = false;
        for (const Ask &a : asks)
            for (Target &t : m_targets) {
                if (t.cam.channel != a.channel)
                    continue;
                t.asked.clear();
                if (!got.pages.contains(a.channel)) {
                    t.error = got.error;
                    continue;
                }
                for (const QString &id : a.ids) {
                    device::Page one; // also when it has none of it
                    for (const auto &g : got.pages[a.channel].groups)
                        if (device::idOf(g) == id)
                            one.groups << g;
                    t.read[id] = one;
                }
            }
        look(); // the next recorder, or what was ticked meanwhile
    }, [this](const QString &) { m_looking = false; });
    refresh();
}

void CopySettings::refresh()
{
    if (m_copying || m_over)
        return;
    const auto all = chosen();
    int cameras = 0;
    bool waiting = false;
    for (Target &t : m_targets) {
        QString note;
        bool can = t.cam.online && t.error.isEmpty();
        if (!t.cam.online) {
            note = tr("Offline");
        } else if (!t.error.isEmpty()) {
            note = tr("Couldn't check. %1").arg(t.error);
        } else if (!all.isEmpty()) {
            QStringList skips;
            int fits = 0, same = 0, open = 0;
            for (const Setting *s : all) {
                if (!t.read.contains(device::idOf(s->group))) {
                    ++open;
                } else if (const auto p = place(t, *s); p.field) {
                    ++fits;
                    same += device::carried(s->field, *p.field) == p.field->value;
                } else {
                    skips << (s->group.title == s->field.label ? s->field.label : QStringLiteral("%1: %2").arg(s->group.title, s->field.label));
                }
            }
            if (open) {
                note = t.cam.battery && !t.box->isChecked() ? tr("Battery camera. It's checked once you select it.") : tr("Checking…");
                can = t.cam.battery || t.box->isChecked();
                waiting |= t.box->isChecked();
            } else if (!fits) {
                can = false;
                note = tr("Can't take this: %1").arg(skips.join(QStringLiteral(", ")));
            } else if (!skips.isEmpty()) {
                note = tr("Will skip: %1").arg(skips.join(QStringLiteral(", ")));
            } else if (same == fits) {
                note = tr("Already the same");
            }
        }
        // What it can't take now stays ticked for the settings that come next, but doesn't count.
        t.box->setEnabled(can);
        t.note->setText(note);
        t.note->setVisible(!note.isEmpty());
        cameras += can && t.box->isChecked();
    }
    m_go->setEnabled(!all.isEmpty() && cameras && !waiting);
    m_status->setText(all.isEmpty() ? tr("Select the settings to copy. A camera's name, zones, privacy masks and video sizes can't be copied.")
                      : !cameras    ? tr("Select the cameras to copy to.")
                      : waiting     ? tr("Checking the selected cameras…")
                                    : tr("This changes the selected cameras right away. You can't undo it."));
}

void CopySettings::start()
{
    m_queue.clear();
    const auto all = chosen();
    QMap<QString, QStringList> risks;
    for (int i = 0; i < m_targets.size(); ++i) {
        const Target &t = m_targets[i];
        if (!t.box->isChecked() || !t.box->isEnabled())
            continue;
        m_queue << i;
        for (const Setting *s : all)
            if (const auto p = place(t, *s); p.field && !p.field->risk.isEmpty()) {
                const QJsonValue v = device::carried(s->field, *p.field);
                if (v != p.field->value && device::takesAway(*p.field, v) && !risks[p.field->risk].contains(t.cam.name))
                    risks[p.field->risk] << t.cam.name;
            }
    }
    if (m_queue.isEmpty() || all.isEmpty())
        return;
    if (!risks.isEmpty()) {
        QStringList lines;
        for (auto r = risks.begin(); r != risks.end(); ++r)
            lines << QStringLiteral("%1: %2").arg(r.value().join(QStringLiteral(", ")), r.key());
        QMessageBox ask(QMessageBox::Question, tr("Copy these settings?"), lines.join(QStringLiteral("\n\n")), QMessageBox::Cancel, this);
        auto *go = ask.addButton(tr("Copy"), QMessageBox::AcceptRole);
        ask.setDefaultButton(QMessageBox::Cancel);
        ask.exec();
        if (ask.clickedButton() != go || m_gone)
            return;
    }
    m_copying = true;
    m_stop = false;
    m_done = m_trouble = 0;
    m_left->setEnabled(false);
    m_right->setEnabled(false);
    m_go->setEnabled(false);
    m_close->setText(tr("Stop"));
    next();
}

// One camera after the other, so that stopping leaves none half done.
void CopySettings::next()
{
    if (m_stop || m_queue.isEmpty()) {
        finish();
        return;
    }
    const int at = m_queue.takeFirst();
    const Target &t = m_targets[at];
    m_status->setText(tr("Copying to %1…").arg(t.cam.name));
    struct Job {
        device::Group group; // the other camera's own, with only what is to change
        device::Changes changes;
    };
    QList<Job> jobs;
    bool labels = false, pictures = false;
    for (const Setting *s : chosen()) {
        const auto p = place(t, *s);
        if (!p.field)
            continue;
        auto j = std::find_if(jobs.begin(), jobs.end(), [&](const Job &x) { return device::idOf(x.group) == device::idOf(*p.group) && x.group.title == p.group->title; });
        if (j == jobs.end()) {
            jobs << Job{*p.group, {}};
            j = jobs.end() - 1;
        }
        j->changes[p.field->path] = device::carried(s->field, *p.field);
        labels |= p.group->command == u"Osd";
        pictures |= p.group->command == u"Enc";
    }
    runAsync(this, [jobs, d = devices::of(t.cam.channel)] {
        NvrHttp http(d.ep, d.cert);
        device::Copied all;
        for (const Job &j : jobs) {
            const auto one = device::copy(http, j.group, j.changes);
            all.refused << one.refused;
            all.changed << one.changed;
            all.unsure |= one.unsure;
            all.error = one.error;
            if (!one.error.isEmpty()) // no use going on
                break;
        }
        return all;
    }, [=, this](const device::Copied &r) {
        QStringList said;
        if (!r.refused.isEmpty())
            said << tr("Didn't accept: %1").arg(r.refused.join(QStringLiteral(", ")));
        if (!r.changed.isEmpty())
            said << tr("Changed in the meantime, so left alone: %1").arg(r.changed.join(QStringLiteral(", ")));
        if (r.unsure)
            said << tr("The connection dropped. Check this camera's settings.");
        else if (!r.error.isEmpty())
            said << tr("Couldn't reach it. %1").arg(r.error);
        m_labels |= labels;
        m_pictures |= pictures;
        ++m_done;
        m_trouble += !said.isEmpty();
        m_targets[at].result = said.isEmpty() ? tr("Copied") : said.join(u'\n');
        next();
    }, [=, this](const QString &e) {
        ++m_done;
        ++m_trouble;
        m_targets[at].result = tr("Couldn't reach it. %1").arg(e);
        next();
    });
}

void CopySettings::finish()
{
    m_copying = false;
    m_over = true;
    const QString left = m_queue.isEmpty() ? QString() : m_queue.size() == 1 ? tr("Stopped. 1 camera wasn't changed.") : tr("Stopped. %1 cameras weren't changed.").arg(m_queue.size());
    if (m_done)
        emit copied(m_labels, m_pictures);
    if (m_gone) {
        deleteLater(); // it is hidden already
        return;
    }
    if (!m_trouble && left.isEmpty()) {
        emit message(m_done == 1 ? tr("Settings copied to 1 camera") : tr("Settings copied to %1 cameras").arg(m_done));
        QDialog::accept();
        return;
    }
    for (int i = 0; i < m_targets.size(); ++i) {
        Target &t = m_targets[i];
        if (m_queue.contains(i))
            t.result = tr("Not changed");
        t.note->setText(t.result);
        t.note->setVisible(!t.result.isEmpty());
    }
    m_right->setEnabled(true);
    for (Target &t : m_targets)
        t.box->setEnabled(false);
    m_status->setText(QStringList{left, m_trouble ? tr("Some settings weren't copied. See the notes under each camera.") : QString()}.join(u' ').trimmed());
    m_go->hide();
    m_close->setText(tr("Close"));
}

void CopySettings::reject()
{
    if (m_copying) {
        m_stop = true;
        m_close->setEnabled(false);
        m_status->setText(tr("Stopping after this camera…"));
        return;
    }
    QDialog::reject();
}

void CopySettings::giveUp()
{
    m_gone = true;
    for (auto *b : findChildren<QMessageBox *>())
        b->reject();
    if (m_copying) {
        m_stop = true;
        hide(); // finish() closes it
    } else {
        QDialog::reject();
    }
}
