//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/agent_link.hpp"

#include "backend/platform/agent_process_platform.hpp"

#include <vss/agent/client.hpp>
#include <vss/agent/remote_studio.hpp>
#include <vss/core/profile.hpp>
#include <vss/studio/studio_access.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QProcess>
#include <QStringList>

#include <utility>

namespace vss::gui
{
namespace
{

/// Starts the agent as a program of its own, so that it outlives this one.
/// A second agent sees the first and ends, so one too many does no harm.
void start_agent(const AgentLink::options& chosen)
{
    VSS_PROFILE_ZONE("gui.backend.agent.start");
    QProcess process;
    process.setProgram(chosen.program);
    QStringList arguments{
        QStringLiteral("--exit-when-idle=%1").arg(chosen.idle.count())};
    if (!chosen.instance.isEmpty())
        arguments << QStringLiteral("--instance=%1").arg(chosen.instance);
    process.setArguments(arguments);
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    // Not the folder Studio was started in, which the agent would keep busy.
    process.setWorkingDirectory(QFileInfo(chosen.program).absolutePath());
    detail::platform_hide_console(process);
    static_cast<void>(process.startDetached());
}

} // namespace

QString agent_program()
{
    const QDir programs(QCoreApplication::applicationDirPath());
    for (const char* name : {"vss_agent.exe", "vss_agent"})
    {
        const QFileInfo found(programs.filePath(QLatin1String(name)));
        if (found.isFile() && found.isExecutable())
            return found.absoluteFilePath();
    }
    return {};
}

AgentLink::AgentLink(options chosen, QObject* parent)
    : QObject(parent), options_(std::move(chosen))
{
}

AgentLink::~AgentLink()
{
    if (!stop_at_end_)
        return;
    try
    {
        vss::agent::client_options asked;
        asked.instance = options_.instance.toStdString();
        asked.name = "vss_gui";
        if (const auto agent = vss::agent::client::connect(asked))
            static_cast<void>((*agent)->shutdown());
    }
    catch (...)
    {
        // Best effort: a destructor must not throw.  An agent that was not
        // told to stop goes on with its ports, as after a crash.
    }
}

vss::result<std::unique_ptr<vss::studio_access>> AgentLink::connect_studio()
{
    VSS_PROFILE_ZONE("gui.backend.agent.connect");
    if (options_.program.isEmpty())
        return vss::make_error_code(vss::errc::unsupported);
    vss::agent::remote_studio_options asked;
    asked.instance = options_.instance.toStdString();
    asked.name = "vss_gui";
    asked.start_timeout = options_.start_timeout;
    asked.start_agent = [chosen = options_] { start_agent(chosen); };
    asked.on_lost = [this]
    {
        QMetaObject::invokeMethod(this, &AgentLink::lost, Qt::QueuedConnection);
    };
    asked.on_back = [this]
    {
        QMetaObject::invokeMethod(this, &AgentLink::back, Qt::QueuedConnection);
    };
    return vss::agent::connect_studio(asked);
}

} // namespace vss::gui
