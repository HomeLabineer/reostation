// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Report.h"

#include <QDateTime>
#include <QDir>
#include <QMutex>
#include <QRegularExpression>
#include <algorithm>

namespace logbook {

struct Line {
    QDateTime at;
    QString text;
    int times = 1;
};
static QMutex mutex;
static QList<Line> lines;

void add(const QString &area, const QString &text)
{
    // A password must not even get this far.
    static const QRegularExpression login(QStringLiteral("://[^/\\s@]*@"));
    const QString t = QStringLiteral("%1: %2").arg(area, QString(text).replace(login, QStringLiteral("://")).simplified().left(400));
    QMutexLocker lock(&mutex);
    for (qsizetype i = lines.size() - 1; i >= qMax<qsizetype>(0, lines.size() - 8); --i)
        if (lines[i].text == t) {
            ++lines[i].times;
            lines[i].at = QDateTime::currentDateTime();
            return;
        }
    lines.append({QDateTime::currentDateTime(), t});
    if (lines.size() > 500)
        lines.removeFirst();
}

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
    const QString w = what.trimmed();
    if (w.size() < 2)
        return;
    m_known.append({w, instead});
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
        {QRegularExpression(QStringLiteral("(?:/var)?/home/[^/\\s:\"']+")), QStringLiteral("~")},
    };
    const auto swap = [&t](const Known &k) {
            t.replace(QRegularExpression(QStringLiteral("(?<![\\w])%1(?![\\w])").arg(QRegularExpression::escape(k.what)), QRegularExpression::CaseInsensitiveOption), QString(k.instead).replace(u'\\', QStringLiteral("\\\\")));
    };
    for (const Known &k : m_places)
        swap(k);
    if (names)
        for (const Known &k : m_known)
            swap(k);
    if (const QString home = QDir::homePath(); home.size() > 1)
        t.replace(home, QStringLiteral("~"));
    for (const auto &[what, instead] : looks)
        t.replace(what, instead);
    return t;
}
