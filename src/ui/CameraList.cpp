// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "CameraList.h"
#include "Devices.h"
#include "Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

static QIcon light(bool online)
{
    QPixmap p(24, 24);
    p.fill(Qt::transparent);
    QPainter g(&p);
    g.setRenderHint(QPainter::Antialiasing);
    g.setPen(Qt::NoPen);
    g.setBrush(online ? QColor(0x3f, 0xa8, 0x6b) : QColor(0x8c, 0x93, 0x9c));
    g.drawEllipse(7, 7, 10, 10);
    return p;
}

CameraList::CameraList(QWidget *parent) : QWidget(parent)
{
    setAccessibleName(tr("Cameras"));
    setObjectName(QStringLiteral("scrollBody"));
    m_box = new QVBoxLayout(this);
    m_box->setContentsMargins(0, 0, 0, 0);
    m_box->setSpacing(2);
    m_box->addStretch();
}

void CameraList::setCameras(const QList<Camera> &given)
{
    auto cams = given;
    const auto single = [](const Camera &c) { return devices::of(c.channel).single; };
    std::stable_partition(cams.begin(), cams.end(), [&](const Camera &c) { return !single(c); });
    for (const Row &r : std::as_const(m_rows))
        r.name->parentWidget()->deleteLater();
    m_rows.clear();
    for (QWidget *w : std::as_const(m_heads))
        w->deleteLater();
    m_heads.clear();
    const auto recorders = devices::all();
    int last = -1; // whose heading was the last; -2: those without a recorder
    m_selected.clear();
    for (const Camera &c : cams) {
        if (const int n = single(c) ? -2 : devices::numberOf(c.channel); recorders.size() > 1 && n != last) {
            last = n;
            auto *head = new QLabel(n == -2 ? tr("Standalone cameras") : devices::get(n).name);
            head->setObjectName(QStringLiteral("section"));
            head->setTextFormat(Qt::PlainText);
            head->setContentsMargins(10, m_heads.isEmpty() ? 2 : 10, 0, 2);
            m_box->insertWidget(m_box->count() - 1, head);
            m_heads << head;
        }
        auto *w = new QWidget;
        auto *line = new QHBoxLayout(w);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(2);
        Row r{c.channel, new QPushButton, new QToolButton, c.name, c.online};
        r.name->setProperty("camera", true);
        r.name->setCheckable(true);
        r.name->setAutoExclusive(false);
        r.name->setFocusPolicy(Qt::TabFocus);
        r.name->setIcon(light(c.online));
        r.name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        r.name->setText(r.text);
        r.name->setToolTip(theme::tip(c.online ? c.name : tr("%1 is offline").arg(c.name)));
        r.add->setFocusPolicy(Qt::TabFocus);
        r.add->setCheckable(true);
        r.add->setIconSize({16, 16});
        line->addWidget(r.name, 1);
        line->addWidget(r.add);
        const int ch = c.channel;
        connect(r.name, &QPushButton::clicked, this, [this, ch] {
            setSelected(QList<int>(m_selected)); // the page decides what is selected, not the click
            emit clicked(ch);
        });
        connect(r.add, &QToolButton::clicked, this, [this, ch] {
            setSelected(QList<int>(m_selected));
            emit toggled(ch);
        });
        m_box->insertWidget(m_box->count() - 1, w);
        m_rows << r;
        update(r);
    }
}

void CameraList::setPicking(Pick what)
{
    m_picking = what;
    for (const Row &r : std::as_const(m_rows))
        update(r);
}

void CameraList::setSelected(const QList<int> &channels)
{
    m_selected = channels;
    for (const Row &r : std::as_const(m_rows))
        update(r);
}

void CameraList::update(const Row &r)
{
    const bool in = m_selected.contains(r.channel);
    r.name->setChecked(in);
    r.add->setVisible(m_picking != Pick::None);
    r.add->setChecked(in);
    r.add->setIcon(theme::icon(in ? QStringLiteral("check") : QStringLiteral("add"), r.add));
    const QString tip = m_picking == Pick::Events ? (in ? tr("Hide events from %1").arg(r.text) : tr("Show events from %1").arg(r.text)) : in ? tr("Remove %1 from split screen").arg(r.text) : tr("Add %1 to split screen").arg(r.text);
    r.add->setToolTip(tip);
    r.add->setAccessibleName(tip);
}
