//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// How a plugin names a place: a port by its name, a link by the names of its
// ends, "COM3 - COM4". The plugin service's table of places and the menus that
// hand a place to a plugin's panel use the one rule, so the plugin gets back
// the name it can look up.
//

#pragma once

#include "backend/view_types.hpp"

#include <QString>
#include <QStringList>

namespace vss::gui
{

/// The name of a link as a place. `name_of` gives the name of a port, or an
/// empty text for one it does not know. Empty when a side has no named end.
template <class Lookup>
QString link_place_name(const link_view& link, Lookup&& name_of)
{
    const auto side = [&name_of](const QVector<vss::endpoint_id>& ends)
    {
        QStringList parts;
        for (const vss::endpoint_id id : ends)
        {
            const QString name = name_of(id);
            if (!name.isEmpty())
                parts << name;
        }
        return parts.join(QLatin1Char('+'));
    };
    const QString left = side(link.sources);
    const QString right = side(link.targets);
    if (left.isEmpty() || right.isEmpty())
        return {};
    return left + QStringLiteral(" - ") + right;
}

} // namespace vss::gui
