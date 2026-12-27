// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Groups.h"
#include "Devices.h"
#include "Theme.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>
#include <algorithm>
#include <memory>

namespace groups {

const CameraGroup *find(const QList<CameraGroup> &all, int id)
{
    for (const CameraGroup &g : all)
        if (g.id == id)
            return &g;
    return nullptr;
}

const CameraGroup *named(const QList<CameraGroup> &all, const QString &name)
{
    for (const CameraGroup &g : all)
        if (g.name.compare(name.simplified(), Qt::CaseInsensitive) == 0)
            return &g;
    return nullptr;
}

int put(QList<CameraGroup> &all, const QString &name, const QSet<int> &cameras)
{
    int next = 1;
    for (CameraGroup &g : all) {
        next = qMax(next, g.id + 1);
        if (g.name.compare(name.simplified(), Qt::CaseInsensitive) == 0) {
            g.name = name.simplified();
            g.cameras = cameras;
            return g.id;
        }
    }
    all << CameraGroup{next, name.simplified(), cameras};
    return next;
}

void forget(QList<CameraGroup> &all, int recorder)
{
    for (CameraGroup &g : all)
        g.cameras.removeIf([recorder](int ch) { return devices::numberOf(ch) == recorder; });
    all.removeIf([](const CameraGroup &g) { return g.cameras.isEmpty(); });
}

QSet<int> there(const CameraGroup &g, const QList<Camera> &cams)
{
    QSet<int> out;
    for (const Camera &c : cams)
        if (g.cameras.contains(devices::firstLens(c.channel)))
            out << devices::firstLens(c.channel);
    return out;
}

static QLabel *muted(const QString &text)
{
    auto *l = new QLabel(text);
    l->setObjectName(QStringLiteral("muted"));
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    return l;
}

void ask(QWidget *parent, const QList<CameraGroup> &all, const QString &name, const QStringList &cameras, const std::function<void(const QString &)> &done)
{
    auto *d = new QDialog(parent);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName(QStringLiteral("groupDialog"));
    d->setWindowTitle(QObject::tr("Save as group"));
    auto *form = new QFormLayout(d);
    auto *line = new QLineEdit(name);
    line->setMaxLength(40);
    line->setMinimumWidth(280);
    line->setPlaceholderText(QObject::tr("Front of house"));
    line->selectAll();
    form->addRow(QObject::tr("&Name"), line);
    form->addRow(QObject::tr("Cameras"), muted(cameras.join(QStringLiteral(", "))));
    auto *hint = muted({});
    form->addRow(hint);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    form->addRow(b);
    const auto look = [=] {
        b->button(QDialogButtonBox::Save)->setEnabled(!line->text().simplified().isEmpty());
        const CameraGroup *g = named(all, line->text());
        hint->setText(g ? QObject::tr("This replaces the group “%1”.").arg(g->name) : QString());
        hint->setVisible(g);
    };
    QObject::connect(line, &QLineEdit::textChanged, d, look);
    look();
    QObject::connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
    QObject::connect(b, &QDialogButtonBox::accepted, d, [=] {
        done(line->text().simplified());
        d->accept();
    });
    d->open();
}

void edit(QWidget *parent, const QList<CameraGroup> &all, const QList<Camera> &cams, const std::function<void(const QList<CameraGroup> &)> &done)
{
    auto *d = new QDialog(parent);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName(QStringLiteral("groupsDialog"));
    d->setWindowTitle(QObject::tr("Camera groups"));
    d->setMinimumWidth(460);
    auto *box = new QVBoxLayout(d);
    auto *rows = new QGridLayout;
    rows->setVerticalSpacing(4);
    rows->setColumnStretch(0, 1);
    box->addLayout(rows);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto kept = std::make_shared<QList<std::pair<CameraGroup, QLineEdit *>>>();
    const auto look = [kept, b] {
        QStringList names;
        for (const auto &[g, line] : std::as_const(*kept))
            names << line->text().simplified().toLower();
        const bool blank = names.contains(QString());
        b->button(QDialogButtonBox::Save)->setEnabled(!blank && names.removeDuplicates() == 0);
    };
    for (const CameraGroup &g : all) {
        QStringList names;
        const auto now = there(g, cams);
        for (const Camera &c : cams)
            if (now.contains(c.channel))
                names << c.name;
        if (const int missing = int(g.cameras.size() - now.size()))
            names << QObject::tr("%1 not available").arg(missing);
        auto *line = new QLineEdit(g.name);
        line->setMaxLength(40);
        line->setAccessibleName(QObject::tr("Name of the group"));
        auto *who = muted(names.join(QStringLiteral(", ")));
        auto *away = new QToolButton;
        away->setIcon(theme::icon(QStringLiteral("trash")));
        away->setToolTip(theme::tip(QObject::tr("Delete the group “%1”. The cameras stay").arg(g.name)));
        away->setAccessibleName(away->toolTip());
        away->setProperty("group", g.id);
        const int at = rows->rowCount();
        rows->addWidget(line, at, 0);
        rows->addWidget(away, at, 1);
        rows->addWidget(who, at + 1, 0);
        rows->setRowMinimumHeight(at + 2, 8);
        kept->append({g, line});
        QObject::connect(line, &QLineEdit::textChanged, d, look);
        QObject::connect(away, &QToolButton::clicked, d, [=] {
            kept->removeIf([&](const auto &k) { return k.second == line; });
            for (QWidget *w : std::initializer_list<QWidget *>{line, who, away})
                w->hide();
            look();
        });
    }
    box->addWidget(muted(QObject::tr("To change a group's cameras, select it on the Events or Recordings page, check others, and save it under the same name.")));
    box->addStretch();
    box->addWidget(b);
    QObject::connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
    QObject::connect(b, &QDialogButtonBox::accepted, d, [=] {
        QList<CameraGroup> out;
        for (auto [g, line] : std::as_const(*kept)) {
            g.name = line->text().simplified();
            out << g;
        }
        done(out);
        d->accept();
    });
    d->open();
}

} // namespace groups
