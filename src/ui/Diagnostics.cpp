// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Diagnostics.h"
#include "Health.h"
#include "Async.h"
#include "DeviceSettings.h"

#include <QtGlobal>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include <QCheckBox>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QLabel>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <mpv/client.h>

namespace diagnostics {

const char *const kIssues = "https://github.com/HomeLabineer/reostation/issues/new?template=bug_report.yml";
const char *const kEmail = "hello@homelabineer.com";

static bool s_crashed = false;

static QString marker()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/running");
}

#ifdef Q_OS_WIN
static HANDLE s_marker = INVALID_HANDLE_VALUE;

// Held for as long as it runs: nobody else can open it meanwhile.
void begin()
{
    const HANDLE h = CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(marker()).utf16()), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) // another one is running, and that is no crash
        return;
    char c;
    DWORD n = 0;
    s_crashed = ReadFile(h, &c, 1, &n, nullptr) && n == 1;
    if (!s_crashed)
        WriteFile(h, "1", 1, &n, nullptr);
    s_marker = h;
}

void end()
{
    if (s_marker == INVALID_HANDLE_VALUE)
        return;
    CloseHandle(s_marker);
    QFile::remove(marker());
    s_marker = INVALID_HANDLE_VALUE;
}
#else
static int s_marker = -1;

// Held for as long as it runs. A process number wouldn't do: in a Flatpak it is nearly always the same one.
void begin()
{
    const int fd = ::open(QFile::encodeName(marker()).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0)
        return;
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) { // another one is running, and that is no crash
        ::close(fd);
        return;
    }
    char c;
    s_crashed = ::read(fd, &c, 1) == 1;
    const QByteArray pid = QByteArray::number(qint64(getpid()));
    [[maybe_unused]] const bool ok = ::ftruncate(fd, 0) == 0 && ::pwrite(fd, pid.constData(), size_t(pid.size()), 0) == pid.size();
    s_marker = fd;
}

void end()
{
    if (s_marker < 0)
        return;
    QFile::remove(marker());
    ::close(s_marker);
    s_marker = -1;
}
#endif

static QtMessageHandler s_before = nullptr;

void listen()
{
    s_before = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &c, const QString &t) {
        if (type != QtDebugMsg && type != QtInfoMsg)
            logbook::add(QStringLiteral("Qt"), t);
        if (s_before)
            s_before(type, c, t);
    });
}

static QString line(const QString &what, const QString &is) { return QStringLiteral("%1: %2\n").arg(what, is.isEmpty() ? QStringLiteral("unknown") : is); }

QString system()
{
    QString out = line(QStringLiteral("ReoStation"), QStringLiteral(REOSTATION_VERSION) + (QFile::exists(QStringLiteral("/.flatpak-info")) ? QStringLiteral(" (Flatpak)") : QString()));
    if (s_crashed)
        out += line(QStringLiteral("Last run"), QStringLiteral("ended unexpectedly"));
    out += line(QStringLiteral("System"), QStringLiteral("%1, %2 %3, %4").arg(QSysInfo::prettyProductName(), QSysInfo::kernelType(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture()));
    out += line(QStringLiteral("Desktop"), QStringLiteral("%1, %2").arg(qEnvironmentVariable("XDG_CURRENT_DESKTOP", QStringLiteral("unknown")), QGuiApplication::platformName()));
    out += line(QStringLiteral("Qt"), QString::fromLatin1(qVersion()));
    if (mpv_handle *m = mpv_create()) {
        mpv_initialize(m);
        for (const char *k : {"mpv-version", "ffmpeg-version"}) {
            char *v = mpv_get_property_string(m, k);
            out += line(QString::fromLatin1(k).section(u'-', 0, 0), QString::fromUtf8(v));
            mpv_free(v);
        }
        mpv_terminate_destroy(m);
    }
    QOffscreenSurface surface;
    surface.create();
    QOpenGLContext gl;
    if (gl.create() && gl.makeCurrent(&surface)) {
        const auto s = [&](GLenum w) { return QString::fromLatin1(reinterpret_cast<const char *>(gl.functions()->glGetString(w))); };
        out += line(QStringLiteral("Graphics"), QStringLiteral("%1, OpenGL %2").arg(s(GL_RENDERER), s(GL_VERSION)));
        gl.doneCurrent();
    } else {
        out += line(QStringLiteral("Graphics"), QStringLiteral("no OpenGL"));
    }
    QStringList screens;
    for (const QScreen *s : QGuiApplication::screens())
        screens << QStringLiteral("%1 x %2 at %3%").arg(s->size().width()).arg(s->size().height()).arg(qRound(s->devicePixelRatio() * 100));
    out += line(QStringLiteral("Screens"), screens.join(QStringLiteral(", ")));
    out += line(QStringLiteral("Language"), QLocale().name());
    out += line(QStringLiteral("Memory"), health::line());
    return out;
}

Scrubber scrubber(const State &s)
{
    Scrubber x;
    int n = 0;
    for (const auto &r : s.settings.recorders) {
        const QString number = QString::number(++n);
        x.place(r.host, QStringLiteral("<address %1>").arg(number));
        x.hide(r.name, QStringLiteral("<recorder %1>").arg(number));
        if (r.user != u"admin")
            x.hide(r.user, QStringLiteral("<user>"));
    }
    for (const Device &d : ::devices::all())
        x.secret(d.ep.password);
    for (const Device &d : ::devices::all())
        if (d.single) // named by its owner; a recorder without a name of its own has its model's
            x.hide(d.name, QStringLiteral("<camera>"));
    n = 0;
    for (const Camera &c : s.cameras) {
        x.hide(c.name, QStringLiteral("<camera %1>").arg(++n));
        x.hide(c.uid, QStringLiteral("<id>"));
    }
    for (const QString &name : s.settings.reportNames) // those of devices that can't be reached now, and older ones
        x.hide(name, QStringLiteral("<camera>"));
    for (const CameraGroup &g : s.settings.groups)
        x.hide(g.name, QStringLiteral("<group>"));
    x.hide(s.settings.clipFolder, QStringLiteral("<clip folder>"));
    x.hide(QSysInfo::machineHostName(), QStringLiteral("<computer>"));
    x.hide(qEnvironmentVariable("USER"), QStringLiteral("<user>"));
    x.hide(qEnvironmentVariable("USERNAME"), QStringLiteral("<user>")); // Windows
    return x;
}

QString devices(const State &s)
{
    // Only fields that say what kind of thing it is are taken over, so names never get in.
    QString out;
    int n = 0;
    for (const auto &r : s.settings.recorders) {
        const Device d = ::devices::get(r.number);
        const QString who = QStringLiteral("Device %1").arg(++n);
        if (!d.valid()) {
            out += line(who, QStringLiteral("not connected"));
            continue;
        }
        try {
            NvrHttp http(d.ep, d.cert);
            const RecorderInfo i = http.recorder();
            out += line(who, QStringLiteral("%1, %2, firmware %3, hardware %4").arg(d.single ? QStringLiteral("camera on its own") : QStringLiteral("recorder"), i.model, i.firmware, i.hardware));
            QStringList disks;
            for (const Disk &k : i.disks)
                disks << (k.ok ? QStringLiteral("%1 GB").arg(qRound(k.totalGb)) : QStringLiteral("not in use"));
            out += line(QStringLiteral("  Disks"), disks.isEmpty() ? QStringLiteral("none") : disks.join(QStringLiteral(", ")));
            if (const qint64 off = qAbs(i.ahead); off > 5)
                out += line(QStringLiteral("  Clock"), QStringLiteral("%1 s off").arg(off));
            for (const Camera &c : s.cameras) {
                if (::devices::numberOf(c.channel) != r.number)
                    continue;
                if (::devices::secondLens(c.channel)) {
                    out += QStringLiteral("    with a second lens\n");
                    continue;
                }
                const QString label = QStringLiteral("  Channel %1").arg(::devices::wire(c.channel) + 1);
                if (!c.online) {
                    out += line(label, QStringLiteral("offline"));
                    continue;
                }
                try {
                    const CameraInfo k = http.camera(c.channel);
                    out += line(label, QStringLiteral("%1, firmware %2, %3 x %4 %5, %6 fps").arg(k.model, k.firmware).arg(k.size.width()).arg(k.size.height()).arg(k.codec).arg(k.fps));
                } catch (const bc::Error &e) {
                    out += line(label, QString::fromUtf8(e.what()));
                }
            }
        } catch (const std::exception &e) {
            out += line(who, QStringLiteral("doesn't answer: %1").arg(QString::fromUtf8(e.what())));
        }
    }
    if (n == 0)
        out = QStringLiteral("none set up\n");
    for (const QString &p : s.problems)
        out += line(QStringLiteral("Problem"), p);
    return scrubber(s).clean(out, false);
}

QString settings(const State &s)
{
    const auto on = [](bool b) { return b ? QStringLiteral("on") : QStringLiteral("off"); };
    QString out;
    for (const QString &f : s.facts)
        out += f + u'\n';
    const Settings &t = s.settings;
    out += line(QStringLiteral("Theme"), t.theme);
    out += line(QStringLiteral("Detection boxes"), on(t.boxes));
    out += line(QStringLiteral("Labels"), QStringLiteral("names %1, time %2").arg(on(t.names), on(t.clock)));
    out += line(QStringLiteral("Alerts"), QStringLiteral("%1, doorbell %2, quiet hours %3").arg(on(t.alerts.on), on(t.doorbell), on(t.alerts.quiet)));
    out += line(QStringLiteral("Recent alerts"), on(t.recent));
    out += line(QStringLiteral("Tray"), on(t.tray));
    out += line(QStringLiteral("PIN"), on(!t.pin.isEmpty()));
    return scrubber(s).clean(out);
}

QString log(const State &s) { return scrubber(s).clean(logbook::last(200).join(u'\n')); }

QString before(const State &s) { return s_crashed ? scrubber(s).clean(logbook::before().join(u'\n')) : QString(); }

} // namespace diagnostics

ReportDialog::ReportDialog(const diagnostics::State &s, QWidget *parent) : QDialog(parent), m_state(s)
{
    setWindowTitle(tr("Report a problem"));
    resize(820, 640);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(20, 18, 20, 18);
    box->setSpacing(12);
    auto *intro = new QLabel(tr("Include this with a bug report to help track down the problem. It leaves out camera and recorder names, addresses, serial numbers and passwords. Nothing is sent automatically. Review it and edit or delete anything you like. Then paste it into an email to us, or into the form on GitHub, where anyone can see it."));
    intro->setWordWrap(true);
    box->addWidget(intro);
    m_text = new QPlainTextEdit;
    m_text->setAccessibleName(tr("Report"));
    m_text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_text->setLineWrapMode(QPlainTextEdit::NoWrap);
    box->addWidget(m_text, 1);
    m_log = new QCheckBox(tr("Include recent errors"));
    m_log->setChecked(true);
    connect(m_log, &QCheckBox::toggled, this, &ReportDialog::fill);
    m_status = new QLabel;
    m_status->setObjectName(QStringLiteral("muted"));
    auto *row = new QHBoxLayout;
    row->addWidget(m_log);
    row->addStretch();
    row->addWidget(m_status);
    box->addLayout(row);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *save = buttons->addButton(tr("Save to file…"), QDialogButtonBox::ActionRole);
    save->setAutoDefault(false);
    m_copy = buttons->addButton(tr("Copy"), QDialogButtonBox::ActionRole);
    m_copy->setAutoDefault(false);
    m_mail = buttons->addButton(tr("Copy and write email"), QDialogButtonBox::ActionRole);
    m_mail->setObjectName(QStringLiteral("reportMail"));
    m_mail->setAutoDefault(false);
    m_mail->setToolTip(QString::fromLatin1(diagnostics::kEmail));
    m_open = buttons->addButton(tr("Copy and open GitHub"), QDialogButtonBox::ActionRole);
    m_open->setProperty("primary", true);
    m_open->setToolTip(QString::fromLatin1(diagnostics::kIssues));
    connect(m_copy, &QPushButton::clicked, this, [this] {
        QGuiApplication::clipboard()->setText(text());
        m_status->setText(tr("Copied"));
    });
    connect(m_mail, &QPushButton::clicked, this, [this] {
        const QString to = QString::fromLatin1(diagnostics::kEmail);
        QGuiApplication::clipboard()->setText(text());
        m_status->setText(tr("Report copied. Paste it into an email to %1").arg(to)); // says where to, for those without a mail program
        QUrl u(QStringLiteral("mailto:") + to);
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("subject"), QStringLiteral("ReoStation problem"));
        q.addQueryItem(QStringLiteral("body"), QString::fromLatin1(QUrl::toPercentEncoding(tr("What happened:\n\n\nReport (paste it here):\n"))));
        u.setQuery(q);
        QDesktopServices::openUrl(u);
    });
    connect(m_open, &QPushButton::clicked, this, [this] {
        QGuiApplication::clipboard()->setText(text());
        m_status->setText(tr("Report copied. Paste it into the form on GitHub"));
        QDesktopServices::openUrl(QUrl(QString::fromLatin1(diagnostics::kIssues))); // the text itself stays out of the address
    });
    connect(save, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, tr("Save the report"), QDir::homePath() + QStringLiteral("/reostation-report.txt"));
        if (path.isEmpty())
            return;
        QFile f(path);
        const QByteArray t = text().toUtf8();
        m_status->setText(f.open(QIODevice::WriteOnly) && f.write(t) == t.size() ? tr("Saved") : tr("Couldn't save %1. Check your free disk space and folder permissions.").arg(path));
    });
    box->addWidget(buttons);
    m_system = diagnostics::system();
    m_devices = QStringLiteral("asking…\n");
    fill();
    m_status->setText(tr("Loading from the recorder…"));
    for (QPushButton *b : {m_copy, m_mail, m_open, save})
        b->setEnabled(false);
    runAsync(this, [s] { return diagnostics::devices(s); }, [this, save](const QString &t) {
        m_devices = t;
        m_ready = true;
        m_status->clear();
        for (QPushButton *b : {m_copy, m_mail, m_open, save})
            b->setEnabled(true);
        fill();
    }, [](const QString &) {});
}

QString ReportDialog::text() const { return m_text->toPlainText(); }

void ReportDialog::fill()
{
    QString t = m_system + QStringLiteral("\nDevices\n") + m_devices + QStringLiteral("\nSettings\n") + diagnostics::settings(m_state);
    if (m_log->isChecked()) {
        const QString l = diagnostics::log(m_state);
        t += QStringLiteral("\nLog\n") + (l.isEmpty() ? QStringLiteral("nothing went wrong since it was started") : l) + u'\n';
        if (const QString b = diagnostics::before(m_state); !b.isEmpty())
            t += QStringLiteral("\nBefore it ended unexpectedly\n") + b + u'\n';
    }
    m_text->setPlainText(t);
}
