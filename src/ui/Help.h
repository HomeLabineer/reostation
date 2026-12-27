// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Help from the same files that GitHub shows: docs/help. A panel beside whatever is on screen, and a page with everything.
#pragma once
#include <QFrame>
#include <QList>
#include <QString>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace help {

struct Block {
    enum Kind { Heading, Step, Point, Row, Text, Picture } kind;
    QString text, more; // of a row: the key and what it does; of a picture: what it shows and its file
};
struct Topic {
    QString id, title, summary;
    QList<Block> brief, rest; // the panel only shows the first
};
struct Group {
    QString title;
    QStringList topics;
};
struct Found {
    QString id, title, line; // the line it was found in, plain
};

Topic read(const QString &id, const QString &text);
QList<Group> readGroups(const QString &text);
const QList<Topic> &topics(); // in the order of the list
const QList<Group> &groups();
const Topic *topic(const QString &id);
QList<Found> search(const QString &words); // the best first
QString plain(const QString &markdown);
QString html(const QString &markdown); // of a line: bold, italics, keys and links

} // namespace help

// One topic, made of labels.
class HelpView : public QWidget
{
    Q_OBJECT
public:
    explicit HelpView(QWidget *parent = nullptr);
    void show(const help::Topic &t, bool all, bool title);

signals:
    void linked(const QString &id);

protected:
    void changeEvent(QEvent *e) override;

private:
    void build();
    void add(const QList<help::Block> &blocks);
    QLabel *line(const QString &markdown, const char *kind = nullptr);

    help::Topic m_topic;
    bool m_all = false, m_title = false;
    QWidget *m_inside = nullptr;
    QVBoxLayout *m_box;
};

class HelpPanel : public QFrame
{
    Q_OBJECT
public:
    static constexpr int Width = 380;
    explicit HelpPanel(QWidget *parent = nullptr);
    void showTopic(const QString &id);
    QString topic() const { return m_id; }

signals:
    void closed();
    void allRequested(const QString &id); // the page, at this topic

private:
    QString m_id;
    QLabel *m_title;
    QScrollArea *m_scroll;
    HelpView *m_view;
    QPushButton *m_all;
};

class HelpPage : public QWidget
{
    Q_OBJECT
public:
    explicit HelpPage(QWidget *parent = nullptr);
    void open(const QString &id); // empty: wherever it was
    QString topic() const { return m_id; }
    QLineEdit *searchBox() const { return m_search; }
    QListWidget *list() const { return m_list; }

private:
    void fill();

    QString m_id;
    QLineEdit *m_search;
    QListWidget *m_list;
    QLabel *m_nothing;
    QScrollArea *m_scroll;
    HelpView *m_view;
};
