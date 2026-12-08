// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QtGlobal>

// Whether the current session is running the Treeland compositor. Used by the
// display backend to pick the Wayland/Treeland code path instead of the X11
// D-Bus daemon path.
inline bool isTreeland()
{
    static const auto diff = qgetenv("DDE_CURRENT_COMPOSITOR").compare("TreeLand", Qt::CaseInsensitive);
    return diff == 0;
}
