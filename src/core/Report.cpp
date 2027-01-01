// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Report.h"

#include <QtGlobal>
#include <fcntl.h>
#include <signal.h>
#ifdef Q_OS_WIN
#include <io.h>
#include <sys/stat.h>
#else
#include <unistd.h>
#endif

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>

namespace logbook {

struct Line {
    QDateTime at;
    QString text;
    int times = 1;
};
static QMutex mutex;
static QList<Line> lines;
static QStringList secrets, folders;
static QString file;
static QStringList earlier;
static qint64 written = 0, most = kMost;
static volatile sig_atomic_t fd = -1; // also used when it crashes

static QString cleaned(QString t)
{
    // A password must not even get this far.
    static const QRegularExpression login(QStringLiteral("://[^/\\s@]*@"));
    static const QRegularExpression field(QStringLiteral("\\b(token|password|pwd)=[^&\\s]+"), QRegularExpression::CaseInsensitiveOption);
    t.replace(login, QStringLiteral("://")).replace(field, QStringLiteral("\\1=<hidden>"));
    for (const QString &s : std::as_const(secrets))
        t.replace(s, QStringLiteral("<hidden>"));
    for (const QString &f : std::as_const(folders))
        for (const QString &path : {f, QDir::toNativeSeparators(f)})
            if (const auto at = t.indexOf(path); at >= 0 && at + path.size() + 1 < t.size() && (t[at + path.size()] == u'/' || t[at + path.size()] == u'\\'))
                t = t.left(at + path.size() + 1) + QStringLiteral("…");
    return t.simplified().left(400);
}

static int start(const QString &path)
{
#ifdef Q_OS_WIN
    return ::_wopen(reinterpret_cast<const wchar_t *>(path.utf16()), _O_WRONLY | _O_CREAT | _O_APPEND | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
#else
    return ::open(QFile::encodeName(path).constData(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
#endif
}

// With the lock held. A log that can't be written is no reason to bother anyone.
static void write(const QString &text)
{
    if (fd < 0)
        return;
    const QByteArray b = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss  ")).toUtf8() + text.toUtf8() + '\n';
    if (written + b.size() > most) {
#ifdef Q_OS_WIN // moves no file that is still open, and none onto another
        ::close(fd);
        QFile::remove(file + QStringLiteral(".1"));
        QFile::rename(file, file + QStringLiteral(".1"));
        fd = start(file);
#else
        const QByteArray now = QFile::encodeName(file), old = now + ".1";
        if (::rename(now.constData(), old.constData()) == 0) {
            const int was = fd;
            fd = start(file);
            ::close(was);
        }
#endif
        written = 0;
        if (fd < 0)
            return;
    }
    if (::write(fd, b.constData(), size_t(b.size())) > 0)
        written += b.size();
}

static void crashed(int signal)
{
    // Only what is allowed in here. Then on to whatever would have happened without this.
    if (fd >= 0) {
        char t[] = "                     crashed: signal 00\n";
        t[sizeof t - 4] = char('0' + signal / 10 % 10);
        t[sizeof t - 3] = char('0' + signal % 10);
        [[maybe_unused]] const auto n = ::write(fd, t, sizeof t - 1);
    }
    ::raise(signal);
}

QString place()
{
#ifdef Q_OS_WIN
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/reostation/reostation.log");
#else
    QString state = qEnvironmentVariable("XDG_STATE_HOME");
    if (!QDir::isAbsolutePath(state))
        state = QDir::homePath() + QStringLiteral("/.local/state");
    return state + QStringLiteral("/reostation/reostation.log");
#endif
}

bool open(const QString &path, const QString &greeting, qint64 limit)
{
    close({});
    QMutexLocker lock(&mutex);
    earlier.clear();
    most = limit;
    QDir().mkpath(QFileInfo(path).path());
    if (QFile f(path); f.open(QIODevice::ReadOnly)) {
        f.seek(qMax<qint64>(0, f.size() - 20'000));
        earlier = QString::fromUtf8(f.readAll()).split(u'\n', Qt::SkipEmptyParts);
        if (f.size() > 20'000 && !earlier.isEmpty())
            earlier.removeFirst(); // half a line
        const qsizetype from = earlier.lastIndexOf(QRegularExpression(QStringLiteral(".*  started: .*")));
        earlier = earlier.mid(std::max<qsizetype>({0, from, earlier.size() - 60}));
        written = f.size();
    } else {
        written = 0;
    }
    file = path;
    fd = start(path);
    if (fd < 0) {
        file.clear();
        return false;
    }
    write(QStringLiteral("started: ") + greeting);
#ifdef Q_OS_WIN
    for (int s : {SIGSEGV, SIGABRT, SIGFPE, SIGILL}) // one time each, then it is as before
        ::signal(s, crashed);
#else
    struct sigaction a = {};
    a.sa_handler = crashed;
    a.sa_flags = SA_RESETHAND | SA_NODEFER;
    for (int s : {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL})
        ::sigaction(s, &a, nullptr);
#endif
    return true;
}

void close(const QString &goodbye)
{
    QMutexLocker lock(&mutex);
    if (fd < 0)
        return;
    if (!goodbye.isEmpty())
        write(goodbye);
    const int was = fd;
    fd = -1;
    ::close(was);
    file.clear();
}

QString path()
{
    QMutexLocker lock(&mutex);
    return file;
}

QStringList before()
{
    QMutexLocker lock(&mutex);
    return earlier;
}

void secret(const QString &what)
{
    QMutexLocker lock(&mutex);
    if (what.size() > 3 && !secrets.contains(what))
        secrets << what;
}

void names(const QString &folder)
{
    QMutexLocker lock(&mutex);
    const QString f = QDir::cleanPath(folder);
    if (f.size() > 1 && !folders.contains(f))
        folders << f;
}

static void put(const QString &area, const QString &text, bool onlyNew)
{
    QMutexLocker lock(&mutex);
    const QString said = cleaned(text), t = area + QStringLiteral(": ") + said;
    for (qsizetype i = lines.size() - 1; i >= qMax<qsizetype>(0, lines.size() - 8); --i) {
        if (onlyNew && !said.isEmpty() && lines[i].text.endsWith(said))
            return;
        if (lines[i].text == t) {
            const int n = ++lines[i].times;
            lines[i].at = QDateTime::currentDateTime();
            if (n == 10 || n == 100 || n == 1000 || n % 10'000 == 0)
                write(QStringLiteral("%1  (%2 times so far)").arg(t).arg(n));
            return;
        }
    }
    lines.append({QDateTime::currentDateTime(), t});
    if (lines.size() > 500)
        lines.removeFirst();
    write(t);
}

void add(const QString &area, const QString &text) { put(area, text, false); }
void addNew(const QString &area, const QString &text) { put(area, text, true); }

QStringList last(int n)
{
    QMutexLocker lock(&mutex);
    QStringList out;
    for (const Line &l : lines.mid(qMax<qsizetype>(0, lines.size() - n)))
        out << l.at.toString(QStringLiteral("HH:mm:ss  ")) + l.text + (l.times > 1 ? QStringLiteral("  (%1 times)").arg(l.times) : QString());
    return out;
}

void clear()
{
    QMutexLocker lock(&mutex);
    lines.clear();
}

} // namespace logbook

void Scrubber::hide(const QString &what, const QString &instead)
{
    const QString w = what.trimmed(), once = what.simplified(); // the log has no two spaces in a row
    if (w.size() < 2)
        return;
    m_known.append({w, instead});
    if (once != w)
        m_known.append({once, instead});
    std::stable_sort(m_known.begin(), m_known.end(), [](const Known &a, const Known &b) { return a.what.size() > b.what.size(); });
}

void Scrubber::secret(const QString &what)
{
    if (!what.isEmpty())
        m_secrets << what;
}

void Scrubber::place(const QString &host, const QString &instead)
{
    if (host.trimmed().size() > 1)
        m_places.append({host.trimmed(), instead});
    std::stable_sort(m_places.begin(), m_places.end(), [](const Known &a, const Known &b) { return a.what.size() > b.what.size(); });
}

QString Scrubber::clean(QString t, bool names) const
{
    for (const QString &s : m_secrets)
        t.replace(s, QStringLiteral("<secret>"));
    static const std::pair<QRegularExpression, QString> looks[] = {
        {QRegularExpression(QStringLiteral("://[^/\\s@]*@")), QStringLiteral("://")},
        {QRegularExpression(QStringLiteral("(?i)\\b(token|password|passwd|pwd|key)=[^&\\s\"']+")), QStringLiteral("\\1=<secret>")},
        {QRegularExpression(QStringLiteral("[\\w.+-]+@[\\w-]+(\\.[\\w-]+)+")), QStringLiteral("<email>")},
        {QRegularExpression(QStringLiteral("(?i)\\b[0-9a-f]{2}([:-][0-9a-f]{2}){5}\\b")), QStringLiteral("<mac>")},
        // Three groups or more, so that a time of day isn't one.
        {QRegularExpression(QStringLiteral("(?i)(?<![\\w:])(?:[0-9a-f]{0,4}:){3,7}[0-9a-f]{0,4}(?![\\w:])")), QStringLiteral("<address>")},
        // Firmware versions have four numbers as well, but after a v.
        {QRegularExpression(QStringLiteral("(?<![\\w.])\\d{1,3}(?:\\.\\d{1,3}){3}(?![\\w]|\\.\\d)")), QStringLiteral("<address>")},
        {QRegularExpression(QStringLiteral("\\b(?=[A-Z0-9]*\\d)(?=[A-Z0-9]*[A-Z])[A-Z0-9]{14,24}\\b")), QStringLiteral("<id>")},
        {QRegularExpression(QStringLiteral("(?i)\\b(?=[0-9a-f]*\\d)[0-9a-f]{12,}\\b")), QStringLiteral("<id>")},
        {QRegularExpression(QStringLiteral("(?:(?:/var)?/home/|[A-Z]:[/\\\\]Users[/\\\\])[^/\\\\\\s:\"']+")), QStringLiteral("~")},
    };
    const auto swap = [&t](const Known &k) {
            t.replace(QRegularExpression(QStringLiteral("(?<![\\w])%1(?![\\w])").arg(QRegularExpression::escape(k.what)), QRegularExpression::CaseInsensitiveOption), QString(k.instead).replace(u'\\', QStringLiteral("\\\\")));
    };
    for (const Known &k : m_places)
        swap(k);
    if (names) {
        for (const Known &k : m_known)
            swap(k);
        static const QRegularExpression quoted(QStringLiteral("“[^”\n]*”")); // groups and a doorbell's messages
        t.replace(quoted, QStringLiteral("“<name>”"));
    }
    if (const QString home = QDir::homePath(); home.size() > 1)
        t.replace(home, QStringLiteral("~")).replace(QDir::toNativeSeparators(home), QStringLiteral("~"));
    for (const auto &[what, instead] : looks)
        t.replace(what, instead);
    return t;
}
