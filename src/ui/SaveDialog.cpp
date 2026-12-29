// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveDialog.h"
#include "Async.h"
#include "Devices.h"

#include <QCheckBox>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThread>

static QString safe(QString s)
{
    static const QRegularExpression bad(QStringLiteral("[\\x00-\\x1f/\\\\:*?\"<>|]+"));
    s = s.replace(bad, QStringLiteral("-")).simplified();
    while (s.startsWith(u'.') || s.startsWith(u'-'))
        s.remove(0, 1);
    return s.left(100).trimmed();
}

QString SaveDialog::folderName(const QString &title, const QDate &day)
{
    const QString t = safe(title);
    return t.isEmpty() ? QString() : day.toString(Qt::ISODate) + u' ' + t;
}

QString SaveDialog::pictureName(const QString &camera, const QDateTime &when)
{
    return QStringLiteral("%1-%2.jpg").arg(safe(camera), when.toString(QStringLiteral("yyyyMMddHHmmss")));
}

QString SaveDialog::fileName(const Camera &cam, const QDateTime &from, const QDateTime &to)
{
    const QString f = QStringLiteral("yyyyMMddHHmmss");
    return QStringLiteral("%1-%2-%3.mp4").arg(safe(cam.name), from.toString(f), to.toString(f));
}

// A device refuses in the same way when there is nothing and when it is busy.
static QString whyRefused(const Camera &cam, const QDateTime &from, const QDateTime &to, const char *said)
{
    try {
        const Device d = devices::of(cam.channel);
        NvrHttp http(d.ep, d.cert);
        bool any = false;
        for (QDate day = from.date(); day <= to.date(); day = day.addDays(1))
            for (const Span &s : http.footage(cam.channel, day))
                any = any || (s.start < to && s.end > from);
        return any ? SaveDialog::tr("The recorder is busy. Close other recordings and try again.") : SaveDialog::tr("There's no recording of this time.");
    } catch (const bc::Error &) {
        return QString::fromUtf8(said);
    }
}

SaveDialog::SaveDialog(const QList<Camera> &cams, const QList<int> &chosen, const QDateTime &from,
                       const QDateTime &to, const QString &folder, QWidget *parent)
    : QDialog(parent), m_cams(cams), m_base(folder), m_cancel(std::make_shared<std::atomic<bool>>(false))
{
    setWindowTitle(tr("Save clip"));
    setMinimumWidth(460);
    auto *form = new QFormLayout;
    m_title = new QLineEdit;
    m_title->setPlaceholderText(tr("What happened?"));
    form->addRow(tr("&Name"), m_title);
    const auto time = [&](const QDateTime &t) {
        auto *e = new QDateTimeEdit(t);
        e->setDisplayFormat(QStringLiteral("yyyy-MM-dd  HH:mm:ss"));
        e->setCalendarPopup(true);
        connect(e, &QDateTimeEdit::dateTimeChanged, this, &SaveDialog::check);
        return e;
    };
    m_from = time(from);
    m_to = time(to);
    form->addRow(tr("&From"), m_from);
    form->addRow(tr("&To"), m_to);
    auto *boxes = new QGridLayout;
    for (int i = 0; i < m_cams.size(); ++i) {
        auto *b = new QCheckBox(m_cams[i].name);
        b->setChecked(chosen.contains(m_cams[i].channel));
        connect(b, &QCheckBox::toggled, this, &SaveDialog::check);
        boxes->addWidget(b, i / 2, i % 2);
        m_boxes << b;
    }
    form->addRow(tr("Cameras"), boxes);
    m_notes = new QPlainTextEdit;
    m_notes->setPlaceholderText(tr("Optional. Saved as notes.txt next to the video."));
    m_notes->setFixedHeight(70);
    form->addRow(tr("N&otes"), m_notes);
    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_progress = new QProgressBar;
    m_progress->setRange(0, 1000);
    m_progress->hide();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    m_save = buttons->addButton(tr("Save clip"), QDialogButtonBox::AcceptRole);
    m_save->setDefault(true);
    m_save->setProperty("primary", true);
    connect(m_save, &QPushButton::clicked, this, &SaveDialog::begin);
    connect(buttons, &QDialogButtonBox::rejected, this, &SaveDialog::reject);
    connect(m_title, &QLineEdit::textChanged, this, &SaveDialog::check);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(20, 18, 20, 18);
    box->setSpacing(12);
    form->setVerticalSpacing(10);
    form->setHorizontalSpacing(14);
    auto *quality = new QLabel(tr("Always saved in Clear, exactly as recorded."));
    quality->setObjectName(QStringLiteral("muted"));
    box->addLayout(form);
    box->addWidget(quality);
    box->addWidget(m_status);
    box->addWidget(m_progress);
    box->addWidget(buttons);
    check();
}

SaveDialog::~SaveDialog() { *m_cancel = true; }

void SaveDialog::reject()
{
    *m_cancel = true;
    QDialog::reject();
}

void SaveDialog::check()
{
    const qint64 secs = m_from->dateTime().secsTo(m_to->dateTime());
    int count = 0;
    for (auto *b : m_boxes)
        count += b->isChecked();
    const QString name = folderName(m_title->text(), m_from->date());
    QString problem;
    if (secs <= 0)
        problem = tr("Choose an end time after the start time.");
    else if (secs > 6 * 3600)
        problem = tr("Clips can be up to 6 hours long.");
    else if (!count)
        problem = tr("Select at least one camera.");
    else if (name.isEmpty())
        problem = tr("Enter a name to save it.");
    m_save->setEnabled(problem.isEmpty());
    m_status->setText(problem.isEmpty() ? tr("Will be saved to %1").arg(QDir::toNativeSeparators(m_base + u'/' + name)) : problem);
}

void SaveDialog::begin()
{
    check();
    if (!m_save->isEnabled())
        return;
    const QString dir = m_base + u'/' + folderName(m_title->text(), m_from->date());
    const QDateTime from = m_from->dateTime(), to = m_to->dateTime();
    const QString notes = m_notes->toPlainText().trimmed(), title = m_title->text().trimmed();
    QList<Camera> cams;
    for (int i = 0; i < m_boxes.size(); ++i)
        if (m_boxes[i]->isChecked())
            cams << m_cams[i];
    for (QWidget *w : std::initializer_list<QWidget *>{m_title, m_from, m_to, m_notes, m_save})
        w->setEnabled(false);
    for (auto *b : m_boxes)
        b->setEnabled(false);
    m_progress->setValue(0);
    m_progress->show();
    m_status->setText(m_ready.hasExpired() ? tr("Saving…") : tr("Saving… The recorder needs a few seconds to finish the newest video."));

    const auto cancel = m_cancel;
    QPointer<SaveDialog> self(this);
    runAsync(this, [=, ready = m_ready] {
        while (!ready.hasExpired()) {
            if (cancel->load())
                throw bc::Cancelled();
            QThread::msleep(50);
        }
        if (!QDir().mkpath(dir))
            throw bc::Error(QStringLiteral("Couldn't create the folder %1. Check your free disk space and folder permissions.").arg(dir));
        QStringList files, shortOnes;
        QString failed;
        for (int i = 0; i < cams.size(); ++i) {
            QString name = fileName(cams[i], from, to);
            for (int n = 2; files.contains(name); ++n) // two recorders can both have a "Front door"
                name = fileName(cams[i], from, to).chopped(4) + QStringLiteral(" (%1).mp4").arg(n);
            const QString path = dir + u'/' + name;
            int last = -1;
            recordings::Clip clip;
            try {
                clip = recordings::save(devices::of(cams[i].channel).ep, cams[i], from, to, true, path, [&](double p) {
                    const int v = int((i + p) / double(cams.size()) * 1000);
                    if (v != last) {
                        last = v;
                        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, v] {
                            if (self)
                                self->m_progress->setValue(v);
                        }, Qt::QueuedConnection);
                    }
                    return !cancel->load();
                });
            } catch (const bc::Cancelled &) {
                throw;
            } catch (const bc::Error &e) { // the other cameras may still have it
                failed = dynamic_cast<const bc::Busy *>(&e) ? whyRefused(cams[i], from, to, e.what()) : QString::fromUtf8(e.what());
                shortOnes << QStringLiteral("%1: %2").arg(cams[i].name, failed);
                continue;
            }
            files << QFileInfo(path).fileName();
            const qint64 wanted = from.secsTo(to);
            if (clip.seconds < double(wanted) - qMin(5.0, double(wanted) / 10))
                shortOnes << QStringLiteral("%1: %2 of %3 seconds").arg(cams[i].name).arg(qRound(clip.seconds)).arg(wanted);
        }
        if (files.isEmpty()) {
            QDir().rmdir(dir); // if it is empty
            throw bc::Error(cams.size() == 1 ? failed : shortOnes.join(u'\n'));
        }
        if (!notes.isEmpty() && !QFileInfo::exists(dir + QStringLiteral("/notes.txt"))) {
            QSaveFile f(dir + QStringLiteral("/notes.txt"));
            const QString text = QStringLiteral("%1\n\n%2\n\n%3 to %4\n%5\n").arg(title, notes, from.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                                                                               to.toString(QStringLiteral("HH:mm:ss")), files.join(u'\n'));
            if (!f.open(QIODevice::WriteOnly) || f.write(text.toUtf8()) < 0 || !f.commit())
                throw bc::Error(QStringLiteral("Your video was saved, but notes.txt wasn't. Check your free disk space and folder permissions."));
        }
        return std::pair(dir, shortOnes.join(u'\n'));
    }, [this](const std::pair<QString, QString> &r) {
        emit saved(r.first, r.second);
        accept();
    }, [this](const QString &error) {
        for (QWidget *w : std::initializer_list<QWidget *>{m_title, m_from, m_to, m_notes})
            w->setEnabled(true);
        for (auto *b : m_boxes)
            b->setEnabled(true);
        m_progress->hide();
        check();
        m_status->setText(error);
    });
}
