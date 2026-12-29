// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Sidebar.h"
#include "Theme.h"

#include <QHBoxLayout>
#include <QPushButton>
#include <QStyle>
#include <QToolButton>

Sidebar::Sidebar(QWidget *panel, QHBoxLayout *head, const QString &show, const QString &hide, QWidget *page, bool edge) : QObject(page), m_panel(panel), m_head(head), m_atEdge(edge)
{
    if (edge) {
        panel->setAttribute(Qt::WA_StyledBackground);
        panel->setFixedWidth(Width);
    }
    m_hide = new QToolButton;
    m_hide->setObjectName(panel->objectName() + QStringLiteral("Hide"));
    m_hide->setIconSize({18, 18});
    const auto tip = [](const QString &what) { return what + QLatin1Char('\n') + tr("Right-click to swap the sidebars"); };
    m_hide->setToolTip(tip(hide));
    m_hide->setAccessibleName(hide);
    m_hide->setFocusPolicy(Qt::NoFocus); // or the window would open with it lit up
    m_hide->setFixedSize(34, 28);
    connect(m_hide, &QToolButton::clicked, this, [this] { emit wanted(false); });
    head->addWidget(m_hide);
    m_handle = new QPushButton(page);
    m_handle->setObjectName(panel->objectName() + QStringLiteral("Handle"));
    m_handle->setToolTip(tip(show));
    m_handle->setAccessibleName(show);
    m_handle->setFocusPolicy(Qt::TabFocus);
    connect(m_handle, &QPushButton::clicked, this, [this] { emit wanted(true); });
    setEdge(Qt::LeftEdge);
}

void Sidebar::setEdge(Qt::Edge e)
{
    m_edge = e;
    const bool left = e == Qt::LeftEdge;
    m_head->setDirection(left ? QBoxLayout::LeftToRight : QBoxLayout::RightToLeft); // the button is on the inner side
    m_hide->setIcon(theme::icon(left ? QStringLiteral("sidebar") : QStringLiteral("sidebar-right"), m_hide));
    m_handle->setText(left ? QStringLiteral("›") : QStringLiteral("‹"));
    if (m_atEdge)
        style(m_panel, "side", e);
    style(m_handle, "handle", e);
}

void Sidebar::style(QWidget *w, const char *part, Qt::Edge e)
{
    const QString side = e == Qt::LeftEdge ? QStringLiteral("left") : QStringLiteral("right");
    if (w->property(part).toString() == side)
        return;
    w->setProperty(part, side);
    w->style()->unpolish(w); // the style sheet looks at it only then
    w->style()->polish(w);
}

bool Sidebar::show(bool panel, bool handle)
{
    const bool changed = panel != open();
    m_panel->setVisible(panel);
    m_handle->setVisible(handle);
    return changed;
}

bool Sidebar::open() const { return !m_panel->isHidden(); }
int Sidebar::width() const { return open() ? Width : 0; }
int Sidebar::handleWidth() const { return m_handle->isHidden() ? 0 : m_handle->width(); }
bool Sidebar::underMouse() const { return m_panel->underMouse() || m_handle->underMouse(); }

void Sidebar::place(bool full)
{
    const QSize page = m_handle->parentWidget()->size();
    const int wide = full ? HandleFull : Handle, high = 64;
    m_handle->setGeometry(m_edge == Qt::LeftEdge ? 0 : page.width() - wide, (page.height() - high) / 2, wide, high);
    m_handle->raise();
}
