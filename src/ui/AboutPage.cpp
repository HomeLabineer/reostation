#include "AboutPage.h"

#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QGridLayout>
#include <QIcon>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

// Fill in an address when the place exists: until then it says "Coming soon" and can't be clicked,
// so nobody is sent to a name somebody else may have taken.
static const struct {
    const char *name, *what, *url;
} kLinks[] = {
    {QT_TRANSLATE_NOOP("AboutPage", "GitHub"), QT_TRANSLATE_NOOP("AboutPage", "Source code, releases and bug reports"), ""},
    {QT_TRANSLATE_NOOP("AboutPage", "Website"), QT_TRANSLATE_NOOP("AboutPage", "HomeLabineer"), ""},
    {QT_TRANSLATE_NOOP("AboutPage", "YouTube"), QT_TRANSLATE_NOOP("AboutPage", "HomeLabineer"), ""},
    {QT_TRANSLATE_NOOP("AboutPage", "Bluesky"), QT_TRANSLATE_NOOP("AboutPage", "HomeLabineer"), ""},
};

static QLabel *label(const QString &t, const char *kind = nullptr)
{
    auto *l = new QLabel(t);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    if (kind)
        l->setObjectName(QString::fromLatin1(kind));
    return l;
}

static QVBoxLayout *card(QVBoxLayout *page, const QString &title)
{
    auto *f = new QFrame;
    f->setObjectName(QStringLiteral("card"));
    auto *box = new QVBoxLayout(f);
    box->setContentsMargins(18, 16, 18, 18);
    box->setSpacing(10);
    box->addWidget(label(title, "title"));
    page->addWidget(f);
    return box;
}

AboutPage::AboutPage(QWidget *parent) : QWidget(parent)
{
    auto *body = new QWidget;
    body->setObjectName(QStringLiteral("scrollBody"));
    auto *all = new QVBoxLayout(body);
    all->setContentsMargins(4, 4, 12, 12);
    all->setSpacing(14);

    auto *top = new QHBoxLayout;
    top->setSpacing(18);
    auto *logo = new QLabel;
    logo->setPixmap(QIcon(QStringLiteral(":/packaging/icon-256.png")).pixmap(QSize(88, 88), devicePixelRatioF()));
    top->addWidget(logo);
    auto *words = new QVBoxLayout;
    words->setSpacing(3);
    words->addWidget(label(tr("ReoViewer"), "big"));
    auto *version = label(tr("Version %1, early beta").arg(QStringLiteral(REOVIEWER_VERSION)));
    version->setTextInteractionFlags(Qt::TextSelectableByMouse);
    version->setAccessibleName(tr("Version"));
    words->addWidget(version);
    words->addWidget(label(tr("A native Linux viewer for Reolink recorders, by HomeLabineer."), "muted"));
    top->addLayout(words, 1);
    top->setAlignment(words, Qt::AlignVCenter);
    all->addLayout(top);

    auto *links = card(all, tr("Find us"));
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(24);
    grid->setVerticalSpacing(12);
    grid->setColumnStretch(1, 1);
    links->addLayout(grid);
    int row = 0;
    for (const auto &l : kLinks) {
        const QString name = tr(l.name), url = QString::fromLatin1(l.url);
        grid->addWidget(label(name), row, 0);
        grid->addWidget(label(tr(l.what), "muted"), row, 1);
        if (url.isEmpty()) {
            grid->addWidget(label(tr("Coming soon"), "muted"), row, 2, Qt::AlignRight);
        } else {
            auto *b = new QPushButton(tr("Open"));
            b->setAccessibleName(tr("Open %1").arg(name));
            b->setToolTip(url);
            connect(b, &QPushButton::clicked, this, [url] { QDesktopServices::openUrl(QUrl(url)); });
            grid->addWidget(b, row, 2, Qt::AlignRight);
        }
        ++row;
    }

    auto *trouble = card(all, tr("Something doesn't work?"));
    auto *help = new QHBoxLayout;
    help->addWidget(label(tr("Make a report for GitHub. It says which system, recorders and cameras you have and what went wrong lately, without names, addresses or passwords. You see it before anyone else does."), "muted"), 1);
    auto *report = new QPushButton(tr("Report a problem…"));
    report->setObjectName(QStringLiteral("report"));
    connect(report, &QPushButton::clicked, this, &AboutPage::reportRequested);
    help->addWidget(report);
    trouble->addLayout(help);

    auto *thanks = card(all, tr("Built with"));
    auto *line = new QHBoxLayout;
    line->addWidget(label(tr("Qt %1, mpv and FFmpeg. What ReoViewer knows about Reolink's own protocol comes from studying reolink_aio.").arg(QString::fromLatin1(qVersion())), "muted"), 1);
    auto *licences = new QPushButton(tr("Licences…"));
    connect(licences, &QPushButton::clicked, this, &AboutPage::showLicences);
    line->addWidget(licences);
    thanks->addLayout(line);

    all->addWidget(label(tr("Not affiliated with Reolink."), "muted"));
    all->addStretch();
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(body);
    scroll->viewport()->setAutoFillBackground(false);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->addWidget(scroll);
}

void AboutPage::showLicences()
{
    auto *d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(tr("Licences"));
    d->resize(640, 480);
    auto *box = new QVBoxLayout(d);
    auto *text = new QPlainTextEdit;
    text->setReadOnly(true);
    QFile f(QStringLiteral(":/THIRD_PARTY.md"));
    if (f.open(QIODevice::ReadOnly))
        text->setPlainText(QString::fromUtf8(f.readAll()));
    box->addWidget(text);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
    box->addWidget(b);
    d->open();
}
