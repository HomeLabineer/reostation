#include "MainWindow.h"
#include "Async.h"
#include "LiveView.h"
#include "MpvWidget.h"
#include "PlaybackView.h"
#include "SaveDialog.h"

#include <QAction>
#include <QButtonGroup>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>
#include <QUrl>

MainWindow::MainWindow()
{
    setWindowTitle(tr("Porchlight"));
    resize(1360, 820);
    m_live = new LiveView;
    m_playback = new PlaybackView;
    m_pages = new QStackedWidget;
    m_pages->addWidget(m_live);
    m_pages->addWidget(m_playback);

    const auto page = [this](const QString &text, const QString &tip) {
        auto *b = new QToolButton;
        b->setText(text);
        b->setToolTip(tip);
        b->setCheckable(true);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setMinimumHeight(34);
        return b;
    };
    m_liveButton = page(tr("Live"), tr("Watch the cameras now (Ctrl+1)"));
    m_playbackButton = page(tr("Recordings"), tr("Look back and save clips (Ctrl+2)"));
    m_liveButton->setShortcut(QKeySequence(QStringLiteral("Ctrl+1")));
    m_playbackButton->setShortcut(QKeySequence(QStringLiteral("Ctrl+2")));
    auto *group = new QButtonGroup(this);
    group->addButton(m_liveButton);
    group->addButton(m_playbackButton);
    m_liveButton->setChecked(true);
    connect(m_liveButton, &QToolButton::clicked, this, &MainWindow::showLive);
    connect(m_playbackButton, &QToolButton::clicked, this, [this] {
        showPlayback(m_live->maximised() >= 0 ? m_live->maximised() : m_playback->channel());
    });

    m_list = new QListWidget;
    m_list->setAccessibleName(tr("Cameras"));
    m_list->setFrameShape(QFrame::NoFrame);
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *i) {
        const int ch = i->data(Qt::UserRole).toInt();
        if (m_pages->currentWidget() == m_playback)
            m_playback->showCamera(ch);
        else
            m_live->maximise(m_live->maximised() == ch ? -1 : ch);
    });
    connect(m_live, &LiveView::maximisedChanged, this, [this](int ch) {
        m_list->clearSelection();
        for (int i = 0; i < m_list->count(); ++i)
            if (m_list->item(i)->data(Qt::UserRole).toInt() == ch)
                m_list->item(i)->setSelected(true);
    });
    auto *more = new QToolButton;
    more->setText(tr("Settings"));
    more->setPopupMode(QToolButton::InstantPopup);
    more->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *menu = new QMenu(more);
    menu->addAction(tr("Clip folder…"), this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Where should clips go?"), m_settings.clipFolder);
        if (!d.isEmpty()) {
            m_settings.clipFolder = d;
            m_settings.save();
        }
    });
    menu->addAction(tr("Connect to another recorder…"), this, [this] { askForDevice({}); });
    more->setMenu(menu);

    auto *side = new QWidget;
    side->setFixedWidth(210);
    auto *box = new QVBoxLayout(side);
    box->setContentsMargins(0, 0, 0, 0);
    auto *row = new QHBoxLayout;
    row->setSpacing(4);
    row->addWidget(m_liveButton);
    row->addWidget(m_playbackButton);
    box->addLayout(row);
    box->addWidget(m_list, 1);
    box->addWidget(more);
    auto *middle = new QWidget;
    auto *all = new QHBoxLayout(middle);
    all->setContentsMargins(8, 8, 8, 8);
    all->setSpacing(8);
    all->addWidget(side);
    all->addWidget(m_pages, 1);
    setCentralWidget(middle);
    statusBar()->setSizeGripEnabled(false);

    auto *full = new QAction(this);
    full->setShortcuts({QKeySequence(Qt::Key_F11), QKeySequence(Qt::Key_F)});
    connect(full, &QAction::triggered, this, [this, side] {
        const bool on = !isFullScreen();
        side->setVisible(!on);
        m_live->setBarVisible(!on);
        statusBar()->setVisible(!on);
        on ? showFullScreen() : showNormal();
    });
    addAction(full);
    auto *back = new QAction(this);
    back->setShortcut(Qt::Key_Escape);
    connect(back, &QAction::triggered, this, [this, full] {
        if (m_pages->currentWidget() == m_playback && m_playback->video()->zoom() > 1)
            m_playback->video()->resetZoom();
        else if (m_pages->currentWidget() == m_live && m_live->escape())
            return;
        else if (isFullScreen())
            full->trigger();
    });
    addAction(back);
    connect(m_playback, &PlaybackView::saveRequested, this, &MainWindow::openSave);
    connect(m_live, &LiveView::message, this, &MainWindow::note);
    connect(m_playback, &PlaybackView::message, this, &MainWindow::note);
}

void MainWindow::note(const QString &text) { statusBar()->showMessage(text, 12000); }

void MainWindow::start()
{
    m_settings = Settings::load();
    if (m_settings.host.isEmpty()) {
        askForDevice({});
        return;
    }
    note(tr("Unlocking the password…"));
    const auto entry = m_settings.keyringEntry();
    runAsync(this, [entry] {
        QString error;
        const QString p = secrets::lookup(entry, &error);
        if (p.isEmpty())
            throw bc::Error(error.isEmpty() ? QStringLiteral("There is no saved password for this recorder.") : error);
        return p;
    }, [this](const QString &p) { connectTo(m_settings, p, false); }, [this](const QString &e) { askForDevice(e); });
}

void MainWindow::askForDevice(const QString &problem)
{
    m_error = problem;
    auto *d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(tr("Connect to a recorder"));
    auto *form = new QFormLayout(d);
    if (!problem.isEmpty()) {
        auto *p = new QLabel(problem);
        p->setTextFormat(Qt::PlainText);
        p->setWordWrap(true);
        form->addRow(p);
    }
    auto *host = new QLineEdit(m_settings.host), *user = new QLineEdit(m_settings.user), *password = new QLineEdit;
    host->setPlaceholderText(QStringLiteral("192.168.1.20"));
    host->setMinimumWidth(260);
    password->setEchoMode(QLineEdit::Password);
    form->addRow(tr("&Address"), host);
    form->addRow(tr("&User"), user);
    form->addRow(tr("&Password"), password);
    auto *hint = new QLabel(tr("The password is kept in your desktop's keyring."));
    form->addRow(hint);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *go = b->addButton(tr("Connect"), QDialogButtonBox::AcceptRole);
    go->setDefault(true);
    form->addRow(b);
    connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
    connect(b, &QDialogButtonBox::accepted, d, [=, this] {
        if (host->text().trimmed().isEmpty())
            return;
        Settings s = m_settings;
        if (s.host != host->text().trimmed())
            s.certificate.clear();
        s.host = host->text().trimmed();
        s.user = user->text().trimmed();
        s.keyring.clear();
        connectTo(s, password->text(), true);
        d->accept();
    });
    d->open();
}

void MainWindow::connectTo(const Settings &s, const QString &password, bool remember)
{
    const bc::Endpoint ep{s.host, 9000, s.user, password};
    note(tr("Connecting to %1…").arg(s.host));
    struct Found {
        QList<Camera> cams;
        QByteArray cert;
        QString model, warning;
    };
    runAsync(this, [=] {
        NvrHttp http(ep, s.certificate);
        Found f;
        f.cams = http.cameras();
        f.model = http.model();
        f.cert = http.certificate();
        if (remember && !secrets::store(s.keyringEntry(), QStringLiteral("Porchlight: ") + s.host, ep.password, &f.warning) && f.warning.isEmpty())
            f.warning = QStringLiteral("The password could not be saved.");
        return f;
    }, [=, this](const Found &f) {
        m_error.clear();
        m_settings = s;
        m_settings.certificate = f.cert;
        m_settings.save();
        m_ep = ep;
        m_cams = f.cams;
        m_list->clear();
        for (const Camera &c : m_cams) {
            auto *i = new QListWidgetItem(c.online ? c.name : tr("%1 (offline)").arg(c.name), m_list);
            i->setData(Qt::UserRole, c.channel);
            i->setSizeHint({0, 34});
        }
        m_live->setCameras(ep, m_cams);
        m_playback->setDevice(ep, m_cams);
        m_live->setActive(m_pages->currentWidget() == m_live);
        note(f.warning.isEmpty() ? tr("Connected to %1").arg(f.model) : f.warning);
    }, [this](const QString &e) { askForDevice(e); });
}

void MainWindow::showLive()
{
    m_liveButton->setChecked(true);
    m_playback->leave();
    m_pages->setCurrentWidget(m_live);
    m_live->setActive(true);
}

void MainWindow::showPlayback(int channel)
{
    if (m_cams.isEmpty())
        return;
    m_playbackButton->setChecked(true);
    m_live->setActive(false);
    m_pages->setCurrentWidget(m_playback);
    for (int i = 0; i < m_list->count(); ++i)
        m_list->item(i)->setSelected(m_list->item(i)->data(Qt::UserRole).toInt() == channel);
    m_playback->showCamera(channel);
    m_playback->setFocus();
}

void MainWindow::openSave(int channel, const QDateTime &from, const QDateTime &to)
{
    auto *d = new SaveDialog(m_ep, m_cams, channel, from, to, m_settings.clipFolder, this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &SaveDialog::saved, this, [this](const QString &dir, const QString &warning) {
        if (!warning.isEmpty())
            QMessageBox::warning(this, tr("Clip is shorter than you asked for"),
                                 tr("The recorder sent less video than the time you picked. There may be a gap in the recording.\n\n%1").arg(warning));
        auto *b = new QPushButton(tr("Open folder"));
        statusBar()->showMessage(tr("Saved to %1").arg(dir));
        statusBar()->addPermanentWidget(b);
        connect(b, &QPushButton::clicked, this, [=] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
            b->deleteLater();
        });
        QTimer::singleShot(20000, b, &QObject::deleteLater);
    });
    d->open();
}
