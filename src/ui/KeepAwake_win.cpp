// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Windows is told directly, and there is nobody to ask first.
#include "KeepAwake.h"

#include <qt_windows.h>

void KeepAwake::ask(By)
{
    m_by = SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED) ? ScreenSaver : Nobody;
}

void KeepAwake::release()
{
    if (m_by != Nobody)
        SetThreadExecutionState(ES_CONTINUOUS);
    m_by = Nobody;
}

void KeepAwake::answered(uint, const QVariantMap &) {}
void KeepAwake::refused(By, const QString &) {}
void KeepAwake::listen(bool) {}
