// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EditorStart.h"
#include "CutPage.h"

#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

EditorStart::EditorStart(QWidget *parent) : QWidget(parent)
{
    const auto text = [](const QString &t, const char *kind) {
        auto *l = new QLabel(t);
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        l->setObjectName(QString::fromLatin1(kind));
        return l;
    };
    auto *all = new QVBoxLayout(this);
    all->setSpacing(14);
    all->addWidget(text(tr("Video editor"), "heading"));
    all->addWidget(text(tr("Keep the parts you want, from one camera or several, and save them as one video. To begin, open Recordings, hold Shift and drag on the timeline to select a part, then click Cut."), "muted"));
    auto *begin = new QPushButton(tr("Go to Recordings"));
    begin->setObjectName(QStringLiteral("editorBegin"));
    begin->setProperty("primary", true);
    connect(begin, &QPushButton::clicked, this, &EditorStart::recordingsWanted);
    all->addWidget(begin, 0, Qt::AlignLeft);
    m_saved = new QFrame;
    m_saved->setObjectName(QStringLiteral("card"));
    auto *box = new QVBoxLayout(m_saved);
    box->setContentsMargins(18, 16, 18, 18);
    box->setSpacing(10);
    box->addWidget(text(tr("Your last cut"), "title"));
    m_what = text({}, "muted");
    box->addWidget(m_what);
    auto *line = new QHBoxLayout;
    auto *go = new QPushButton(tr("Resume"));
    go->setObjectName(QStringLiteral("editorResume"));
    connect(go, &QPushButton::clicked, this, &EditorStart::resumeWanted);
    auto *drop = new QPushButton(tr("Discard…"));
    drop->setObjectName(QStringLiteral("editorDiscard"));
    connect(drop, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, tr("Discard your last cut?"), tr("Your changes and the copied video are deleted from this computer. Your recordings and anything you've saved stay."),
                                  QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Discard)
            return;
        CutPage::discard();
        refresh();
        emit discarded();
    });
    line->addWidget(go);
    line->addWidget(drop);
    line->addStretch();
    box->addLayout(line);
    all->addWidget(m_saved);
    all->addStretch();
    refresh();
}

void EditorStart::refresh()
{
    const auto s = CutPage::saved();
    m_saved->setVisible(s.has_value());
    if (!s)
        return;
    const QString size = s->bytes < 1'000'000'000 ? tr("%1 MB").arg(qMax<qint64>(1, s->bytes / 1'000'000)) : tr("%1 GB").arg(QLocale().toString(double(s->bytes) / 1e9, 'f', 1));
    m_what->setText(tr("%1, recorded %2. Last changed %3. It takes up %4.").arg(s->cameras.join(QStringLiteral(", ")), s->from.toString(QStringLiteral("ddd d MMM, HH:mm")),
                                                                              s->touched.toString(QStringLiteral("ddd d MMM, HH:mm")), size));
}
