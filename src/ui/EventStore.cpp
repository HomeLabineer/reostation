// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EventStore.h"
#include "Devices.h"

#include <QDateTime>
#include <QDir>
#include <QMutex>
#include <QRegularExpression>
#include <QSaveFile>
#include <algorithm>
#include <atomic>

static constexpr char kRoles[] = "abcs"; // as in Shot::Role

void EventStore::open(const QString &folder)
{
    m_folder = folder;
    m_found.clear();
    m_all.clear();
    m_near.clear();
    m_near.setMaxCost(160'000); // kB
    if (!folder.isEmpty() && QDir().mkpath(folder))
        QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}

const EventStore::Found *EventStore::found(int channel, const QDate &day) const
{
    const auto it = m_found.constFind({channel, day});
    return it == m_found.constEnd() ? nullptr : &*it;
}

void EventStore::learn(int channel, const QDate &day, const QDateTime &from, const QDateTime &until, const QList<Detection> &found)
{
    m_found.removeIf([&](const auto &i) { return devices::numberOf(i.key().first) == devices::numberOf(channel) && i.key().second < until.date().addDays(-14) && i.key().second != day && !m_keep.contains(i.key().second); }); // older ones are hardly opened twice
    Found &f = m_found[{channel, day}];
    f.all.removeIf([&](const Detection &old) {
        return old.start >= from || std::any_of(found.begin(), found.end(), [&](const Detection &d) { return d.start == old.start; });
    });
    f.all += found;
    f.until = until;
}

void EventStore::clockSetBack(int number, const QDateTime &now)
{
    m_found.removeIf([&](const auto &i) { return devices::numberOf(i.key().first) == number && i->until > now; });
}

QString EventStore::key(int channel, const Detection &d)
{
    return QStringLiteral("%1-%2-%3").arg(d.start.toString(QStringLiteral("yyyyMMddHHmmss"))).arg(channel).arg(d.start.secsTo(d.end));
}

QString EventStore::path(const QString &folder, const QString &key, Role role, int offset)
{
    return QStringLiteral("%1/%2-%3%4.jpg").arg(folder, key).arg(QLatin1Char(kRoles[role])).arg(offset);
}

void EventStore::loadDay(const QDate &day)
{
    if (m_folder.isEmpty())
        return;
    // What was known may have been deleted meanwhile to make room. Then it has to be fetched again.
    const QString date = day.toString(QStringLiteral("yyyyMMdd"));
    m_all.removeIf([&](const auto &i) { return i.key().startsWith(date) && !i->failed; });
    for (const QString &n : m_near.keys())
        if (n.startsWith(u'/' + date) && m_near.object(n)->isNull())
            m_near.remove(n);
    static const QRegularExpression name(QStringLiteral("^(\\d{14}-\\d+-\\d+)-(?:([abcs])(-?\\d+)\\.jpg|all)$"));
    for (const QString &f : QDir(m_folder).entryList({date + u'*'}, QDir::Files)) {
        const auto m = name.match(f);
        if (!m.hasMatch())
            continue;
        Entry &e = m_all[m.captured(1)];
        if (m.captured(2).isEmpty())
            e.all = true;
        else if (m.captured(2) == u"s") {
            if (const int at = m.captured(3).toInt(); !e.seconds.contains(at))
                e.seconds << at;
        } else
            e.main[int(QLatin1StringView(kRoles).indexOf(m.captured(2)))] = m.captured(3).toInt();
    }
    for (Entry &e : m_all)
        std::sort(e.seconds.begin(), e.seconds.end());
}

const EventStore::Entry &EventStore::entry(const QString &key) const
{
    static const Entry none;
    const auto it = m_all.constFind(key);
    return it == m_all.constEnd() ? none : *it;
}

void EventStore::add(const QString &key, Role role, int offset, const QImage &image)
{
    Entry &e = m_all[key];
    if (role != Role::Second)
        e.main[role] = offset;
    else if (const auto at = std::lower_bound(e.seconds.begin(), e.seconds.end(), offset); at == e.seconds.end() || *at != offset)
        e.seconds.insert(at, offset);
    m_near.insert(path({}, key, role, offset), new QPixmap(QPixmap::fromImage(image)), int(image.sizeInBytes() / 1024) + 1);
}

void EventStore::finish(const QString &key) { m_all[key].all = true; }
void EventStore::fail(const QString &key) { m_all[key].failed = true; }

void EventStore::forgetFailures()
{
    for (Entry &e : m_all)
        e.failed = false;
}

QPixmap EventStore::picture(const QString &key, Role role, int offset) const
{
    const QString name = path({}, key, role, offset);
    if (const QPixmap *p = m_near.object(name))
        return *p;
    const QPixmap p(path(m_folder, key, role, offset));
    // Kept even if it can't be read, or every repaint would try again.
    m_near.insert(name, new QPixmap(p), p.width() * p.height() * 4 / 1024 + 1);
    return p;
}

void EventStore::rest()
{
    for (const QString &n : m_near.keys())
        if (QFile::exists(m_folder + n))
            m_near.remove(n);
}

QImage EventStore::image(const movie::Picture &p)
{
    if (p.rgb.isEmpty())
        return {};
    return QImage(reinterpret_cast<const uchar *>(p.rgb.constData()), p.width, p.height, p.width * 3, QImage::Format_RGB888).copy();
}

void EventStore::save(const QString &folder, const QString &key, Role role, int offset, const QImage &image)
{
    QSaveFile f(path(folder, key, role, offset)); // never half a picture
    if (!image.isNull() && f.open(QIODevice::WriteOnly) && image.save(&f, "JPEG", 82))
        if (const qint64 size = f.size(); f.commit())
            wrote(folder, size);
}

void EventStore::wrote(const QString &folder, qint64 bytes)
{
    static std::atomic<qint64> since = 0;
    static QMutex one;
    if ((since += bytes) < often || !one.tryLock())
        return;
    since = 0;
    prune(QFileInfo(folder).path(), Most); // the folders of all recorders lie side by side
    one.unlock();
}

void EventStore::saveFinished(const QString &folder, const QString &key)
{
    QFile f(QStringLiteral("%1/%2-all").arg(folder, key));
    [[maybe_unused]] const bool ok = f.open(QIODevice::WriteOnly);
}

void EventStore::prune(const QString &folder, qint64 most)
{
    QFileInfoList files;
    QStringList folders{folder};
    for (const QFileInfo &d : QDir(folder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        folders << d.filePath();
    for (const QString &d : std::as_const(folders))
        files += QDir(d).entryInfoList({QStringLiteral("*.jpg"), QStringLiteral("*-all")}, QDir::Files);
    std::sort(files.begin(), files.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() > b.lastModified(); });
    qint64 sum = 0;
    for (const QFileInfo &f : std::as_const(files))
        if ((sum += f.size()) > most) {
            QFile::remove(f.filePath());
            // Without all of its pictures an event is not complete any more.
            QFile::remove(f.path() + u'/' + f.fileName().section(u'-', 0, 2) + QStringLiteral("-all"));
        }
}
