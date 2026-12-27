// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "PinLock.h"

#include <QLabel>
#include <QLineEdit>
#include <QPasswordDigestor>
#include <QPushButton>
#include <QRandomGenerator>
#include <QTimer>
#include <QVBoxLayout>

static constexpr int kRounds = 200000, kTries = 5, kWait = 30;

bool pin::valid(const QString &p)
{
    return p.size() >= Shortest && p.size() <= Longest && std::all_of(p.begin(), p.end(), [](QChar c) { return c >= u'0' && c <= u'9'; });
}

static QByteArray hash(const QString &p, const QByteArray &salt, int rounds)
{
    return QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, p.toUtf8(), salt, rounds, 32);
}

QString pin::seal(const QString &p)
{
    QByteArray salt(16, 0);
    QRandomGenerator::system()->generate(salt.begin(), salt.end());
    return QStringLiteral("%1:%2:%3").arg(kRounds).arg(QString::fromLatin1(salt.toHex()), QString::fromLatin1(hash(p, salt, kRounds).toHex()));
}

bool pin::fits(const QString &p, const QString &sealed)
{
    const QStringList part = sealed.split(u':');
    const int rounds = part.value(0).toInt();
    const QByteArray want = QByteArray::fromHex(part.value(2).toLatin1());
    return part.size() == 3 && rounds > 0 && rounds <= 10000000 && want.size() == 32 && hash(p, QByteArray::fromHex(part[1].toLatin1()), rounds) == want;
}

PinLock::PinLock(QWidget *parent) : QWidget(parent)
{
    auto *all = new QVBoxLayout(this);
    all->addStretch();
    auto *title = m_title = new QLabel(tr("Settings locked"));
    title->setObjectName(QStringLiteral("heading"));
    m_entry = new QLineEdit;
    m_entry->setEchoMode(QLineEdit::Password);
    m_entry->setPlaceholderText(tr("PIN"));
    m_entry->setAccessibleName(tr("PIN"));
    m_entry->setFixedWidth(220);
    m_go = new QPushButton(tr("Unlock"));
    m_go->setProperty("primary", true);
    m_note = new QLabel;
    m_note->setObjectName(QStringLiteral("muted"));
    for (QWidget *w : std::initializer_list<QWidget *>{title, m_entry, m_go, m_note})
        all->addWidget(w, 0, Qt::AlignHCenter);
    all->addStretch();
    connect(m_go, &QPushButton::clicked, this, &PinLock::check);
    connect(m_entry, &QLineEdit::returnPressed, this, &PinLock::check);
    setFocusProxy(m_entry);
    reset();
}

void PinLock::setTitle(const QString &t) { m_title->setText(t); }

void PinLock::reset()
{
    m_entry->clear();
    if (m_entry->isEnabled()) // not while it waits after too many wrong ones
        m_note->setText(tr("Forgot your PIN? The password of the first device in your list also works."));
}

void PinLock::check()
{
    const QString typed = m_entry->text();
    if (typed.isEmpty() || !m_entry->isEnabled())
        return;
    if (pin::fits(typed, m_sealed) || (!m_password.isEmpty() && typed == m_password)) {
        m_wrong = 0;
        reset();
        emit opened();
        return;
    }
    m_entry->clear();
    if (++m_wrong < kTries) {
        m_note->setText(tr("Wrong PIN. The password of the first device in your list also works."));
        return;
    }
    m_wrong = 0;
    m_entry->setEnabled(false);
    m_go->setEnabled(false);
    m_note->setText(tr("Too many failed attempts. Try again in %1 seconds.").arg(kWait));
    QTimer::singleShot(kWait * 1000, this, [this] {
        m_entry->setEnabled(true);
        m_go->setEnabled(true);
        reset();
        m_entry->setFocus();
    });
}
