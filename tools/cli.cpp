// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Command-line access to the same code the app uses.
//   reostation-cli HOST cameras | days CH YYYY-MM | footage CH DAY | detections CH DAY
//                       | save CH START END FILE [sub]
// The password comes from the keyring; REOSTATION_KEYRING="k=v,k=v" picks another entry.
#include "Recordings.h"
#include "Secrets.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTextStream>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTextStream out(stdout), err(stderr);
    const QStringList a = app.arguments().mid(1);
    if (a.size() < 2) {
        err << "usage: reostation-cli HOST cameras|days|footage|detections|save ...\n";
        return 2;
    }
    try {
        bc::Endpoint ep{a[0], 9000, qEnvironmentVariable("REOSTATION_USER", QStringLiteral("admin")), {}};
        secrets::Attributes key = secrets::forDevice(ep.host, ep.user);
        if (const QString k = qEnvironmentVariable("REOSTATION_KEYRING"); !k.isEmpty()) {
            key.clear();
            for (const QString &p : k.split(u','))
                key[p.section(u'=', 0, 0)] = p.section(u'=', 1);
        }
        ep.password = secrets::lookup(key);
        if (ep.password.isEmpty())
            throw bc::Error(QStringLiteral("No password in the keyring for %1").arg(ep.host));
        struct SignOut {
            ~SignOut() { NvrHttp::signOut(); }
        } signOut;
        NvrHttp http(ep, {});
        const auto cams = http.cameras();
        const QString cmd = a[1];
        if (cmd == u"cameras") {
            out << http.about().model << "\n";
            for (const auto &c : cams)
                out << c.channel << "  " << c.name << (c.online ? "" : "  (offline)") << "\n";
            return 0;
        }
        Camera cam;
        bool found = false;
        for (const auto &c : cams)
            if (c.channel == a.value(2).toInt())
                cam = c, found = true;
        if (!found)
            throw bc::Error(QStringLiteral("No such camera"));
        if (cmd == u"days") {
            const QDate m = QDate::fromString(a.value(3) + QStringLiteral("-01"), Qt::ISODate);
            for (int d : http.daysWithFootage(cam.channel, m.year(), m.month()))
                out << d << " ";
            out << "\n";
        } else if (cmd == u"footage") {
            for (const auto &s : http.footage(cam.channel, QDate::fromString(a.value(3), Qt::ISODate)))
                out << s.start.toString(Qt::ISODate) << "  " << s.end.toString(Qt::ISODate) << "\n";
        } else if (cmd == u"detections") {
            bc::Session s(ep);
            s.login();
            const QDate d = QDate::fromString(a.value(3), Qt::ISODate);
            const auto list = recordings::detections(s, cam, QDateTime(d, QTime(0, 0)), QDateTime(d, QTime(23, 59, 59)));
            for (const auto &e : list)
                out << e.start.toString(Qt::ISODate) << "  " << e.start.secsTo(e.end) << "s  kinds=" << e.kinds << "\n";
            out << list.size() << " detections\n";
        } else if (cmd == u"save") {
            QElapsedTimer t;
            t.start();
            const auto clip = recordings::save(ep, cam, QDateTime::fromString(a.value(3), Qt::ISODate),
                                               QDateTime::fromString(a.value(4), Qt::ISODate), a.value(6) != u"sub", a.value(5),
                                               [](double) { return true; });
            out << clip.path << "  " << clip.seconds << "s  audio=" << clip.audio << "  took " << t.elapsed() / 1000.0 << "s\n";
        }
    } catch (const std::exception &e) {
        err << "error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
