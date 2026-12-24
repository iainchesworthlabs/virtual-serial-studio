//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The window's backend over a real `vss_agent`, which `AgentLink` starts: the
// ports outlive the backend, and an agent that ends is started again.
//

#include "backend/agent_link.hpp"
#include "backend/engine_studio_backend.hpp"

#include "qt_wait.hpp"
#include "test_framework.hpp"

#include <vss/agent/client.hpp>
#include <vss/agent/proto/error.hpp>
#include <vss/studio/studio_access.hpp>

#include <QCoreApplication>
#include <QString>

#include <chrono>
#include <memory>
#include <utility>

namespace
{

using namespace std::chrono_literals;

vss::gui::AgentLink::options test_options()
{
    static int counter = 0;
    vss::gui::AgentLink::options options;
    options.program = QStringLiteral(VSS_TEST_AGENT_PROGRAM);
    options.instance = QStringLiteral("gui-%1-%2")
                           .arg(QCoreApplication::applicationPid())
                           .arg(counter++);
    options.start_timeout = 30000ms;
    // An agent that a failed test leaves behind goes soon.
    options.idle = 3s;
    return options;
}

/// One window's worth: the link to the agent and the backend over it.
struct window_side
{
    vss::gui::AgentLink link;
    std::unique_ptr<vss::gui::EngineStudioBackend> backend;
    int lost = 0;
    int back = 0;
    bool back_empty = false;
    std::size_t ports_when_back = 0;

    explicit window_side(const vss::gui::AgentLink::options& options)
        : link(options)
    {
        auto studio = link.connect_studio();
        REQUIRE(studio);
        backend =
            std::make_unique<vss::gui::EngineStudioBackend>(std::move(*studio));
        backend->set_background_agent(true);
        using vss::gui::AgentLink;
        using vss::gui::EngineStudioBackend;
        QObject::connect(&link, &AgentLink::lost, backend.get(),
                         &EngineStudioBackend::note_engine_lost);
        QObject::connect(&link, &AgentLink::back, backend.get(),
                         &EngineStudioBackend::note_engine_back);
        QObject::connect(backend.get(), &EngineStudioBackend::engine_lost,
                         backend.get(), [this] { ++lost; });
        QObject::connect(backend.get(), &EngineStudioBackend::engine_back,
                         backend.get(),
                         [this](bool empty)
                         {
                             ++back;
                             back_empty = empty;
                             ports_when_back = backend->ports().size();
                         });
    }
};

/// Ends the agent as a crash does: without a word to the window.
void end_agent(const QString& instance)
{
    vss::agent::client_options options;
    options.instance = instance.toStdString();
    auto agent = vss::agent::client::connect(options);
    REQUIRE(agent);
    REQUIRE((*agent)->shutdown());
}

bool agent_runs(const QString& instance)
{
    vss::agent::client_options options;
    options.instance = instance.toStdString();
    const auto agent = vss::agent::client::connect(options);
    return agent || agent.error() != vss::agent::protocol_errc::not_running;
}

} // namespace

TEST_CASE("agent link: the ports stay when the window goes")
{
    const auto options = test_options();
    {
        window_side first(options);
        REQUIRE(first.backend->caps().background_agent);
        REQUIRE(!first.backend->caps().benchmark);
        REQUIRE(first.backend->create_virtual_port(
            QStringLiteral("console"), vss::virtual_port_kind::loopback, true));
    }
    window_side second(options);
    REQUIRE_EQ(second.backend->ports().size(), std::size_t{1});
    REQUIRE(second.backend->ports().front().name == QStringLiteral("console"));
    second.link.stop_at_end();
    second.backend.reset();
}

TEST_CASE("agent link: an agent that ends is started again, and the window "
          "hears of it before its ports go")
{
    const auto options = test_options();
    window_side window(options);
    REQUIRE(window.backend->create_virtual_port(
        QStringLiteral("console"), vss::virtual_port_kind::loopback, true));
    REQUIRE_EQ(window.backend->snapshot().ports.size(), std::size_t{1});

    end_agent(options.instance);
    REQUIRE(vss_test::wait_until([&] { return window.lost == 1; }, 30000));
    // What ran is still there to be read, for the running setup.
    REQUIRE_EQ(window.backend->ports().size(), std::size_t{1});
    REQUIRE_EQ(window.backend->snapshot().ports.size(), std::size_t{1});

    REQUIRE(vss_test::wait_until([&] { return window.back == 1; }, 30000));
    REQUIRE(window.back_empty);
    REQUIRE_EQ(window.ports_when_back, std::size_t{1});
    REQUIRE(window.backend->ports().empty());
    REQUIRE(window.backend->hub_running());

    // The new agent works, and its events reach the same window.
    REQUIRE(window.backend->create_virtual_port(
        QStringLiteral("again"), vss::virtual_port_kind::loopback, true));
    REQUIRE_EQ(window.backend->ports().size(), std::size_t{1});
    window.link.stop_at_end();
    window.backend.reset();
}

TEST_CASE("agent link: a Quit stops the agent, and an idle one goes")
{
    const auto stopped = test_options();
    {
        window_side window(stopped);
        REQUIRE(window.backend->create_virtual_port(
            QStringLiteral("console"), vss::virtual_port_kind::loopback, true));
        window.link.stop_at_end();
        window.backend.reset();
    }
    REQUIRE(vss_test::wait_until([&] { return !agent_runs(stopped.instance); },
                                 30000));

    // Nothing asks this one to stop.  It has no port, so it goes by itself.
    const auto idle = test_options();
    {
        window_side window(idle);
    }
    REQUIRE(agent_runs(idle.instance));
    vss_test::spin(3500);
    REQUIRE(vss_test::wait_until(
        [&]
        {
            const bool gone = !agent_runs(idle.instance);
            // Looking is a connection, and that keeps the agent too.
            if (!gone)
                vss_test::spin(3500);
            return gone;
        },
        30000));
}

TEST_CASE("agent link: no agent to start is an error and not a wait")
{
    auto options = test_options();
    options.program.clear();
    vss::gui::AgentLink link(options);
    const auto studio = link.connect_studio();
    REQUIRE(!studio);
    REQUIRE(studio.error() == vss::errc::unsupported);

    // A program that does not start is given up after the time.
    options.program = QStringLiteral("/no/such/vss_agent");
    options.start_timeout = 200ms;
    vss::gui::AgentLink broken(options);
    const auto never = broken.connect_studio();
    REQUIRE(!never);
    REQUIRE(never.error() == vss::agent::protocol_errc::not_running);
}
