#include "LiveView.h"
#include "MainWindow.h"
#include "MpvWidget.h"
#include "SelfTest.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QThreadPool>
#include <clocale>

int main(int argc, char **argv)
{
    // Wayland first; X11 where there is no Wayland. An explicit choice still wins.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "wayland;xcb");
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("porchlight"));
    QApplication::setApplicationDisplayName(QStringLiteral("Porchlight"));
    QApplication::setApplicationVersion(QStringLiteral(PORCHLIGHT_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("io.github.homelabineer.Porchlight"));
    QIcon icon;
    for (int size : {32, 48, 64, 128, 256})
        icon.addFile(QStringLiteral(":/packaging/icon-%1.png").arg(size));
    QApplication::setWindowIcon(icon);
    std::setlocale(LC_NUMERIC, "C"); // libmpv refuses to start otherwise
    QThreadPool::globalInstance()->setMaxThreadCount(16); // these threads mostly wait on the network

    QCommandLineParser args;
    args.addHelpOption();
    args.addVersionOption();
    QCommandLineOption self(QStringLiteral("self-test"), QStringLiteral("Check the app against the configured recorder; pictures go to <dir>."), QStringLiteral("dir"));
    args.addOption(self);
    args.addPositionalArgument(QStringLiteral("time"), QStringLiteral("With --self-test: a time with footage."), QStringLiteral("[time]"));
    args.process(app);

    MpvWidget::silent = args.isSet(self);
    if (args.isSet(self)) // leave the person's own layouts alone
        LiveView::statePath = args.value(self) + QStringLiteral("/layouts.json");
    int result = 0;
    {
        MainWindow w;
        w.show();
        w.start();
        if (args.isSet(self))
            runSelfTest(&w, args.value(self), args.positionalArguments().value(0));
        result = QApplication::exec();
    }
    QThreadPool::globalInstance()->waitForDone(5000);
    return result;
}
