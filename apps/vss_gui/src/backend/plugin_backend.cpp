//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/plugin_backend.hpp"

#include <QMetaObject>

namespace vss::gui
{

PluginBackend::PluginBackend(QObject* parent) : QObject(parent)
{
    qRegisterMetaType<vss::gui::plugin_secret_request>();
    qRegisterMetaType<vss::gui::plugin_control_request>();
    qRegisterMetaType<vss::gui::plugin_request_result>();
    qRegisterMetaType<vss::gui::plugin_key_file_view>();
    qRegisterMetaType<vss::gui::plugin_inspection_view>();
    qRegisterMetaType<vss::gui::plugin_bundle_result>();
}

PluginBackend::~PluginBackend() = default;

void PluginBackend::notify_snapshot_changed()
{
    // One queued call is enough for any number of changes before it runs.
    if (snapshot_pending_.exchange(true))
        return;
    QMetaObject::invokeMethod(
        this,
        [this]
        {
            snapshot_pending_.store(false);
            Q_EMIT snapshot_changed();
        },
        Qt::QueuedConnection);
}

void PluginBackend::notify_request_finished(const plugin_request_result& result)
{
    QMetaObject::invokeMethod(
        this, [this, result] { Q_EMIT request_finished(result); },
        Qt::QueuedConnection);
}

void PluginBackend::notify_key_file_read(quint64 request,
                                         const plugin_key_file_view& key)
{
    QMetaObject::invokeMethod(
        this, [this, request, key] { Q_EMIT key_file_read(request, key); },
        Qt::QueuedConnection);
}

void PluginBackend::notify_plugin_inspected(quint64 request,
                                            const plugin_inspection_view& found)
{
    QMetaObject::invokeMethod(
        this, [this, request, found]
        { Q_EMIT plugin_inspected(request, found); }, Qt::QueuedConnection);
}

void PluginBackend::notify_bundle_progress(quint64 request, quint64 done,
                                           quint64 total)
{
    {
        const std::scoped_lock lock(bundle_mutex_);
        const bool first = bundle_progress_.empty();
        bundle_progress_[request] = {done, total};
        if (!first)
            return;
    }
    // One queued call carries every report made before it runs.
    QMetaObject::invokeMethod(
        this, [this] { deliver_bundle_progress(); }, Qt::QueuedConnection);
}

void PluginBackend::deliver_bundle_progress()
{
    std::map<quint64, std::pair<quint64, quint64>> latest;
    {
        const std::scoped_lock lock(bundle_mutex_);
        latest.swap(bundle_progress_);
    }
    for (const auto& [request, count] : latest)
        Q_EMIT bundle_section_progress(request, count.first, count.second);
}

void PluginBackend::notify_bundle_prepared(const plugin_bundle_result& result)
{
    // Queued behind the progress of the same request, so that a late report
    // never follows the answer.
    QMetaObject::invokeMethod(
        this,
        [this, result]
        {
            deliver_bundle_progress();
            Q_EMIT bundle_section_prepared(result);
        },
        Qt::QueuedConnection);
}

} // namespace vss::gui
