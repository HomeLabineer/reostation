// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Health.h"
#include "Report.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QStringList>
#include <QTimer>
#include <utility>
#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

namespace health {

#ifdef Q_OS_WIN
Now now()
{
    Now n;
    PROCESS_MEMORY_COUNTERS_EX m = {};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&m), sizeof m)) {
        n.memory = qint64(m.WorkingSetSize);
        n.swapped = qMax<qint64>(0, qint64(m.PrivateUsage) - n.memory);
    }
    if (DWORD handles = 0; GetProcessHandleCount(GetCurrentProcess(), &handles))
        n.files = int(handles);
    return n;
}
#else
// "VmRSS:     1234 kB"
static qint64 field(const QByteArray &text, const char *name)
{
    const qsizetype at = ('\n' + text).indexOf('\n' + QByteArray(name) + ':');
    if (at < 0)
        return -1;
    bool ok = false;
    const qint64 kb = text.mid(at + qsizetype(qstrlen(name)) + 1, 40).simplified().split(' ').value(0).toLongLong(&ok);
    return ok ? kb * 1024 : -1;
}

Now now()
{
    const auto read = [](const char *path) {
        QFile f(QString::fromLatin1(path));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    const QByteArray own = read("/proc/self/status"), all = read("/proc/meminfo");
    Now n;
    n.memory = field(own, "VmRSS");
    n.swapped = field(own, "VmSwap");
    n.kernel = field(all, "Slab");
    const auto files = QDir(QStringLiteral("/proc/self/fd")).entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot);
    n.files = files.isEmpty() ? -1 : int(files.size());
    return n;
}
#endif

QString line()
{
    const Now n = now();
    const auto mb = [](qint64 bytes) { return QString::number(qRound(double(bytes) / 1e6)); };
    QStringList out;
    if (n.memory >= 0)
        out << QStringLiteral("%1 MB").arg(mb(n.memory));
    if (n.swapped >= 0)
        out << QStringLiteral("%1 MB swapped out").arg(mb(n.swapped));
    if (n.kernel >= 0)
        out << QStringLiteral("%1 MB in the kernel for all programs").arg(mb(n.kernel));
    if (n.files >= 0)
        out << QStringLiteral("%1 open files").arg(n.files);
    return out.join(QStringLiteral(", "));
}

// Milliseconds, but not while the computer sleeps.
static qint64 awake()
{
#ifdef Q_OS_WIN
    ULONGLONG t = 0;
    QueryUnbiasedInterruptTime(&t);
    return qint64(t / 10'000);
#else
    return QDeadlineTimer::current().deadline();
#endif
}

void watch(QObject *parent)
{
    QElapsedTimer since;
    since.start();
    const auto tell = [since] { logbook::add(QStringLiteral("memory"), QStringLiteral("after %1 h: %2").arg(double(since.elapsed()) / 3'600'000, 0, 'f', 1).arg(line())); };
    QTimer::singleShot(5 * 60'000, parent, tell); // when everything has settled, to compare with
    auto *t = new QTimer(parent);
    QObject::connect(t, &QTimer::timeout, parent, tell);
    t->start(60 * 60'000);
    // The desktop says after a few seconds that the program doesn't answer. Then nobody remembers when that was.
    auto *beat = new QTimer(parent);
    QObject::connect(beat, &QTimer::timeout, parent, [last = awake()]() mutable {
        const qint64 now = awake(), away = now - std::exchange(last, now);
        if (away > 3000)
            logbook::add(QStringLiteral("window"), QStringLiteral("stood still for %1 s").arg(double(away - 500) / 1000, 0, 'f', 1));
    });
    beat->start(500);
}

} // namespace health
