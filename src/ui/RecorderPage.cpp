// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "RecorderPage.h"
#include "Async.h"

#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QMutex>
#include <QProgressBar>
#include <QRegularExpression>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QWaitCondition>
#include <thread>

struct RecorderMonitor::Job {
    QMutex mutex;
    QWaitCondition wake;
    bool stopped = false;
    bc::Session *session = nullptr;
    std::thread thread;
};

void RecorderMonitor::start(const bc::Endpoint &ep)
{
    stop();
    auto job = std::make_shared<Job>();
    m_job = job;
    QPointer<RecorderMonitor> self(this);
    job->thread = std::thread([job = job.get(), ep, self] {
        const auto rest = [job](int ms) { // false once stopped
            QMutexLocker lock(&job->mutex);
            if (!job->stopped)
                job->wake.wait(&job->mutex, QDeadlineTimer(ms));
            return !job->stopped;
        };
        static const QRegularExpression cpu(QStringLiteral("<cpuUseRate>(\\d+)<")), net(QStringLiteral("<netDataRate>(\\d+)<"));
        do {
            try {
                bc::Session s(ep);
                struct Register {
                    Job *job;
                    Register(Job *j, bc::Session *s) : job(j)
                    {
                        QMutexLocker lock(&j->mutex);
                        if (j->stopped)
                            throw bc::Cancelled();
                        j->session = s;
                    }
                    ~Register() { QMutexLocker lock(&job->mutex); job->session = nullptr; }
                } reg(job, &s);
                s.login();
                do {
                    const QString x = QString::fromUtf8(s.request(122, -1, {}));
                    RecorderLoad l;
                    if (const auto m = cpu.match(x); m.hasMatch())
                        l.cpu = m.captured(1).toInt();
                    if (const auto m = net.match(x); m.hasMatch())
                        l.networkMb = m.captured(1).toDouble() / 1e6;
                    QMetaObject::invokeMethod(QCoreApplication::instance(), [self, l] {
                        if (self)
                            emit self->updated(l);
                    }, Qt::QueuedConnection);
                } while (rest(4000));
            } catch (const bc::Rejected &) {
                return;
            } catch (const bc::Refused &) { // it doesn't share this, and won't tomorrow
                return;
            } catch (const std::exception &) { // busy, restarting or too old to say; try again later
            }
        } while (rest(30000));
    });
}

void RecorderMonitor::stop()
{
    if (!m_job)
        return;
    {
        QMutexLocker lock(&m_job->mutex);
        m_job->stopped = true;
        if (m_job->session)
            m_job->session->cancel();
        m_job->wake.wakeAll();
    }
    m_job->thread.join();
    m_job.reset();
}

RecorderCard::RecorderCard(int number, bool small, QWidget *parent) : QPushButton(parent), m_number(number)
{
    setObjectName(QStringLiteral("cardButton"));
    setCheckable(true);
    setFocusPolicy(Qt::TabFocus);
    setMinimumHeight(small ? 58 : 86);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(12, 10, 12, 12);
    box->setSpacing(5);
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("title"));
    m_title->setTextFormat(Qt::PlainText);
    m_text = new QLabel;
    m_text->setObjectName(QStringLiteral("muted"));
    m_text->setVisible(!small);
    m_bar = new QProgressBar;
    m_bar->setTextVisible(false);
    for (QWidget *w : std::initializer_list<QWidget *>{m_title, m_text, m_bar}) {
        w->setAttribute(Qt::WA_TransparentForMouseEvents);
        box->addWidget(w);
    }
    m_monitor = new RecorderMonitor(this);
    connect(m_monitor, &RecorderMonitor::updated, this, [this](const RecorderLoad &l) {
        if (l.cpu >= 0) {
            m_text->setText(tr("Processor use: %1%").arg(l.cpu));
            m_bar->setValue(l.cpu);
        }
        m_load = l;
        emit loaded(l);
    });
    setName({});
}

void RecorderCard::setName(const QString &name, bool single)
{
    if (single) { // it doesn't say how busy it is
        m_text->setText(tr("Standalone camera"));
        m_bar->hide();
    }
    m_title->setText(name.isEmpty() ? tr("Not connected") : name);
    setAccessibleName(name.isEmpty() ? tr("Recorder details") : tr("%1: details").arg(name));
    setToolTip(tr("Processor, disks and cameras (Ctrl+3)"));
}

void RecorderCard::run(bool on)
{
    const Device d = devices::get(m_number);
    on && d.valid() ? m_monitor->start(d.ep) : m_monitor->stop();
}

static QLabel *label(const QString &text, const char *kind = nullptr)
{
    auto *l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (kind)
        l->setObjectName(QString::fromLatin1(kind));
    return l;
}

static QFrame *card(QBoxLayout **inside, const QString &title)
{
    auto *f = new QFrame;
    f->setObjectName(QStringLiteral("card"));
    auto *box = new QVBoxLayout(f);
    box->setContentsMargins(18, 16, 18, 18);
    box->setSpacing(8);
    box->addWidget(label(title, "muted"));
    *inside = box;
    return f;
}

static void clear(QLayout *l)
{
    while (QLayoutItem *i = l->takeAt(0)) {
        if (QWidget *w = i->widget())
            w->deleteLater();
        if (QLayout *inner = i->layout())
            clear(inner);
        delete i;
    }
}

static QString sizeText(double gb)
{
    return gb >= 1000 ? RecorderPage::tr("%1 TB").arg(QLocale().toString(gb / 1000, 'f', 1)) : RecorderPage::tr("%1 GB").arg(QLocale().toString(gb, 'f', 0));
}

RecorderPage::RecorderPage(QWidget *parent) : QWidget(parent)
{
    auto *body = new QWidget;
    body->setObjectName(QStringLiteral("scrollBody"));
    auto *all = new QVBoxLayout(body);
    all->setContentsMargins(4, 4, 12, 12);
    all->setSpacing(14);
    m_model = label(tr("Recorder"), "heading");
    all->addWidget(m_model);

    auto *row = new QHBoxLayout;
    row->setSpacing(14);
    QBoxLayout *in;
    row->addWidget(card(&in, tr("Processor")), 1);
    m_cpu = label(QStringLiteral("–"), "big");
    m_cpuBar = new QProgressBar;
    m_cpuBar->setTextVisible(false);
    m_cpuBar->setAccessibleName(tr("Processor use"));
    in->addWidget(m_cpu);
    in->addWidget(m_cpuBar);
    in->addStretch();
    row->addWidget(card(&in, tr("Network")), 1);
    m_network = label(QStringLiteral("–"), "big");
    in->addWidget(m_network);
    in->addWidget(label(tr("Total data sent to viewers"), "muted"));
    in->addStretch();
    row->addWidget(card(&in, tr("Oldest recording")), 1);
    m_storage = label(QStringLiteral("–"), "big");
    m_storageNote = label({}, "muted");
    in->addWidget(m_storage);
    in->addWidget(m_storageNote);
    in->addStretch();
    all->addLayout(row);

    auto *row2 = new QHBoxLayout;
    row2->setSpacing(14);
    row2->addWidget(card(&in, tr("Disks")), 1);
    m_disks = new QVBoxLayout;
    m_disks->setSpacing(6);
    in->addLayout(m_disks);
    in->addStretch();
    row2->addWidget(card(&in, tr("System")), 1);
    m_about = new QGridLayout;
    m_about->setHorizontalSpacing(24);
    m_about->setVerticalSpacing(8);
    m_about->setColumnStretch(1, 1);
    in->addLayout(m_about);
    in->addStretch();
    all->addLayout(row2);

    all->addWidget(card(&in, tr("Cameras")));
    m_cameras = new QGridLayout;
    m_cameras->setHorizontalSpacing(28);
    m_cameras->setVerticalSpacing(10);
    m_cameras->setColumnStretch(5, 1);
    in->addLayout(m_cameras);
    all->addStretch();

    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(body);
    scroll->viewport()->setAutoFillBackground(false);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->addWidget(scroll);
}

void RecorderPage::setDevice(const Device &d, const QList<Camera> &cams)
{
    m_number = d.number;
    m_name = devices::all().size() > 1 || d.single ? d.name : QString();
    m_single = d.single;
    m_ep = d.ep;
    m_cert = d.cert;
    m_info = {};
    m_cams.clear();
    for (const Camera &c : cams)
        if (devices::numberOf(c.channel) == d.number)
            m_cams << c;
    setLoad({});
    m_loaded = false;
    m_cameraInfo.clear();
    m_oldest = {};
    m_walking = false;
    ++m_device;
    refresh(false);
}

void RecorderPage::setLoad(const RecorderLoad &l)
{
    m_cpu->setText(l.cpu < 0 ? QStringLiteral("–") : QStringLiteral("%1%").arg(l.cpu));
    m_cpuBar->setValue(qMax(0, l.cpu));
    m_network->setText(l.networkMb < 0 ? QStringLiteral("–") : tr("%1 MB/s").arg(QLocale().toString(l.networkMb, 'f', 1)));
}

void RecorderPage::refresh(bool all)
{
    const int request = ++m_request;
    const auto ep = m_ep;
    const auto cert = m_cert;
    const auto cams = m_cams;
    const auto failed = [=, this](const QString &e) {
        if (request == m_request)
            emit message(e);
    };
    runAsync(this, [=] {
        const RecorderInfo r = NvrHttp(ep, cert).recorder();
        return std::pair(r, QDateTime::currentDateTime());
    }, [=, this](const std::pair<RecorderInfo, QDateTime> &r) {
        if (request != m_request)
            return;
        m_info = r.first;
        m_clockOff = r.second.secsTo(m_info.clock);
        m_loaded = true;
        fill();
        emit infoChanged();
    }, failed);
    if (m_cameraInfo.isEmpty())
        runAsync(this, [=] {
            NvrHttp http(ep, cert);
            QList<CameraInfo> out;
            for (const Camera &c : cams)
                if (c.online)
                    try {
                        out << http.camera(c.channel);
                    } catch (const bc::Error &) { // one camera that won't say shouldn't hide the others
                    }
            return out;
        }, [=, this](const QList<CameraInfo> &c) {
            if (request != m_request)
                return;
            m_cameraInfo = c;
            fill();
        }, failed);
    if (!all || m_oldest.isValid() || m_walking)
        return;
    // How far back footage goes: back until a month has nothing. Each month costs the recorder
    // about two seconds, so one camera answers for all.
    const auto one = std::find_if(cams.begin(), cams.end(), [](const Camera &c) { return c.online; });
    if (one == cams.end())
        return;
    m_walking = true;
    const int device = m_device;
    runAsync(this, [=, ch = one->channel] {
        NvrHttp http(ep, cert);
        QDate oldest, month = QDate::currentDate();
        for (int i = 0; i < 24; ++i, month = month.addMonths(-1)) {
            const auto days = http.daysWithFootage(ch, month.year(), month.month());
            if (days.isEmpty())
                break;
            oldest = QDate(month.year(), month.month(), days.first());
        }
        return oldest;
    }, [=, this](const QDate &oldest) {
        if (device != m_device)
            return;
        m_walking = false;
        m_oldest = oldest;
        fill();
    }, [=, this](const QString &e) {
        if (device == m_device)
            m_walking = false;
        failed(e);
    });
}

void RecorderPage::fill()
{
    m_model->setText(!m_name.isEmpty() ? m_name : m_info.model.isEmpty() ? tr("Recorder") : tr("Reolink %1").arg(m_info.model));
    clear(m_disks);
    double total = 0;
    for (const Disk &d : m_info.disks) {
        total += d.totalGb;
        auto *line = new QHBoxLayout;
        line->addWidget(label(m_single ? tr("Memory card") : tr("Disk %1").arg(d.number)));
        line->addStretch();
        line->addWidget(label(m_single && !d.ok ? tr("Not in use. Erase it in Settings to start using it.") : !d.ok ? tr("Not in use. Check it in the recorder's menu.") : tr("%1, %2 free").arg(sizeText(d.totalGb), sizeText(d.freeGb)), "muted"));
        m_disks->addLayout(line);
        auto *bar = new QProgressBar;
        bar->setTextVisible(false);
        bar->setValue(d.totalGb > 0 ? qRound((1 - d.freeGb / d.totalGb) * 100) : 0);
        bar->setAccessibleName(tr("Disk %1, space used").arg(d.number));
        m_disks->addWidget(bar);
        m_disks->addSpacing(6);
    }
    auto *full = label(!m_single ? tr("Full disks are normal. New recordings replace the oldest ones.") : m_info.disks.isEmpty() ? tr("This camera has no memory card, so it can't store recordings.") : tr("A full card is normal. New recordings replace the oldest ones."), "muted");
    full->setWordWrap(true);
    m_disks->addWidget(full);
    m_storage->setText(m_oldest.isValid() ? QLocale().toString(m_oldest, QStringLiteral("d MMM yyyy")) : QStringLiteral("–"));
    m_storageNote->setText(m_oldest.isValid() ? tr("%1 days of recordings, %2 of storage").arg(m_oldest.daysTo(QDate::currentDate())).arg(sizeText(total)) : tr("%1 of storage").arg(sizeText(total)));

    clear(m_about);
    int row = 0;
    const auto add = [&](const QString &k, const QString &v) {
        m_about->addWidget(label(k, "muted"), row, 0, Qt::AlignTop);
        auto *value = label(v);
        value->setWordWrap(true);
        m_about->addWidget(value, row++, 1);
    };
    add(tr("Model"), m_info.model);
    add(tr("Firmware"), m_info.firmware);
    add(tr("Hardware"), m_info.hardware);
    add(tr("Address"), m_ep.host); // or a name
    const qint64 off = qAbs(m_clockOff);
    add(tr("Clock"), off <= 2 ? tr("Correct") : m_clockOff > 0 ? tr("%1 s ahead of this computer").arg(off) : tr("%1 s behind this computer").arg(off));
    int online = 0;
    for (const Camera &c : m_cams)
        online += c.online;
    add(tr("Cameras"), tr("%1 of %2 online").arg(online).arg(m_cams.size()));
    if (!m_single)
        add(tr("Memory and uptime"), tr("Reolink recorders don't report these"));

    clear(m_cameras);
    int col = 0;
    for (const QString &h : {tr("Name"), tr("Model"), tr("Clear video"), tr("Frame rate and bitrate"), tr("Firmware")})
        m_cameras->addWidget(label(h, "section"), 0, col++);
    row = 1;
    for (const Camera &c : m_cams) {
        m_cameras->addWidget(label(c.name), row, 0);
        const CameraInfo *i = nullptr;
        for (const CameraInfo &x : m_cameraInfo)
            if (x.channel == c.channel)
                i = &x;
        if (i) {
            m_cameras->addWidget(label(i->model), row, 1);
            m_cameras->addWidget(label(QStringLiteral("%1 × %2  %3").arg(i->size.width()).arg(i->size.height()).arg(i->codec), "muted"), row, 2);
            m_cameras->addWidget(label(tr("%1 fps, %2 Mbit/s").arg(i->fps).arg(QLocale().toString(i->kbps / 1024.0, 'f', 1)), "muted"), row, 3);
            m_cameras->addWidget(label(i->firmware, "muted"), row, 4);
        } else {
            m_cameras->addWidget(label(c.online ? QStringLiteral("…") : tr("Offline"), "muted"), row, 1);
        }
        ++row;
    }
}
