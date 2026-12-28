// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The button that says whose events are shown, with a menu to choose cameras and groups. It can also offer what they
// are about; then it has a light for each kind, so one look tells which are on. Or it says which cameras are on screen.
#pragma once
#include "Groups.h"
#include <QToolButton>

class CameraPick : public QToolButton
{
    Q_OBJECT
public:
    enum { Kinds = 1 << 24 }; // in the menu, a kind is an entry with this and its number as data
    explicit CameraPick(const QString &name, QWidget *parent = nullptr); // of the menu; the button's has "Button" added
    void offerOnScreen() { m_offers = true; } // "Cameras on screen", whichever those are
    void offerKinds(const QList<std::pair<int, QString>> &kinds); // Detection::Kind and what it is called
    void setKinds(int on);
    void offerGrouping() { m_groupable = true; } // "Group repeated alerts", before whose they are
    void setGrouped(bool on);
    // What is chosen is what is on screen: each camera has its check mark, also when it's all of them, and a click on
    // one is toggleWanted(). chosen() is only for groups, by first lens, and for all.
    void setExact() { m_exact = true; }
    // The chosen may name cameras that aren't there right now; none means all.
    void fill(const QList<Camera> &cams, const QList<CameraGroup> &groups, const QSet<int> &chosen, bool onScreen = false);
    static QSet<int> known(const QSet<int> &chosen, const QList<Camera> &cams); // of those that are there; empty for all
    static QSet<int> toggled(const QSet<int> &chosen, const QList<Camera> &cams, int channel); // one more, or one less

signals:
    void chosen(const QSet<int> &cameras);
    void toggleWanted(int camera);
    void onScreenChosen();
    void kindToggled(int kind, bool on);
    void groupedToggled(bool on);
    void groupWanted(const QSet<int> &cameras, const QString &name); // to be saved under a name; `name` is a suggestion
    void groupsWanted(); // to be edited

protected:
    void paintEvent(QPaintEvent *e) override;
    void changeEvent(QEvent *e) override;

private:
    void pick(int what);
    void say();

    QMenu *m_menu;
    QList<Camera> m_cams;
    QList<CameraGroup> m_groups;
    QSet<int> m_chosen;
    QString m_picked; // the last group picked
    bool m_offers = false, m_onScreen = false, m_exact = false, m_groupable = false, m_grouped = true;
    QList<std::pair<int, QString>> m_kinds;
    int m_on = 0;
    QString m_what, m_whose; // for the tooltip: shown now, and from which
};
