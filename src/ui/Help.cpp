// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Help.h"
#include "Theme.h"

#include <QEvent>
#include <QFile>
#include <QGridLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace help {

Topic read(const QString &id, const QString &text)
{
    static const QRegularExpression step(QStringLiteral("^\\d+\\. (.+)$")), picture(QStringLiteral("^!\\[(.*)\\]\\(\\.\\./(.+)\\)$"));
    Topic t;
    t.id = id;
    QList<Block> *to = &t.brief;
    bool row = false; // past the head of a table
    for (const QString &raw : text.split(u'\n')) {
        const QString l = raw.trimmed();
        if (!l.startsWith(u'|'))
            row = false;
        if (l.isEmpty())
            continue;
        if (l == u"<!-- more -->") {
            to = &t.rest;
        } else if (l.startsWith(u"## ")) {
            *to << Block{Block::Heading, l.mid(3), {}};
        } else if (l.startsWith(u"# ")) {
            t.title = l.mid(2);
        } else if (const auto m = step.match(l); m.hasMatch()) {
            *to << Block{Block::Step, m.captured(1), {}};
        } else if (l.startsWith(u"- ")) {
            *to << Block{Block::Point, l.mid(2), {}};
        } else if (const auto p = picture.match(l); p.hasMatch()) {
            *to << Block{Block::Picture, p.captured(1), QStringLiteral(":/docs/") + p.captured(2)};
        } else if (l.startsWith(u'|')) {
            const QStringList cells = l.split(u'|');
            if (l.contains(u"---"))
                row = true;
            else if (row && cells.size() > 3)
                *to << Block{Block::Row, cells[1].trimmed(), cells[2].trimmed()};
        } else if (t.summary.isEmpty() && t.brief.isEmpty() && to == &t.brief) {
            t.summary = l;
        } else {
            *to << Block{Block::Text, l, {}};
        }
    }
    return t;
}

QList<Group> readGroups(const QString &text)
{
    static const QRegularExpression link(QStringLiteral("^- \\[.+\\]\\(([a-z-]+)\\.md\\)"));
    QList<Group> out;
    for (const QString &l : text.split(u'\n')) {
        if (l.startsWith(u"## "))
            out << Group{l.mid(3).trimmed(), {}};
        else if (const auto m = link.match(l); m.hasMatch() && !out.isEmpty())
            out.last().topics << m.captured(1);
    }
    return out;
}

static QString file(const QString &name)
{
    QFile f(QStringLiteral(":/docs/help/%1.md").arg(name));
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const QList<Group> &groups()
{
    static const QList<Group> all = readGroups(file(QStringLiteral("README")));
    return all;
}

const QList<Topic> &topics()
{
    static const QList<Topic> all = [] {
        QList<Topic> out;
        for (const Group &g : groups())
            for (const QString &id : g.topics)
                out << read(id, file(id));
        return out;
    }();
    return all;
}

const Topic *topic(const QString &id)
{
    for (const Topic &t : topics())
        if (t.id == id)
            return &t;
    return nullptr;
}

QString plain(const QString &markdown)
{
    static const QRegularExpression link(QStringLiteral("\\[([^\\]]+)\\]\\([^)]+\\)"));
    QString t = markdown;
    return t.replace(link, QStringLiteral("\\1")).remove(QStringLiteral("**")).remove(u'*').remove(u'`');
}

QString html(const QString &markdown)
{
    static const QRegularExpression link(QStringLiteral("\\[([^\\]]+)\\]\\(([a-z-]+)\\.md\\)")), bold(QStringLiteral("\\*\\*(.+?)\\*\\*")), italic(QStringLiteral("\\*(.+?)\\*")),
        key(QStringLiteral("`([^`]+)`"));
    QString t = markdown.toHtmlEscaped();
    t.replace(link, QStringLiteral("<a href=\"\\2\">\\1</a>"));
    t.replace(bold, QStringLiteral("<b>\\1</b>")).replace(italic, QStringLiteral("<i>\\1</i>")).replace(key, QStringLiteral("<b>\\1</b>"));
    return t;
}

QList<Found> search(const QString &words)
{
    const QStringList all = words.simplified().split(u' ', Qt::SkipEmptyParts);
    QList<std::pair<int, Found>> hits;
    if (all.isEmpty())
        return {};
    for (const Topic &t : topics()) {
        QStringList lines{t.summary};
        QString headings;
        for (const auto &part : {t.brief, t.rest})
            for (const Block &b : part) {
                const QString l = plain(b.kind == Block::Row ? b.text + QStringLiteral(": ") + b.more : b.text);
                (b.kind == Block::Heading ? headings += l + u' ' : (lines << l, headings));
            }
        const auto in = [](const QString &where, const QString &w) { return where.contains(w, Qt::CaseInsensitive); };
        int score = 0;
        const bool every = std::all_of(all.begin(), all.end(), [&](const QString &w) {
            const int s = in(t.title, w) * 20 + in(headings, w) * 5 + int(std::count_if(lines.begin(), lines.end(), [&](const QString &l) { return in(l, w); }));
            score += s;
            return s > 0;
        });
        if (!every)
            continue;
        // The line with most of the words, and the first of those.
        const auto best = std::max_element(lines.begin(), lines.end(), [&](const QString &a, const QString &b) {
            const auto n = [&](const QString &l) { return std::count_if(all.begin(), all.end(), [&](const QString &w) { return in(l, w); }); };
            return n(a) < n(b);
        });
        hits.append({score, {t.id, t.title, *best}});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    QList<Found> out;
    for (const auto &h : std::as_const(hits))
        out << h.second;
    return out;
}

} // namespace help

HelpView::HelpView(QWidget *parent) : QWidget(parent)
{
    m_box = new QVBoxLayout(this);
    m_box->setContentsMargins(0, 0, 0, 0);
}

void HelpView::show(const help::Topic &t, bool all, bool title)
{
    m_topic = t;
    m_all = all;
    m_title = title;
    build();
}

void HelpView::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::PaletteChange && m_inside) // links carry their colour with them
        QMetaObject::invokeMethod(this, &HelpView::build, Qt::QueuedConnection);
}

QLabel *HelpView::line(const QString &markdown, const char *kind)
{
    auto *l = new QLabel(QStringLiteral("<style>a { color: %1; text-decoration: none; }</style>").arg(theme::now().accentText.name()) + help::html(markdown));
    l->setTextFormat(Qt::RichText);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextBrowserInteraction);
    if (kind)
        l->setObjectName(QString::fromLatin1(kind));
    connect(l, &QLabel::linkActivated, this, &HelpView::linked);
    return l;
}

void HelpView::build()
{
    if (m_inside) {
        m_box->removeWidget(m_inside);
        m_inside->hide();
        m_inside->deleteLater();
    }
    m_inside = new QWidget;
    m_box->addWidget(m_inside);
    auto *box = new QVBoxLayout(m_inside);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(10);
    if (m_title)
        box->addWidget(line(m_topic.title, "big"));
    box->addWidget(line(m_topic.summary, "muted"));
    add(m_topic.brief);
    if (m_all)
        add(m_topic.rest);
    box->addStretch();
}

void HelpView::add(const QList<help::Block> &blocks)
{
    using help::Block;
    auto *box = static_cast<QVBoxLayout *>(m_inside->layout());
    int number = 0;
    QGridLayout *table = nullptr;
    for (const Block &b : blocks) {
        if (b.kind != Block::Row)
            table = nullptr;
        switch (b.kind) {
        case Block::Heading: {
            number = 0;
            box->addSpacing(8);
            box->addWidget(line(b.text, "title"));
            break;
        }
        case Block::Step: {
            auto *row = new QHBoxLayout;
            row->setSpacing(12);
            auto *n = new QLabel(QString::number(++number));
            n->setObjectName(QStringLiteral("stepNumber"));
            n->setAlignment(Qt::AlignCenter);
            n->setFixedSize(24, 24);
            row->addWidget(n, 0, Qt::AlignTop);
            auto *l = line(b.text);
            l->setContentsMargins(0, 2, 0, 0);
            row->addWidget(l, 1);
            box->addLayout(row);
            break;
        }
        case Block::Point: {
            auto *f = new QFrame;
            f->setObjectName(QStringLiteral("tip"));
            auto *in = new QVBoxLayout(f);
            in->setContentsMargins(13, 10, 13, 11);
            in->addWidget(line(b.text));
            box->addWidget(f);
            break;
        }
        case Block::Row: {
            if (!table) {
                table = new QGridLayout;
                table->setHorizontalSpacing(16);
                table->setVerticalSpacing(7);
                table->setColumnStretch(1, 1);
                box->addLayout(table);
            }
            const int at = table->rowCount();
            auto *key = new QLabel(help::plain(b.text));
            key->setObjectName(QStringLiteral("key"));
            table->addWidget(key, at, 0, Qt::AlignLeft | Qt::AlignTop);
            table->addWidget(line(b.more, "muted"), at, 1);
            break;
        }
        case Block::Text:
            box->addWidget(line(b.text));
            break;
        case Block::Picture: {
            QImage i(b.more);
            if (i.isNull()) // a computer without the plugin for these pictures
                break;
            const double ratio = devicePixelRatioF();
            const int wide = qMin(640, i.width());
            i = i.scaledToWidth(int(wide * ratio), Qt::SmoothTransformation);
            i.setDevicePixelRatio(ratio);
            auto *l = new QLabel;
            l->setPixmap(QPixmap::fromImage(i));
            l->setAccessibleName(b.text);
            l->setToolTip(b.text);
            box->addWidget(l, 0, Qt::AlignLeft);
            break;
        }
        }
    }
}

static QScrollArea *scroller(QWidget *inside)
{
    inside->setObjectName(QStringLiteral("scrollBody"));
    auto *s = new QScrollArea;
    s->setWidget(inside);
    s->setWidgetResizable(true);
    s->setFrameShape(QFrame::NoFrame);
    s->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    return s;
}

HelpPanel::HelpPanel(QWidget *parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("helpPanel"));
    setAttribute(Qt::WA_StyledBackground);
    setFixedWidth(Width);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(20, 16, 8, 16);
    box->setSpacing(6);
    auto *top = new QHBoxLayout;
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("big"));
    m_title->setTextFormat(Qt::PlainText);
    m_title->setWordWrap(true);
    top->addWidget(m_title, 1);
    auto *close = new QToolButton;
    close->setObjectName(QStringLiteral("closeHelp"));
    close->setIcon(theme::icon(QStringLiteral("close")));
    close->setToolTip(tr("Close help (F1)"));
    close->setAccessibleName(close->toolTip());
    close->setFocusPolicy(Qt::TabFocus);
    connect(close, &QToolButton::clicked, this, &HelpPanel::closed);
    top->addWidget(close, 0, Qt::AlignTop);
    box->addLayout(top);
    auto *body = new QWidget;
    auto *in = new QVBoxLayout(body);
    in->setContentsMargins(0, 0, 12, 0);
    m_view = new HelpView;
    connect(m_view, &HelpView::linked, this, &HelpPanel::showTopic);
    in->addWidget(m_view);
    in->addStretch();
    m_scroll = scroller(body);
    box->addWidget(m_scroll, 1);
    m_all = new QPushButton(tr("Open all help topics"));
    m_all->setObjectName(QStringLiteral("allHelp"));
    connect(m_all, &QPushButton::clicked, this, [this] { emit allRequested(m_id); });
    auto *foot = new QHBoxLayout;
    foot->setContentsMargins(0, 6, 12, 0);
    foot->addWidget(m_all);
    box->addLayout(foot);
}

void HelpPanel::showTopic(const QString &id)
{
    const help::Topic *t = help::topic(id);
    if (!t || id == m_id)
        return;
    m_id = id;
    m_title->setText(t->title);
    m_view->show(*t, false, false);
    m_scroll->verticalScrollBar()->setValue(0);
}

HelpPage::HelpPage(QWidget *parent) : QWidget(parent)
{
    auto *all = new QVBoxLayout(this);
    all->setContentsMargins(4, 4, 4, 4);
    all->setSpacing(14);
    auto *title = new QLabel(tr("Help"));
    title->setObjectName(QStringLiteral("big"));
    all->addWidget(title);
    m_search = new QLineEdit;
    m_search->setPlaceholderText(tr("Search help…"));
    m_search->setAccessibleName(tr("Search help"));
    m_search->setClearButtonEnabled(true);
    m_search->setMaximumWidth(420);
    all->addWidget(m_search);
    auto *columns = new QHBoxLayout;
    columns->setSpacing(18);
    auto *left = new QVBoxLayout;
    m_list = new QListWidget;
    m_list->setObjectName(QStringLiteral("helpTopics"));
    m_list->setAccessibleName(tr("Help topics"));
    m_list->setFixedWidth(270);
    m_list->setWordWrap(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_nothing = new QLabel(tr("Nothing found. Try another word."));
    m_nothing->setObjectName(QStringLiteral("muted"));
    m_nothing->setWordWrap(true);
    m_nothing->setFixedWidth(270);
    m_nothing->hide();
    left->addWidget(m_nothing);
    left->addWidget(m_list, 1);
    columns->addLayout(left);
    auto *card = new QFrame;
    card->setObjectName(QStringLiteral("card"));
    auto *cardBox = new QVBoxLayout(card);
    cardBox->setContentsMargins(24, 20, 8, 8);
    auto *body = new QWidget;
    auto *in = new QHBoxLayout(body);
    in->setContentsMargins(0, 0, 14, 12);
    m_view = new HelpView;
    m_view->setMaximumWidth(760); // lines longer than this are hard to read
    in->addWidget(m_view, 1);
    in->addStretch();
    m_scroll = scroller(body);
    cardBox->addWidget(m_scroll);
    columns->addWidget(card, 1);
    all->addLayout(columns, 1);
    connect(m_view, &HelpView::linked, this, [this](const QString &id) {
        m_search->clear();
        open(id);
    });
    connect(m_search, &QLineEdit::textChanged, this, &HelpPage::fill);
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        for (int i = 0; i < m_list->count(); ++i)
            if (const QString id = m_list->item(i)->data(Qt::UserRole).toString(); !id.isEmpty())
                return open(id);
    });
    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *now) {
        if (now && !now->data(Qt::UserRole).toString().isEmpty())
            open(now->data(Qt::UserRole).toString());
    });
    fill();
}

void HelpPage::fill()
{
    const QSignalBlocker quiet(m_list);
    m_list->clear();
    const auto add = [this](const QString &text, const QString &id) {
        auto *i = new QListWidgetItem(text, m_list);
        i->setData(Qt::UserRole, id);
        if (id.isEmpty()) {
            i->setFlags(Qt::NoItemFlags);
            QFont f = font();
            f.setBold(true);
            i->setFont(f);
        } else if (id == m_id) {
            m_list->setCurrentItem(i);
        }
    };
    if (m_search->text().trimmed().isEmpty()) {
        for (const help::Group &g : help::groups()) {
            add(g.title, {});
            for (const QString &id : g.topics)
                if (const auto *t = help::topic(id))
                    add(t->title, id);
        }
    } else {
        for (const help::Found &f : help::search(m_search->text()))
            add(f.title + u'\n' + (f.line.size() > 90 ? f.line.left(88).trimmed() + u'…' : f.line), f.id);
    }
    m_nothing->setVisible(m_list->count() == 0);
    m_list->setVisible(m_list->count() > 0);
}

void HelpPage::open(const QString &id)
{
    const help::Topic *t = help::topic(id.isEmpty() && m_id.isEmpty() && !help::topics().isEmpty() ? help::topics().first().id : id);
    if (!t || t->id == m_id)
        return;
    m_id = t->id;
    m_view->show(*t, true, true);
    m_scroll->verticalScrollBar()->setValue(0);
    const QSignalBlocker quiet(m_list);
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(Qt::UserRole).toString() == m_id)
            m_list->setCurrentRow(i);
}
