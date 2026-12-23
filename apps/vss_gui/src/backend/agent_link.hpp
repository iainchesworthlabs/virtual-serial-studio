//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_BACKEND_AGENT_LINK_HPP
#define VSS_GUI_BACKEND_AGENT_LINK_HPP

#include <vss/core/error.hpp>

#include <QObject>
#include <QString>

#include <chrono>
#include <memory>

namespace vss
{
class studio_access;
} // namespace vss

namespace vss::gui
{

/// The `vss_agent` beside this program, or empty when this build has none.
QString agent_program();

/// The background agent that runs the ports when the person chose that
/// (`ui/portsInAgent`; docs/agent.md).
///
/// It gives the backend the studio in the agent, starts the agent when none
/// runs, and starts it again when it ends.  It outlives the backend that has
/// the studio.
class AgentLink final : public QObject
{
    Q_OBJECT

public:
    struct options
    {
        /// The program to start.
        QString program = agent_program();
        /// As `vss::agent::client_options::instance`; the tests have their own.
        QString instance;
        std::chrono::milliseconds start_timeout{10000};
        /// How long an agent with nothing to do stays.
        std::chrono::seconds idle{60};
    };

    explicit AgentLink(options chosen, QObject* parent = nullptr);
    AgentLink() : AgentLink(options{}) {}
    /// Stops the agent when `stop_at_end` was called.
    ~AgentLink() override;

    /// Connects, and starts the agent first when none runs.  Waits for it.
    vss::result<std::unique_ptr<vss::studio_access>> connect_studio();

    /// The person quit Studio, which stops the ports: the agent closes them
    /// and ends once the backend has gone.
    void stop_at_end() { stop_at_end_ = true; }

Q_SIGNALS:
    /// The agent has gone, and its ports with it.  On the thread of this
    /// object, as `back`.
    void lost();
    /// There is an agent again.
    void back();

private:
    const options options_;
    bool stop_at_end_ = false;
};

} // namespace vss::gui

#endif // VSS_GUI_BACKEND_AGENT_LINK_HPP
