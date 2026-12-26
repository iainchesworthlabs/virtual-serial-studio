//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Reopening a port from what the studio kept of it, the retry of a lost
// connection, and the ports of the Windows driver that a restart takes away.
//

#include "reconnector.hpp"
#include "support/scripted_transport.hpp"
#include "support/test_support.hpp"

#include <vss/studio/studio.hpp>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/write.hpp>
#include <boost/system/errc.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace vss;
using namespace vss::testkit;

namespace
{
using namespace std::chrono_literals;
namespace asio = boost::asio;

/// A TCP server on loopback that can drop its client, stop listening and start
/// again on the same port.
class tcp_server
{
public:
    tcp_server()
    {
        listen(0);
        thread_ = std::thread([this] { io_.run(); });
    }

    ~tcp_server()
    {
        try
        {
            io_.stop();
        }
        catch (...)
        {
            // best effort: a destructor must not throw, and nothing can act on
            // a failed stop
        }
        if (thread_.joinable())
            thread_.join();
    }

    std::uint16_t port() const { return port_; }

    std::size_t accepted() const { return accepted_.load(); }

    std::string received() const
    {
        std::lock_guard lock(mutex_);
        return received_;
    }

    /// Hangs up on the client, as a server that restarted would.
    void drop()
    {
        asio::post(io_,
                   [this]
                   {
                       boost::system::error_code ignored;
                       if (socket_)
                           socket_->close(ignored);
                       socket_.reset();
                   });
    }

    /// Refuses new connections until #resume.
    void pause()
    {
        std::promise<void> done;
        asio::post(io_,
                   [this, &done]
                   {
                       boost::system::error_code ignored;
                       acceptor_->close(ignored);
                       done.set_value();
                   });
        done.get_future().wait();
    }

    void resume()
    {
        std::promise<void> done;
        asio::post(io_,
                   [this, &done]
                   {
                       listen(port_);
                       done.set_value();
                   });
        done.get_future().wait();
    }

    void send(const std::string& text)
    {
        std::promise<void> done;
        asio::post(io_,
                   [this, &text, &done]
                   {
                       boost::system::error_code ignored;
                       if (socket_)
                           asio::write(*socket_, asio::buffer(text), ignored);
                       done.set_value();
                   });
        done.get_future().wait();
    }

private:
    void listen(std::uint16_t port)
    {
        acceptor_ = std::make_unique<asio::ip::tcp::acceptor>(io_);
        boost::system::error_code error;
        acceptor_->open(asio::ip::tcp::v4(), error);
        REQUIRE(!error);
        acceptor_->set_option(asio::socket_base::reuse_address(true), error);
        // Loopback only: a bind to every address makes Windows Firewall ask.
        acceptor_->bind(
            asio::ip::tcp::endpoint(asio::ip::address_v4::loopback(), port),
            error);
        REQUIRE(!error);
        port_ = acceptor_->local_endpoint().port();
        acceptor_->listen(asio::socket_base::max_listen_connections, error);
        REQUIRE(!error);
        accept();
    }

    void accept()
    {
        acceptor_->async_accept(
            [this](boost::system::error_code error,
                   asio::ip::tcp::socket socket)
            {
                if (error)
                    return;
                socket_ = std::move(socket);
                accepted_.fetch_add(1);
                read();
                accept();
            });
    }

    void read()
    {
        if (!socket_)
            return;
        socket_->async_read_some(
            asio::buffer(buffer_),
            [this](boost::system::error_code error, std::size_t count)
            {
                if (error)
                    return;
                {
                    std::lock_guard lock(mutex_);
                    received_.append(buffer_.data(), count);
                }
                read();
            });
    }

    mutable std::mutex mutex_;
    asio::io_context io_;
    // Keeps run() going while no accept or read is pending.
    asio::executor_work_guard<asio::io_context::executor_type> guard_{
        io_.get_executor()};
    std::unique_ptr<asio::ip::tcp::acceptor> acceptor_;
    std::optional<asio::ip::tcp::socket> socket_;
    std::thread thread_;
    std::array<char, 4096> buffer_{};
    std::uint16_t port_ = 0;
    std::atomic<std::size_t> accepted_{0};
    std::string received_;
};

std::string uri_of(const tcp_server& server)
{
    return "tcp://127.0.0.1:" + std::to_string(server.port());
}

bool wait_for_state(const std::shared_ptr<endpoint>& port, endpoint_state state,
                    std::chrono::milliseconds limit = 5000ms)
{
    return wait_until([&] { return port->state() == state; }, limit);
}

/// The log messages an endpoint has published, as text.
struct log_watch
{
    std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();
    std::shared_ptr<std::vector<std::string>> lines =
        std::make_shared<std::vector<std::string>>();
    studio& app;
    subscriber_id id = 0;

    explicit log_watch(studio& studio_app) : app(studio_app)
    {
        id = app.engine().subscribe(
            event_filter{std::nullopt, event_kind::log_message},
            [mutex = mutex, lines = lines](const endpoint_event& event)
            {
                std::lock_guard lock(*mutex);
                lines->push_back(event.message);
            });
    }

    ~log_watch() { app.engine().unsubscribe(id); }

    bool saw(const std::string& fragment) const
    {
        std::lock_guard lock(*mutex);
        for (const auto& line : *lines)
        {
            if (line.find(fragment) != std::string::npos)
                return true;
        }
        return false;
    }
};

/// Stands in for opening an address, so that a test decides when a connection
/// comes up.  Every call makes a scripted transport.  After #hold_next the
/// next call waits inside the factory until #release, as a connection that
/// takes a while does.
class held_opener
{
public:
    held_opener() = default;
    held_opener(const held_opener&) = delete;
    held_opener& operator=(const held_opener&) = delete;

    /// A test that fails must not leave a thread waiting here.
    ~held_opener() { release(); }

    studio_options options()
    {
        studio_options made;
        made.make_transport = [this](const transport::executor_type& executor,
                                     const std::string&, const serial_settings*,
                                     error_code&) { return open(executor); };
        return made;
    }

    void hold_next()
    {
        std::lock_guard lock(mutex_);
        hold_ = true;
        entered_ = false;
        released_ = false;
    }

    bool wait_entered(std::chrono::milliseconds limit = 10000ms)
    {
        return wait_until(
            [this]
            {
                std::lock_guard lock(mutex_);
                return entered_;
            },
            limit);
    }

    void release()
    {
        {
            std::lock_guard lock(mutex_);
            released_ = true;
        }
        changed_.notify_all();
    }

    /// How many transports were made.
    std::size_t opened() const
    {
        std::lock_guard lock(mutex_);
        return made_.size();
    }

    std::shared_ptr<vss_test_support::scripted_transport>
    transport_at(std::size_t index) const
    {
        std::lock_guard lock(mutex_);
        return made_.at(index);
    }

    /// How many owners transport `index` has, this opener being one: 1 means
    /// nothing else holds it.
    long owners_of(std::size_t index) const
    {
        std::lock_guard lock(mutex_);
        return made_.at(index).use_count();
    }

private:
    std::shared_ptr<transport> open(const transport::executor_type& executor)
    {
        auto made =
            std::make_shared<vss_test_support::scripted_transport>(executor);
        std::unique_lock lock(mutex_);
        made_.push_back(made);
        if (hold_)
        {
            hold_ = false;
            entered_ = true;
            // The limit is only there so that a broken test cannot hang.
            changed_.wait_for(lock, 60s, [this] { return released_; });
        }
        return made;
    }

    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<std::shared_ptr<vss_test_support::scripted_transport>> made_;
    bool hold_ = false;
    bool entered_ = false;
    bool released_ = false;
};

config::port_entry client_entry(const std::string& name)
{
    config::port_entry port;
    port.name = name;
    port.kind = "tcp";
    port.uri = "tcp://127.0.0.1:4001";
    return port;
}

/// True when transport `index` of the opener was closed, never had a read
/// armed, and is held by nothing but the opener.
bool unused_and_released(const held_opener& opener, std::size_t index)
{
    const auto made = opener.transport_at(index);
    // `made` is an owner too.
    return wait_until(
               [&] { return !made->is_open() && opener.owners_of(index) == 2; },
               10000ms) &&
           made->reads_armed() == 0;
}

reconnect_policy quick_policy(unsigned max_attempts = 0)
{
    reconnect_policy policy;
    policy.enabled = true;
    policy.first_delay = 40ms;
    policy.max_delay = 160ms;
    policy.max_attempts = max_attempts;
    return policy;
}

} // namespace

TEST_CASE("reconnect: the delay doubles up to the longest")
{
    reconnect_policy policy;
    policy.first_delay = 1000ms;
    policy.max_delay = 5000ms;
    REQUIRE_EQ(backoff_delay(policy, 0).count(), 1000);
    REQUIRE_EQ(backoff_delay(policy, 1).count(), 2000);
    REQUIRE_EQ(backoff_delay(policy, 2).count(), 4000);
    REQUIRE_EQ(backoff_delay(policy, 3).count(), 5000);
    REQUIRE_EQ(backoff_delay(policy, 40).count(), 5000);

    // Odd settings still give a wait the thread can use.
    policy.first_delay = 0ms;
    policy.max_delay = 0ms;
    REQUIRE_EQ(backoff_delay(policy, 0).count(), 1);
    REQUIRE_EQ(backoff_delay(policy, 9).count(), 1);
    policy.first_delay = 9000ms;
    policy.max_delay = 2000ms;
    REQUIRE_EQ(backoff_delay(policy, 0).count(), 2000);
}

TEST_CASE("reopen: a TCP client whose server hung up is opened again")
{
    tcp_server server;
    studio app;
    const auto port = app.attach_serial("remote", uri_of(server));
    REQUIRE(port);
    REQUIRE(wait_until([&] { return server.accepted() == 1; }, 5000ms));

    server.drop();
    REQUIRE(wait_for_state(*port, endpoint_state::closed));

    REQUIRE(app.reopen((*port)->id()));
    REQUIRE((*port)->is_open());
    REQUIRE(wait_until([&] { return server.accepted() == 2; }, 5000ms));

    // The same endpoint carries bytes both ways again.
    const auto written = (*port)->write_sync(as_bytes("again"), 3000ms);
    REQUIRE(written);
    REQUIRE(wait_until([&] { return server.received() == "again"; }, 5000ms));
    server.send("back");
    REQUIRE(wait_for_rx(**port, 4, 5000ms));
}

TEST_CASE("reopen: the links of the port stay")
{
    tcp_server server;
    studio app;
    const auto remote = app.attach_serial("remote", uri_of(server));
    REQUIRE(remote);
    const auto local =
        app.create_virtual_port("local", virtual_port_kind::loopback);
    REQUIRE(local);
    const auto link = app.connect("remote", "local");
    REQUIRE(link);
    // The server must hold the connection before it can hang up on it.
    REQUIRE(wait_until([&] { return server.accepted() == 1; }, 5000ms));

    server.drop();
    REQUIRE(wait_for_state(*remote, endpoint_state::closed));
    REQUIRE(app.reopen((*remote)->id()));
    // The client side connects first: until the server has accepted the new
    // connection, what it sends goes nowhere.
    REQUIRE(wait_until([&] { return server.accepted() == 2; }, 5000ms));

    // A link made before the loss still joins the two.
    REQUIRE_EQ(app.link_infos().size(), std::size_t{1});
    server.send("through");
    REQUIRE(
        wait_until([&] { return (*local)->stats().bytes_tx >= 7; }, 5000ms));
}

TEST_CASE(
    "reopen: a server that is still down reports why and the port stays down")
{
    tcp_server server;
    studio app;
    const auto port = app.attach_serial("remote", uri_of(server));
    REQUIRE(port);

    server.pause();
    server.drop();
    REQUIRE(wait_for_state(*port, endpoint_state::closed));

    const auto failed = app.reopen((*port)->id());
    REQUIRE(!failed);
    REQUIRE((*port)->state() == endpoint_state::closed);

    server.resume();
    REQUIRE(app.reopen((*port)->id()));
    REQUIRE((*port)->is_open());
}

TEST_CASE("reopen: what cannot be made again says so")
{
    studio app;
    REQUIRE_EQ(app.reopen(9999), make_error_code(errc::not_found));

    const auto loopback =
        app.create_virtual_port("loop", virtual_port_kind::loopback);
    REQUIRE(loopback);
    REQUIRE_EQ(app.reopen((*loopback)->id()),
               make_error_code(errc::unsupported));

    const auto fixture = app.create_mock_port("fixture");
    REQUIRE(fixture);
    REQUIRE_EQ(app.reopen((*fixture)->id()),
               make_error_code(errc::unsupported));
}

TEST_CASE("reopen: a listener binds its address again")
{
    studio app;
    const auto listener = app.attach_serial("wait", "tcp-listen://127.0.0.1:0");
    REQUIRE(listener);
    REQUIRE((*listener)->is_open());

    // Restarting a listener on port 0 gives it a fresh port; it stays open.
    REQUIRE(app.reopen((*listener)->id()));
    REQUIRE((*listener)->is_open());
}

TEST_CASE("reconnect: it is on from the start, and off when turned off")
{
    tcp_server server;
    studio app;
    REQUIRE(app.current_reconnect_policy().enabled);
    const auto port = app.attach_serial("remote", uri_of(server));
    REQUIRE(port);
    REQUIRE(wait_until([&] { return server.accepted() == 1; }, 5000ms));
    server.drop();
    REQUIRE(wait_until([&] { return server.accepted() == 2; }, 10000ms));
    REQUIRE(wait_for_state(*port, endpoint_state::open));

    app.set_reconnect_policy(reconnect_policy{});
    REQUIRE(!app.current_reconnect_policy().enabled);
    server.drop();
    REQUIRE(wait_for_state(*port, endpoint_state::closed));
    std::this_thread::sleep_for(400ms);
    REQUIRE((*port)->state() == endpoint_state::closed);
    REQUIRE_EQ(server.accepted(), std::size_t{2});
}

TEST_CASE("reconnect: a loss during the try that succeeded starts new tries")
{
    // The server accepts the connection and hangs up before the try that made
    // it has returned, so the loss is reported while the port still counts as
    // waiting.
    constexpr endpoint_id id = 7;
    std::atomic<int> tries{0};
    std::promise<reconnector*> made;
    std::shared_future<reconnector*> self(made.get_future());
    reconnector retry(
        [&](endpoint_id lost) -> result<void>
        {
            if (++tries == 1)
                self.get()->lost(lost);
            return {};
        },
        {}, [&](endpoint_id) { return tries.load() < 2; });
    made.set_value(&retry);
    retry.set_policy(quick_policy());
    retry.allow(id);
    retry.lost(id);
    REQUIRE(wait_until([&] { return tries.load() == 2; }, 5000ms));
    REQUIRE(wait_until([&] { return retry.pending() == 0; }, 5000ms));
    std::this_thread::sleep_for(200ms);
    REQUIRE_EQ(tries.load(), 2);
}

TEST_CASE("apply: a server whose address is taken waits for it")
{
    auto holder = std::make_unique<tcp_server>();
    config::document document;
    config::port_entry listener;
    listener.name = "shared";
    listener.kind = "tcp";
    listener.uri = "tcp-listen://127.0.0.1:" + std::to_string(holder->port());
    document.ports.push_back(listener);

    studio app;
    log_watch watch(app);
    app.set_reconnect_policy(quick_policy());
    REQUIRE(app.apply(document));
    const auto port = app.find("shared");
    REQUIRE(port != nullptr);
    REQUIRE(
        wait_until([&] { return watch.saw("could not reconnect"); }, 5000ms));
    REQUIRE(port->state() != endpoint_state::open);

    holder.reset();
    REQUIRE(wait_for_state(port, endpoint_state::open));
    // The port is open a moment before the studio has noted its address.
    REQUIRE(wait_until([&] { return !app.advertised_path(port->id()).empty(); },
                       5000ms));

    // Two ports of one setup can never both have it, so that is an error.
    listener.name = "second";
    document.ports.push_back(listener);
    studio other;
    REQUIRE(!other.apply(document));
}

TEST_CASE("reconnect: a lost connection is opened again, and it says so")
{
    tcp_server server;
    studio app;
    log_watch watch(app);
    app.set_reconnect_policy(quick_policy());
    REQUIRE(app.current_reconnect_policy() == quick_policy());

    const auto port = app.attach_serial("remote", uri_of(server));
    REQUIRE(port);
    REQUIRE(wait_until([&] { return server.accepted() == 1; }, 5000ms));

    server.drop();
    REQUIRE(wait_until([&] { return server.accepted() == 2; }, 5000ms));
    REQUIRE(wait_for_state(*port, endpoint_state::open));
    REQUIRE((*port)->is_open());
    REQUIRE(wait_until([&] { return watch.saw("connection lost"); }, 5000ms));
    REQUIRE(wait_until([&] { return watch.saw("reconnected"); }, 5000ms));

    // And again: every loss starts a fresh sequence.
    server.drop();
    REQUIRE(wait_until([&] { return server.accepted() == 3; }, 5000ms));
    // The server accepts the connection before the client has finished with
    // it: the port is not open on the new connection until the client has
    // swapped it in. A write before that is refused, so wait for the port.
    // (It cannot be the old open state that is seen here: the third
    // connection is made only after the loss was noticed.)
    REQUIRE(wait_for_state(*port, endpoint_state::open));
    REQUIRE(wait_until([&] { return (*port)->is_open(); }, 5000ms));
    const auto written = (*port)->write_sync(as_bytes("alive"), 3000ms);
    REQUIRE(written);
    REQUIRE(wait_until([&] { return server.received() == "alive"; }, 5000ms));
}

TEST_CASE("reconnect: a client made while the server refuses connects later")
{
    tcp_server server;
    server.pause();
    studio app;
    log_watch watch(app);
    app.set_reconnect_policy(quick_policy());

    // The ordinary way is refused while the server is down.
    REQUIRE(!app.attach_serial("remote", uri_of(server)));
    // The waiting way makes the port and keeps trying.
    const auto port = app.attach_waiting("remote", uri_of(server));
    REQUIRE(port);
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{1});
    REQUIRE(
        wait_until([&] { return watch.saw("could not reconnect"); }, 5000ms));

    server.resume();
    REQUIRE(wait_until([&] { return server.accepted() == 1; }, 5000ms));
    REQUIRE(wait_for_state(*port, endpoint_state::open));

    // An address that does not connect out has nothing to wait for.
    REQUIRE_EQ(app.attach_waiting("net", "tcp-listen://127.0.0.1:0").error(),
               make_error_code(errc::invalid_uri));
}

TEST_CASE("stop_port: a stopped client stays closed and is not retried")
{
    tcp_server server;
    studio app;
    app.set_reconnect_policy(quick_policy());
    const auto port = app.attach_serial("remote", uri_of(server));
    REQUIRE(port);
    REQUIRE(wait_until([&] { return server.accepted() == 1; }, 5000ms));
    REQUIRE(app.port_stopped((*port)->id()).value_or(true) == false);
    const auto status = app.connection((*port)->id());
    REQUIRE(status);
    REQUIRE(!status->retrying);

    REQUIRE(app.stop_port((*port)->id()));
    REQUIRE(wait_for_state(*port, endpoint_state::closed));
    REQUIRE(app.port_stopped((*port)->id()).value_or(false) == true);
    // The port and its record are kept, and nothing opens it again even
    // though the retry policy is on.
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{1});
    std::this_thread::sleep_for(500ms);
    REQUIRE_EQ(server.accepted(), 1);
    const auto shown = app.connection((*port)->id());
    REQUIRE(shown.has_value());
    REQUIRE(!shown->retrying);

    REQUIRE(app.start_port((*port)->id()));
    REQUIRE(wait_until([&] { return server.accepted() == 2; }, 5000ms));
    REQUIRE(wait_for_state(*port, endpoint_state::open));
    REQUIRE(app.port_stopped((*port)->id()).value_or(true) == false);
}

TEST_CASE("stop_port: a port with no address cannot be stopped")
{
    studio app;
    const auto port =
        app.create_virtual_port("plain", virtual_port_kind::loopback);
    REQUIRE(port);
    REQUIRE(!app.port_stopped((*port)->id()).has_value());
    REQUIRE_EQ(app.stop_port((*port)->id()).error(),
               make_error_code(errc::unsupported));
    REQUIRE_EQ(app.stop_port(9999).error(), make_error_code(errc::not_found));
}

TEST_CASE("stop_port: starting a client whose server refuses keeps trying")
{
    tcp_server server;
    studio app;
    app.set_reconnect_policy(quick_policy());
    const auto port = app.attach_serial("remote", uri_of(server));
    REQUIRE(port);
    REQUIRE(wait_until([&] { return server.accepted() == 1; }, 5000ms));
    REQUIRE(app.stop_port((*port)->id()));

    server.pause();
    REQUIRE(app.start_port((*port)->id()));
    REQUIRE(wait_until([&] { return app.connection((*port)->id())->retrying; },
                       5000ms));
    server.resume();
    REQUIRE(wait_until([&] { return server.accepted() == 2; }, 5000ms));
    REQUIRE(wait_for_state(*port, endpoint_state::open));
}

TEST_CASE("pause_port: a paused client stays closed, is saved and resumes")
{
    tcp_server server;
    studio app;
    app.set_reconnect_policy(quick_policy());
    const auto port = app.attach_serial("remote", uri_of(server));
    REQUIRE(port);
    REQUIRE(wait_until([&] { return server.accepted() == 1; }, 5000ms));
    REQUIRE(app.port_paused((*port)->id()).value_or(true) == false);

    REQUIRE(app.pause_port((*port)->id()));
    REQUIRE(wait_for_state(*port, endpoint_state::closed));
    REQUIRE(app.port_paused((*port)->id()).value_or(false) == true);
    // A pause is not a stop.
    REQUIRE(app.port_stopped((*port)->id()).value_or(true) == false);
    std::this_thread::sleep_for(500ms);
    REQUIRE_EQ(server.accepted(), 1);
    const auto shown = app.connection((*port)->id());
    REQUIRE(shown.has_value());
    REQUIRE(!shown->retrying);

    // The setup carries the pause; a stop is not carried.
    const auto saved = app.snapshot();
    REQUIRE_EQ(saved.ports.size(), std::size_t{1});
    REQUIRE(saved.ports.front().paused);

    REQUIRE(app.resume_port((*port)->id()));
    REQUIRE(wait_until([&] { return server.accepted() == 2; }, 5000ms));
    REQUIRE(wait_for_state(*port, endpoint_state::open));
    REQUIRE(app.port_paused((*port)->id()).value_or(true) == false);
    REQUIRE(!app.snapshot().ports.front().paused);

    REQUIRE(app.stop_port((*port)->id()));
    REQUIRE(!app.snapshot().ports.front().paused);
    REQUIRE(app.port_paused((*port)->id()).value_or(true) == false);
}

TEST_CASE("pause_port: a setup with a paused port opens it paused")
{
    tcp_server server;
    studio first;
    REQUIRE(first.attach_serial("remote", uri_of(server)));
    auto document = first.snapshot();
    REQUIRE_EQ(document.ports.size(), std::size_t{1});
    document.ports.front().paused = true;

    studio second;
    REQUIRE(second.apply(document));
    const auto port = second.find("remote");
    REQUIRE(port != nullptr);
    REQUIRE(second.port_paused(port->id()).value_or(false));
    REQUIRE(second.snapshot().ports.front().paused);
    REQUIRE(second.resume_port(port->id()));
    REQUIRE(wait_for_state(port, endpoint_state::open));
}

TEST_CASE("apply: a client whose server refuses is made, and the rest of the "
          "setup opens")
{
    tcp_server server;
    studio first;
    REQUIRE(first.attach_serial("remote", uri_of(server)));
    REQUIRE(first.create_mock_port("other"));
    const auto document = first.snapshot();
    REQUIRE_EQ(document.ports.size(), std::size_t{2});

    // The server is there when the setup is saved and refuses when it is
    // opened again, as a BrainBox that has another client does.
    server.pause();
    studio second;
    second.set_reconnect_policy(quick_policy());
    REQUIRE(second.apply(document));
    REQUIRE_EQ(second.endpoint_infos().size(), std::size_t{2});
    const auto port = second.find("remote");
    REQUIRE(port != nullptr);

    server.resume();
    REQUIRE(wait_until([&] { return server.accepted() >= 1; }, 5000ms));
    REQUIRE(wait_for_state(port, endpoint_state::open));
}

TEST_CASE("pause_port: a port with no address cannot be paused")
{
    studio app;
    const auto port =
        app.create_virtual_port("plain", virtual_port_kind::loopback);
    REQUIRE(port);
    REQUIRE(!app.port_paused((*port)->id()).has_value());
    REQUIRE_EQ(app.pause_port((*port)->id()).error(),
               make_error_code(errc::unsupported));
    REQUIRE_EQ(app.pause_port(9999).error(), make_error_code(errc::not_found));
}

TEST_CASE("reconnect: it keeps trying while the server is down")
{
    tcp_server server;
    studio app;
    log_watch watch(app);
    app.set_reconnect_policy(quick_policy());
    const auto port = app.attach_serial("remote", uri_of(server));
    REQUIRE(port);
    REQUIRE(wait_until([&] { return server.accepted() == 1; }, 5000ms));

    server.pause();
    server.drop();
    REQUIRE(
        wait_until([&] { return watch.saw("could not reconnect"); }, 5000ms));
    REQUIRE((*port)->state() == endpoint_state::closed);

    server.resume();
    REQUIRE(wait_until([&] { return server.accepted() == 2; }, 5000ms));
    REQUIRE(wait_for_state(*port, endpoint_state::open));
}

TEST_CASE("reconnect: it gives up after the most tries asked for")
{
    tcp_server server;
    studio app;
    log_watch watch(app);
    app.set_reconnect_policy(quick_policy(2));
    const auto port = app.attach_serial("remote", uri_of(server));
    REQUIRE(port);
    REQUIRE(wait_until([&] { return server.accepted() == 1; }, 5000ms));

    server.pause();
    server.drop();
    REQUIRE(wait_until([&] { return watch.saw("giving up after 2 tries"); },
                       5000ms));

    // Gave up: the server coming back changes nothing until it is asked.
    server.resume();
    std::this_thread::sleep_for(400ms);
    REQUIRE((*port)->state() == endpoint_state::closed);
    REQUIRE(app.reopen((*port)->id()));
}

TEST_CASE("reconnect: removing the port ends its tries")
{
    tcp_server server;
    studio app;
    app.set_reconnect_policy(quick_policy());
    const auto port = app.attach_serial("remote", uri_of(server));
    REQUIRE(port);
    REQUIRE(wait_until([&] { return server.accepted() == 1; }, 5000ms));

    server.pause();
    server.drop();
    REQUIRE(wait_for_state(*port, endpoint_state::closed));
    REQUIRE(app.remove_port((*port)->id()));

    server.resume();
    std::this_thread::sleep_for(400ms);
    REQUIRE_EQ(server.accepted(), std::size_t{1});
    REQUIRE(app.endpoint_infos().empty());
}

TEST_CASE("reconnect: only a client that connects out is retried")
{
    studio app;
    log_watch watch(app);
    app.set_reconnect_policy(quick_policy());

    // A listener and an in-process port that stop are not retried.
    const auto listener = app.attach_serial("wait", "tcp-listen://127.0.0.1:0");
    REQUIRE(listener);
    const auto loopback =
        app.create_virtual_port("loop", virtual_port_kind::loopback);
    REQUIRE(loopback);
    (*listener)->close();
    (*loopback)->close();
    REQUIRE(wait_for_state(*listener, endpoint_state::closed));
    std::this_thread::sleep_for(300ms);
    REQUIRE(!watch.saw("connection lost"));
    REQUIRE((*listener)->state() == endpoint_state::closed);
}

TEST_CASE("reconnect: turning the policy off stops the tries that are waiting")
{
    tcp_server server;
    studio app;
    reconnect_policy slow = quick_policy();
    slow.first_delay = 300ms;
    slow.max_delay = 300ms;
    app.set_reconnect_policy(slow);
    const auto port = app.attach_serial("remote", uri_of(server));
    REQUIRE(port);
    REQUIRE(wait_until([&] { return server.accepted() == 1; }, 5000ms));

    server.drop();
    REQUIRE(wait_for_state(*port, endpoint_state::closed));
    app.set_reconnect_policy(reconnect_policy{});
    std::this_thread::sleep_for(700ms);
    REQUIRE_EQ(server.accepted(), std::size_t{1});
    REQUIRE((*port)->state() == endpoint_state::closed);
}

TEST_CASE("unplugged device: it is known again by its identity")
{
    const auto device = [](const std::string& path, const std::string& identity)
    {
        serial_device_info made;
        made.path = path;
        made.identity = identity;
        return made;
    };
    const auto wanted = remember_device(
        {device("COM3", "usb:a"), device("COM4", "usb:b")}, "COM3");
    REQUIRE(wanted.has_value());

    // Back under its old name, back under another, and not back yet.
    REQUIRE(find_device_again({device("COM3", "usb:a")}, *wanted) == "COM3");
    REQUIRE(find_device_again({device("COM9", "usb:a")}, *wanted) == "COM9");
    REQUIRE(!find_device_again({}, *wanted));
    // Another adapter took the old name.
    REQUIRE(!find_device_again({device("COM3", "usb:b")}, *wanted));
    // Two that cannot be told apart, neither under the old name.
    REQUIRE(!find_device_again(
        {device("COM7", "usb:a"), device("COM8", "usb:a")}, *wanted));

    // Alike from the start: only the old name will do.
    const auto twin = remember_device(
        {device("COM3", "usb:a"), device("COM4", "usb:a")}, "COM3");
    REQUIRE(twin.has_value());
    REQUIRE(!find_device_again({device("COM4", "usb:a")}, *twin));
    REQUIRE(find_device_again({device("COM3", "usb:a")}, *twin) == "COM3");

    // No identity: only the name is known.
    const auto plain = remember_device({device("COM1", "")}, "COM1");
    REQUIRE(plain.has_value());
    REQUIRE(find_device_again({device("COM1", "")}, *plain) == "COM1");
    REQUIRE(!find_device_again({device("COM2", "")}, *plain));

    // Not a device, or a virtual one: nothing to wait for.
    REQUIRE(!remember_device({device("COM3", "usb:a")}, "/dev/pts/4"));
    auto made_up = device("COM5", "usb:c");
    made_up.virtual_device = true;
    REQUIRE(!remember_device({made_up}, "COM5"));
}

TEST_CASE("unplugged device: the identity of a USB adapter")
{
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "vss-usb-identity-test";
    fs::remove_all(root);
    const fs::path adapter = root / "1-2.3";
    const fs::path port = adapter / "interface" / "ttyUSB0";
    fs::create_directories(port);
    const auto put = [](const fs::path& file, const std::string& text)
    { std::ofstream(file) << text << '\n'; };
    put(adapter / "interface" / "bInterfaceNumber", "00");
    put(port / "port_number", "1");

    // Not a USB device: nothing above it says so.
    REQUIRE_EQ(usb_identity(port), std::string());

    put(adapter / "idVendor", "0403");
    put(adapter / "idProduct", "6001");
    REQUIRE_EQ(usb_identity(port), std::string("usb:0403:6001@1-2.3:00:1"));
    put(adapter / "serial", "A50285BI");
    REQUIRE_EQ(usb_identity(port), std::string("usb:0403:6001:A50285BI:00:1"));

    fs::remove_all(root);
    REQUIRE_EQ(usb_identity(port), std::string());
}

namespace
{

/// Serial devices a test plugs in and unplugs.
class device_bench
{
public:
    studio_options options()
    {
        studio_options made;
        made.device_wait_step = 20ms;
        made.list_devices = [this]
        {
            std::lock_guard lock(mutex_);
            return devices_;
        };
        made.make_transport = [this](const transport::executor_type& executor,
                                     const std::string& uri,
                                     const serial_settings* settings,
                                     error_code&)
        {
            auto port = std::make_shared<vss_test_support::scripted_transport>(
                executor);
            std::lock_guard lock(mutex_);
            opened_.push_back(uri);
            speeds_.push_back(settings != nullptr ? settings->baud_rate : 0);
            last_ = port;
            return port;
        };
        return made;
    }

    void plug(const std::string& path, const std::string& identity)
    {
        serial_device_info device;
        device.path = path;
        device.identity = identity;
        std::lock_guard lock(mutex_);
        devices_.push_back(device);
    }

    /// Takes every device away, and ends the read on the last opened port with
    /// `how`: an input/output error on Linux.
    void
    unplug(boost::system::error_code how = boost::system::errc::make_error_code(
               boost::system::errc::io_error))
    {
        std::shared_ptr<vss_test_support::scripted_transport> port;
        {
            std::lock_guard lock(mutex_);
            devices_.clear();
            port = last_;
        }
        REQUIRE(wait_until([&] { return port->fail_read(how); }, 5000ms));
    }

    std::vector<std::string> opened() const
    {
        std::lock_guard lock(mutex_);
        return opened_;
    }

    std::vector<unsigned> speeds() const
    {
        std::lock_guard lock(mutex_);
        return speeds_;
    }

private:
    mutable std::mutex mutex_;
    std::vector<serial_device_info> devices_;
    std::vector<std::string> opened_;
    std::vector<unsigned> speeds_;
    std::shared_ptr<vss_test_support::scripted_transport> last_;
};

} // namespace

TEST_CASE("unplugged device: its port opens again under the new name")
{
    device_bench bench;
    bench.plug("/dev/ttyUSB0", "usb:a");
    studio app(bench.options());
    log_watch watch(app);
    app.set_device_reconnect(true);

    serial_settings settings;
    settings.baud_rate = 57600;
    const auto port = app.attach_serial(
        "device", "serial:///dev/ttyUSB0?exclusive=1", settings);
    REQUIRE(port);
    const endpoint_id id = (*port)->id();
    const auto terminal =
        app.create_virtual_port("terminal", virtual_port_kind::loopback);
    REQUIRE(terminal);
    REQUIRE(app.connect("device", "terminal"));

    bench.unplug();
    REQUIRE(wait_for_state(*port, endpoint_state::failed));
    REQUIRE(wait_until(
        [&]
        {
            const auto status = app.connection(id);
            return status && status->retrying && status->attempts > 1;
        },
        5000ms));
    REQUIRE(watch.saw("waiting for it to come back"));
    // The tries themselves are not announced.
    REQUIRE(!watch.saw("could not reconnect"));

    // Another adapter that takes the name is left alone.
    bench.plug("/dev/ttyUSB0", "usb:b");
    std::this_thread::sleep_for(200ms);
    REQUIRE_EQ(bench.opened().size(), std::size_t{1});

    bench.plug("/dev/ttyUSB1", "usb:a");
    REQUIRE(wait_for_state(*port, endpoint_state::open));
    REQUIRE_EQ(bench.opened().back(),
               std::string("serial:///dev/ttyUSB1?exclusive=1"));
    REQUIRE_EQ(bench.speeds().back(), 57600U);
    REQUIRE(wait_until([&] { return watch.saw("came back as /dev/ttyUSB1"); },
                       5000ms));
    REQUIRE_EQ(app.link_infos().size(), std::size_t{1});
    REQUIRE(wait_until(
        [&]
        {
            const auto status = app.connection(id);
            return status && !status->retrying &&
                   status->uri == "serial:///dev/ttyUSB1?exclusive=1";
        },
        5000ms));

    // And again, from the new name.
    bench.unplug();
    REQUIRE(wait_for_state(*port, endpoint_state::failed));
    bench.plug("/dev/ttyUSB0", "usb:a");
    REQUIRE(wait_for_state(*port, endpoint_state::open));
    REQUIRE_EQ(bench.opened().back(),
               std::string("serial:///dev/ttyUSB0?exclusive=1"));
}

TEST_CASE("unplugged device: a read that the system aborts is noticed")
{
    device_bench bench;
    bench.plug("COM50", "usb:a");
    studio app(bench.options());
    app.set_device_reconnect(true);
    const auto port = app.attach_serial("device", "serial://COM50");
    REQUIRE(port);

    bench.unplug(boost::asio::error::operation_aborted);
    REQUIRE(wait_for_state(*port, endpoint_state::failed));
    bench.plug("COM50", "usb:a");
    REQUIRE(wait_for_state(*port, endpoint_state::open));
    REQUIRE_EQ(bench.opened().size(), std::size_t{2});
}

TEST_CASE("unplugged device: off, stopped or removed, nothing opens it")
{
    device_bench bench;
    bench.plug("/dev/ttyUSB0", "usb:a");
    studio app(bench.options());
    const auto port = app.attach_serial("device", "serial:///dev/ttyUSB0");
    REQUIRE(port);
    const endpoint_id id = (*port)->id();

    // Off, as it is unless asked for.
    bench.unplug();
    REQUIRE(wait_for_state(*port, endpoint_state::failed));
    bench.plug("/dev/ttyUSB0", "usb:a");
    std::this_thread::sleep_for(200ms);
    REQUIRE_EQ(bench.opened().size(), std::size_t{1});

    // Turned on with the device back: the port that is down opens.
    app.set_device_reconnect(true);
    REQUIRE(wait_for_state(*port, endpoint_state::open));

    // Stopped by the user while it waits.
    bench.unplug();
    REQUIRE(wait_for_state(*port, endpoint_state::failed));
    REQUIRE(app.stop_port(id));
    bench.plug("/dev/ttyUSB1", "usb:a");
    std::this_thread::sleep_for(200ms);
    REQUIRE_EQ(bench.opened().size(), std::size_t{2});

    // Start finds the device under its new name, and watches it again.
    REQUIRE(app.start_port(id));
    REQUIRE_EQ(bench.opened().back(), std::string("serial:///dev/ttyUSB1"));
    bench.unplug();
    REQUIRE(wait_until([&] { return app.connection(id)->retrying; }, 5000ms));

    // Turning a policy for network clients off does not end the wait.
    app.set_reconnect_policy(reconnect_policy{});
    const auto still = app.connection(id);
    REQUIRE(still.has_value());
    REQUIRE(still->retrying);

    REQUIRE(app.remove_port(id));
    bench.plug("/dev/ttyUSB1", "usb:a");
    std::this_thread::sleep_for(200ms);
    REQUIRE_EQ(bench.opened().size(), std::size_t{3});
}

TEST_CASE("lost ports: a studio without the Windows driver has none")
{
    studio app;
    const auto loopback =
        app.create_virtual_port("loop", virtual_port_kind::loopback);
    REQUIRE(loopback);
    REQUIRE(app.lost_ports().empty());
    const auto report = app.recreate_lost_ports();
    REQUIRE(report.recreated.empty());
    REQUIRE(report.failed.empty());
}

TEST_CASE("reopen: a port removed while its new connection is made stays "
          "removed")
{
    held_opener opener;
    studio app(opener.options());
    const auto port = app.attach_serial("remote", "tcp://127.0.0.1:4001");
    REQUIRE(port);
    const endpoint_id id = (*port)->id();
    (*port)->close();
    REQUIRE(wait_for_state(*port, endpoint_state::closed));

    // The connection takes its time, and the port is removed meanwhile.
    opener.hold_next();
    auto outcome =
        std::async(std::launch::async, [&app, id] { return app.reopen(id); });
    REQUIRE(opener.wait_entered());
    REQUIRE(app.remove_port(id));
    opener.release();

    const auto reopened = outcome.get();
    REQUIRE(!reopened);
    REQUIRE_EQ(reopened.error(), make_error_code(errc::not_found));
    REQUIRE_EQ(opener.opened(), std::size_t{2});
    // The new connection was closed and is held by nothing.
    REQUIRE(unused_and_released(opener, 1));
    REQUIRE(app.engine().find_endpoint(id) == nullptr);
    REQUIRE(app.endpoint_infos().empty());
}

TEST_CASE("reopen: a port that File > Open replaces while its new connection "
          "is made stays removed")
{
    held_opener opener;
    studio app(opener.options());
    config::document first;
    first.name = "first";
    first.ports = {client_entry("remote")};
    REQUIRE(app.apply(first));
    const auto old_port = app.find("remote");
    REQUIRE(old_port);
    const endpoint_id id = old_port->id();
    old_port->close();
    REQUIRE(wait_for_state(old_port, endpoint_state::closed));

    opener.hold_next();
    auto outcome =
        std::async(std::launch::async, [&app, id] { return app.reopen(id); });
    REQUIRE(opener.wait_entered());

    // A setup in which the port differs: it is removed and made again.
    config::port_entry changed = client_entry("remote");
    changed.capture = false;
    config::document second;
    second.name = "second";
    second.ports = {changed};
    REQUIRE(app.replace(second));
    opener.release();

    const auto reopened = outcome.get();
    REQUIRE(!reopened);
    REQUIRE_EQ(reopened.error(), make_error_code(errc::not_found));
    REQUIRE_EQ(opener.opened(), std::size_t{3});
    REQUIRE(unused_and_released(opener, 1));
    REQUIRE(app.engine().find_endpoint(id) == nullptr);

    // What replace made is the only port, and it runs.
    REQUIRE_EQ(app.endpoint_infos().size(), std::size_t{1});
    const auto made = app.find("remote");
    REQUIRE(made);
    REQUIRE(made->id() != id);
    const auto kept = opener.transport_at(2);
    REQUIRE(wait_until(
        [&] { return kept->is_open() && kept->reads_armed() > 0; }, 10000ms));
    REQUIRE(made->is_open());
}

TEST_CASE("reconnect: a try that is under way when the port is removed does "
          "not bring it back")
{
    held_opener opener;
    studio app(opener.options());
    app.set_reconnect_policy(quick_policy());
    const auto port = app.attach_serial("remote", "tcp://127.0.0.1:4001");
    REQUIRE(port);
    const endpoint_id id = (*port)->id();

    // The connection is lost, and the reconnector is inside its first try.
    opener.hold_next();
    (*port)->close();
    REQUIRE(opener.wait_entered());
    REQUIRE(app.remove_port(id));
    opener.release();

    REQUIRE(unused_and_released(opener, 1));
    REQUIRE(app.engine().find_endpoint(id) == nullptr);
    REQUIRE(app.endpoint_infos().empty());

    // And it does not try again for a port that is gone.
    std::this_thread::sleep_for(500ms);
    REQUIRE_EQ(opener.opened(), std::size_t{2});
}

TEST_CASE("reopen: a removal that races the hand-over leaves nothing running")
{
    // Whether the removal comes before the hand-over, during it or after it
    // depends on the threads; each is allowed to happen, and each must end
    // with the port gone and the new transport closed and released.
    held_opener opener;
    studio app(opener.options());
    for (std::size_t round = 0; round < 25; ++round)
    {
        // The test keeps no handle on the endpoint, which would hold the
        // transport it was given until the end of the round.
        endpoint_id id = 0;
        {
            const auto port =
                app.attach_serial("remote", "tcp://127.0.0.1:4001");
            REQUIRE(port);
            id = (*port)->id();
            (*port)->close();
            REQUIRE(wait_for_state(*port, endpoint_state::closed));
        }

        opener.hold_next();
        auto outcome = std::async(std::launch::async,
                                  [&app, id] { return app.reopen(id); });
        REQUIRE(opener.wait_entered());
        opener.release();
        REQUIRE(app.remove_port(id));
        static_cast<void>(outcome.get());

        const std::size_t fresh = opener.opened() - 1;
        const auto made = opener.transport_at(fresh);
        REQUIRE(wait_until([&] { return !made->is_open(); }, 10000ms));
        // `made` is an owner too.
        REQUIRE(
            wait_until([&] { return opener.owners_of(fresh) == 2; }, 10000ms));
        REQUIRE(app.engine().find_endpoint(id) == nullptr);
        REQUIRE(app.endpoint_infos().empty());
    }
}

TEST_CASE("reconfigure: a port removed while its new connection is made stays "
          "removed")
{
    held_opener opener;
    studio app(opener.options());
    const auto port = app.attach_serial("device", "serial://not-a-device");
    REQUIRE(port);
    const endpoint_id id = (*port)->id();

    opener.hold_next();
    serial_settings settings;
    settings.baud_rate = 9600;
    auto outcome = std::async(std::launch::async, [&app, id, settings]
                              { return app.reconfigure_port(id, settings); });
    REQUIRE(opener.wait_entered());
    REQUIRE(app.remove_port(id));
    opener.release();

    const auto reconfigured = outcome.get();
    REQUIRE(!reconfigured);
    REQUIRE_EQ(reconfigured.error(), make_error_code(errc::not_found));
    REQUIRE(unused_and_released(opener, 1));
    REQUIRE(app.engine().find_endpoint(id) == nullptr);
}

namespace
{

/// Stands in for a real serial device: it can be open once.  A second open
/// while an earlier handle is still open fails with "access denied", as a COM
/// port does on Windows.  A test can also make the device refuse every open.
class exclusive_device
{
public:
    studio_options options()
    {
        studio_options made;
        made.make_transport =
            [this](const transport::executor_type& executor, const std::string&,
                   const serial_settings* settings,
                   error_code& ec) -> std::shared_ptr<transport>
        {
            std::lock_guard lock(mutex_);
            if (refuse_)
            {
                ec = make_error_code(boost::system::errc::permission_denied);
                return nullptr;
            }
            for (const auto& handle : handles_)
            {
                if (handle->is_open())
                {
                    ++denied_;
                    ec =
                        make_error_code(boost::system::errc::permission_denied);
                    return nullptr;
                }
            }
            if (settings != nullptr)
                last_baud_ = settings->baud_rate;
            auto made_handle =
                std::make_shared<vss_test_support::scripted_transport>(
                    executor);
            handles_.push_back(made_handle);
            return made_handle;
        };
        return made;
    }

    void refuse(bool value)
    {
        std::lock_guard lock(mutex_);
        refuse_ = value;
    }

    int denied() const
    {
        std::lock_guard lock(mutex_);
        return denied_;
    }

    unsigned last_baud() const
    {
        std::lock_guard lock(mutex_);
        return last_baud_;
    }

    std::size_t opened() const
    {
        std::lock_guard lock(mutex_);
        return handles_.size();
    }

    bool newest_open() const
    {
        std::lock_guard lock(mutex_);
        return !handles_.empty() && handles_.back()->is_open();
    }

private:
    mutable std::mutex mutex_;
    std::vector<std::shared_ptr<vss_test_support::scripted_transport>> handles_;
    bool refuse_ = false;
    int denied_ = 0;
    unsigned last_baud_ = 0;
};

} // namespace

TEST_CASE("reconfigure: a device that can be open once is closed before it is "
          "opened with the new settings")
{
    exclusive_device device;
    studio app(device.options());
    const auto port = app.attach_serial("device", "serial://not-a-device");
    REQUIRE(port);
    const endpoint_id id = (*port)->id();

    serial_settings settings;
    settings.baud_rate = 9600;
    REQUIRE(app.reconfigure_port(id, settings));
    REQUIRE_EQ(device.denied(), 0);
    REQUIRE_EQ(device.opened(), std::size_t{2});
    REQUIRE_EQ(device.last_baud(), 9600u);
    REQUIRE(device.newest_open());
    REQUIRE((*port)->is_open());
    const auto applied = app.port_settings(id);
    REQUIRE(applied.has_value());
    REQUIRE_EQ(applied->baud_rate, 9600u);

    // And again, as a person who tries a few speeds does.
    settings.baud_rate = 57600;
    REQUIRE(app.reconfigure_port(id, settings));
    REQUIRE_EQ(device.denied(), 0);
    REQUIRE_EQ(device.last_baud(), 57600u);
}

TEST_CASE("reconfigure: a device that refuses the new settings is put back as "
          "it was")
{
    exclusive_device device;
    studio app(device.options());
    const auto port = app.attach_serial("device", "serial://not-a-device");
    REQUIRE(port);
    const endpoint_id id = (*port)->id();
    const auto original = app.port_settings(id);
    REQUIRE(original.has_value());
    const unsigned before = original->baud_rate;

    // Another program holds the device: every open is refused.
    device.refuse(true);
    serial_settings settings;
    settings.baud_rate = 9600;
    const auto refused = app.reconfigure_port(id, settings);
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(),
               make_error_code(boost::system::errc::permission_denied));
    // The saved settings are the old ones.
    const auto kept = app.port_settings(id);
    REQUIRE(kept.has_value());
    REQUIRE_EQ(kept->baud_rate, before);
}

TEST_CASE("pause_port and resume_port: a device is closed before it is "
          "opened again")
{
    exclusive_device device;
    studio app(device.options());
    const auto port = app.attach_serial("device", "serial://not-a-device");
    REQUIRE(port);
    const endpoint_id id = (*port)->id();

    REQUIRE(app.pause_port(id));
    REQUIRE(!(*port)->is_open());
    REQUIRE(app.resume_port(id));
    REQUIRE_EQ(device.denied(), 0);
    REQUIRE((*port)->is_open());

    REQUIRE(app.stop_port(id));
    REQUIRE(app.start_port(id));
    REQUIRE_EQ(device.denied(), 0);
    REQUIRE((*port)->is_open());
}

TEST_CASE("snapshot: wiring, notes and a pause survive the file")
{
    const auto made = [](studio& app)
    {
        REQUIRE(app.create_virtual_port("a", virtual_port_kind::loopback));
        REQUIRE(app.create_virtual_port("b", virtual_port_kind::loopback));
        const auto link = app.connect("a", "b");
        REQUIRE(link);
        modem_wiring wiring;
        wiring.dtr_to_ri = true;
        REQUIRE(app.engine().set_link_wiring(*link, wiring));
        config::window_notes notes;
        notes.diagram = {{"a", 10, 20}, {"gone", 1, 1}, {"b", 300, 20}};
        notes.jobs = {{"a", "Bench", true, false}};
        REQUIRE(app.set_window_notes(notes));
        return wiring;
    };
    studio first;
    const auto wiring = made(first);

    // An entry for no port is left out, and names follow a rename.
    REQUIRE_EQ(first.window_notes().diagram.size(), std::size_t{2});
    REQUIRE(first.rename_port(first.find("b")->id(), "c"));
    const auto saved = first.snapshot();
    REQUIRE((saved.window.diagram[1] == config::diagram_place{"c", 300, 20}));
    REQUIRE(saved.links[0].wiring == wiring);
    REQUIRE(!config::validate(saved));

    // A value the file could not hold is refused.
    config::window_notes wild;
    wild.diagram = {{"a", 2'000'000, 0}};
    REQUIRE(!first.set_window_notes(wild));

    studio second;
    REQUIRE(second.replace(saved));
    REQUIRE(second.snapshot() == saved);
    REQUIRE(second.link_infos()[0].options.wiring == wiring);
    // Only the notes differ: the ports and the link stay.
    auto moved = saved;
    moved.window.diagram[0].x = 50;
    const auto id = second.find("a")->id();
    REQUIRE(second.replace(moved));
    REQUIRE_EQ(second.find("a")->id(), id);
    REQUIRE_EQ(second.window_notes().diagram[0].x, 50);

    // Added to ports with the same names, the notes go to the new ones.
    REQUIRE(second.apply(saved));
    REQUIRE((second.window_notes().diagram[2] ==
             config::diagram_place{"a-2", 10, 20}));

    REQUIRE(second.remove_port("a"));
    REQUIRE_EQ(second.window_notes().diagram.size(), std::size_t{3});
}

TEST_CASE("pause_port: a setup that replaces another opens its port paused")
{
    tcp_server server;
    studio first;
    const auto port = first.attach_serial("remote", uri_of(server));
    REQUIRE(port);
    REQUIRE(first.pause_port((*port)->id()));
    const auto saved = first.snapshot();
    REQUIRE(saved.ports[0].paused);

    studio second;
    REQUIRE(second.replace(saved));
    REQUIRE(second.port_paused(second.find("remote")->id()).value_or(false));
    REQUIRE(second.snapshot() == saved);
}
