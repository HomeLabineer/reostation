// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "CutSave.h"
#include "Async.h"
#include "SaveDialog.h"

#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>

CutSave::CutSave(const movie::Plan &plan, bool asMovie, const QString &folder, QWidget *parent)
    : QDialog(parent), m_plan(plan), m_movie(asMovie), m_base(folder), m_day(QDateTime::fromMSecsSinceEpoch(plan.edit.kept().value(0).from).date())
{
    setWindowTitle(asMovie ? tr("Save as one video") : tr("Save originals"));
    setMinimumWidth(460);
    m_title = new QLineEdit;
    m_title->setPlaceholderText(tr("What happened?"));
    auto *form = new QFormLayout;
    form->setHorizontalSpacing(14);
    form->addRow(tr("&Name"), m_title);
    const int parts = int(plan.edit.kept().size() * plan.cameras.size());
    auto *what = new QLabel(asMovie ? tr("One %1-second video, %2 × %3, cut to the exact frame.").arg(qRound(double(plan.edit.length()) / 1000)).arg(plan.size.width()).arg(plan.size.height())
                                    : tr("%n file(s), exactly as recorded. Each may start a few seconds early, because unedited video can only start at certain points.", nullptr, parts));
    const auto &all = plan.edit.pieces();
    if (!asMovie && std::any_of(all.begin(), all.end(), [](const Edit::Piece &p) { return !p.removed && p.zoom() > 1; }))
        what->setText(what->text() + u' ' + tr("These files show the full picture, without your zoom."));
    what->setObjectName(QStringLiteral("muted"));
    what->setWordWrap(true);
    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_progress = new QProgressBar;
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);
    m_progress->hide();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    m_save = buttons->addButton(tr("Save"), QDialogButtonBox::AcceptRole);
    m_save->setDefault(true);
    m_save->setProperty("primary", true);
    connect(m_save, &QPushButton::clicked, this, &CutSave::begin);
    connect(buttons, &QDialogButtonBox::rejected, this, &CutSave::reject);
    connect(m_title, &QLineEdit::textChanged, this, &CutSave::check);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(20, 18, 20, 18);
    box->setSpacing(12);
    box->addLayout(form);
    box->addWidget(what);
    box->addWidget(m_status);
    box->addWidget(m_progress);
    box->addWidget(buttons);
    for (QLabel *l : {what, m_status}) // room for wrapped text, which windows forget to make
        l->setMinimumHeight(l->fontMetrics().lineSpacing() * (l == what && !asMovie ? 4 : 2) + 2);
    m_status->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    what->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    check();
}

void CutSave::reject()
{
    *m_cancel = true;
    QDialog::reject();
}

void CutSave::check()
{
    const QString name = SaveDialog::folderName(m_title->text(), m_day);
    m_save->setEnabled(!name.isEmpty());
    m_status->setText(name.isEmpty() ? tr("Enter a name to save it.") : tr("Will be saved to %1").arg(QDir::toNativeSeparators(m_base + u'/' + name)));
}

// A free name next to what is already there; nothing is ever replaced.
static QString freeName(const QString &path)
{
    const QFileInfo f(path);
    QString out = path;
    for (int i = 2; QFileInfo::exists(out); ++i)
        out = f.path() + u'/' + f.completeBaseName() + QStringLiteral(" (%1).").arg(i) + f.suffix();
    return out;
}

void CutSave::begin()
{
    check();
    if (!m_save->isEnabled())
        return;
    const QString name = SaveDialog::folderName(m_title->text(), m_day), dir = m_base + u'/' + name;
    m_title->setEnabled(false);
    m_save->setEnabled(false);
    m_progress->setValue(0);
    m_progress->show();
    m_status->setText(m_movie ? tr("Creating the video…") : tr("Saving…"));
    QPointer<CutSave> self(this);
    const auto cancel = m_cancel;
    const auto shared = std::make_shared<int>(-1);
    const auto tell = [self, cancel, shared](double p) {
        if (const int v = int(p * 1000); v != *shared) {
            *shared = v;
            QMetaObject::invokeMethod(QCoreApplication::instance(), [self, v] {
                if (self)
                    self->m_progress->setValue(v);
            }, Qt::QueuedConnection);
        }
        return !cancel->load();
    };
    runAsync(this, [plan = m_plan, asMovie = m_movie, dir, name, tell] {
        if (!QDir().mkpath(dir))
            throw bc::Error(QStringLiteral("Couldn't create the folder %1. Check your free disk space and folder permissions.").arg(dir));
        // The file gets its name only once it is complete.
        const auto write = [](const QString &path, const auto &make) {
            const QString part = path + QStringLiteral(".part");
            try {
                make(part);
            } catch (...) {
                QFile::remove(part);
                throw;
            }
            if (!QFile::rename(part, path)) {
                QFile::remove(part);
                throw bc::Error(QStringLiteral("Couldn't save %1. Check your free disk space and folder permissions.").arg(path));
            }
        };
        if (asMovie) {
            write(freeName(dir + u'/' + name + QStringLiteral(".mp4")), [&](const QString &p) { movie::render(plan, p, tell); });
            return dir;
        }
        const auto kept = plan.edit.kept();
        const double count = double(kept.size() * plan.cameras.size());
        int done = 0, written = 0;
        for (const Footage &f : plan.cameras) {
            Camera cam;
            cam.name = f.name;
            for (const auto &r : kept) {
                // Where the camera has a hole, take what lies next to it inside this part.
                std::optional<qint64> a, b;
                for (qint64 t = r.from; t < r.to && !a; t += 200)
                    a = f.find(t);
                for (qint64 t = r.to; t > r.from && !b; t -= 200)
                    b = f.find(t);
                if (a && b && *b > *a) {
                    const QString path = dir + u'/' + SaveDialog::fileName(cam, QDateTime::fromMSecsSinceEpoch(r.from), QDateTime::fromMSecsSinceEpoch(r.to));
                    write(freeName(path), [&](const QString &p) {
                        movie::copyPart(f.path, p, *a, *b, [&](double v) { return tell((done + v) / count); });
                    });
                    ++written;
                }
                ++done;
            }
        }
        if (!written)
            throw bc::Error(QStringLiteral("The parts you kept contain no recording. Select a part that has one."));
        return dir;
    }, [this](const QString &folder) {
        emit saved(folder);
        accept();
    }, [this](const QString &error) {
        m_title->setEnabled(true);
        m_progress->hide();
        check();
        m_status->setText(error);
    });
}
