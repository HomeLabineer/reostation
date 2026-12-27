// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "CarePanel.h"
#include "Async.h"
#include "DeviceSettings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

static QLabel *text(const QString &t, const char *kind = nullptr)
{
    auto *l = new QLabel(t);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    if (kind)
        l->setObjectName(QString::fromLatin1(kind));
    return l;
}

static void clear(QLayout *l)
{
    while (QLayoutItem *i = l->takeAt(0)) {
        if (i->layout())
            clear(i->layout());
        delete i->widget();
        delete i;
    }
}

static QString sizeText(double gb) { return gb >= 1000 ? CarePanel::tr("%1 TB").arg(QLocale().toString(gb / 1000, 'f', 1)) : CarePanel::tr("%1 GB").arg(qRound(gb)); }

QString CarePanel::say(const QString &t) const { return device::called(t, m_single); }

CarePanel::CarePanel(const Device &d, QWidget *parent) : QWidget(parent), m_ep(d.ep), m_cert(d.cert), m_single(d.single)
{
    auto *all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(14);
    const auto card = [&](const QString &title) {
        auto *f = new QFrame;
        f->setObjectName(QStringLiteral("card"));
        auto *box = new QVBoxLayout(f);
        box->setContentsMargins(18, 16, 18, 18);
        box->setSpacing(10);
        box->addWidget(text(title, "title"));
        all->addWidget(f);
        return box;
    };
    const auto button = [](const QString &t, const char *name) {
        auto *b = new QPushButton(t);
        b->setObjectName(QString::fromLatin1(name));
        return b;
    };
    auto *people = card(tr("Users"));
    m_userRows = new QVBoxLayout;
    people->addLayout(m_userRows);
    m_add = button(tr("Add user…"), "addUser");
    m_add->setEnabled(false);
    connect(m_add, &QPushButton::clicked, this, &CarePanel::addUser);
    people->addWidget(m_add, 0, Qt::AlignLeft);
    people->addWidget(text(tr("Tip: create a separate account for Home Assistant and other programs. You can then remove their access without changing your own password. To change a password, use the Reolink app."), "muted"));

    auto *disks = card(m_single ? tr("Memory card") : tr("Disks"));
    m_diskRows = new QVBoxLayout;
    disks->addLayout(m_diskRows);
    disks->addWidget(text(m_single ? tr("A full card is normal. New recordings replace the oldest ones. Only erase it if it's new or not working properly.") : tr("Full disks are normal. New recordings replace the oldest ones. Only erase a disk if it's new or not working properly."), "muted"));

    auto *care = card(tr("Firmware and restart"));
    m_firmware = text(say(tr("Loading from the recorder…")));
    care->addWidget(m_firmware);
    m_firmwareNote = text({}, "muted");
    m_firmwareNote->hide();
    care->addWidget(m_firmwareNote);
    auto *row = new QHBoxLayout;
    m_look = button(tr("Check for updates"), "findUpdate");
    m_install = button(tr("Install update…"), "installUpdate");
    m_install->hide();
    m_restart = button(tr("Restart…"), "restart");
    row->addWidget(m_look);
    row->addWidget(m_install);
    row->addStretch();
    row->addWidget(m_restart);
    care->addLayout(row);
    connect(m_look, &QPushButton::clicked, this, &CarePanel::look);
    connect(m_install, &QPushButton::clicked, this, &CarePanel::install);
    connect(m_restart, &QPushButton::clicked, this, &CarePanel::restart);
    m_progress = new QTimer(this);
    m_progress->setSingleShot(true);
    m_progress->setInterval(3000);
    connect(m_progress, &QTimer::timeout, this, &CarePanel::follow);
    load();
}

void CarePanel::load()
{
    struct Seen {
        QList<care::User> users;
        RecorderInfo info;
    };
    runAsync(this, [ep = m_ep, cert = m_cert] {
        NvrHttp http(ep, cert);
        Seen s;
        s.info = http.recorder();
        try {
            s.users = care::users(http, ep.user);
        } catch (const NvrHttp::Refused &) { // only those who may change things get to see them
        }
        return s;
    }, [this](const Seen &s) {
        m_users = s.users;
        m_info = s.info;
        m_ready = true;
        fill();
    }, [this](const QString &e) { m_firmware->setText(e); });
}

void CarePanel::fill()
{
    clear(m_userRows);
    bool mayChange = false;
    for (const care::User &u : std::as_const(m_users))
        mayChange |= u.self && u.admin;
    for (const care::User &u : std::as_const(m_users)) {
        auto *row = new QHBoxLayout;
        row->addWidget(text(u.name));
        row->addWidget(text(u.self ? tr("Your account") : u.admin ? tr("Full access") : tr("View only"), "muted"), 1);
        auto *b = new QPushButton(tr("Remove…"));
        b->setAccessibleName(tr("Remove %1").arg(u.name));
        b->setProperty("user", u.name);
        b->setVisible(mayChange && !u.self && u.name != u"admin");
        connect(b, &QPushButton::clicked, this, [this, u] { removeUser(u); });
        row->addWidget(b);
        m_userRows->addLayout(row);
    }
    if (m_users.isEmpty())
        m_userRows->addWidget(text(tr("Your account doesn't have permission to see other users."), "muted"));
    m_add->setEnabled(mayChange && m_users.size() < 20);
    clear(m_diskRows);
    if (m_single && m_info.disks.isEmpty())
        m_diskRows->addWidget(text(tr("This camera has no memory card, so it can't store recordings."), "muted"));
    for (const Disk &d : std::as_const(m_info.disks)) {
        auto *row = new QHBoxLayout;
        row->addWidget(text(m_single ? tr("Memory card") : tr("Disk %1").arg(d.number)));
        row->addWidget(text(!d.ok ? tr("Not in use. Erase it to start using it.") : tr("%1, %2 free").arg(sizeText(d.totalGb), sizeText(d.freeGb)), "muted"), 1);
        auto *b = new QPushButton(tr("Erase…"));
        b->setAccessibleName(m_single ? tr("Erase memory card") : tr("Erase disk %1").arg(d.number));
        b->setProperty("disk", d.number);
        b->setVisible(d.number > 0);
        connect(b, &QPushButton::clicked, this, [this, d] { eraseDisk(d); });
        row->addWidget(b);
        m_diskRows->addLayout(row);
    }
    m_firmware->setText(tr("%1, firmware %2").arg(m_info.model, m_info.firmware));
}

void CarePanel::act(const QString &done, const std::function<void(NvrHttp &)> &what)
{
    setEnabled(false);
    runAsync(this, [ep = m_ep, cert = m_cert, what] {
        NvrHttp http(ep, cert);
        what(http);
        return true;
    }, [this, done](bool) {
        setEnabled(true);
        emit message(done);
        load();
    }, [this](const QString &e) {
        setEnabled(true);
        emit message(tr("That didn't work. %1").arg(e));
        load();
    });
}

void CarePanel::addUser()
{
    auto *d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName(QStringLiteral("newUser"));
    d->setWindowTitle(tr("Add user"));
    auto *form = new QFormLayout(d);
    form->setContentsMargins(20, 18, 20, 18);
    auto *name = new QLineEdit, *one = new QLineEdit, *two = new QLineEdit;
    name->setObjectName(QStringLiteral("name"));
    one->setObjectName(QStringLiteral("password"));
    two->setObjectName(QStringLiteral("again"));
    name->setMinimumWidth(260);
    for (QLineEdit *e : {one, two})
        e->setEchoMode(QLineEdit::Password);
    auto *level = new QComboBox;
    level->addItem(tr("View only"), false);
    level->addItem(tr("Full access"), true);
    form->addRow(tr("&Name"), name);
    form->addRow(tr("&Password"), one);
    form->addRow(tr("&Confirm"), two);
    form->addRow(tr("&Access"), level);
    auto *hint = text({}, "muted");
    hint->setMinimumHeight(hint->fontMetrics().lineSpacing() * 2);
    form->addRow(hint);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *go = b->addButton(tr("Add"), QDialogButtonBox::AcceptRole);
    go->setProperty("primary", true);
    form->addRow(b);
    const auto look = [=, this] {
        QString p = care::nameProblem(name->text().trimmed(), m_users);
        if (p.isEmpty())
            p = care::passwordProblem(one->text());
        if (p.isEmpty() && one->text() != two->text())
            p = tr("The passwords don't match. Enter them again.");
        go->setEnabled(p.isEmpty());
        hint->setText(p);
    };
    for (QLineEdit *e : {name, one, two})
        connect(e, &QLineEdit::textChanged, d, look);
    look();
    connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
    connect(b, &QDialogButtonBox::accepted, d, [=, this] {
        const QString n = name->text().trimmed(), p = one->text();
        const bool admin = level->currentData().toBool();
        d->accept();
        act(tr("%1 can now sign in").arg(n), [=](NvrHttp &http) { care::addUser(http, n, p, admin); });
    });
    d->open();
}

// Asks with the button that does it named after what it does; Cancel is the default.
static void ask(QWidget *parent, const QString &title, const QString &what, const QString &button, const std::function<void()> &yes)
{
    auto *box = new QMessageBox(QMessageBox::Question, title, what, QMessageBox::Cancel, parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextFormat(Qt::PlainText);
    auto *go = box->addButton(button, QMessageBox::AcceptRole);
    box->setDefaultButton(QMessageBox::Cancel);
    QObject::connect(box, &QMessageBox::buttonClicked, parent, [go, yes](QAbstractButton *b) {
        if (b == go)
            yes();
    });
    box->open();
}

void CarePanel::removeUser(const care::User &u)
{
    ask(this, tr("Remove %1?").arg(u.name), say(tr("%1 will no longer be able to sign in to the recorder. Phones and programs that use this account, such as Home Assistant, will lose access to the cameras.").arg(u.name)), tr("Remove"),
        [this, n = u.name] { act(tr("%1 was removed").arg(n), [n](NvrHttp &http) { care::removeUser(http, n); }); });
}

bool CarePanel::confirms(const QString &typed) { return !typed.trimmed().compare(tr("erase"), Qt::CaseInsensitive); }

void CarePanel::eraseDisk(const Disk &disk)
{
    auto *d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName(QStringLiteral("eraseDisk"));
    d->setWindowTitle(m_single ? tr("Erase the memory card?") : tr("Erase disk %1?").arg(disk.number));
    auto *box = new QVBoxLayout(d);
    box->setContentsMargins(20, 18, 20, 18);
    box->setSpacing(12);
    auto *what = text(m_single ? tr("This permanently erases every recording on this camera's memory card (%1). You can't recover them. Save any clips you need first.").arg(sizeText(disk.totalGb))
                                   : tr("This permanently erases every recording from every camera on disk %1 (%2). You can't recover them. Save any clips you need first.").arg(disk.number).arg(sizeText(disk.totalGb)));
    what->setMinimumWidth(420);
    what->setMinimumHeight(what->fontMetrics().lineSpacing() * 3 + 4);
    box->addWidget(what);
    box->addWidget(text(tr("Type “%1” to confirm.").arg(tr("erase"))));
    auto *word = new QLineEdit;
    box->addWidget(word);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *go = b->addButton(m_single ? tr("Erase memory card") : tr("Erase disk %1").arg(disk.number), QDialogButtonBox::DestructiveRole);
    go->setObjectName(QStringLiteral("erase"));
    go->setEnabled(false);
    go->setAutoDefault(false);
    box->addWidget(b);
    connect(word, &QLineEdit::textChanged, go, [go](const QString &t) { go->setEnabled(confirms(t)); });
    connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
    connect(go, &QPushButton::clicked, d, [this, d, n = disk.number] {
        d->accept();
        act(m_single ? tr("The camera is erasing its memory card. This can take a few minutes.") : tr("The recorder is erasing disk %1. This can take a few minutes.").arg(n), [n](NvrHttp &http) { care::eraseDisk(http, n); });
    });
    d->open();
}

void CarePanel::look()
{
    m_look->setEnabled(false);
    m_firmwareNote->setText(say(tr("Checking with Reolink…")));
    m_firmwareNote->show();
    runAsync(this, [ep = m_ep, cert = m_cert] {
        NvrHttp http(ep, cert);
        return care::findUpdate(http);
    }, [this](const care::Update &u) {
        m_look->setEnabled(true);
        m_update = u;
        m_looked = true;
        m_install->setVisible(u.there);
        m_firmwareNote->setText(!u.there ? tr("Your firmware is up to date.") : u.version.isEmpty() ? tr("A firmware update is available.") : tr("Firmware update %1 is available.").arg(u.version));
    }, [this](const QString &e) {
        m_look->setEnabled(true);
        m_firmwareNote->setText(say(tr("The recorder couldn't check for updates: %1").arg(e)));
    });
}

void CarePanel::install()
{
    ask(this, say(tr("Update the recorder?")), say(tr("The recorder downloads the new firmware and restarts. It won't record for several minutes. Don't turn it off during the update, or it might not start again.")), tr("Update"), [this] {
        m_look->setEnabled(false);
        m_install->setEnabled(false);
        m_restart->setEnabled(false);
        m_firmwareNote->setText(tr("Updating…"));
        runAsync(this, [ep = m_ep, cert = m_cert] {
            NvrHttp http(ep, cert);
            care::startUpdate(http);
            return true;
        }, [this](bool) { m_progress->start(); }, [this](const QString &e) {
            m_look->setEnabled(true);
            m_install->setEnabled(true);
            m_restart->setEnabled(true);
            m_firmwareNote->setText(tr("Couldn't start the firmware update. %1").arg(e));
        });
    });
}

void CarePanel::follow()
{
    runAsync(this, [ep = m_ep, cert = m_cert] {
        NvrHttp http(ep, cert);
        return care::updateProgress(http);
    }, [this](int percent) {
        if (percent >= 0 && percent < 100) {
            m_firmwareNote->setText(tr("Updating firmware… %1%").arg(percent));
            m_progress->start();
            return;
        }
        m_firmwareNote->setText(say(tr("The recorder is restarting. Check back in a few minutes.")));
    }, [this](const QString &) { m_firmwareNote->setText(say(tr("The recorder is restarting. Check back in a few minutes."))); });
}

void CarePanel::restart()
{
    ask(this, say(tr("Restart the recorder?")), m_single ? tr("This camera will be offline and won't record for about two minutes.") : tr("The recorder will be back in about two minutes. Until then, nothing is recorded and no camera can be viewed."), tr("Restart"), [this] {
        m_restart->setEnabled(false);
        runAsync(this, [ep = m_ep, cert = m_cert] {
            NvrHttp http(ep, cert);
            care::restart(http);
            return true;
        }, [this](bool) { emit message(say(tr("The recorder is restarting. It should be back in about two minutes."))); }, [this](const QString &e) {
            // It may be gone before it could say yes.
            m_restart->setEnabled(true);
            emit message(tr("Couldn't confirm the restart. %1").arg(e));
        });
    });
}
