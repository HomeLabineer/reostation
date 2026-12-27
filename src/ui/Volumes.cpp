// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Volumes.h"
#include <QSlider>

Volumes &Volumes::all()
{
    static Volumes v;
    return v;
}

void Volumes::restore(bool on, const QHash<int, int> &by)
{
    m_on = on;
    m_by = by;
    emit changed();
}

void Volumes::setOn(bool on)
{
    m_on = on;
    emit changed();
}

void Volumes::set(int channel, int percent)
{
    percent = qBound(0, percent, 100);
    if (m_by.value(channel, 100) == percent)
        return;
    percent == 100 ? void(m_by.remove(channel)) : void(m_by[channel] = percent);
    emit changed();
}

QSlider *Volumes::slider(int channel, QWidget *parent)
{
    auto *s = new QSlider(Qt::Horizontal, parent);
    s->setObjectName(QStringLiteral("volume"));
    s->setRange(0, 100);
    s->setFixedWidth(90);
    s->setCursor(Qt::ArrowCursor);
    s->setAccessibleName(tr("Camera volume"));
    s->setStyleSheet(QStringLiteral("QSlider{background:transparent;margin:0 6px}QSlider::groove:horizontal{height:4px;border-radius:2px;background:rgba(255,255,255,70)}"
                                    "QSlider::sub-page:horizontal{border-radius:2px;background:white}"
                                    "QSlider::handle:horizontal{width:12px;height:12px;margin:-4px 0;border-radius:6px;background:white}QSlider::handle:horizontal:focus{background:#f2a83b}"));
    const auto show = [s, channel] {
        const QSignalBlocker quiet(s);
        s->setValue(all().of(channel));
        s->setToolTip(tr("Camera volume: %1%").arg(s->value()));
    };
    show();
    QObject::connect(&all(), &Volumes::changed, s, show);
    QObject::connect(s, &QSlider::valueChanged, s, [channel](int v) { all().set(channel, v); });
    return s;
}
