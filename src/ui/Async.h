// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Runs blocking work off the interface thread and brings the result back.
#pragma once
#include "BcSession.h"
#include "Report.h"
#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>
#include <QThreadPool>
#include <exception>
#include <memory>
#include <optional>
#include <type_traits>

template <typename Work, typename Done, typename Failed>
void runAsync(QObject *context, Work work, Done done, Failed failed)
{
    QPointer<QObject> guard(context);
    QObject *app = QCoreApplication::instance();
    QThreadPool::globalInstance()->start([=]() mutable {
        using R = std::invoke_result_t<Work>;
        auto result = std::make_shared<std::optional<R>>();
        QString error;
        try {
            result->emplace(work());
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
            if (!dynamic_cast<const bc::Cancelled *>(&e)) // so no failure goes by without a trace
                logbook::addNew(QStringLiteral("background"), error);
        }
        // Delivered through the application so a closed window is noticed on its own thread.
        QMetaObject::invokeMethod(app, [=]() mutable {
            if (!guard)
                return;
            if (*result)
                done(std::move(**result));
            else
                failed(error);
        }, Qt::QueuedConnection);
    });
}
