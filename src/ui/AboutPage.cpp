// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "AboutPage.h"
#include "Report.h"
#include "Async.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QGridLayout>
#include <QIcon>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

// Fill in an address when the place exists: until then it says "Coming soon" and can't be clicked,
// so nobody is sent to a name somebody else may have taken.
static const struct {
    const char *name, *what, *url;
} kLinks[] = {
    {QT_TRANSLATE_NOOP("AboutPage", "Website"), QT_TRANSLATE_NOOP("AboutPage", "What ReoStation does, downloads and common questions"), "https://reostation.com"},
    {QT_TRANSLATE_NOOP("AboutPage", "GitHub"), QT_TRANSLATE_NOOP("AboutPage", "Source code, releases and bug reports"), "https://github.com/HomeLabineer/reostation"},
    {QT_TRANSLATE_NOOP("AboutPage", "Email"), QT_TRANSLATE_NOOP("AboutPage", "hello@homelabineer.com, for questions and ideas"), "mailto:hello@homelabineer.com?subject=ReoStation"},
    {QT_TRANSLATE_NOOP("AboutPage", "Support the project"), QT_TRANSLATE_NOOP("AboutPage", "Leave a tip on Ko-fi. ReoStation stays free either way."), "https://ko-fi.com/homelabineer"},
};

static QLabel *label(const QString &t, const char *kind = nullptr)
{
    auto *l = new QLabel(t);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    if (kind)
        l->setObjectName(QString::fromLatin1(kind));
    return l;
}

static QVBoxLayout *card(QVBoxLayout *page, const QString &title)
{
    auto *f = new QFrame;
    f->setObjectName(QStringLiteral("card"));
    auto *box = new QVBoxLayout(f);
    box->setContentsMargins(18, 16, 18, 18);
    box->setSpacing(10);
    box->addWidget(label(title, "title"));
    page->addWidget(f);
    return box;
}

AboutPage::AboutPage(QWidget *parent) : QWidget(parent)
{
    auto *body = new QWidget;
    body->setObjectName(QStringLiteral("scrollBody"));
    auto *all = new QVBoxLayout(body);
    all->setContentsMargins(4, 4, 12, 12);
    all->setSpacing(14);

    auto *top = new QHBoxLayout;
    top->setSpacing(18);
    auto *logo = new QLabel;
    logo->setPixmap(QIcon(QStringLiteral(":/packaging/icon-256.png")).pixmap(QSize(88, 88), devicePixelRatioF()));
    top->addWidget(logo);
    auto *words = new QVBoxLayout;
    words->setSpacing(3);
    words->addWidget(label(tr("ReoStation"), "big"));
    auto *version = label(tr("Version %1 (early beta)").arg(QStringLiteral(REOSTATION_VERSION)));
    version->setTextInteractionFlags(Qt::TextSelectableByMouse);
    version->setAccessibleName(tr("Version"));
    words->addWidget(version);
    words->addWidget(label(tr("A native app for Reolink cameras and recorders, by HomeLabineer."), "muted"));
    top->addLayout(words, 1);
    top->setAlignment(words, Qt::AlignVCenter);
    all->addLayout(top);

    auto *fresh = card(all, tr("Updates"));
    auto *ask = new QHBoxLayout;
    m_update = label(tr("ReoStation asks GitHub for the latest version. Nothing is installed."), "muted");
    m_update->setObjectName(QStringLiteral("updateText"));
    ask->addWidget(m_update, 1);
    m_copy = new QPushButton(tr("Copy command"));
    m_copy->setObjectName(QStringLiteral("copyUpdate"));
    m_copy->hide();
    connect(m_copy, &QPushButton::clicked, this, [this] {
        QGuiApplication::clipboard()->setText(updates::command(updates::channel()));
        m_copy->setText(tr("Copied"));
    });
    m_get = new QPushButton(tr("What's new"));
    m_get->setObjectName(QStringLiteral("getUpdate"));
    m_get->hide();
    connect(m_get, &QPushButton::clicked, this, [this] { QDesktopServices::openUrl(m_found.page); });
    m_check = new QPushButton(tr("Check for updates"));
    m_check->setObjectName(QStringLiteral("checkUpdates"));
    connect(m_check, &QPushButton::clicked, this, &AboutPage::check);
    ask->addWidget(m_copy);
    ask->addWidget(m_get);
    ask->addWidget(m_check);
    fresh->addLayout(ask);
    auto *daily = new QHBoxLayout;
    m_daily = label({}, "muted");
    daily->addWidget(m_daily, 1);
    auto *change = new QPushButton(tr("Change…"));
    change->setAccessibleName(tr("Change automatic checks in the settings"));
    connect(change, &QPushButton::clicked, this, &AboutPage::settingsRequested);
    daily->addWidget(change);
    fresh->addLayout(daily);
    setDaily(false);

    auto *links = card(all, tr("Links"));
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(24);
    grid->setVerticalSpacing(12);
    grid->setColumnStretch(1, 1);
    links->addLayout(grid);
    int row = 0;
    for (const auto &l : kLinks) {
        const QString name = tr(l.name), url = QString::fromLatin1(l.url);
        grid->addWidget(label(name), row, 0);
        grid->addWidget(label(tr(l.what), "muted"), row, 1);
        if (url.isEmpty()) {
            grid->addWidget(label(tr("Coming soon"), "muted"), row, 2, Qt::AlignRight);
        } else {
            auto *b = new QPushButton(tr("Open"));
            b->setAccessibleName(tr("Open %1").arg(name));
            b->setToolTip(url);
            connect(b, &QPushButton::clicked, this, [url] { QDesktopServices::openUrl(QUrl(url)); });
            grid->addWidget(b, row, 2, Qt::AlignRight);
        }
        ++row;
    }

    auto *trouble = card(all, tr("Having trouble?"));
    auto *help = new QHBoxLayout;
    help->addWidget(label(tr("Create a report to send by email or post on GitHub. It lists your system, recorders, cameras and recent errors, but no names, addresses or passwords. You can review it before you share it."), "muted"), 1);
    auto *report = new QPushButton(tr("Report a problem…"));
    report->setObjectName(QStringLiteral("report"));
    connect(report, &QPushButton::clicked, this, &AboutPage::reportRequested);
    help->addWidget(report);
    trouble->addLayout(help);
    auto *kept = new QHBoxLayout;
    kept->addWidget(label(tr("ReoStation keeps a log of errors on this computer, without passwords. It may contain camera names and addresses, so share the report instead."), "muted"), 1);
    auto *log = new QPushButton(tr("View log…"));
    log->setObjectName(QStringLiteral("viewLog"));
    log->setEnabled(!logbook::path().isEmpty());
    connect(log, &QPushButton::clicked, this, [this] { showText(tr("Log"), logbook::path(), true); });
    kept->addWidget(log);
    trouble->addLayout(kept);

    auto *rights = card(all, tr("License"));
    auto *free = new QHBoxLayout;
    free->addWidget(label(tr("Copyright © 2026 HomeLabineer and contributors. Free software under the GNU General Public License, version 3 or later. You may use, change and share it. It comes without any warranty."), "muted"), 1);
    auto *full = new QPushButton(tr("Read the license…"));
    full->setObjectName(QStringLiteral("license"));
    connect(full, &QPushButton::clicked, this, [this] { showText(tr("License"), QStringLiteral(":/LICENSE")); });
    free->addWidget(full);
    rights->addLayout(free);

    auto *thanks = card(all, tr("Built with"));
    auto *line = new QHBoxLayout;
    line->addWidget(label(tr("Qt %1, mpv and FFmpeg. Much of what ReoStation knows about Reolink's protocol comes from the reolink_aio project.").arg(QString::fromLatin1(qVersion())), "muted"), 1);
    auto *licences = new QPushButton(tr("Licenses…"));
    connect(licences, &QPushButton::clicked, this, [this] { showText(tr("Licenses"), QStringLiteral(":/THIRD_PARTY.md")); });
    line->addWidget(licences);
    thanks->addLayout(line);

    all->addWidget(label(tr("Not affiliated with Reolink."), "muted"));
    all->addStretch();
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(body);
    scroll->viewport()->setAutoFillBackground(false);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->addWidget(scroll);
}

void AboutPage::setDaily(bool on) { m_daily->setText(on ? tr("Automatic checks are on: once a day.") : tr("Automatic checks are off.")); }

void AboutPage::check()
{
    m_check->setEnabled(false);
    m_get->hide();
    m_copy->hide();
    m_update->setText(tr("Asking GitHub…"));
    runAsync(this, [] { return updates::latest(); }, [this](const updates::Release &r) {
        show(r);
        emit checked();
    }, [this](const QString &e) {
        m_check->setEnabled(true);
        m_update->setText(e);
        emit checked();
    });
}

void AboutPage::show(const updates::Release &r)
{
    m_check->setEnabled(true);
    m_found = r;
    const bool there = updates::newer(r.version, QStringLiteral(REOSTATION_VERSION));
    m_get->setVisible(there);
    m_copy->setText(tr("Copy command"));
    const QString command = there ? updates::command(updates::channel()) : QString();
    m_copy->setVisible(!command.isEmpty());
    if (r.version.isEmpty()) {
        m_update->setText(tr("No version has been published yet."));
        return;
    }
    if (!there) {
        m_update->setText(tr("You have the latest version."));
        return;
    }
    QString how;
    switch (updates::channel()) {
    case updates::Channel::Source: how = tr("You built this one from source: get the new source and build it again."); break;
    case updates::Channel::File: how = tr("Download the new file from its page and open it to install it."); break;
    case updates::Channel::Package: how = tr("Update it with your package manager."); break;
    default: how = tr("Update it in your software center, or with: %1").arg(command);
    }
    m_update->setText(tr("ReoStation %1 is available.").arg(r.version) + u' ' + how);
}

void AboutPage::showText(const QString &title, const QString &file, bool newest)
{
    auto *d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(title);
    d->resize(640, 480);
    auto *box = new QVBoxLayout(d);
    auto *text = new QPlainTextEdit;
    text->setReadOnly(true);
    QFile f(file);
    if (f.open(QIODevice::ReadOnly))
        text->setPlainText(QString::fromUtf8(f.readAll()));
    box->addWidget(text);
    if (newest) {
        d->resize(860, 560);
        text->setLineWrapMode(QPlainTextEdit::NoWrap);
        text->moveCursor(QTextCursor::End);
        text->moveCursor(QTextCursor::StartOfLine);
        auto *where = label(file, "muted"); // to find it without ReoStation
        where->setTextInteractionFlags(Qt::TextSelectableByMouse);
        box->addWidget(where);
    }
    auto *b = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
    box->addWidget(b);
    d->open();
}
