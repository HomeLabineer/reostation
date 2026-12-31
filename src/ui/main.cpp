// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Autostart.h"
#include "CutPage.h"
#include "Diagnostics.h"
#include "EventsPage.h"
#include "Health.h"
#include "LiveLine.h"
#include "LiveView.h"
#include "MainWindow.h"
#include "MpvWidget.h"
#include "NvrHttp.h"
#include "OnlyOne.h"
#include "Report.h"
#include "SelfTest.h"
#include "Settings.h"
#include "Talker.h"
#include "Theme.h"
#include "Updates.h"

#include <QSocketNotifier>
#include <csignal>
#include <memory>
#ifndef Q_OS_WIN
#include <fcntl.h>
#include <unistd.h>
#endif
#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QThreadPool>
#include <clocale>
#include <cstdio>

int main(int argc, char **argv)
{
#ifndef Q_OS_WIN
    // Wayland first; X11 where there is no Wayland. An explicit choice still wins.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "wayland;xcb");
#else
    // Without a graphics driver Qt takes Mesa's OpenGL, if it is there. Of its own choices some quit in a virtual machine.
    if (!qEnvironmentVariableIsSet("GALLIUM_DRIVER"))
        qputenv("GALLIUM_DRIVER", "llvmpipe");
#endif
    const QByteArray token = qgetenv("XDG_ACTIVATION_TOKEN"); // Qt takes it away
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("reostation"));
    QApplication::setApplicationDisplayName(QStringLiteral("ReoStation"));
    QApplication::setApplicationVersion(QStringLiteral(REOSTATION_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("io.github.homelabineer.ReoStation"));
    QIcon icon;
    for (int size : {32, 48, 64, 128, 256})
        icon.addFile(QStringLiteral(":/packaging/icon-%1.png").arg(size));
    QApplication::setWindowIcon(icon);
    std::setlocale(LC_NUMERIC, "C"); // libmpv refuses to start otherwise
    QThreadPool::globalInstance()->setMaxThreadCount(256); // these threads mostly wait on the network, some of them for as long as the program runs

    QCommandLineParser args;
    args.addHelpOption();
    args.addVersionOption();
    QCommandLineOption self(QStringLiteral("self-test"), QStringLiteral("Check the app against the configured recorder; pictures go to <dir>."), QStringLiteral("dir"));
    args.addOption(self);
    QCommandLineOption report(QStringLiteral("diagnostics"), QStringLiteral("Print what a bug report should say about this computer, and exit."));
    args.addOption(report);
    QCommandLineOption hidden(QStringLiteral("hidden"), QStringLiteral("What the desktop uses at sign-in: starts in the tray or in full screen, as the settings say."));
    args.addOption(hidden);
    QCommandLineOption full(QStringLiteral("full-screen"), QStringLiteral("Start in full screen, whatever the settings say."));
    args.addOption(full);
    args.addPositionalArgument(QStringLiteral("time"), QStringLiteral("With --self-test: a time with footage, and optionally one part: live, pages, recordings, events, follow, alerts, full, extras, side, old, fold, split, cut, look, sidebar or save."), QStringLiteral("[time [part]]"));
    args.process(app);

    if (args.isSet(report)) {
        diagnostics::State s;
        s.settings = Settings::load();
        const QString t = diagnostics::system() + QStringLiteral("\nDevices\n%1 set up, not asked\n\nSettings\n").arg(s.settings.recorders.size()) + diagnostics::settings(s);
        std::fputs(t.toUtf8().constData(), stdout);
        return 0;
    }
    OnlyOne one;
    if (!args.isSet(self) && OnlyOne::wake(OnlyOne::name(), args.isSet(full) ? '+' + token : args.isSet(hidden) ? QByteArray("-") : token))
        return 0;

    diagnostics::listen();
    logbook::open(args.isSet(self) ? args.value(self) + QStringLiteral("/reostation.log") : logbook::place(),
                  QStringLiteral("ReoStation %1, Qt %2, %3").arg(QStringLiteral(REOSTATION_VERSION), QString::fromLatin1(qVersion()), QGuiApplication::platformName()));
    if (!args.isSet(self))
        diagnostics::begin();
    MpvWidget::silent = args.isSet(self);
    if (args.isSet(self)) // leave the person's own layouts alone
        LiveView::statePath = args.value(self) + QStringLiteral("/layouts.json");
    if (args.isSet(self))
        CutPage::root = args.value(self) + QStringLiteral("/cut");
    if (args.isSet(self))
        EventsPage::root = args.value(self) + QStringLiteral("/events");
    Settings::readOnly = Talker::dry = args.isSet(self);
    if (args.isSet(self)) // a test asks nobody outside
        updates::address = QUrl(QStringLiteral("http://127.0.0.1:9/"));
    // A test never changes a device or makes it speak. Only the pretend recorder on this computer may be changed.
    NvrHttp::readOnly = args.isSet(self) && !(qEnvironmentVariableIsSet("REOSTATION_DEMO_PASSWORD") && [] {
        const auto all = Settings::load().recorders;
        return !all.isEmpty() && std::all_of(all.begin(), all.end(), [](const auto &r) { return r.host == u"127.0.0.1"; });
    }());
    if (args.isSet(self) && args.positionalArguments().value(1) == u"guard")
        MainWindow::presenceMs = 1000;
    theme::setMode(theme::fromName(Settings::load().theme));
    int result = 0;
    {
        MainWindow w;
        switch (Settings::load().opens(args.isSet(hidden), args.isSet(full))) {
        case Settings::Opens::Full: w.startFull(); break;
        case Settings::Opens::Tray: w.startHidden(); break;
        case Settings::Opens::Window: w.show(); break;
        }
        w.start();
        health::watch(&w);
#ifndef Q_OS_WIN
        if (!args.isSet(self))
            autostart::update();
#endif
        if (!args.isSet(self))
            one.claim(OnlyOne::name(), [&w](const QByteArray &how) { w.startedAgain(how); });
#ifndef Q_OS_WIN // there Qt hears it from Windows
        // Told to stop by the system: still say goodbye to the recorder.
        static int wake[2] = {-1, -1};
        std::unique_ptr<QSocketNotifier> ending;
        if (pipe2(wake, O_CLOEXEC | O_NONBLOCK) == 0) {
            ending = std::make_unique<QSocketNotifier>(wake[0], QSocketNotifier::Read);
            QObject::connect(ending.get(), &QSocketNotifier::activated, &app, [] {
                qApp->setProperty("ending", true);
                QCoreApplication::exit(0);
            });
            const auto handler = [](int) { [[maybe_unused]] const auto n = write(wake[1], "x", 1); };
            for (int s : {SIGTERM, SIGINT, SIGHUP})
                std::signal(s, handler);
        }
#endif
        if (args.isSet(self))
            runSelfTest(&w, args.value(self), args.positionalArguments().value(0), args.positionalArguments().value(1));
        result = QApplication::exec();
        one.release(); // the window is about to go
    }
    NvrHttp::closing = true;
    liveline::hurry();
    const bool done = QThreadPool::globalInstance()->waitForDone(5000);
    NvrHttp::signOut();
    logbook::close(QStringLiteral("quit"));
    if (!args.isSet(self))
        diagnostics::end();
    if (!done) // something still waits for a device, and must not find the program half gone
        ::_exit(result);
    return result;
}
