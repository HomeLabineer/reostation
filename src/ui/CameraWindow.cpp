// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "CameraWindow.h"

#include <QAction>
#include <QCloseEvent>
#include <QEvent>
#include <QVBoxLayout>

CameraWindow::CameraWindow(const Camera &cam)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_StyledBackground);
    setObjectName(QStringLiteral("page"));
    m_live = new LiveView(nullptr, true);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(8, 8, 8, 8);
    box->addWidget(m_live);
    const auto full = [this] { setWindowState(windowState() ^ Qt::WindowFullScreen); };
    connect(m_live, &LiveView::fullScreenRequested, this, full);
    auto *f = new QAction(this);
    f->setShortcuts({QKeySequence(Qt::Key_F11), QKeySequence(Qt::Key_F)});
    connect(f, &QAction::triggered, this, full);
    addAction(f);
    auto *esc = new QAction(this);
    esc->setShortcut(Qt::Key_Escape);
    connect(esc, &QAction::triggered, this, [this, full] {
        if (!m_live->escape() && isFullScreen())
            full();
    });
    addAction(esc);
    auto *close = new QAction(this);
    close->setShortcut(QKeySequence(QStringLiteral("Ctrl+W")));
    connect(close, &QAction::triggered, this, &QWidget::close);
    addAction(close);
    const double shape = qBound(0.5, m_live->shapeOf(cam.channel), 4.0);
    const int wide = shape < 1 ? 460 : 720;
    resize(wide, int(wide / shape) + 56);
    setCamera(cam);
    m_live->setResting(true); // the buttons on the picture come with the mouse
}

void CameraWindow::setCamera(const Camera &cam)
{
    setWindowTitle(tr("%1, live").arg(cam.name));
    m_live->setActive(false);
    m_live->setCameras({cam});
    m_live->setActive(true); // also minimized: someone may listen, and else it pauses by itself
}

void CameraWindow::closeEvent(QCloseEvent *e)
{
    m_live->setActive(false);
    QWidget::closeEvent(e);
}

void CameraWindow::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::WindowStateChange) {
        m_live->setBarVisible(!isFullScreen());
        const int gap = isFullScreen() ? 0 : 8;
        layout()->setContentsMargins(gap, gap, gap, gap);
    }
}

void CameraWindow::enterEvent(QEnterEvent *e)
{
    QWidget::enterEvent(e);
    m_live->setResting(false);
}

void CameraWindow::leaveEvent(QEvent *e)
{
    QWidget::leaveEvent(e);
    m_live->setResting(true);
}
