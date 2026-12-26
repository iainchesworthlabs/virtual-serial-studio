//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/plugin_places.hpp"

#include "backend/place_name.hpp"

#include <vss/core/serial_settings.hpp>

#include <QStringList>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <unordered_map>

namespace vss::gui
{
namespace
{

namespace host = vss::plugin::host;

} // namespace

std::shared_ptr<const plugin_place_table>
make_plugin_place_table(const StudioBackend& backend)
{
    auto table = std::make_shared<plugin_place_table>();
    std::unordered_map<vss::endpoint_id, QString> names;
    for (const port_view& port : backend.ports())
    {
        names.emplace(port.id, port.name);
        host::capture_place place;
        place.tap.name = port.name.toStdString();
        place.tap.endpoints = {port.id};
        place.kind = host::place_kind::port;
        place.settings = vss::to_label(port.serial);
        place.lines = port.lines;
        table->emplace(place.tap.name, std::move(place));
    }
    for (const link_view& link : backend.links())
    {
        const QString name = link_place_name(
            link,
            [&names](vss::endpoint_id id)
            {
                const auto found = names.find(id);
                return found != names.end() ? found->second : QString();
            });
        if (name.isEmpty())
            continue;
        host::capture_place place;
        place.tap.name = name.toStdString();
        for (const vss::endpoint_id id : link.sources)
            place.tap.endpoints.push_back(id);
        for (const vss::endpoint_id id : link.targets)
            place.tap.endpoints.push_back(id);
        place.tap.link = link.id;
        place.kind = host::place_kind::link;
        table->emplace(place.tap.name, std::move(place));
    }
    return table;
}

std::shared_ptr<const plugin_endpoint_table>
make_plugin_endpoint_table(const StudioBackend& backend, const vss::hub& source)
{
    auto table = std::make_shared<plugin_endpoint_table>();
    for (const port_view& port : backend.ports())
    {
        if (auto endpoint = source.find_endpoint(port.id))
            table->emplace(port.name.toStdString(), std::move(endpoint));
    }
    return table;
}

std::map<std::string, std::string>
renamed_places(const plugin_place_table& before,
               const plugin_place_table& after)
{
    // A port keeps its number and a link its own, whatever they are called.
    const auto same =
        [](const host::capture_place& one, const host::capture_place& other)
    {
        if (one.kind != other.kind)
            return false;
        return one.kind == host::place_kind::link
                   ? one.tap.link == other.tap.link
                   : one.tap.endpoints == other.tap.endpoints;
    };
    std::map<std::string, std::string> renamed;
    for (const auto& [old_name, old_place] : before)
    {
        if (after.contains(old_name))
            continue;
        for (const auto& [name, place] : after)
        {
            if (!before.contains(name) && same(old_place, place))
            {
                renamed.emplace(old_name, name);
                break;
            }
        }
    }
    return renamed;
}

std::set<std::string>
deleted_places(std::map<vss::endpoint_id, std::string>& deleted,
               const plugin_place_table& before,
               const plugin_place_table& after,
               const std::map<std::string, std::string>& renamed)
{
    std::set<std::string> gone;
    for (auto port = deleted.begin(); port != deleted.end();)
    {
        const auto& [id, name] = *port;
        const auto now = after.find(name);
        if (now != after.end() &&
            now->second.tap.endpoints == std::vector<vss::endpoint_id>{id})
        {
            // The table was made before the port went.
            ++port;
            continue;
        }
        if (now == after.end())
        {
            gone.insert(name);
            for (const auto& [link, place] : before)
            {
                if (place.kind == host::place_kind::link &&
                    std::ranges::find(place.tap.endpoints, id) !=
                        place.tap.endpoints.end() &&
                    !after.contains(link) && !renamed.contains(link))
                    gone.insert(link);
            }
        }
        port = deleted.erase(port);
    }
    return gone;
}

QStringList place_names_in(const StudioBackend& backend)
{
    QStringList names;
    const auto table = make_plugin_place_table(backend);
    for (const auto& [name, place] : *table)
        names << QString::fromStdString(name);
    return names;
}

void publish_plugin_places(const StudioBackend& backend,
                           ServicePluginBackend& plugins,
                           const vss::hub& source)
{
    const auto publish = [&backend, &plugins, &source]
    {
        plugins.set_places(make_plugin_place_table(backend));
        plugins.set_writable_ports(make_plugin_endpoint_table(backend, source));
    };
    auto* soon = new QTimer(&plugins);
    soon->setSingleShot(true);
    soon->setInterval(std::chrono::milliseconds(100));
    QObject::connect(soon, &QTimer::timeout, &plugins, publish);
    // A change while the timer runs is in the table it publishes. Starting the
    // timer again for it would put the table off for as long as, for example,
    // the control lines of a port keep changing.
    const auto changed = [soon]
    {
        if (!soon->isActive())
            soon->start();
    };
    QObject::connect(&backend, &StudioBackend::ports_changed, soon, changed);
    QObject::connect(&backend, &StudioBackend::links_changed, soon, changed);
    QObject::connect(&backend, &StudioBackend::lines_changed, soon, changed);
    publish();
}

} // namespace vss::gui
