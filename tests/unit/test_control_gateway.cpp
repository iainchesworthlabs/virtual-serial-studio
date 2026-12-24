//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The control gateway over the real pipe or socket, with a real agent behind
// it in the same process: who a connection is taken to be, what it may do,
// every way of asking for something before or without the right to it, the
// limits, a hostile client, and what the audit log says afterwards
// (docs/remote-control.md, section 15).  Every gateway and agent here has its
// own instance name and its own audit directory, so none of them meets the
// user's own or another test.  Nothing waits for a fixed time: each wait has
// a condition and a deadline.
//

#include <vss/agent/client.hpp>
#include <vss/agent/local_stream.hpp>
#include <vss/agent/proto/error.hpp>
#include <vss/agent/proto/frame.hpp>
#include <vss/agent/server.hpp>
#include <vss/control/audit_log.hpp>
#include <vss/control/client.hpp>
#include <vss/control/gateway.hpp>
#include <vss/control/licence_watch.hpp>
#include <vss/control/loopback.hpp>
#include <vss/control/proto/message.hpp>
#include <vss/control/proto/secret.hpp>
#include <vss/control/proto/token.hpp>
#include <vss/control/token_store.hpp>
#include <vss/core/bytes.hpp>
#include <vss/studio/studio.hpp>

#include "licence_test_files.hpp"
#include "scratch_directory.hpp"
#include "test_framework.hpp"
#include "token_file.hpp"

#include <boost/asio/buffer.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/write.hpp>
#include <boost/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace agent = vss::agent;
namespace control = vss::control;
namespace license = vss::license;
namespace json = boost::json;
using namespace std::chrono_literals;

namespace
{

using steady = std::chrono::steady_clock;

/// Long enough for a sanitizer build on a loaded machine.  A test that passes
/// takes milliseconds.
constexpr std::chrono::milliseconds long_wait{20000};

vss::error_code code(control::api_errc value)
{
    return control::make_error_code(value);
}

vss::error_code code(agent::protocol_errc value)
{
    return agent::make_error_code(value);
}

/// A thread that is joined when it goes out of scope.
class joining_thread
{
public:
    explicit joining_thread(std::function<void()> function)
        : thread_(std::move(function))
    {
    }

    joining_thread(joining_thread&&) noexcept = default;
    joining_thread& operator=(joining_thread&&) = delete;

    ~joining_thread()
    {
        if (thread_.joinable())
            thread_.join();
    }

private:
    std::thread thread_;
};

// -- instance names ----------------------------------------------------------

std::string unique_instance_name()
{
    static const unsigned random = std::random_device{}();
    static std::atomic<unsigned> counter{0};
    std::ostringstream out;
    out << "c" << std::hex << random << '-' << std::dec << counter.fetch_add(1);
    return out.str();
}

/// A name no other gateway or agent has.  Where the transport leaves lock
/// files beside the sockets, they are removed with the name.
class scoped_instance
{
public:
    scoped_instance() : name_(unique_instance_name()) {}

    ~scoped_instance()
    {
        try
        {
            for (const agent::local_endpoint endpoint :
                 {agent::local_endpoint::agent, agent::local_endpoint::control,
                  agent::local_endpoint::control_admin})
            {
                const auto address = agent::local_address(endpoint, name_);
                if (!address)
                    continue;
                std::filesystem::path lock(*address);
                if (lock.extension() != ".sock")
                    continue;
                lock.replace_extension(".lock");
                std::error_code ignored;
                std::filesystem::remove(lock, ignored);
            }
        }
        catch (...)
        {
            // best effort: a lock file left behind fails no test, and a
            // destructor has nobody to tell.
        }
    }

    scoped_instance(const scoped_instance&) = delete;
    scoped_instance& operator=(const scoped_instance&) = delete;

    const std::string& name() const noexcept { return name_; }

private:
    std::string name_;
};

/// The agent a gateway serves: a studio and its server, in this process.
struct agent_side
{
    explicit agent_side(const std::string& instance)
        : server(app, options_for(instance))
    {
        const auto started = server.start();
        REQUIRE(started);
    }

    static agent::server_options options_for(const std::string& instance)
    {
        agent::server_options options;
        options.instance = instance;
        return options;
    }

    vss::studio app;
    agent::server server;
};

/// A gateway with its own name and audit directory, started, and the agent
/// behind it unless the test wants none.
struct fixture
{
    /// `audit` is a directory to keep the audit log in, for a test that
    /// has put a log there; by default a new one of the fixture's own.
    explicit fixture(control::gateway_options options = {},
                     bool with_agent = true, std::filesystem::path audit = {})
        : audit_directory(audit.empty() ? scratch.path() / "audit"
                                        : std::move(audit)),
          gate(prepared(std::move(options)))
    {
        if (with_agent)
            start_agent();
        const auto started = gate.start();
        REQUIRE(started);
    }

    control::gateway_options prepared(control::gateway_options options) const
    {
        options.instance = instance.name();
        options.agent_instance = instance.name();
        options.audit_directory = audit_directory;
        return options;
    }

    void start_agent()
    {
        backend = std::make_unique<agent_side>(instance.name());
    }
    void stop_agent() { backend.reset(); }

    std::unique_ptr<control::client> connect(bool admin = false,
                                             const char* label = "test")
    {
        control::client_options options;
        options.instance = instance.name();
        options.name = label;
        options.admin = admin;
        auto connected = control::client::connect(options);
        REQUIRE(connected);
        return std::move(*connected);
    }

    scoped_instance instance;
    vss_test_support::scratch_directory scratch;
    std::filesystem::path audit_directory;
    // The agent is declared before the gateway, so the gateway goes first.
    std::unique_ptr<agent_side> backend;
    control::gateway gate;
};

// -- waiting -----------------------------------------------------------------

template <class Predicate>
bool run_until(boost::asio::io_context& io, Predicate done,
               std::chrono::milliseconds limit)
{
    const auto deadline = steady::now() + limit;
    while (!done())
    {
        const auto now = steady::now();
        if (now >= deadline)
            return false;
        io.restart();
        io.run_one_for(deadline - now);
    }
    return true;
}

template <class Predicate>
bool wait_until(Predicate done, std::chrono::milliseconds limit = long_wait)
{
    const auto deadline = steady::now() + limit;
    while (!done())
    {
        if (steady::now() >= deadline)
            return false;
        std::this_thread::yield();
    }
    return true;
}

// -- raw bytes ---------------------------------------------------------------

vss::byte_buffer wire_of(const control::frame& value)
{
    auto bytes = agent::encode_frame(value);
    REQUIRE(bytes);
    return std::move(*bytes);
}

vss::byte_buffer wire_of(const control::request& value)
{
    return wire_of(control::encode(value));
}

/// A frame with this header and no blob, as the wire carries it.
vss::byte_buffer wire_of_header(std::string header)
{
    control::frame value;
    value.header = std::move(header);
    return wire_of(value);
}

void append(vss::byte_buffer& to, const vss::byte_buffer& from)
{
    to.insert(to.end(), from.begin(), from.end());
}

/// What a connection and its operations in flight share.  The handlers hold it
/// through a `shared_ptr`, so an operation can outlive the call that started
/// it, and `stream` is cleared before the stream is destroyed.
struct channel
{
    agent::local_stream* stream = nullptr;
    vss::byte_buffer inbound = vss::byte_buffer(std::size_t{64} * 1024);
    agent::frame_reader reader;
    bool reading = false;
    bool read_failed = false;
    vss::byte_buffer outbound;
    std::size_t written = 0;
    bool writing = false;
    bool write_failed = false;
};

void continue_write(const std::shared_ptr<channel>& state)
{
    if (state->stream == nullptr || state->written >= state->outbound.size())
    {
        state->writing = false;
        return;
    }
    state->stream->async_write_some(
        boost::asio::buffer(state->outbound.data() + state->written,
                            state->outbound.size() - state->written),
        [state](boost::system::error_code failed, std::size_t size)
        {
            if (failed)
            {
                state->write_failed = true;
                state->writing = false;
                return;
            }
            state->written += size;
            continue_write(state);
        });
}

void start_read(const std::shared_ptr<channel>& state)
{
    if (state->reading || state->read_failed || state->stream == nullptr)
        return;
    state->reading = true;
    state->stream->async_read_some(
        boost::asio::buffer(state->inbound),
        [state](boost::system::error_code failed, std::size_t size)
        {
            state->reading = false;
            if (failed)
            {
                state->read_failed = true;
                return;
            }
            state->reader.feed(vss::bytes_view(state->inbound.data(), size));
        });
}

/// A connection to the gateway that speaks bytes, not messages, so a test can
/// send what a client library never would.  Its operations run only while one
/// of its own calls drives the io_context.
class raw_client
{
public:
    explicit raw_client(const std::string& instance, bool admin = false)
        : state_(std::make_shared<channel>())
    {
        auto connected =
            agent::connect_local(io_.get_executor(),
                                 admin ? agent::local_endpoint::control_admin
                                       : agent::local_endpoint::control,
                                 instance);
        REQUIRE(connected);
        stream_ = std::move(*connected);
        state_->stream = stream_.get();
    }

    ~raw_client() { state_->stream = nullptr; }

    raw_client(const raw_client&) = delete;
    raw_client& operator=(const raw_client&) = delete;

    /// Writes all of `bytes`; false when it did not finish in time.
    bool send(vss::byte_buffer bytes,
              std::chrono::milliseconds limit = long_wait)
    {
        send_nowait(std::move(bytes));
        const bool finished =
            run_until(io_, [this] { return !state_->writing; }, limit);
        return finished && !state_->write_failed;
    }

    /// Starts the write and returns.  It goes on while later calls drive the
    /// io_context; one write at a time.
    void send_nowait(vss::byte_buffer bytes)
    {
        REQUIRE(!state_->writing);
        state_->outbound = std::move(bytes);
        state_->written = 0;
        state_->write_failed = false;
        state_->writing = true;
        continue_write(state_);
    }

    /// The next whole frame, or nothing when the time is up, the connection
    /// ended or the bytes were not a frame.
    std::optional<control::frame>
    read_frame(std::chrono::milliseconds limit = long_wait)
    {
        const auto deadline = steady::now() + limit;
        for (;;)
        {
            auto next = state_->reader.next();
            if (!next)
                return std::nullopt;
            if (next->has_value())
                return std::move(*next);
            if (state_->read_failed)
                return std::nullopt;
            start_read(state_);
            const auto now = steady::now();
            if (now >= deadline)
                return std::nullopt;
            io_.restart();
            io_.run_one_for(deadline - now);
        }
    }

    /// True when a read ended with an error: the gateway closed the
    /// connection.
    bool wait_closed(std::chrono::milliseconds limit = long_wait)
    {
        return run_until(
            io_,
            [this]
            {
                start_read(state_);
                return state_->read_failed;
            },
            limit);
    }

    /// Who the operating system says serves the other end.
    agent::peer_identity server()
    {
        const auto identity = stream_->peer();
        REQUIRE(identity);
        return *identity;
    }

private:
    // The io_context goes first in the list, so it is destroyed last: the
    // stream and the handlers it still owes are gone before it.
    boost::asio::io_context io_;
    std::unique_ptr<agent::local_stream> stream_;
    std::shared_ptr<channel> state_;
};

control::reply read_reply(raw_client& raw)
{
    const auto received = raw.read_frame();
    REQUIRE(received.has_value());
    const auto message = control::decode_reply(*received);
    REQUIRE(message);
    return *message;
}

control::api_error error_of(const control::reply& answer)
{
    const auto* refused = std::get_if<control::error_reply>(&answer.body);
    REQUIRE(refused != nullptr);
    return refused->error;
}

/// Says hello as a good client would, and returns the welcome.
control::hello_reply say_hello(raw_client& raw, const char* name = "raw")
{
    const control::hello_request greeting{control::api_version, name};
    REQUIRE(raw.send(wire_of(control::request{1, greeting})));
    const control::reply welcome = read_reply(raw);
    REQUIRE_EQ(welcome.id, std::uint64_t{1});
    const auto* body = std::get_if<control::hello_reply>(&welcome.body);
    REQUIRE(body != nullptr);
    return *body;
}

/// The gateway answered with this error and closed the connection.
void expect_refused_and_closed(raw_client& raw, control::api_errc expected)
{
    const control::reply answer = read_reply(raw);
    REQUIRE_EQ(error_of(answer).code,
               std::string(control::code_name(expected)));
    REQUIRE(raw.wait_closed());
}

bool has_scope(const control::hello_reply& welcome, std::string_view name)
{
    return std::ranges::find(welcome.scopes, name) != welcome.scopes.end();
}

// -- the audit log -----------------------------------------------------------

/// Every record of the audit log, oldest first.  Each line must be one JSON
/// object: a line that is not would mean something a client sent became a
/// line of its own.  A last line without its newline is not read: some tests
/// poll the log, and the gateway may still be writing that line.
std::vector<json::object> audit_records(const std::filesystem::path& directory)
{
    std::vector<json::object> out;
    std::ifstream file(directory / "audit.jsonl", std::ios::binary);
    std::string line;
    // getline sets eof when the file ends before it finds a newline.
    while (std::getline(file, line) && !file.eof())
    {
        boost::system::error_code failed;
        json::value parsed = json::parse(line, failed);
        REQUIRE(!failed);
        REQUIRE(parsed.is_object());
        out.push_back(std::move(parsed.as_object()));
    }
    return out;
}

std::string text_of(const json::object& record, std::string_view key)
{
    const json::value* const item = record.if_contains(key);
    if (item == nullptr || !item->is_string())
        return {};
    return std::string(item->get_string().c_str());
}

std::uint64_t number_of(const json::object& record, std::string_view key)
{
    const json::value* const item = record.if_contains(key);
    if (item == nullptr)
        return 0;
    if (item->is_uint64())
        return item->get_uint64();
    if (item->is_int64() && item->get_int64() >= 0)
        return static_cast<std::uint64_t>(item->get_int64());
    return 0;
}

std::vector<json::object> records_of(const std::vector<json::object>& all,
                                     std::string_view event)
{
    std::vector<json::object> out;
    for (const json::object& record : all)
    {
        if (text_of(record, "event") == event)
            out.push_back(record);
    }
    return out;
}

void require_intact(const std::filesystem::path& directory)
{
    const auto verdict = control::verify_audit_log(directory);
    REQUIRE(verdict);
    REQUIRE(verdict->intact);
}

} // namespace

// -- who a connection is -----------------------------------------------------

TEST_CASE("control gateway: a local connection is this user and may monitor")
{
    fixture env;
    const auto port = env.backend->app.create_virtual_port(
        "alpha", vss::virtual_port_kind::loopback);
    REQUIRE(port);

    raw_client raw(env.instance.name());
    // The client asks the kernel who serves the pipe or socket, too.
    const agent::peer_identity server = raw.server();
    REQUIRE(server.same_user);
    REQUIRE(!server.user.empty());

    const control::hello_reply welcome = say_hello(raw);
    REQUIRE_EQ(welcome.api, control::api_version);
    REQUIRE_EQ(welcome.version, control::gateway_version());
    REQUIRE_EQ(welcome.principal, "local:" + server.user);
    REQUIRE(welcome.scopes == std::vector<std::string>{"monitor"});

    auto client = env.connect();
    const auto status = client->status();
    REQUIRE(status);
    REQUIRE(status->agent_running);
    REQUIRE_EQ(status->agent_version, agent::agent_version());
    REQUIRE_EQ(status->sessions, std::uint64_t{2});
    // A gateway that is told of no licence says so.
    REQUIRE_EQ(status->edition, std::string("community"));
    REQUIRE_EQ(status->licence_state, std::string("none"));

    const auto listed = client->list_ports();
    REQUIRE(listed);
    REQUIRE_EQ(listed->ports.size(), std::size_t{1});
    REQUIRE_EQ(listed->ports[0].name, std::string("alpha"));
    REQUIRE_EQ(listed->ports[0].id, control::port_id_text((*port)->id()));
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{2});
}

TEST_CASE("control gateway: status gives the edition and the state of the "
          "licence, and nothing else of it")
{
    struct told
    {
        license::state state;
        license::edition edition;
        const char* edition_given = nullptr;
        const char* state_given = nullptr;
    };
    using license::edition;
    using license::state;
    // What the program knows, and what a caller is told.  An edition counts
    // only with a licence in force.
    const told cases[] = {
        {state::valid, edition::pro, "pro", "valid"},
        {state::expiring, edition::enterprise, "enterprise", "expiring"},
        {state::grace, edition::pro, "pro", "grace"},
        {state::expired, edition::pro, "community", "expired"},
        {state::not_yet_valid, edition::enterprise, "community",
         "not_yet_valid"},
        {state::clock_suspect, edition::pro, "community", "clock_suspect"},
        {state::invalid, edition::pro, "community", "invalid"},
        {state::none, edition::pro, "community", "none"},
    };
    for (const told& item : cases)
    {
        license::status known;
        known.state = item.state;
        license::licence held;
        held.edition = item.edition;
        held.licence_id = "L-0042";
        held.licensee_name = "Acme Ltd";
        known.value = held;
        control::gateway_options options;
        options.licence = [known] { return known; };
        fixture env(options);
        auto client = env.connect();
        const auto status = client->status();
        REQUIRE(status);
        REQUIRE_EQ(status->edition, std::string(item.edition_given));
        REQUIRE_EQ(status->licence_state, std::string(item.state_given));
    }

    // A state that says the licence is in force, with no licence to go
    // with it, gives no edition.
    license::status bare;
    bare.state = license::state::valid;
    control::gateway_options options;
    options.licence = [bare] { return bare; };
    fixture env(options);
    auto client = env.connect();
    const auto status = client->status();
    REQUIRE(status);
    REQUIRE_EQ(status->edition, std::string("community"));
    REQUIRE_EQ(status->licence_state, std::string("valid"));

    // The reply as it crosses the wire has those two words of the licence
    // and no other.
    control::status_reply reply;
    reply.edition = "pro";
    reply.licence_state = "valid";
    const std::string wire = control::encode(control::reply{1, reply}).header;
    REQUIRE(wire.find(R"("licence":{"edition":"pro","state":"valid"})") !=
            std::string::npos);
}

TEST_CASE("control gateway: status follows the licence files in the folders")
{
    namespace files = vss_test_support::licence_files;
    files::fixture folders;
    const auto written = files::write_file(
        folders.user(), "VSS-2026-000123.vsslic",
        files::licence_file(files::annual()));

    const auto watch = control::watch_licence_folders(
        folders.options(), std::chrono::milliseconds(20));
    control::gateway_options options;
    options.licence = [&watch] { return watch->latest(); };
    fixture env(std::move(options), false);
    auto client = env.connect();

    const auto with_licence = client->status();
    REQUIRE(with_licence);
    REQUIRE_EQ(with_licence->edition, std::string("pro"));
    REQUIRE_EQ(with_licence->licence_state, std::string("valid"));

    // The file is taken away, and the next reading finds none.
    std::filesystem::remove(written);
    std::string edition = "pro";
    std::string state = "valid";
    const auto give_up =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (edition != "community" &&
           std::chrono::steady_clock::now() < give_up)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const auto now = client->status();
        REQUIRE(now);
        edition = now->edition;
        state = now->licence_state;
    }
    REQUIRE_EQ(edition, std::string("community"));
    REQUIRE_EQ(state, std::string("none"));

    // The gateway only reads: it keeps no clock file and makes no folder.
    REQUIRE(!std::filesystem::exists(folders.clock_file()));
    REQUIRE(!std::filesystem::exists(folders.machine()));
}

TEST_CASE("control gateway: audit.verify checks the gateway's own log, for "
          "this user alone")
{
    fixture env({}, false);
    // Something to check: a session that came and went.
    {
        auto visitor = env.connect();
        REQUIRE(visitor->ping());
    }
    auto admin = env.connect(true);
    const auto found = admin->verify_audit();
    REQUIRE(found);
    REQUIRE(found->intact);
    // The start of the gateway and the sessions so far, at the least.
    REQUIRE(found->records >= 3);
    REQUIRE(found->file.empty());
    REQUIRE_EQ(found->line, std::uint64_t{0});
    REQUIRE(found->problem.empty());

    // More records are in the log by now, and the chain still holds.
    const auto again = admin->verify_audit();
    REQUIRE(again);
    REQUIRE(again->intact);
    REQUIRE(again->records >= found->records);

    // Not for a caller of the public endpoint, whatever it may do there.
    auto local = env.connect();
    const auto refused = local->verify_audit();
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(),
               make_error_code(control::api_errc::forbidden));
    // The refusal is a record too, and the log is still whole.
    const auto after = admin->verify_audit();
    REQUIRE(after);
    REQUIRE(after->intact);
    REQUIRE(after->records > again->records);
}

TEST_CASE("control gateway: audit.verify says where a log that was cut "
          "breaks, by the file's name alone")
{
    const vss_test_support::scratch_directory scratch;
    const auto directory = scratch.path() / "audit";
    // A log of an earlier run, with one line taken out afterwards.
    {
        control::audit_options options;
        options.directory = directory;
        auto log = control::audit_log::open(std::move(options));
        REQUIRE(log);
        for (int number = 0; number < 6; ++number)
            (*log)->record("test.record", {{"number", std::uint64_t(number)}});
    }
    const auto file = directory / "audit.jsonl";
    std::vector<std::string> lines;
    {
        std::ifstream in(file, std::ios::binary);
        for (std::string line; std::getline(in, line);)
            lines.push_back(line);
    }
    REQUIRE_EQ(lines.size(), std::size_t{6});
    lines.erase(lines.begin() + 2);
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        for (const std::string& line : lines)
            out << line << '\n';
    }

    // The gateway goes on from the last line, which is whole.
    fixture env({}, false, directory);
    auto admin = env.connect(true);
    const auto found = admin->verify_audit();
    REQUIRE(found);
    REQUIRE(!found->intact);
    REQUIRE_EQ(found->file, std::string("audit.jsonl"));
    REQUIRE(found->line >= 3 && found->line <= 4);
    REQUIRE(!found->problem.empty());
    // Where the log is kept is not said.
    REQUIRE(found->problem.find(scratch.path().string()) == std::string::npos);
    REQUIRE(found->file.find_first_of("/\\") == std::string::npos);
}

TEST_CASE("control gateway: the control role is a setting, and admin is "
          "never one")
{
    control::gateway_options options;
    options.local_scopes = control::role_control();
    {
        fixture env(options);
        raw_client raw(env.instance.name());
        const control::hello_reply welcome = say_hello(raw);
        REQUIRE(welcome.scopes ==
                control::scope_names(control::role_control()));
        REQUIRE(!has_scope(welcome, "admin"));
    }

    // Even a gateway that is told to give the public endpoint everything
    // does not give it admin, and does not let it stop the gateway.
    options.local_scopes = control::every_scope();
    fixture env(options);
    raw_client raw(env.instance.name());
    const control::hello_reply welcome = say_hello(raw);
    REQUIRE(has_scope(welcome, "control.apply"));
    REQUIRE(!has_scope(welcome, "admin"));

    REQUIRE(raw.send(
        wire_of(control::request{2, control::endpoint_stop_request{}})));
    const control::reply answer = read_reply(raw);
    REQUIRE_EQ(answer.id, std::uint64_t{2});
    REQUIRE_EQ(error_of(answer).code, std::string("forbidden"));
    REQUIRE(!env.gate.wait_for_stop_request(0ms));
}

TEST_CASE("control gateway: the administration endpoint holds admin and can "
          "stop the gateway")
{
    fixture env;
    raw_client raw(env.instance.name(), true);
    const control::hello_reply welcome = say_hello(raw);
    REQUIRE(has_scope(welcome, "admin"));
    REQUIRE(has_scope(welcome, "monitor"));

    auto admin = env.connect(true);
    REQUIRE(!env.gate.wait_for_stop_request(0ms));
    const auto stopped = admin->stop();
    REQUIRE(stopped);
    REQUIRE(env.gate.wait_for_stop_request(long_wait));
}

// -- asking before, or without, the right to ---------------------------------

TEST_CASE("control gateway: before hello every request is refused the same "
          "way")
{
    fixture env;
    const std::vector<vss::byte_buffer> attempts{
        wire_of(control::request{1, control::status_request{}}),
        wire_of(control::request{1, control::ports_list_request{}}),
        wire_of(control::request{1, control::endpoint_stop_request{}}),
        // An operation that does not exist: the caller does not learn that.
        wire_of_header(R"({"id":1,"op":"tokens.forge"})"),
        // Operations that exist, and that only administration may use.
        wire_of_header(R"({"id":1,"op":"tokens.list"})"),
        wire_of_header(
            R"({"id":1,"op":"tokens.create","label":"x","scopes":["monitor"],)"
            R"("life_s":0})"),
        // Not a request at all.
        wire_of_header(R"({"hello":true})"), wire_of_header("[]"),
        // A hello with no version.
        wire_of_header(R"({"id":1,"op":"hello"})")};

    for (const bool admin : {false, true})
    {
        for (const vss::byte_buffer& attempt : attempts)
        {
            raw_client raw(env.instance.name(), admin);
            REQUIRE(raw.send(attempt));
            const control::reply answer = read_reply(raw);
            const control::api_error refused = error_of(answer);
            REQUIRE_EQ(refused.code, std::string("unauthenticated"));
            // The same words every time: nothing about what was wrong.
            REQUIRE(refused ==
                    control::to_api_error(control::api_errc::unauthenticated));
            REQUIRE(raw.wait_closed());
        }
    }
    REQUIRE(!env.gate.wait_for_stop_request(0ms));
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{0});
    REQUIRE(wait_until([&] { return env.gate.counters().connections == 0; }));
    // None of it reached an operation.
    REQUIRE(
        records_of(audit_records(env.audit_directory), "operation").empty());
    REQUIRE(records_of(audit_records(env.audit_directory), "session.opened")
                .empty());
}

TEST_CASE("control gateway: a request sent with a refused hello is never "
          "run")
{
    fixture env;
    raw_client raw(env.instance.name(), true);
    // A hello for an API this gateway does not speak, and in the same write
    // the request that would stop it.
    vss::byte_buffer both = wire_of(control::request{
        1, control::hello_request{control::api_version + 1, "future"}});
    append(both,
           wire_of(control::request{2, control::endpoint_stop_request{}}));
    REQUIRE(raw.send(std::move(both)));

    const control::reply answer = read_reply(raw);
    REQUIRE_EQ(answer.id, std::uint64_t{1});
    REQUIRE_EQ(error_of(answer).code, std::string("unsupported"));
    REQUIRE(raw.wait_closed());
    REQUIRE(!env.gate.wait_for_stop_request(0ms));
}

TEST_CASE("control gateway: a second hello cannot change who a connection is")
{
    fixture env;
    raw_client raw(env.instance.name());
    say_hello(raw);
    const control::hello_request again{control::api_version, "again"};
    REQUIRE(raw.send(wire_of(control::request{2, again})));
    const control::reply answer = read_reply(raw);
    REQUIRE_EQ(answer.id, std::uint64_t{2});
    REQUIRE_EQ(error_of(answer).code, std::string("invalid_argument"));
    REQUIRE(raw.wait_closed());
}

TEST_CASE("control gateway: what a caller may not do is refused, counted and "
          "recorded, and the session goes on")
{
    fixture env;
    auto client = env.connect();
    const auto refused = client->stop();
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(), code(control::api_errc::forbidden));
    REQUIRE(!env.gate.wait_for_stop_request(0ms));
    REQUIRE_EQ(env.gate.counters().forbidden, std::uint64_t{1});

    // The session is still good for what it may do.
    REQUIRE(client->status());

    const auto forbidden =
        records_of(audit_records(env.audit_directory), "request.forbidden");
    REQUIRE_EQ(forbidden.size(), std::size_t{1});
    REQUIRE_EQ(text_of(forbidden[0], "operation"),
               std::string("endpoint.stop"));
    REQUIRE_EQ(text_of(forbidden[0], "missing"), std::string("admin"));
    REQUIRE_EQ(text_of(forbidden[0], "principal"), client->gateway().principal);
}

TEST_CASE("control gateway: a flood of refused requests cannot fill the "
          "audit log")
{
    control::gateway_options options;
    options.audit_burst_period = 60000ms;
    fixture env(options);
    constexpr std::uint64_t attempts = 40;
    {
        auto client = env.connect();
        for (std::uint64_t index = 0; index < attempts; ++index)
            REQUIRE(!client->stop());
    }
    REQUIRE_EQ(env.gate.counters().forbidden, attempts);
    REQUIRE(wait_until([&] { return env.gate.counters().connections == 0; }));

    // One record for the first, and the rest as a number when the session
    // ended.  Nothing was lost and nothing was written forty times.
    const auto records = audit_records(env.audit_directory);
    const auto forbidden = records_of(records, "request.forbidden");
    REQUIRE_EQ(forbidden.size(), std::size_t{1});
    const auto closed = records_of(records, "session.closed");
    REQUIRE_EQ(closed.size(), std::size_t{1});
    REQUIRE_EQ(number_of(closed[0], "forbidden_unrecorded"), attempts - 1);
    require_intact(env.audit_directory);
}

// -- the protocol ------------------------------------------------------------

TEST_CASE("control gateway: a hello may be small, and what follows may be "
          "large")
{
    fixture env;
    {
        // 5000 bytes where 4096 are allowed.
        raw_client raw(env.instance.name());
        const control::hello_request big{control::api_version,
                                         std::string(1000, 'x')};
        control::frame padded = control::encode(control::request{1, big});
        padded.header.insert(padded.header.size() - 1,
                             R"(,"pad":")" + std::string(5000, 'p') + R"(")");
        REQUIRE(raw.send(wire_of(padded)));
        expect_refused_and_closed(raw, control::api_errc::limit_exceeded);
    }

    // After hello the same connection may send a frame of 100 KiB.
    raw_client raw(env.instance.name());
    say_hello(raw);
    control::frame large =
        control::encode(control::request{2, control::status_request{}});
    large.header.insert(large.header.size() - 1,
                        R"(,"pad":")" +
                            std::string(std::size_t{100} * 1024, 'p') + R"(")");
    REQUIRE(raw.send(wire_of(large)));
    const control::reply answer = read_reply(raw);
    REQUIRE_EQ(answer.id, std::uint64_t{2});
    REQUIRE(std::holds_alternative<control::status_reply>(answer.body));
}

TEST_CASE("control gateway: a length that cannot be right ends the "
          "connection")
{
    fixture env;
    raw_client raw(env.instance.name());
    say_hello(raw);
    // A frame of 2 MiB is announced; nothing more is sent.
    REQUIRE(raw.send(
        {vss::byte{0x00}, vss::byte{0x00}, vss::byte{0x20}, vss::byte{0x00}}));
    expect_refused_and_closed(raw, control::api_errc::limit_exceeded);
}

TEST_CASE("control gateway: an operation this gateway does not have costs an "
          "error, not the session")
{
    fixture env;
    raw_client raw(env.instance.name());
    say_hello(raw);
    REQUIRE(raw.send(wire_of_header(R"({"id":5,"op":"ports.settings"})")));
    const control::reply answer = read_reply(raw);
    REQUIRE_EQ(answer.id, std::uint64_t{5});
    REQUIRE_EQ(error_of(answer).code, std::string("unsupported"));

    REQUIRE(raw.send(wire_of(control::request{6, control::status_request{}})));
    const control::reply next = read_reply(raw);
    REQUIRE_EQ(next.id, std::uint64_t{6});
    REQUIRE(std::holds_alternative<control::status_reply>(next.body));
}

TEST_CASE("control gateway: a request that is not one ends the session")
{
    fixture env;
    for (const char* header :
         {R"({"id":0,"op":"status"})", R"({"op":"status"})", "{}",
          R"({"id":3,"op":"status","x":[[[[[[[[1]]]]]]]]})"})
    {
        raw_client raw(env.instance.name());
        say_hello(raw);
        REQUIRE(raw.send(wire_of_header(header)));
        expect_refused_and_closed(raw, control::api_errc::invalid_argument);
    }
    // A request with bytes attached, which no request of this version has.
    raw_client raw(env.instance.name());
    say_hello(raw);
    control::frame carried =
        control::encode(control::request{9, control::status_request{}});
    carried.blob.assign(64, vss::byte{0x55});
    REQUIRE(raw.send(wire_of(carried)));
    expect_refused_and_closed(raw, control::api_errc::invalid_argument);
}

TEST_CASE("control gateway: a client that says nothing is closed")
{
    control::gateway_options options;
    options.handshake_timeout = 200ms;
    fixture env(options);
    raw_client raw(env.instance.name());
    REQUIRE(raw.wait_closed());
    REQUIRE_EQ(env.gate.counters().handshake_timeouts, std::uint64_t{1});
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{0});

    const auto rejected =
        records_of(audit_records(env.audit_directory), "connection.rejected");
    REQUIRE_EQ(rejected.size(), std::size_t{1});
    REQUIRE_EQ(text_of(rejected[0], "reason"),
               std::string("handshake_timeout"));
}

// -- limits ------------------------------------------------------------------

TEST_CASE("control gateway: one principal has so many sessions, and the "
          "administration endpoint is counted apart")
{
    control::gateway_options options;
    options.max_sessions_per_principal = 2;
    fixture env(options);
    auto first = env.connect();
    auto second = env.connect();

    {
        raw_client third(env.instance.name());
        const control::hello_request greeting{control::api_version, "third"};
        REQUIRE(third.send(wire_of(control::request{1, greeting})));
        expect_refused_and_closed(third, control::api_errc::busy);
    }
    REQUIRE_EQ(env.gate.counters().refused_busy, std::uint64_t{1});
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{2});

    // A full public endpoint can still be administered.
    auto admin = env.connect(true);
    REQUIRE(admin->status());

    // A session that ends makes room.
    first.reset();
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 2; }));
    auto again = env.connect();
    REQUIRE(again->status());
}

TEST_CASE("control gateway: only so many connections may wait to say hello")
{
    control::gateway_options options;
    options.max_unauthenticated = 2;
    fixture env(options);
    raw_client first(env.instance.name());
    raw_client second(env.instance.name());
    REQUIRE(wait_until([&] { return env.gate.counters().connections == 2; }));

    raw_client third(env.instance.name());
    expect_refused_and_closed(third, control::api_errc::busy);

    // The ones that were waiting are not disturbed.
    say_hello(first);
    say_hello(second);
}

TEST_CASE("control gateway: requests faster than the allowance are refused "
          "and may be tried again")
{
    control::gateway_options options;
    options.requests_per_second = 0.001;
    options.request_burst = 3.0;
    fixture env(options);
    raw_client raw(env.instance.name());
    say_hello(raw);

    constexpr std::uint64_t sent = 10;
    vss::byte_buffer burst;
    for (std::uint64_t index = 0; index < sent; ++index)
        append(burst, wire_of(control::request{100 + index,
                                               control::status_request{}}));
    REQUIRE(raw.send(std::move(burst)));

    std::uint64_t answered = 0;
    std::uint64_t limited = 0;
    for (std::uint64_t index = 0; index < sent; ++index)
    {
        const control::reply answer = read_reply(raw);
        if (std::holds_alternative<control::status_reply>(answer.body))
        {
            ++answered;
            continue;
        }
        const control::api_error refused = error_of(answer);
        REQUIRE_EQ(refused.code, std::string("limit_exceeded"));
        REQUIRE(refused.retryable);
        ++limited;
    }
    REQUIRE_EQ(answered, std::uint64_t{3});
    REQUIRE_EQ(limited, sent - 3);
    REQUIRE_EQ(env.gate.counters().rate_limited, sent - 3);

    // Another session has its own allowance.
    auto other = env.connect();
    REQUIRE(other->status());
}

TEST_CASE("control gateway: a client whose unread replies pile up is closed")
{
    control::gateway_options options;
    options.max_unsent_bytes = std::size_t{64} * 1024;
    options.requests_per_second = 1e9;
    options.request_burst = 1e9;
    fixture env(options);
    raw_client raw(env.instance.name());
    say_hello(raw);

    // Requests the gateway answers at once, and nobody reads the answers.
    const vss::byte_buffer one =
        wire_of_header(R"({"id":7,"op":"no.such.operation"})");
    vss::byte_buffer flood;
    for (int index = 0; index < 4000; ++index)
        append(flood, one);
    const auto deadline = steady::now() + long_wait;
    while (env.gate.counters().slow_clients_closed == 0 &&
           steady::now() < deadline)
    {
        if (!raw.send(flood, 200ms))
            break;
    }
    REQUIRE(wait_until(
        [&] { return env.gate.counters().slow_clients_closed == 1; }));
    REQUIRE(wait_until([&] { return env.gate.counters().connections == 0; }));

    // The gateway still serves the others.
    auto other = env.connect();
    REQUIRE(other->status());
}

// -- the agent behind it -----------------------------------------------------

TEST_CASE("control gateway: without an agent it says so, and recovers when "
          "one starts")
{
    fixture env({}, false);
    auto client = env.connect();
    const auto status = client->status();
    REQUIRE(status);
    REQUIRE(!status->agent_running);
    REQUIRE(status->agent_version.empty());

    const auto listed = client->list_ports();
    REQUIRE(!listed);
    REQUIRE_EQ(listed.error(), code(control::api_errc::unavailable));

    env.start_agent();
    REQUIRE(env.backend->app.create_virtual_port(
        "late", vss::virtual_port_kind::loopback));
    const auto after = client->list_ports();
    REQUIRE(after);
    REQUIRE_EQ(after->ports.size(), std::size_t{1});

    // The agent goes away under the session, and comes back.
    env.stop_agent();
    const auto gone = client->list_ports();
    REQUIRE(!gone);
    REQUIRE_EQ(gone.error(), code(control::api_errc::unavailable));
    const auto quiet = client->status();
    REQUIRE(quiet);
    REQUIRE(!quiet->agent_running);

    env.start_agent();
    const auto back = client->list_ports();
    REQUIRE(back);
    REQUIRE(back->ports.empty());
}

TEST_CASE("control gateway: what the agent says is not passed on as it is")
{
    fixture env;
    // A name that is not UTF-8 cannot be made through the studio, so the
    // public ids are what is checked: none is a number the engine uses or a
    // path.
    const auto first = env.backend->app.create_virtual_port(
        "one", vss::virtual_port_kind::loopback);
    const auto second = env.backend->app.create_virtual_port(
        "two", vss::virtual_port_kind::loopback);
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(
        env.backend->app.engine().redirect((*first)->id(), (*second)->id()));

    auto client = env.connect();
    const auto listed = client->list_ports();
    REQUIRE(listed);
    REQUIRE_EQ(listed->ports.size(), std::size_t{2});
    for (const control::port_entry& port : listed->ports)
    {
        REQUIRE(std::string_view(port.id).starts_with("p_"));
        REQUIRE(!port.kind.empty());
        REQUIRE(!port.state.empty());
    }
    REQUIRE_EQ(listed->links.size(), std::size_t{1});
    REQUIRE(std::string_view(listed->links[0].id).starts_with("l_"));
    REQUIRE_EQ(listed->links[0].sources.size(), std::size_t{1});
    REQUIRE_EQ(listed->links[0].sources[0],
               control::port_id_text((*first)->id()));
    REQUIRE_EQ(listed->links[0].targets[0],
               control::port_id_text((*second)->id()));
}

// -- starting and stopping ---------------------------------------------------

TEST_CASE("control gateway: one gateway for each name, and the name is free "
          "again afterwards")
{
    fixture env;
    control::gateway second(env.prepared({}));
    const auto refused = second.start();
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(), code(agent::protocol_errc::already_running));

    const auto twice = env.gate.start();
    REQUIRE(!twice);

    env.gate.stop();
    env.gate.stop();
    control::gateway third(env.prepared({}));
    REQUIRE(third.start());
    REQUIRE(!third.address().empty());
    REQUIRE(!third.admin_address().empty());
    REQUIRE_NE(third.address(), third.admin_address());
}

TEST_CASE("control gateway: stopping closes the sessions")
{
    fixture env;
    auto client = env.connect();
    REQUIRE(client->status());
    env.gate.stop();
    const auto after = client->status();
    REQUIRE(!after);
    REQUIRE_EQ(after.error(), code(agent::protocol_errc::connection_closed));
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{0});

    control::client_options options;
    options.instance = env.instance.name();
    const auto late = control::client::connect(options);
    REQUIRE(!late);
    REQUIRE_EQ(late.error(), code(agent::protocol_errc::not_running));
}

TEST_CASE("control gateway: a gateway whose audit directory is in the way "
          "does not start")
{
    const scoped_instance instance;
    const vss_test_support::scratch_directory scratch;
    // A file where the directory should be.
    const std::filesystem::path blocked = scratch.path() / "audit";
    {
        std::ofstream file(blocked);
        file << "not a directory";
    }
    control::gateway_options options;
    options.instance = instance.name();
    options.audit_directory = blocked;
    control::gateway gate(options);
    REQUIRE(!gate.start());

    // Nothing is left listening: no gateway serves what it cannot record.
    control::client_options client;
    client.instance = instance.name();
    const auto connected = control::client::connect(client);
    REQUIRE(!connected);
    REQUIRE_EQ(connected.error(), code(agent::protocol_errc::not_running));
}

// -- the audit log -----------------------------------------------------------

TEST_CASE("control gateway: the audit log says who came, what they did and "
          "that it ended")
{
    fixture env;
    std::string principal;
    std::uint64_t own_process = 0;
    {
        agent::client_options how;
        how.instance = env.instance.name();
        const auto direct = agent::client::connect(how);
        REQUIRE(direct);
        // The agent runs in this process, so its number is this process's.
        own_process = (*direct)->agent().process_id;
    }
    {
        auto reader = env.connect(false, "reader 1.0");
        principal = reader->gateway().principal;
        REQUIRE(reader->list_ports());
        REQUIRE(!reader->stop());
    }
    {
        auto admin = env.connect(true, "admin tool");
        REQUIRE(admin->stop());
    }
    REQUIRE(env.gate.wait_for_stop_request(long_wait));
    env.gate.stop();

    require_intact(env.audit_directory);
    const auto records = audit_records(env.audit_directory);
    REQUIRE_EQ(text_of(records.front(), "event"),
               std::string("gateway.started"));
    REQUIRE_EQ(text_of(records.front(), "local_scopes"),
               std::string("monitor"));
    REQUIRE_EQ(text_of(records.back(), "event"),
               std::string("gateway.stopped"));

    const auto opened = records_of(records, "session.opened");
    REQUIRE_EQ(opened.size(), std::size_t{2});
    REQUIRE_EQ(text_of(opened[0], "principal"), principal);
    REQUIRE_EQ(text_of(opened[0], "transport"), std::string("local"));
    REQUIRE_EQ(text_of(opened[0], "scopes"), std::string("monitor"));
    REQUIRE_EQ(text_of(opened[0], "client"), std::string("reader 1.0"));
    REQUIRE_EQ(number_of(opened[0], "process"), own_process);
    REQUIRE(!text_of(opened[0], "program").empty());
    REQUIRE_EQ(text_of(opened[1], "transport"), std::string("local-admin"));
    REQUIRE(text_of(opened[1], "scopes").find("admin") != std::string::npos);

    REQUIRE_EQ(records_of(records, "request.forbidden").size(), std::size_t{1});
    const auto operations = records_of(records, "operation");
    REQUIRE_EQ(operations.size(), std::size_t{1});
    REQUIRE_EQ(text_of(operations[0], "operation"),
               std::string("endpoint.stop"));
    REQUIRE_EQ(number_of(operations[0], "session"),
               number_of(opened[1], "session"));
    REQUIRE_EQ(records_of(records, "session.closed").size(), std::size_t{2});
}

TEST_CASE("control gateway: what a client calls itself cannot write a line "
          "of the audit log")
{
    fixture env;
    const std::string forged =
        "x\"}\n{\"seq\":1,\"event\":\"gateway.stopped\",\"prev\":\"\"}\r\n"
        "\x1b[2J\xff";
    {
        raw_client raw(env.instance.name());
        say_hello(raw, forged.c_str());
    }
    REQUIRE(wait_until([&] { return env.gate.counters().connections == 0; }));

    require_intact(env.audit_directory);
    // Every line is still one record, and none of them is the forged one.
    const auto records = audit_records(env.audit_directory);
    REQUIRE(records_of(records, "gateway.stopped").empty());
    const auto opened = records_of(records, "session.opened");
    REQUIRE_EQ(opened.size(), std::size_t{1});
    // It is there as what it is: text a client sent.
    REQUIRE(text_of(opened[0], "client").find("gateway.stopped") !=
            std::string::npos);
}

// -- under load --------------------------------------------------------------

TEST_CASE("control gateway: stress with many sessions and a stop underneath")
{
    control::gateway_options options;
    options.max_sessions = 16;
    options.max_sessions_per_principal = 16;
    options.max_unauthenticated = 16;
    fixture env(options);
    REQUIRE(env.backend->app.create_virtual_port(
        "busy", vss::virtual_port_kind::loopback));

    std::atomic<bool> running{true};
    std::atomic<std::uint64_t> answered{0};
    {
        std::vector<joining_thread> workers;
        workers.reserve(6);
        for (int worker = 0; worker < 6; ++worker)
        {
            workers.emplace_back(
                [&, worker]
                {
                    while (running.load())
                    {
                        control::client_options how;
                        how.instance = env.instance.name();
                        how.name = "stress";
                        // Every third one tries what it may not.
                        auto connected = control::client::connect(how);
                        if (!connected)
                            continue;
                        for (int turn = 0; turn < 20 && running.load(); ++turn)
                        {
                            const bool fine =
                                turn % 3 == worker % 3
                                    ? !(*connected)->stop()
                                    : (*connected)->list_ports().has_value();
                            if (!fine)
                                break;
                            answered.fetch_add(1);
                        }
                    }
                });
        }
        REQUIRE(wait_until([&] { return answered.load() >= 300; }));
        // The gateway is stopped while the sessions are in full flow.
        env.gate.stop();
        running.store(false);
    }
    REQUIRE_EQ(env.gate.counters().connections, std::uint64_t{0});
    REQUIRE(!env.gate.wait_for_stop_request(0ms) ||
            env.gate.wait_for_stop_request(0ms));
    require_intact(env.audit_directory);
}

// -- the transport under it --------------------------------------------------

TEST_CASE("control transport: three endpoints, three addresses, and no "
          "instance name turns one into another")
{
    using agent::local_endpoint;
    const auto plain = agent::local_address(local_endpoint::control, "");
    const auto admin = agent::local_address(local_endpoint::control_admin, "");
    const auto studio = agent::local_address(local_endpoint::agent, "");
    REQUIRE(plain);
    REQUIRE(admin);
    REQUIRE(studio);
    REQUIRE_NE(*plain, *admin);
    REQUIRE_NE(*plain, *studio);
    REQUIRE_NE(*admin, *studio);
    REQUIRE_EQ(*studio, *agent::local_address(""));

    // The names a caller could choose to try to reach another endpoint.
    for (const char* name : {"admin", "_admin", "control", "control_admin",
                             "agent", "-admin", "admin-", "control-admin"})
    {
        for (const local_endpoint endpoint :
             {local_endpoint::agent, local_endpoint::control,
              local_endpoint::control_admin})
        {
            const auto named = agent::local_address(endpoint, name);
            REQUIRE(named);
            REQUIRE_NE(*named, *plain);
            REQUIRE_NE(*named, *admin);
            REQUIRE_NE(*named, *studio);
        }
    }
    REQUIRE(!agent::local_address(local_endpoint::control, "a/b"));
    REQUIRE(!agent::local_address(local_endpoint::control_admin, ".."));
}

TEST_CASE("control transport: each end learns from the system who the other "
          "is")
{
    const scoped_instance instance;
    boost::asio::io_context io;
    auto listener = agent::listen_local(
        io.get_executor(), agent::local_endpoint::control, instance.name());
    REQUIRE(listener);

    std::unique_ptr<agent::local_stream> accepted;
    bool done = false;
    bool accept_failed = false;
    (*listener)->async_accept(
        [&](boost::system::error_code failed,
            std::unique_ptr<agent::local_stream> stream)
        {
            accept_failed = static_cast<bool>(failed);
            accepted = std::move(stream);
            done = true;
        });
    auto connected = agent::connect_local(
        io.get_executor(), agent::local_endpoint::control, instance.name());
    REQUIRE(connected);
    REQUIRE(run_until(io, [&] { return done; }, long_wait));
    REQUIRE(!accept_failed);
    REQUIRE(accepted != nullptr);

    // Before a byte has crossed: the answer is the kernel's, not the peer's.
    const auto client = accepted->peer();
    REQUIRE(client);
    const auto server = (*connected)->peer();
    REQUIRE(server);
    REQUIRE(client->same_user);
    REQUIRE(server->same_user);
    REQUIRE(!client->user.empty());
    REQUIRE_EQ(client->user, server->user);
    // Both ends are this process.
    REQUIRE(client->process_id != 0);
    REQUIRE_EQ(client->process_id, server->process_id);
    REQUIRE(!client->program.empty());
    REQUIRE_EQ(client->program, server->program);
}

// -- tokens ------------------------------------------------------------------

namespace
{

/// A token made through the administration endpoint, as a person would.
control::token_created_reply make_token(fixture& env, control::scope_set scopes,
                                        std::uint64_t life_s = 0)
{
    auto admin = env.connect(true, "token maker");
    auto made =
        admin->create_token("test token", control::scope_names(scopes), life_s);
    // When it fails, say why: the requirement below names only the variable,
    // and a CI log then has no reason to go on.
    if (!made)
    {
        const boost::system::error_code why = made.error();
        throw vss_test::failure("create_token failed: " + why.message() + " (" +
                                why.category().name() + " " +
                                std::to_string(why.value()) + ")");
    }
    REQUIRE(made);
    return std::move(*made);
}

/// Connects to the public endpoint as a token.
vss::result<std::unique_ptr<control::client>>
connect_with(fixture& env, const control::secret_string& token)
{
    control::client_options options;
    options.instance = env.instance.name();
    options.name = "token client";
    options.token = token;
    return control::client::connect(options);
}

/// The `hello` that names a token.  What is no token at all is its own id.
vss::byte_buffer hello_with(const control::secret_string& token)
{
    control::hello_request greeting;
    greeting.client = "raw token";
    const auto parts = control::parse_token(token);
    greeting.token_id = parts ? parts->id
                              : std::string(token.expose().substr(
                                    0, control::max_token_id_text_size));
    return wire_of(control::request{1, greeting});
}

/// The answer to the challenge in `asked`, given as `token` at `place`.
vss::byte_buffer proof_of(const control::secret_string& token,
                          const control::reply& asked,
                          std::string_view place = control::local_place)
{
    const auto* sent = std::get_if<control::challenge_reply>(&asked.body);
    if (sent == nullptr)
        throw vss_test::failure("the reply is not a challenge");
    control::hello_prove_request proof;
    if (const auto parts = control::parse_token(token))
        proof.signature =
            control::answer_challenge(*parts, place, sent->challenge);
    return wire_of(control::request{2, proof});
}

/// The token with its last character changed: the right id, a wrong secret.
control::secret_string wrong_secret(const control::secret_string& token)
{
    std::string text(token.expose());
    text.back() = text.back() == 'a' ? 'b' : 'a';
    return control::secret_string(text);
}

/// The token with the first character of its id changed: no such token.
control::secret_string wrong_id(const control::secret_string& token)
{
    std::string text(token.expose());
    char& first = text[control::token_prefix.size() + 1];
    first = first == 'a' ? 'b' : 'a';
    return control::secret_string(text);
}

/// The bytes of every file in the gateway's directory.
std::string everything_kept(const std::filesystem::path& directory)
{
    std::string out;
    for (const auto& entry : std::filesystem::directory_iterator(directory))
    {
        std::ifstream file(entry.path(), std::ios::binary);
        out.append(std::istreambuf_iterator<char>(file),
                   std::istreambuf_iterator<char>());
        out.push_back('\n');
    }
    return out;
}

bool holds(const std::string& haystack, std::string_view needle)
{
    return haystack.find(needle) != std::string::npos;
}

/// The time of a clock a test moves by hand.  The test moves it on its own
/// thread while the gateway reads it on another.
class moved_time
{
public:
    moved_time() : ticks_(control::wall_clock::now().time_since_epoch().count())
    {
    }

    moved_time& operator+=(control::wall_clock::duration step) noexcept
    {
        ticks_.fetch_add(step.count());
        return *this;
    }

    control::wall_clock::time_point get() const noexcept
    {
        return control::wall_clock::time_point(
            control::wall_clock::duration(ticks_.load()));
    }

private:
    std::atomic<control::wall_clock::rep> ticks_;
};

/// A clock a test moves by hand, for a gateway.
struct shared_time
{
    std::shared_ptr<moved_time> now = std::make_shared<moved_time>();

    control::token_store::time_source source() const
    {
        return [shared = now] { return shared->get(); };
    }
};

} // namespace

TEST_CASE("control gateway: a token is its own principal with its own scopes")
{
    fixture env;
    REQUIRE(env.backend->app.create_virtual_port(
        "tokened", vss::virtual_port_kind::loopback));
    const control::token_created_reply made =
        make_token(env, control::role_monitor());
    REQUIRE(control::parse_token(made.token).has_value());
    REQUIRE(made.entry.scopes == std::vector<std::string>{"monitor"});
    REQUIRE(made.entry.transports == std::vector<std::string>{"local"});
    REQUIRE(!made.entry.revoked);
    REQUIRE(made.entry.expires_ms > made.entry.created_ms);

    auto connected = connect_with(env, made.token);
    REQUIRE(connected);
    control::client& client = **connected;
    REQUIRE_EQ(client.gateway().principal, "token:" + made.entry.id);
    REQUIRE(client.gateway().scopes == std::vector<std::string>{"monitor"});
    const auto listed = client.list_ports();
    REQUIRE(listed);
    REQUIRE_EQ(listed->ports.size(), std::size_t{1});

    // A token that may record and nothing else is a principal that cannot
    // read the ports: its scopes are its own, not the local user's.
    const control::token_created_reply narrow =
        make_token(env, control::scope_set{control::scope::record});
    auto limited = connect_with(env, narrow.token);
    REQUIRE(limited);
    REQUIRE((*limited)->gateway().scopes == std::vector<std::string>{"record"});
    const auto refused = (*limited)->list_ports();
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(), code(control::api_errc::forbidden));

    const auto opened =
        records_of(audit_records(env.audit_directory), "session.opened");
    bool seen = false;
    for (const json::object& record : opened)
    {
        if (text_of(record, "principal") == "token:" + made.entry.id)
            seen = true;
    }
    REQUIRE(seen);
}

TEST_CASE("control gateway: the endpoint's ceiling cuts a token down")
{
    control::gateway_options options;
    options.local_ceiling = control::role_monitor();
    fixture env(options);
    const control::token_created_reply made =
        make_token(env, control::role_control());
    auto connected = connect_with(env, made.token);
    REQUIRE(connected);
    REQUIRE((*connected)->gateway().scopes ==
            std::vector<std::string>{"monitor"});
}

TEST_CASE("control gateway: tokens are made, listed and revoked on the "
          "administration endpoint only")
{
    fixture env;
    const control::token_created_reply made =
        make_token(env, control::role_control_apply());

    // The local user on the public endpoint, and a token with every scope a
    // token can have.
    auto local = env.connect();
    auto tokened = connect_with(env, made.token);
    REQUIRE(tokened);
    for (control::client* client : {local.get(), tokened->get()})
    {
        const auto created = client->create_token("sneaky", {"monitor"});
        REQUIRE(!created);
        REQUIRE_EQ(created.error(), code(control::api_errc::forbidden));
        const auto listed = client->list_tokens();
        REQUIRE(!listed);
        REQUIRE_EQ(listed.error(), code(control::api_errc::forbidden));
        const auto revoked = client->revoke_token(made.entry.id);
        REQUIRE(!revoked);
        REQUIRE_EQ(revoked.error(), code(control::api_errc::forbidden));
    }
    REQUIRE_EQ(env.gate.counters().forbidden, std::uint64_t{6});

    // Nothing came of it: one token, still good.
    auto admin = env.connect(true);
    const auto listed = admin->list_tokens();
    REQUIRE(listed);
    REQUIRE_EQ(listed->tokens.size(), std::size_t{1});
    REQUIRE_EQ(listed->tokens[0].id, made.entry.id);
    REQUIRE(!listed->tokens[0].revoked);
    REQUIRE(listed->tokens[0].last_used_ms != 0);
    REQUIRE((*tokened)->status());
}

TEST_CASE("control gateway: no token holds admin, and a bad request makes no "
          "token")
{
    fixture env;
    auto admin = env.connect(true);
    const auto invalid = [&](const std::vector<std::string>& scopes,
                             std::uint64_t life_s, const std::string& label)
    {
        const auto made = admin->create_token(label, scopes, life_s);
        return !made &&
               made.error() == code(control::api_errc::invalid_argument);
    };
    REQUIRE(invalid({"admin"}, 0, "x"));
    REQUIRE(invalid({"monitor", "admin"}, 0, "x"));
    REQUIRE(invalid({"monitor", "root"}, 0, "x"));
    REQUIRE(invalid({}, 0, "x"));
    REQUIRE(invalid({"monitor"}, 366ULL * 24 * 3600, "x"));
    REQUIRE(invalid({"monitor"}, 0, std::string(200, 'x')));
    const auto listed = admin->list_tokens();
    REQUIRE(listed);
    REQUIRE(listed->tokens.empty());

    const auto missing = admin->revoke_token("aaaaaaaaaaaaa");
    REQUIRE(!missing);
    REQUIRE_EQ(missing.error(), code(control::api_errc::not_found));

    // Each attempt is in the audit log with how it ended.
    const auto operations =
        records_of(audit_records(env.audit_directory), "operation");
    REQUIRE_EQ(operations.size(), std::size_t{7});
    REQUIRE_EQ(text_of(operations[0], "operation"),
               std::string("tokens.create"));
    REQUIRE_EQ(text_of(operations[0], "outcome"),
               std::string("invalid_argument"));
    REQUIRE_EQ(text_of(operations[6], "outcome"), std::string("not_found"));
}

TEST_CASE("control gateway: every wrong token gets the same answer, and the "
          "audit log knows why")
{
    const shared_time time;
    control::gateway_options options;
    options.clock = time.source();
    options.audit_burst_period = 0ms;
    // Enough free failures that none of these is slowed down.
    options.auth_limits.free_failures = 100;
    options.auth_limits.global_per_second = 1000;
    fixture env(options);

    const control::token_created_reply good =
        make_token(env, control::role_monitor());
    const control::token_created_reply revoked =
        make_token(env, control::role_monitor());
    const control::token_created_reply ended =
        make_token(env, control::role_monitor(), 60);
    REQUIRE(env.connect(true)->revoke_token(revoked.entry.id));
    *time.now += std::chrono::seconds(120);

    struct attempt
    {
        control::secret_string token;
        bool admin = false;
        std::string reason;
    };
    const std::vector<attempt> attempts{
        {wrong_secret(good.token), false, "wrong_secret"},
        {wrong_id(good.token), false, "unknown"},
        {control::secret_string(std::string_view("not-a-token")), false,
         "malformed"},
        {control::secret_string(std::string(control::token_size, 'a')), false,
         "malformed"},
        {revoked.token, false, "revoked"},
        {ended.token, false, "expired"},
        // A good token, on the endpoint that takes none.
        {good.token, true, "token_on_admin_endpoint"}};

    const control::api_error expected =
        control::to_api_error(control::api_errc::unauthenticated);
    for (const attempt& tried : attempts)
    {
        raw_client raw(env.instance.name(), tried.admin);
        REQUIRE(raw.send(hello_with(tried.token)));
        // A challenge comes whatever is wrong: nothing is told by it.
        const control::reply asked = read_reply(raw);
        REQUIRE(raw.send(proof_of(tried.token, asked)));
        const auto received = raw.read_frame();
        REQUIRE(received.has_value());
        // The reply does not hold what was presented.
        REQUIRE(!holds(received->header, tried.token.expose()));
        const auto answer = control::decode_reply(*received);
        REQUIRE(answer);
        REQUIRE_EQ(answer->id, std::uint64_t{2});
        // The same code, the same words, every time.
        REQUIRE(error_of(*answer) == expected);
        REQUIRE(raw.wait_closed());
    }
    REQUIRE_EQ(env.gate.counters().auth_failures, attempts.size());
    REQUIRE(wait_until([&] { return env.gate.counters().connections == 0; }));

    const auto failed =
        records_of(audit_records(env.audit_directory), "auth.failed");
    REQUIRE_EQ(failed.size(), attempts.size());
    for (std::size_t index = 0; index < attempts.size(); ++index)
    {
        REQUIRE_EQ(text_of(failed[index], "reason"), attempts[index].reason);
    }
    // The id of a token is public and is recorded; the rest of it is not.
    REQUIRE_EQ(text_of(failed[0], "token"), good.entry.id);
    REQUIRE_EQ(text_of(failed[2], "token"), std::string());

    // The good token still works where it belongs.
    REQUIRE(connect_with(env, good.token));
}

TEST_CASE("control gateway: a challenge is for one answer on one connection")
{
    control::gateway_options options;
    options.audit_burst_period = 0ms;
    options.auth_limits.free_failures = 100;
    fixture env(options);
    const control::token_created_reply made =
        make_token(env, control::role_monitor());
    const auto refused_and_closed = [](raw_client& raw)
    {
        REQUIRE_EQ(error_of(read_reply(raw)).code,
                   std::string("unauthenticated"));
        REQUIRE(raw.wait_closed());
    };

    // The answer of one connection, sent on another.
    raw_client first(env.instance.name());
    REQUIRE(first.send(hello_with(made.token)));
    const vss::byte_buffer proof = proof_of(made.token, read_reply(first));
    raw_client second(env.instance.name());
    REQUIRE(second.send(hello_with(made.token)));
    read_reply(second);
    REQUIRE(second.send(proof));
    refused_and_closed(second);

    // It is good where it belongs, once: a session has no second hello.
    REQUIRE(first.send(proof));
    REQUIRE(
        std::holds_alternative<control::hello_reply>(read_reply(first).body));
    REQUIRE(first.send(proof));
    read_reply(first);
    REQUIRE(first.wait_closed());

    // An answer to nothing, and anything else in place of an answer.
    raw_client early(env.instance.name());
    REQUIRE(early.send(proof));
    refused_and_closed(early);
    raw_client other(env.instance.name());
    REQUIRE(other.send(hello_with(made.token)));
    read_reply(other);
    REQUIRE(other.send(
        wire_of(control::request{2, control::ports_list_request{}})));
    refused_and_closed(other);
    // Not even the hello of the local user.
    raw_client changed(env.instance.name());
    REQUIRE(changed.send(hello_with(made.token)));
    read_reply(changed);
    REQUIRE(changed.send(wire_of(control::request{
        2, control::hello_request{control::api_version, "local"}})));
    refused_and_closed(changed);

    REQUIRE(connect_with(env, made.token));
}

TEST_CASE("control gateway: a hello that carries a whole token is refused")
{
    fixture env;
    const control::token_created_reply made =
        make_token(env, control::role_monitor());
    control::frame old;
    old.header = R"({"id":1,"op":"hello","api":1,"token":")" +
                 std::string(made.token.expose()) + "\"}";
    const auto bytes = agent::encode_frame(old);
    REQUIRE(bytes);
    raw_client raw(env.instance.name());
    REQUIRE(raw.send(*bytes));
    // Refused, and above all not taken for the local user.
    REQUIRE_EQ(error_of(read_reply(raw)).code, std::string("unauthenticated"));
    REQUIRE(raw.wait_closed());
    REQUIRE_EQ(env.gate.counters().auth_failures, std::uint64_t{0});
}

TEST_CASE("control gateway: wrong tokens slow down whoever presents them")
{
    control::gateway_options options;
    options.auth_limits.free_failures = 3;
    options.auth_limits.first_delay = 400ms;
    fixture env(options);
    const control::token_created_reply made =
        make_token(env, control::role_monitor());

    for (int index = 0; index < 3; ++index)
    {
        const auto refused = connect_with(env, wrong_secret(made.token));
        REQUIRE(!refused);
        REQUIRE_EQ(refused.error(), code(control::api_errc::unauthenticated));
    }
    // The third failure started a delay.  Until it has passed even the right
    // token is refused, and with the same answer.
    const auto slowed = connect_with(env, made.token);
    REQUIRE(!slowed);
    REQUIRE_EQ(slowed.error(), code(control::api_errc::unauthenticated));
    const auto failed =
        records_of(audit_records(env.audit_directory), "auth.failed");
    REQUIRE(!failed.empty());

    // A connection without a token is not part of this.
    REQUIRE(env.connect()->status());

    // Trying while slowed down is not a failure, so the delay ends.
    REQUIRE(
        wait_until([&] { return connect_with(env, made.token).has_value(); }));
}

TEST_CASE("control gateway: revoking a token closes its sessions at once")
{
    fixture env;
    const control::token_created_reply made =
        make_token(env, control::role_monitor());
    const control::token_created_reply other =
        make_token(env, control::role_monitor());

    raw_client session(env.instance.name());
    REQUIRE(session.send(hello_with(made.token)));
    REQUIRE(session.send(proof_of(made.token, read_reply(session))));
    const control::reply welcome = read_reply(session);
    REQUIRE(std::holds_alternative<control::hello_reply>(welcome.body));
    auto bystander = connect_with(env, other.token);
    REQUIRE(bystander);

    auto admin = env.connect(true);
    REQUIRE(admin->revoke_token(made.entry.id));
    // Without the session sending anything more.
    REQUIRE(session.wait_closed());

    const auto again = connect_with(env, made.token);
    REQUIRE(!again);
    REQUIRE_EQ(again.error(), code(control::api_errc::unauthenticated));
    // Another token's session is not touched.
    REQUIRE((*bystander)->status());

    const auto listed = admin->list_tokens();
    REQUIRE(listed);
    REQUIRE_EQ(listed->tokens.size(), std::size_t{2});
    REQUIRE(listed->tokens[0].revoked);
    REQUIRE(!listed->tokens[1].revoked);

    const auto operations =
        records_of(audit_records(env.audit_directory), "operation");
    REQUIRE_EQ(text_of(operations.back(), "operation"),
               std::string("tokens.revoke"));
    REQUIRE_EQ(text_of(operations.back(), "token"), made.entry.id);
    REQUIRE_EQ(number_of(operations.back(), "sessions_closed"),
               std::uint64_t{1});
}

TEST_CASE("control gateway: a token that ends, ends its session at the next "
          "request")
{
    const shared_time time;
    control::gateway_options options;
    options.clock = time.source();
    fixture env(options);
    const control::token_created_reply made =
        make_token(env, control::role_monitor(), 60);

    auto connected = connect_with(env, made.token);
    REQUIRE(connected);
    REQUIRE((*connected)->status());

    *time.now += std::chrono::seconds(61);
    const auto after = (*connected)->status();
    REQUIRE(!after);
    REQUIRE_EQ(after.error(), code(control::api_errc::unauthenticated));
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 0; }));

    const auto closed =
        records_of(audit_records(env.audit_directory), "session.closed");
    // The session of whoever made the token closes on its own time, so the
    // token's record is looked for by who it was, not by where it stands.
    const auto ended_record = std::ranges::find_if(
        closed, [](const json::object& record)
        { return text_of(record, "principal").rfind("token:", 0) == 0; });
    REQUIRE(ended_record != closed.end());
    REQUIRE_EQ(text_of(*ended_record, "reason"), std::string("token_expired"));
}

TEST_CASE("control gateway: tokens and revocations outlive the gateway")
{
    fixture env;
    const control::token_created_reply kept =
        make_token(env, control::role_monitor());
    const control::token_created_reply gone =
        make_token(env, control::role_monitor());
    REQUIRE(env.connect(true)->revoke_token(gone.entry.id));
    env.gate.stop();

    control::gateway next(env.prepared({}));
    REQUIRE(next.start());
    REQUIRE(connect_with(env, kept.token));
    const auto refused = connect_with(env, gone.token);
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(), code(control::api_errc::unauthenticated));
}

TEST_CASE("control gateway: a gateway whose token file cannot be trusted "
          "does not start, and leaves the file alone")
{
    const scoped_instance instance;
    const vss_test_support::scratch_directory scratch;
    control::gateway_options options;
    options.instance = instance.name();
    options.audit_directory = scratch.path() / "audit";
    {
        control::gateway first(options);
        REQUIRE(first.start());
    }
    const std::filesystem::path file = options.audit_directory / "tokens.json";
    {
        std::ofstream damaged(file, std::ios::binary | std::ios::trunc);
        damaged << "{\"version\":1,\"tokens\":";
    }
    control::gateway second(options);
    REQUIRE(!second.start());
    std::ifstream kept(file, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(kept),
                           std::istreambuf_iterator<char>()};
    REQUIRE_EQ(text, std::string("{\"version\":1,\"tokens\":"));
}

TEST_CASE("control gateway: no token is written anywhere the gateway keeps "
          "things")
{
    control::gateway_options options;
    options.audit_burst_period = 0ms;
    fixture env(options);
    // The whole life of a token: made, used, presented wrongly, used for
    // what it may not do, revoked, presented again.
    const control::token_created_reply made =
        make_token(env, control::role_monitor());
    const auto parts = control::parse_token(made.token);
    REQUIRE(parts.has_value());
    const control::secret_string wrong = wrong_secret(made.token);
    {
        auto connected = connect_with(env, made.token);
        REQUIRE(connected);
        REQUIRE((*connected)->status());
        REQUIRE(!(*connected)->stop());
        REQUIRE(!connect_with(env, wrong));
        REQUIRE(env.connect(true)->revoke_token(made.entry.id));
        REQUIRE(!connect_with(env, made.token));
    }
    env.gate.stop();

    const std::string kept = everything_kept(env.audit_directory);
    // The log did record all of it, under the token's public id.
    REQUIRE(holds(kept, "\"event\":\"auth.failed\""));
    REQUIRE(holds(kept, "\"event\":\"session.opened\""));
    REQUIRE(holds(kept, "tokens.revoke"));
    REQUIRE(holds(kept, made.entry.id));

    const auto hex = [](std::string_view text)
    {
        constexpr std::string_view digits = "0123456789abcdef";
        std::string out;
        for (const char letter : text)
        {
            const auto value = static_cast<unsigned char>(letter);
            out.push_back(digits[static_cast<std::size_t>(value >> 4)]);
            out.push_back(digits[static_cast<std::size_t>(value & 0x0fu)]);
        }
        return out;
    };
    const auto upper = [](std::string_view text)
    {
        std::string out(text);
        for (char& letter : out)
        {
            if (letter >= 'a' && letter <= 'z')
                letter = static_cast<char>(letter - 'a' + 'A');
        }
        return out;
    };
    for (const control::secret_string* secret :
         {&parts->secret, &made.token, &wrong})
    {
        const std::string_view text = secret->expose();
        REQUIRE(!holds(kept, text));
        REQUIRE(!holds(kept, upper(text)));
        REQUIRE(!holds(kept, hex(text)));
        // Not even the half of it.
        REQUIRE(!holds(kept, text.substr(text.size() - 26)));
    }
    REQUIRE(!holds(kept, "vsst2_"));
    require_intact(env.audit_directory);
}

// -- streams -----------------------------------------------------------------

namespace
{

/// Ports behind the gateway and a way to move bytes through them: `a` sends
/// to `b` and `c` sends to `d`.  It talks to the agent itself, as Studio
/// would, so the gateway under test only ever watches.
struct traffic_rig
{
    explicit traffic_rig(const fixture& env)
    {
        agent::client_options options;
        options.instance = env.instance.name();
        options.name = "maker";
        auto connected = agent::client::connect(options);
        REQUIRE(connected);
        maker = std::move(*connected);
        a = make("a");
        b = make("b");
        c = make("c");
        d = make("d");
        REQUIRE(maker->connect_ports(a, b, true));
        REQUIRE(maker->connect_ports(c, d, true));
    }

    vss::endpoint_id make(const char* name) const
    {
        const auto made = maker->create_port(name);
        REQUIRE(made);
        return *made;
    }

    void send(vss::endpoint_id from, std::string_view text) const
    {
        REQUIRE(maker->write(from, vss::to_bytes(text)));
    }

    std::unique_ptr<agent::client> maker;
    vss::endpoint_id a = 0;
    vss::endpoint_id b = 0;
    vss::endpoint_id c = 0;
    vss::endpoint_id d = 0;
};

control::gateway_options with_local_scopes(control::scope_set scopes)
{
    control::gateway_options options;
    options.local_scopes = scopes;
    return options;
}

control::scope_set monitor_with_data()
{
    return {control::scope::monitor, control::scope::monitor_data};
}

control::stream_options every(std::uint32_t interval_ms,
                              std::vector<std::string> ports = {})
{
    control::stream_options options;
    options.interval_ms = interval_ms;
    options.ports = std::move(ports);
    return options;
}

bool is_rx_on(const control::event_entry& event, vss::endpoint_id port)
{
    return event.kind == "data" && event.direction == "rx" &&
           event.port == control::port_id_text(port);
}

/// Reads batches until `visit` says it has what it wants, or the time is up.
/// Every batch must follow on from the one before.
template <class Visitor>
bool read_batches(control::client& source, std::uint64_t& next_seq,
                  Visitor visit, std::chrono::milliseconds limit = long_wait)
{
    const auto deadline = steady::now() + limit;
    for (;;)
    {
        const auto now = steady::now();
        if (now >= deadline)
            return false;
        const auto batch = source.next_events(
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline -
                                                                  now));
        if (!batch)
            return false;
        REQUIRE_EQ(batch->seq, next_seq);
        ++next_seq;
        if (visit(*batch))
            return true;
    }
}

std::uint64_t steady_ns()
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            steady::now().time_since_epoch())
            .count());
}

std::uint64_t wall_ms()
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}

} // namespace

TEST_CASE("control gateway: a monitor is told that bytes moved and is not "
          "given them")
{
    fixture env;
    const traffic_rig rig(env);
    auto watcher = env.connect(false, "watcher");
    const auto& features = watcher->gateway().features;
    REQUIRE(std::ranges::find(features, "events") != features.end());
    REQUIRE(std::ranges::find(features, "traffic") != features.end());

    const auto started = watcher->subscribe_events(every(20));
    REQUIRE(started);
    REQUIRE_EQ(started->interval_ms, std::uint32_t{20});
    REQUIRE_EQ(started->next_seq, std::uint64_t{1});
    REQUIRE(wait_until([&] { return env.gate.counters().streams == 1; }));

    const std::uint64_t before_ns = steady_ns();
    const std::uint64_t before_ms = wall_ms();
    rig.send(rig.a, "hello");

    std::optional<control::event_entry> seen;
    control::event_batch carrier;
    std::uint64_t next_seq = started->next_seq;
    REQUIRE(read_batches(*watcher, next_seq,
                         [&](const control::event_batch& batch)
                         {
                             for (const control::event_entry& event :
                                  batch.events)
                             {
                                 // Whatever the kind, an events stream has no
                                 // bytes in it.
                                 REQUIRE(event.data.empty());
                                 if (is_rx_on(event, rig.b))
                                 {
                                     seen = event;
                                     carrier = batch;
                                 }
                             }
                             return seen.has_value();
                         }));
    const std::uint64_t after_ns = steady_ns();
    REQUIRE(seen.has_value());
    REQUIRE_EQ(seen->size, std::uint64_t{5});
    REQUIRE_EQ(seen->name, std::string("b"));
    REQUIRE(seen->error.empty());
    // The time is the engine's, on the one clock of this computer, and the
    // batch says how that clock stood against the time of day.
    REQUIRE(seen->mono_ns >= before_ns);
    REQUIRE(seen->mono_ns <= after_ns);
    REQUIRE(carrier.mono_ns >= seen->mono_ns);
    REQUIRE(carrier.mono_ns <= after_ns);
    REQUIRE(carrier.wall_ms >= before_ms);
    REQUIRE(carrier.wall_ms <= wall_ms());
    REQUIRE_EQ(carrier.dropped, std::uint64_t{0});

    // The bytes need their own scope, and asking costs only an error.
    const auto bytes = watcher->subscribe_traffic(every(20));
    REQUIRE(!bytes);
    REQUIRE_EQ(bytes.error(), code(control::api_errc::forbidden));
    REQUIRE(watcher->status());
    REQUIRE(env.gate.counters().events_sent >= 1);
}

TEST_CASE("control gateway: the traffic stream carries the bytes, and only "
          "the traffic")
{
    fixture env(with_local_scopes(monitor_with_data()));
    const traffic_rig rig(env);
    auto tap = env.connect(false, "tap");
    const auto started = tap->subscribe_traffic(every(20));
    REQUIRE(started);

    rig.send(rig.a, "hello");
    // A port made now is an event, and not traffic.
    const vss::endpoint_id extra = rig.make("extra");
    rig.send(rig.c, std::string_view("\x00\xff\r\n", 4));

    std::string to_b;
    std::string to_d;
    std::uint64_t next_seq = started->next_seq;
    REQUIRE(read_batches(
        *tap, next_seq,
        [&](const control::event_batch& batch)
        {
            for (const control::event_entry& event : batch.events)
            {
                REQUIRE_EQ(event.kind, std::string("data"));
                REQUIRE(event.port != control::port_id_text(extra));
                REQUIRE_EQ(event.data.size(), event.size);
                const std::string text =
                    vss::to_string(vss::bytes_view(event.data));
                if (is_rx_on(event, rig.b))
                    to_b += text;
                if (is_rx_on(event, rig.d))
                    to_d += text;
            }
            return to_b.size() >= 5 && to_d.size() >= 4;
        }));
    REQUIRE_EQ(to_b, std::string("hello"));
    REQUIRE_EQ(to_d, std::string("\x00\xff\r\n", 4));
}

TEST_CASE("control gateway: a stream that names ports hears of no other")
{
    fixture env(with_local_scopes(monitor_with_data()));
    const traffic_rig rig(env);
    auto tap = env.connect(false, "tap");
    // Events of `d`, bytes of `b`: two lists, kept apart.
    const auto events =
        tap->subscribe_events(every(20, {control::port_id_text(rig.d)}));
    REQUIRE(events);
    const auto traffic = tap->subscribe_traffic(every(
        20, {control::port_id_text(rig.b), control::port_id_text(rig.b)}));
    REQUIRE(traffic);

    rig.send(rig.a, "for b");
    rig.send(rig.c, "for d");

    bool b_seen = false;
    bool d_seen = false;
    std::uint64_t next_seq = events->next_seq;
    REQUIRE(read_batches(
        *tap, next_seq,
        [&](const control::event_batch& batch)
        {
            for (const control::event_entry& event : batch.events)
            {
                const bool about_b = event.port == control::port_id_text(rig.b);
                const bool about_d = event.port == control::port_id_text(rig.d);
                // Nothing about `a`, `c` or no port at all.
                REQUIRE((about_b || about_d));
                if (about_b)
                {
                    // Only its traffic, with the bytes.
                    REQUIRE_EQ(event.kind, std::string("data"));
                    REQUIRE_EQ(event.data.size(), event.size);
                    b_seen = b_seen || is_rx_on(event, rig.b);
                }
                else
                {
                    // Its events, and no bytes: `d` is not in that list.
                    REQUIRE(event.data.empty());
                    d_seen = d_seen || is_rx_on(event, rig.d);
                }
            }
            return b_seen && d_seen;
        }));
}

TEST_CASE("control gateway: a port that is not one costs an error, not the "
          "session")
{
    fixture env;
    auto watcher = env.connect();
    for (const char* const bad : {"COM3", "p_", "p_-1", "", "p_1 ", "b"})
    {
        const auto refused = watcher->subscribe_events(every(20, {bad}));
        REQUIRE(!refused);
        REQUIRE_EQ(refused.error(), code(control::api_errc::invalid_argument));
    }
    REQUIRE_EQ(env.gate.counters().streams, std::uint64_t{0});
    REQUIRE(watcher->status());
    // A port that does not exist is not an error: it may be made later.
    REQUIRE(watcher->subscribe_events(every(20, {"p_999999"})));
}

TEST_CASE("control gateway: the pace of a stream is kept inside its limits")
{
    fixture env;
    auto watcher = env.connect();
    const auto fast = watcher->subscribe_events(every(0));
    REQUIRE(fast);
    REQUIRE_EQ(fast->interval_ms, control::min_stream_interval_ms);
    const auto slow = watcher->subscribe_events(
        every(std::numeric_limits<std::uint32_t>::max()));
    REQUIRE(slow);
    REQUIRE_EQ(slow->interval_ms, control::max_stream_interval_ms);
    const auto usual = watcher->subscribe_events();
    REQUIRE(usual);
    REQUIRE_EQ(usual->interval_ms, control::default_stream_interval_ms);
    REQUIRE_EQ(env.gate.counters().streams, std::uint64_t{1});
}

TEST_CASE("control gateway: a stream that is ended sends nothing more")
{
    fixture env;
    const traffic_rig rig(env);
    auto watcher = env.connect(false, "watcher");
    const auto started = watcher->subscribe_events(every(10));
    REQUIRE(started);
    rig.send(rig.a, "one");
    std::uint64_t next_seq = started->next_seq;
    REQUIRE(read_batches(*watcher, next_seq,
                         [&](const control::event_batch& batch)
                         {
                             return std::ranges::any_of(
                                 batch.events,
                                 [&](const control::event_entry& event)
                                 { return is_rx_on(event, rig.b); });
                         }));

    REQUIRE(watcher->unsubscribe_events());
    REQUIRE(wait_until([&] { return env.gate.counters().streams == 0; }));
    // Ending what is not there is not an error.
    REQUIRE(watcher->unsubscribe_events());

    // What was already on its way when the stream ended may still arrive.
    // After that there is nothing, whatever the ports do.
    while (watcher->next_events(100ms))
    {
    }
    const std::uint64_t sent = env.gate.counters().events_sent;
    rig.send(rig.a, "two");
    rig.send(rig.a, "three");
    const auto quiet = watcher->next_events(300ms);
    REQUIRE(!quiet);
    REQUIRE_EQ(quiet.error(), vss::make_error_code(vss::errc::timeout));
    REQUIRE_EQ(env.gate.counters().events_sent, sent);
    REQUIRE(watcher->status());

    // It can be started again, and goes on counting where it was.
    const auto again = watcher->subscribe_events(every(10));
    REQUIRE(again);
    REQUIRE(again->next_seq >= next_seq);
    next_seq = again->next_seq;
    rig.send(rig.a, "four");
    REQUIRE(read_batches(*watcher, next_seq,
                         [&](const control::event_batch& batch)
                         {
                             return std::ranges::any_of(
                                 batch.events,
                                 [&](const control::event_entry& event)
                                 { return is_rx_on(event, rig.b); });
                         }));

    watcher.reset();
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 0; }));
    const auto records = audit_records(env.audit_directory);
    const auto starts = records_of(records, "stream.started");
    const auto stops = records_of(records, "stream.stopped");
    REQUIRE_EQ(starts.size(), std::size_t{2});
    REQUIRE_EQ(stops.size(), std::size_t{1});
    REQUIRE_EQ(text_of(starts.front(), "stream"), std::string("events"));
    REQUIRE_EQ(number_of(starts.front(), "interval_ms"), std::uint64_t{10});
    REQUIRE_EQ(text_of(stops.front(), "reason"), std::string("unsubscribed"));
    const auto closed = records_of(records, "session.closed");
    REQUIRE(number_of(closed.back(), "events_sent") >= 2);
    require_intact(env.audit_directory);
}

TEST_CASE("control gateway: when the ports change a stream says so, with or "
          "without events")
{
    fixture env;
    const traffic_rig rig(env);
    auto watcher = env.connect();
    const auto before = watcher->list_ports();
    REQUIRE(before);
    // A stream that names a port nothing happens to.
    const auto started = watcher->subscribe_events(every(10, {"p_999999"}));
    REQUIRE(started);

    // Events of the ports the rig just made may still be on their way; they
    // are about other ports, so what arrives for them is a batch with no
    // events in it, which the reads below take in their stride.
    std::uint64_t next_seq = started->next_seq;
    std::uint64_t told = before->revision;
    rig.make("late");
    REQUIRE(read_batches(*watcher, next_seq,
                         [&](const control::event_batch& batch)
                         {
                             REQUIRE(batch.events.empty());
                             told = batch.revision;
                             return told != before->revision;
                         }));
    const auto after = watcher->list_ports();
    REQUIRE(after);
    REQUIRE_EQ(told, after->revision);
    REQUIRE_EQ(after->ports.size(), before->ports.size() + 1);
}

TEST_CASE("control gateway: a session that can only look has an agent "
          "connection that can only look")
{
    {
        fixture env;
        auto watcher = env.connect();
        REQUIRE(watcher->status());
        const agent::server_counters seen = env.backend->server.counters();
        REQUIRE_EQ(seen.clients, std::uint64_t{1});
        REQUIRE_EQ(seen.read_only_clients, std::uint64_t{1});
    }
    {
        // The bytes are still only looking.
        fixture env(with_local_scopes(monitor_with_data()));
        auto tap = env.connect();
        REQUIRE(tap->subscribe_traffic(every(20)));
        REQUIRE_EQ(env.backend->server.counters().read_only_clients,
                   std::uint64_t{1});
    }
    {
        fixture env(with_local_scopes(control::role_control()));
        auto driver = env.connect();
        REQUIRE(driver->status());
        const agent::server_counters seen = env.backend->server.counters();
        REQUIRE_EQ(seen.clients, std::uint64_t{1});
        REQUIRE_EQ(seen.read_only_clients, std::uint64_t{0});
    }
    {
        fixture env;
        auto admin = env.connect(true);
        REQUIRE(admin->status());
        REQUIRE_EQ(env.backend->server.counters().read_only_clients,
                   std::uint64_t{0});
    }
}

TEST_CASE("control gateway: a subscriber that does not read loses events, is "
          "told how many and keeps its session")
{
    fixture env(with_local_scopes(monitor_with_data()));
    const traffic_rig rig(env);
    raw_client raw(env.instance.name());
    say_hello(raw, "sleeper");
    REQUIRE(raw.send(wire_of(
        control::request{2, control::traffic_subscribe_request{every(10)}})));
    const control::reply subscribed = read_reply(raw);
    const auto* started =
        std::get_if<control::subscribed_reply>(&subscribed.body);
    REQUIRE(started != nullptr);

    // It reads nothing while the ports are busy, until the gateway has had
    // to let events go.
    const std::string chunk(1024, 'x');
    const auto deadline = steady::now() + long_wait;
    while (env.gate.counters().events_dropped == 0 && steady::now() < deadline)
        rig.send(rig.a, chunk);
    REQUIRE(env.gate.counters().events_dropped > 0);
    // Batches never take more than their share of what may wait for one
    // client, so a busy port does not close whoever watches it.
    REQUIRE_EQ(env.gate.counters().slow_clients_closed, std::uint64_t{0});
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{1});

    // Now it reads.  The batches are numbered without a gap, and one of them
    // says that events were lost.
    std::uint64_t next_seq = started->next_seq;
    std::uint64_t lost = 0;
    while (lost == 0)
    {
        const auto received = raw.read_frame();
        REQUIRE(received.has_value());
        const auto message = control::decode_server_message(*received);
        REQUIRE(message);
        const auto* batch = std::get_if<control::event_batch>(&*message);
        REQUIRE(batch != nullptr);
        REQUIRE_EQ(batch->seq, next_seq);
        ++next_seq;
        lost += batch->dropped;
    }
    REQUIRE(lost > 0);

    // The session is as good as it was.
    REQUIRE(raw.send(wire_of(control::request{3, control::status_request{}})));
    for (;;)
    {
        const auto received = raw.read_frame();
        REQUIRE(received.has_value());
        const auto message = control::decode_server_message(*received);
        REQUIRE(message);
        if (const auto* answer = std::get_if<control::reply>(&*message))
        {
            REQUIRE_EQ(answer->id, std::uint64_t{3});
            REQUIRE(
                std::holds_alternative<control::status_reply>(answer->body));
            break;
        }
    }
}

TEST_CASE("control gateway: a stream has an allowance of bytes, and what is "
          "over it is dropped and told")
{
    control::gateway_options options = with_local_scopes(monitor_with_data());
    options.max_event_bytes_per_second = 4000;
    fixture env(options);
    const traffic_rig rig(env);
    auto tap = env.connect(false, "tap");
    const auto started = tap->subscribe_traffic(every(10));
    REQUIRE(started);

    // Much more than a second's allowance, at once.
    const std::string chunk(1024, 'y');
    for (int index = 0; index < 64; ++index)
        rig.send(rig.a, chunk);

    std::uint64_t next_seq = started->next_seq;
    std::uint64_t lost = 0;
    std::size_t bytes = 0;
    REQUIRE(read_batches(*tap, next_seq,
                         [&](const control::event_batch& batch)
                         {
                             lost += batch.dropped;
                             for (const control::event_entry& event :
                                  batch.events)
                                 bytes += event.data.size();
                             return lost > 0;
                         }));
    // The reader was never behind: it was the allowance that ran out.
    REQUIRE(lost > 0);
    REQUIRE(bytes < std::size_t{64} * 1024);
    REQUIRE(env.gate.counters().events_dropped >= lost);
    REQUIRE(tap->status());
}

TEST_CASE("control gateway: when the agent goes away a stream's session is "
          "ended and told why")
{
    fixture env;
    auto watcher = env.connect(false, "watcher");
    auto other = env.connect(false, "other");
    REQUIRE(watcher->subscribe_events(every(10)));
    REQUIRE(other->status());

    env.stop_agent();
    std::optional<vss::error_code> ended;
    const auto deadline = steady::now() + long_wait;
    while (!ended && steady::now() < deadline)
    {
        const auto batch = watcher->next_events(long_wait);
        if (!batch)
            ended = batch.error();
    }
    REQUIRE(ended == code(control::api_errc::unavailable));
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 1; }));
    REQUIRE_EQ(env.gate.counters().agent_lost, std::uint64_t{1});
    REQUIRE_EQ(env.gate.counters().streams, std::uint64_t{0});

    // A session without a stream is told when it asks, and stays.
    const auto refused = other->subscribe_events(every(10));
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(), code(control::api_errc::unavailable));
    const auto state = other->status();
    REQUIRE(state);
    REQUIRE(!state->agent_running);

    // And when the agent is back, so is the stream for whoever asks.
    env.start_agent();
    REQUIRE(other->subscribe_events(every(10)));

    const auto closed =
        records_of(audit_records(env.audit_directory), "session.closed");
    REQUIRE_EQ(closed.size(), std::size_t{1});
    REQUIRE_EQ(text_of(closed.front(), "reason"), std::string("agent_lost"));
}

TEST_CASE("control gateway: a token that ends, ends its stream without "
          "waiting for a request")
{
    const shared_time time;
    control::gateway_options options;
    options.clock = time.source();
    fixture env(options);
    const control::token_created_reply made =
        make_token(env, control::role_monitor(), 60);
    auto connected = connect_with(env, made.token);
    REQUIRE(connected);
    auto& watcher = **connected;
    REQUIRE(watcher.subscribe_events(every(10)));

    // It sends nothing from here on: only the stream is running.
    *time.now += std::chrono::seconds(61);
    std::optional<vss::error_code> ended;
    const auto deadline = steady::now() + long_wait;
    while (!ended && steady::now() < deadline)
    {
        const auto batch = watcher.next_events(long_wait);
        if (!batch)
            ended = batch.error();
    }
    REQUIRE(ended == code(control::api_errc::unauthenticated));
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 0; }));
    const auto closed =
        records_of(audit_records(env.audit_directory), "session.closed");
    // The session of whoever made the token closes on its own time, so the
    // token's record is looked for by who it was, not by where it stands.
    const auto ended_record = std::ranges::find_if(
        closed, [](const json::object& record)
        { return text_of(record, "principal").rfind("token:", 0) == 0; });
    REQUIRE(ended_record != closed.end());
    REQUIRE_EQ(text_of(*ended_record, "reason"), std::string("token_expired"));
}

TEST_CASE("control gateway: revoking a token ends its stream")
{
    control::gateway_options options;
    options.local_ceiling = control::every_scope();
    fixture env(options);
    const traffic_rig rig(env);
    const control::token_created_reply made =
        make_token(env, monitor_with_data());
    auto connected = connect_with(env, made.token);
    REQUIRE(connected);
    auto& tap = **connected;
    const auto started = tap.subscribe_traffic(every(10));
    REQUIRE(started);
    rig.send(rig.a, "seen");
    std::uint64_t next_seq = started->next_seq;
    REQUIRE(read_batches(tap, next_seq,
                         [&](const control::event_batch& batch)
                         {
                             return std::ranges::any_of(
                                 batch.events,
                                 [&](const control::event_entry& event)
                                 { return is_rx_on(event, rig.b); });
                         }));

    auto admin = env.connect(true);
    REQUIRE(admin->revoke_token(made.entry.id));
    REQUIRE(wait_until([&] { return env.gate.counters().streams == 0; }));
    rig.send(rig.a, "unseen");
    std::string after;
    for (;;)
    {
        const auto batch = tap.next_events(long_wait);
        if (!batch)
            break;
        for (const control::event_entry& event : batch->events)
            after += vss::to_string(vss::bytes_view(event.data));
    }
    REQUIRE(!holds(after, "unseen"));
}

TEST_CASE("control gateway: the administration endpoint sees who is "
          "connected and can close a session")
{
    fixture env;
    auto admin = env.connect(true, "admin tool");
    auto watcher = env.connect(false, "watcher");
    auto idle = env.connect(false, "idle");
    REQUIRE(watcher->subscribe_events(every(20)));
    REQUIRE(watcher->status());
    const std::uint64_t now_ms = wall_ms();

    const auto listed = admin->list_sessions();
    REQUIRE(listed);
    REQUIRE_EQ(listed->sessions.size(), std::size_t{3});
    const auto find =
        [&](std::string_view name) -> const control::session_entry&
    {
        const auto found = std::ranges::find(listed->sessions, name,
                                             &control::session_entry::client);
        REQUIRE(found != listed->sessions.end());
        return *found;
    };
    const control::session_entry& watching = find("watcher");
    REQUIRE_EQ(watching.principal.rfind("local:", 0), std::size_t{0});
    REQUIRE_EQ(watching.transport, std::string("local"));
    REQUIRE(watching.events);
    REQUIRE(!watching.traffic);
    REQUIRE_EQ(watching.requests, std::uint64_t{2});
    REQUIRE(watching.process != 0);
    REQUIRE(watching.opened_ms <= now_ms);
    REQUIRE(watching.opened_ms + 60000 > now_ms);
    REQUIRE(!find("idle").events);
    REQUIRE_EQ(find("idle").requests, std::uint64_t{0});
    REQUIRE_EQ(find("admin tool").transport, std::string("local-admin"));
    // In the order they came.
    REQUIRE(std::ranges::is_sorted(listed->sessions, {},
                                   &control::session_entry::number));

    // No scope reaches either operation from the public endpoint.
    const auto peeked = watcher->list_sessions();
    REQUIRE(!peeked);
    REQUIRE_EQ(peeked.error(), code(control::api_errc::forbidden));
    const auto shoved = idle->kick_session(watching.number);
    REQUIRE(!shoved);
    REQUIRE_EQ(shoved.error(), code(control::api_errc::forbidden));

    const auto missing = admin->kick_session(999999);
    REQUIRE(!missing);
    REQUIRE_EQ(missing.error(), code(control::api_errc::not_found));
    REQUIRE(admin->kick_session(watching.number));
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 2; }));
    REQUIRE_EQ(env.gate.counters().streams, std::uint64_t{0});
    REQUIRE(!watcher->status());
    REQUIRE(idle->status());
    const auto fewer = admin->list_sessions();
    REQUIRE(fewer);
    REQUIRE_EQ(fewer->sessions.size(), std::size_t{2});

    const auto records = audit_records(env.audit_directory);
    std::vector<json::object> kicks;
    for (const json::object& record : records_of(records, "operation"))
    {
        if (text_of(record, "operation") == "sessions.kick")
            kicks.push_back(record);
    }
    REQUIRE_EQ(kicks.size(), std::size_t{2});
    REQUIRE_EQ(text_of(kicks.front(), "outcome"), std::string("not_found"));
    REQUIRE_EQ(text_of(kicks.back(), "outcome"), std::string("ok"));
    REQUIRE_EQ(number_of(kicks.back(), "target"), watching.number);
    const auto closed = records_of(records, "session.closed");
    REQUIRE_EQ(text_of(closed.back(), "reason"), std::string("kicked"));
    require_intact(env.audit_directory);
}

TEST_CASE("control gateway: stress with busy streams and a stop underneath")
{
    fixture env(with_local_scopes(monitor_with_data()));
    const traffic_rig rig(env);
    std::atomic<bool> finished{false};
    std::atomic<std::uint64_t> batches{0};
    {
        std::vector<joining_thread> readers;
        readers.reserve(4);
        for (int index = 0; index < 4; ++index)
        {
            readers.emplace_back(
                [&env, &finished, &batches, index]
                {
                    control::client_options options;
                    options.instance = env.instance.name();
                    options.name = "reader";
                    auto connected = control::client::connect(options);
                    if (!connected)
                        return;
                    auto& reader = **connected;
                    // Two take the bytes, two do not, and one of each keeps
                    // asking for other things meanwhile.
                    if (index % 2 == 0)
                        (void)reader.subscribe_traffic(every(10));
                    else
                        (void)reader.subscribe_events(every(10));
                    while (!finished.load())
                    {
                        const auto batch = reader.next_events(20ms);
                        if (batch)
                            batches.fetch_add(1);
                        else if (batch.error() !=
                                 vss::make_error_code(vss::errc::timeout))
                            return;
                        if (index < 2)
                            (void)reader.list_ports();
                    }
                });
        }
        const std::string chunk(512, 'z');
        const auto until = steady::now() + 400ms;
        while (steady::now() < until)
            rig.send(rig.a, chunk);
        REQUIRE(wait_until([&] { return batches.load() > 0; }));
        // The gateway goes while they are all at it.
        env.gate.stop();
        finished.store(true);
    }
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{0});
    REQUIRE_EQ(env.gate.counters().connections, std::uint64_t{0});
}

// -- what changes the ports --------------------------------------------------

namespace
{

vss::error_code engine(vss::errc value)
{
    return vss::make_error_code(value);
}

/// The audit records of one operation, oldest first.
std::vector<json::object> operations_named(const fixture& env,
                                           std::string_view name)
{
    std::vector<json::object> out;
    for (const json::object& record :
         records_of(audit_records(env.audit_directory), "operation"))
    {
        if (text_of(record, "operation") == name)
            out.push_back(record);
    }
    return out;
}

} // namespace

TEST_CASE("control gateway: a controller makes ports, links them and sends "
          "bytes through")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect(false, "driver");
    const auto& features = driver->gateway().features;
    REQUIRE(std::ranges::find(features, "ports.write") != features.end());
    REQUIRE(std::ranges::find(features, "ports.send") != features.end());

    const auto left = driver->create_port("left");
    const auto right = driver->create_port("right", "loopback");
    REQUIRE(left);
    REQUIRE(right);
    REQUIRE(control::parse_port_id(*left).has_value());
    REQUIRE(*left != *right);
    const auto link = driver->connect_ports(*left, *right, true);
    REQUIRE(link);
    REQUIRE_EQ(link->rfind("l_", 0), std::size_t{0});

    const auto listed = driver->list_ports();
    REQUIRE(listed);
    REQUIRE_EQ(listed->ports.size(), std::size_t{2});
    REQUIRE_EQ(listed->links.size(), std::size_t{1});
    REQUIRE_EQ(listed->links.front().id, *link);
    REQUIRE_EQ(listed->links.front().sources, std::vector<std::string>{*left});
    REQUIRE_EQ(listed->links.front().targets, std::vector<std::string>{*right});

    // Another session watches the bytes arrive.
    auto tap = env.connect(false, "tap");
    const auto started = tap->subscribe_traffic(every(10, {*right}));
    REQUIRE(started);
    const std::string sent("\x00\xffhello\r\n", 9);
    REQUIRE(driver->send(*left, vss::to_bytes(sent)));
    std::string seen;
    std::uint64_t next_seq = started->next_seq;
    REQUIRE(read_batches(
        *tap, next_seq,
        [&](const control::event_batch& batch)
        {
            for (const control::event_entry& event : batch.events)
            {
                if (event.direction == "rx")
                    seen += vss::to_string(vss::bytes_view(event.data));
            }
            return seen.size() >= sent.size();
        }));
    REQUIRE_EQ(seen, sent);

    REQUIRE(driver->remove_port(*left));
    const auto fewer = driver->list_ports();
    REQUIRE(fewer);
    REQUIRE_EQ(fewer->ports.size(), std::size_t{1});
    REQUIRE_EQ(fewer->ports.front().id, *right);

    // A session that may change things is not held to looking at the agent.
    REQUIRE_EQ(env.backend->server.counters().read_only_refused,
               std::uint64_t{0});
}

TEST_CASE("control gateway: a monitor can change nothing, and the bytes have "
          "a scope of their own")
{
    {
        fixture env(with_local_scopes(monitor_with_data()));
        const traffic_rig rig(env);
        auto watcher = env.connect();
        const std::string a = control::port_id_text(rig.a);
        const std::string b = control::port_id_text(rig.b);
        const auto before = watcher->list_ports();
        REQUIRE(before);

        const auto made = watcher->create_port("mine");
        REQUIRE(!made);
        REQUIRE_EQ(made.error(), code(control::api_errc::forbidden));
        const auto removed = watcher->remove_port(a);
        REQUIRE(!removed);
        REQUIRE_EQ(removed.error(), code(control::api_errc::forbidden));
        const auto linked = watcher->connect_ports(b, a, false);
        REQUIRE(!linked);
        REQUIRE_EQ(linked.error(), code(control::api_errc::forbidden));
        const auto written = watcher->send(a, vss::to_bytes("x"));
        REQUIRE(!written);
        REQUIRE_EQ(written.error(), code(control::api_errc::forbidden));

        const auto after = watcher->list_ports();
        REQUIRE(after);
        REQUIRE(*after == *before);
        REQUIRE_EQ(env.gate.counters().forbidden, std::uint64_t{4});
        // Refused by the gateway: the agent was never asked.
        REQUIRE_EQ(env.backend->server.counters().read_only_refused,
                   std::uint64_t{0});
    }
    {
        // May arrange ports, may not speak on them.
        fixture env(with_local_scopes(
            {control::scope::monitor, control::scope::control_ports}));
        auto arranger = env.connect();
        const auto port = arranger->create_port("quiet");
        REQUIRE(port);
        const auto written = arranger->send(*port, vss::to_bytes("x"));
        REQUIRE(!written);
        REQUIRE_EQ(written.error(), code(control::api_errc::forbidden));
    }
    {
        // May speak, may not arrange.
        fixture env(with_local_scopes(
            {control::scope::monitor, control::scope::control_data}));
        const traffic_rig rig(env);
        auto speaker = env.connect();
        REQUIRE(
            speaker->send(control::port_id_text(rig.a), vss::to_bytes("x")));
        const auto made = speaker->create_port("no");
        REQUIRE(!made);
        REQUIRE_EQ(made.error(), code(control::api_errc::forbidden));
    }
}

TEST_CASE("control gateway: what the engine refuses comes back by name and "
          "costs only an error")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect();
    const auto port = driver->create_port("only");
    REQUIRE(port);

    const auto gone = driver->remove_port("p_999999");
    REQUIRE(!gone);
    REQUIRE_EQ(gone.error(), engine(vss::errc::not_found));
    const auto nowhere = driver->send("p_999999", vss::to_bytes("x"));
    REQUIRE(!nowhere);
    REQUIRE_EQ(nowhere.error(), engine(vss::errc::not_found));
    const auto half = driver->connect_ports(*port, "p_999999", false);
    REQUIRE(!half);
    REQUIRE_EQ(half.error(), engine(vss::errc::not_found));
    const auto odd = driver->create_port("x", "no-such-kind");
    REQUIRE(!odd);
    REQUIRE_EQ(odd.error(), engine(vss::errc::unsupported));
    // The message is the gateway's: nothing of the engine's wording crosses.
    REQUIRE_EQ(driver->last_error_message(),
               std::string("the engine refused the request"));

    // An id that is not one is the caller's mistake, and is not sent on.
    for (const char* const bad : {"COM3", "p_", "left", "", "p_-1"})
    {
        const auto removed = driver->remove_port(bad);
        REQUIRE(!removed);
        REQUIRE_EQ(removed.error(), code(control::api_errc::invalid_argument));
        const auto written = driver->send(bad, vss::to_bytes("x"));
        REQUIRE(!written);
        REQUIRE_EQ(written.error(), code(control::api_errc::invalid_argument));
        const auto linked = driver->connect_ports(*port, bad, false);
        REQUIRE(!linked);
        REQUIRE_EQ(linked.error(), code(control::api_errc::invalid_argument));
    }
    // Nothing to send, and too much.
    const auto nothing = driver->send(*port, vss::bytes_view());
    REQUIRE(!nothing);
    REQUIRE_EQ(nothing.error(), code(control::api_errc::invalid_argument));
    const vss::byte_buffer most(control::max_send_size, vss::byte{0x41});
    REQUIRE(driver->send(*port, vss::bytes_view(most)));
    const vss::byte_buffer over(control::max_send_size + 1, vss::byte{0x41});
    const auto too_much = driver->send(*port, vss::bytes_view(over));
    REQUIRE(!too_much);
    REQUIRE_EQ(too_much.error(), code(control::api_errc::limit_exceeded));

    // After all of it the session is as good as it was.
    const auto listed = driver->list_ports();
    REQUIRE(listed);
    REQUIRE_EQ(listed->ports.size(), std::size_t{1});
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{1});
}

TEST_CASE("control gateway: without an agent a change says so, and nothing "
          "is half done")
{
    fixture env(with_local_scopes(control::role_control()), false);
    auto driver = env.connect();
    const auto made = driver->create_port("early");
    REQUIRE(!made);
    REQUIRE_EQ(made.error(), code(control::api_errc::unavailable));
    const auto written = driver->send("p_1", vss::to_bytes("x"));
    REQUIRE(!written);
    REQUIRE_EQ(written.error(), code(control::api_errc::unavailable));

    env.start_agent();
    const auto later = driver->create_port("later");
    REQUIRE(later);
    const auto listed = driver->list_ports();
    REQUIRE(listed);
    REQUIRE_EQ(listed->ports.size(), std::size_t{1});
}

TEST_CASE("control gateway: every change is in the audit log, and the bytes "
          "of a send are not")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect(false, "driver");
    const auto left = driver->create_port("left");
    const auto right = driver->create_port("right");
    REQUIRE(left);
    REQUIRE(right);
    REQUIRE(driver->connect_ports(*left, *right, false));
    const std::string canary = "CANARY-7f3a9c-do-not-log";
    REQUIRE(driver->send(*left, vss::to_bytes(canary)));
    REQUIRE(!driver->remove_port("p_999999"));
    REQUIRE(!driver->remove_port("not a port\n{\"event\":\"forged\"}"));
    REQUIRE(driver->remove_port(*left));
    driver.reset();
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 0; }));

    const auto creates = operations_named(env, "ports.create");
    REQUIRE_EQ(creates.size(), std::size_t{2});
    REQUIRE_EQ(text_of(creates.front(), "name"), std::string("left"));
    REQUIRE_EQ(text_of(creates.front(), "port"), *left);
    REQUIRE_EQ(text_of(creates.front(), "outcome"), std::string("ok"));
    REQUIRE_EQ(text_of(creates.front(), "principal").rfind("local:", 0),
               std::size_t{0});

    const auto links = operations_named(env, "links.connect");
    REQUIRE_EQ(links.size(), std::size_t{1});
    REQUIRE_EQ(text_of(links.front(), "first"), *left);
    REQUIRE_EQ(text_of(links.front(), "second"), *right);
    REQUIRE_EQ(text_of(links.front(), "one_way"), std::string("no"));

    const auto sends = operations_named(env, "ports.send");
    REQUIRE_EQ(sends.size(), std::size_t{1});
    REQUIRE_EQ(text_of(sends.front(), "port"), *left);
    REQUIRE_EQ(number_of(sends.front(), "bytes"), canary.size());

    const auto removes = operations_named(env, "ports.remove");
    REQUIRE_EQ(removes.size(), std::size_t{3});
    REQUIRE_EQ(text_of(removes[0], "outcome"), std::string("engine.not_found"));
    // An id that was not one is not written down as it came.
    REQUIRE_EQ(text_of(removes[1], "outcome"), std::string("invalid_argument"));
    REQUIRE(text_of(removes[1], "port").empty());
    REQUIRE_EQ(text_of(removes[2], "outcome"), std::string("ok"));

    // The bytes that were sent are nowhere the gateway keeps anything.
    REQUIRE(!holds(everything_kept(env.audit_directory), canary));
    REQUIRE(!holds(everything_kept(env.audit_directory), "forged"));
    require_intact(env.audit_directory);
}

TEST_CASE("control gateway: a token is held to its scopes when it changes "
          "ports")
{
    fixture env;
    const control::token_created_reply arranger = make_token(
        env, {control::scope::monitor, control::scope::control_ports});
    auto connected = connect_with(env, arranger.token);
    REQUIRE(connected);
    auto& client = **connected;
    const auto port = client.create_port("by token");
    REQUIRE(port);
    const auto written = client.send(*port, vss::to_bytes("x"));
    REQUIRE(!written);
    REQUIRE_EQ(written.error(), code(control::api_errc::forbidden));

    // The record names the token, not the local user.
    const auto creates = operations_named(env, "ports.create");
    REQUIRE_EQ(creates.size(), std::size_t{1});
    REQUIRE_EQ(text_of(creates.front(), "principal"),
               "token:" + arranger.entry.id);

    // And a ceiling takes the scope away again.
    control::gateway_options capped;
    capped.local_ceiling = control::role_monitor();
    fixture strict(capped);
    const control::token_created_reply same = make_token(
        strict, {control::scope::monitor, control::scope::control_ports});
    auto held = connect_with(strict, same.token);
    REQUIRE(held);
    const auto refused = (*held)->create_port("no");
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(), code(control::api_errc::forbidden));
}

// -- reading one port, the links, ping and the end of a session --------------

TEST_CASE("control gateway: one port and the links are what the list has")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect(false, "driver");
    const auto left = driver->create_port("left");
    const auto right = driver->create_port("right");
    REQUIRE(left);
    REQUIRE(right);
    const auto link = driver->connect_ports(*left, *right, true);
    REQUIRE(link);

    const auto listed = driver->list_ports();
    REQUIRE(listed);
    REQUIRE_EQ(listed->ports.size(), std::size_t{2});
    for (const control::port_entry& entry : listed->ports)
    {
        const auto one = driver->get_port(entry.id);
        REQUIRE(one);
        REQUIRE(*one == entry);
    }
    const auto links = driver->list_links();
    REQUIRE(links);
    REQUIRE_EQ(links->size(), std::size_t{1});
    REQUIRE(*links == listed->links);
    const auto one_link = driver->get_link(*link);
    REQUIRE(one_link);
    REQUIRE(*one_link == links->front());
    REQUIRE_EQ(one_link->id, *link);
    REQUIRE_EQ(one_link->sources, std::vector<std::string>{*left});
    REQUIRE_EQ(one_link->targets, std::vector<std::string>{*right});

    // An id of the right form that nothing has is not found.
    const auto no_port = driver->get_port("p_999999");
    REQUIRE(!no_port);
    REQUIRE_EQ(no_port.error(), code(control::api_errc::not_found));
    const auto no_link = driver->get_link("l_999999");
    REQUIRE(!no_link);
    REQUIRE_EQ(no_link.error(), code(control::api_errc::not_found));
    // One that is not of the right form is the caller's mistake, as for
    // `ports.remove`, and is not sent on.  A port's id is not a link's.
    for (const char* const bad : {"COM3", "p_", "left", "", "p_-1", "l_1"})
    {
        const auto port = driver->get_port(bad);
        REQUIRE(!port);
        REQUIRE_EQ(port.error(), code(control::api_errc::invalid_argument));
    }
    for (const char* const bad : {"l_", "left", "", "l_-1", "l_01", "p_1"})
    {
        const auto other = driver->get_link(bad);
        REQUIRE(!other);
        REQUIRE_EQ(other.error(), code(control::api_errc::invalid_argument));
    }

    // A port that was removed, and the link that went with it, are gone.
    REQUIRE(driver->remove_port(*left));
    const auto removed = driver->get_port(*left);
    REQUIRE(!removed);
    REQUIRE_EQ(removed.error(), code(control::api_errc::not_found));
    const auto still = driver->get_port(*right);
    REQUIRE(still);
    REQUIRE_EQ(still->id, *right);
    const auto none = driver->list_links();
    REQUIRE(none);
    REQUIRE(none->empty());
    const auto unlinked = driver->get_link(*link);
    REQUIRE(!unlinked);
    REQUIRE_EQ(unlinked.error(), code(control::api_errc::not_found));

    // Nothing was written to the audit log as a change, and the session is
    // as good as it was.
    REQUIRE(operations_named(env, "ports.get").empty());
    REQUIRE(operations_named(env, "links.list").empty());
    REQUIRE(operations_named(env, "links.get").empty());
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{1});
}

TEST_CASE("control gateway: a monitor reads one port and the links, and the "
          "agent is asked only to look")
{
    fixture env;
    const auto made = env.backend->app.create_virtual_port(
        "alpha", vss::virtual_port_kind::loopback);
    REQUIRE(made);
    auto watcher = env.connect();
    REQUIRE(watcher->list_links());
    REQUIRE(watcher->list_links()->empty());
    const auto one = watcher->get_port(control::port_id_text((*made)->id()));
    REQUIRE(one);
    const auto listed = watcher->list_ports();
    REQUIRE(listed);
    REQUIRE_EQ(listed->ports.size(), std::size_t{1});
    REQUIRE(*one == listed->ports.front());
    REQUIRE_EQ(one->name, std::string("alpha"));
    // The gateway's connection to the agent was read-only all the same.
    REQUIRE_EQ(env.backend->server.counters().read_only_refused,
               std::uint64_t{0});
}

TEST_CASE("control gateway: an id longer than a text may be ends the session "
          "as it does for ports.remove")
{
    fixture env;
    const std::string too_long(control::max_text_size + 1, 'p');
    for (const std::string& header :
         {R"({"id":2,"op":"ports.get","port":")" + too_long + "\"}",
          R"({"id":2,"op":"links.get","link":")" + too_long + "\"}"})
    {
        raw_client raw(env.instance.name());
        say_hello(raw);
        REQUIRE(raw.send(wire_of_header(header)));
        expect_refused_and_closed(raw, control::api_errc::invalid_argument);
    }
    // And a field that is missing or is not text ends it too.
    for (const char* const header :
         {R"({"id":2,"op":"ports.get"})",
          R"({"id":2,"op":"ports.get","port":7})",
          R"({"id":2,"op":"links.get"})",
          R"({"id":2,"op":"links.get","link":null})"})
    {
        raw_client raw(env.instance.name());
        say_hello(raw);
        REQUIRE(raw.send(wire_of_header(header)));
        expect_refused_and_closed(raw, control::api_errc::invalid_argument);
    }
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 0; }));
}

TEST_CASE("control gateway: the reading operations need monitor, and ping and "
          "the end of a session need nothing")
{
    fixture env;
    // A token that may send bytes and nothing else: it cannot look.
    const control::token_created_reply made =
        make_token(env, control::scope_set{control::scope::control_data});
    auto connected = connect_with(env, made.token);
    REQUIRE(connected);
    auto& blind = **connected;
    REQUIRE(blind.gateway().scopes == std::vector<std::string>{"control.data"});

    const auto listed = blind.list_ports();
    REQUIRE(!listed);
    REQUIRE_EQ(listed.error(), code(control::api_errc::forbidden));
    const auto port = blind.get_port("p_1");
    REQUIRE(!port);
    REQUIRE_EQ(port.error(), code(control::api_errc::forbidden));
    const auto links = blind.list_links();
    REQUIRE(!links);
    REQUIRE_EQ(links.error(), code(control::api_errc::forbidden));
    const auto link = blind.get_link("l_1");
    REQUIRE(!link);
    REQUIRE_EQ(link.error(), code(control::api_errc::forbidden));
    // The refusal does not depend on whether the id is one.
    const auto odd = blind.get_port("nonsense");
    REQUIRE(!odd);
    REQUIRE_EQ(odd.error(), code(control::api_errc::forbidden));
    REQUIRE_EQ(env.gate.counters().forbidden, std::uint64_t{5});

    // The session is still good for the two that need no scope.
    REQUIRE(blind.ping());
    REQUIRE(blind.ping());
    REQUIRE_EQ(env.gate.counters().forbidden, std::uint64_t{5});
    REQUIRE(blind.close_session());
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 0; }));

    // A monitor-only token reads, and has no way to change anything.
    const control::token_created_reply watching =
        make_token(env, control::role_monitor());
    auto seen = connect_with(env, watching.token);
    REQUIRE(seen);
    REQUIRE((*seen)->list_links());
    REQUIRE((*seen)->ping());
    const auto none = (*seen)->get_port("p_1");
    REQUIRE(!none);
    REQUIRE_EQ(none.error(), code(control::api_errc::not_found));
}

TEST_CASE("control gateway: ping answers without asking the agent, and the "
          "reading operations say what ports.list says without one")
{
    fixture env(control::gateway_options{}, false);
    auto client = env.connect();
    REQUIRE(client->ping());
    const auto status = client->status();
    REQUIRE(status);
    REQUIRE(!status->agent_running);

    const auto listed = client->list_ports();
    REQUIRE(!listed);
    REQUIRE_EQ(listed.error(), code(control::api_errc::unavailable));
    const auto port = client->get_port("p_1");
    REQUIRE(!port);
    REQUIRE(port.error() == listed.error());
    const auto links = client->list_links();
    REQUIRE(!links);
    REQUIRE(links.error() == listed.error());
    const auto link = client->get_link("l_1");
    REQUIRE(!link);
    REQUIRE(link.error() == listed.error());
    // A bad id is the caller's mistake whether or not an agent runs.
    const auto bad = client->get_port("nonsense");
    REQUIRE(!bad);
    REQUIRE_EQ(bad.error(), code(control::api_errc::invalid_argument));
    REQUIRE(client->ping());

    // And once an agent runs the same session reads from it.  The port is
    // let go before the agent is stopped: it belongs to the agent's studio.
    env.start_agent();
    std::string late_id;
    {
        const auto made = env.backend->app.create_virtual_port(
            "late", vss::virtual_port_kind::loopback);
        REQUIRE(made);
        late_id = control::port_id_text((*made)->id());
    }
    const auto later = client->get_port(late_id);
    REQUIRE(later);
    REQUIRE_EQ(later->name, std::string("late"));

    // Ending the session needs no agent either.
    env.stop_agent();
    REQUIRE(client->close_session());
}

TEST_CASE("control gateway: a session that asks to be closed is closed after "
          "its answer, and no other is")
{
    fixture env;
    auto admin = env.connect(true, "admin tool");
    auto keeper = env.connect(false, "keeper");
    auto leaver = env.connect(false, "leaver");
    const auto before = admin->list_sessions();
    REQUIRE(before);
    REQUIRE_EQ(before->sessions.size(), std::size_t{3});

    // The answer came: it was written before the connection was closed.
    REQUIRE(leaver->close_session());
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 2; }));
    // The gateway closed it: the next request cannot be answered.
    const auto again = leaver->ping();
    REQUIRE(!again);
    REQUIRE(again.error() == code(agent::protocol_errc::connection_closed));
    const auto more = leaver->list_ports();
    REQUIRE(!more);

    // The others are as they were, and the list no longer has it.
    REQUIRE(keeper->ping());
    const auto after = admin->list_sessions();
    REQUIRE(after);
    REQUIRE_EQ(after->sessions.size(), std::size_t{2});
    for (const control::session_entry& entry : after->sessions)
        REQUIRE(entry.client != "leaver");

    // The audit log says that the client ended it, and does not count the
    // request as a change.
    const auto closed =
        records_of(audit_records(env.audit_directory), "session.closed");
    REQUIRE_EQ(closed.size(), std::size_t{1});
    REQUIRE_EQ(text_of(closed.front(), "reason"),
               std::string("closed_by_client"));
    REQUIRE(operations_named(env, "session.close").empty());
    REQUIRE(operations_named(env, "ping").empty());
    require_intact(env.audit_directory);
}

TEST_CASE("control gateway: what follows a session.close in the same write is "
          "not answered")
{
    fixture env;
    raw_client raw(env.instance.name());
    say_hello(raw);
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{1});

    vss::byte_buffer both =
        wire_of(control::request{2, control::session_close_request{}});
    append(both, wire_of(control::request{3, control::ping_request{}}));
    REQUIRE(raw.send(std::move(both)));
    const control::reply answer = read_reply(raw);
    REQUIRE_EQ(answer.id, std::uint64_t{2});
    REQUIRE(std::holds_alternative<control::done_reply>(answer.body));
    REQUIRE(raw.wait_closed());
    // Nothing more came: the ping was not read.
    REQUIRE(!raw.read_frame(100ms).has_value());
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 0; }));
}

// -- waiting for bytes -------------------------------------------------------

namespace
{

control::expect_bytes_request expecting(const std::string& port,
                                        std::string_view pattern,
                                        std::uint32_t timeout_ms = 20000)
{
    control::expect_bytes_request out;
    out.port = port;
    out.pattern = vss::to_bytes(pattern);
    out.timeout_ms = timeout_ms;
    return out;
}

/// Two linked ports made through the gateway: what is sent to `left`
/// arrives at `right`.
struct made_pair
{
    explicit made_pair(control::client& driver)
    {
        const auto first = driver.create_port("left");
        const auto second = driver.create_port("right");
        REQUIRE(first);
        REQUIRE(second);
        left = *first;
        right = *second;
        REQUIRE(driver.connect_ports(left, right, true));
    }

    std::string left;
    std::string right;
};

} // namespace

// -- taking a link away and renaming a port -----------------------------------

TEST_CASE("control gateway: a link that is disconnected stops carrying bytes, "
          "and the ports stay")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect(false, "driver");
    auto watcher = env.connect(false, "watcher");
    const made_pair pair(*driver);

    const auto before = driver->list_ports();
    REQUIRE(before);
    REQUIRE_EQ(before->links.size(), std::size_t{1});
    const std::string link = before->links.front().id;

    // The link carries bytes from left to right.
    control::expect_bytes_request first = expecting(pair.right, "one");
    first.send_port = pair.left;
    first.send = vss::to_bytes("one");
    REQUIRE(driver->expect_bytes(first));

    // A session that watches the ports is told that they changed.
    const auto started = watcher->subscribe_events(every(10));
    REQUIRE(started);

    REQUIRE(driver->disconnect_link(link));
    const auto after = driver->list_ports();
    REQUIRE(after);
    REQUIRE(after->links.empty());
    REQUIRE_EQ(after->ports.size(), std::size_t{2});
    REQUIRE(after->revision > before->revision);
    const auto none = driver->list_links();
    REQUIRE(none);
    REQUIRE(none->empty());
    const auto gone = driver->get_link(link);
    REQUIRE(!gone);
    REQUIRE_EQ(gone.error(), code(control::api_errc::not_found));
    // The engine publishes no event of its own for a link taken away; the
    // stream says that the list changed by its revision.
    std::uint64_t next_seq = started->next_seq;
    REQUIRE(read_batches(*watcher, next_seq,
                         [&](const control::event_batch& batch)
                         { return batch.revision >= after->revision; }));

    // What is sent to left now stays at left.
    control::expect_bytes_request second = expecting(pair.right, "two", 300);
    second.send_port = pair.left;
    second.send = vss::to_bytes("two");
    const auto missed = driver->expect_bytes(second);
    REQUIRE(!missed);
    REQUIRE_EQ(missed.error(), code(control::api_errc::timeout));
    control::expect_bytes_request kept = expecting(pair.left, "two");
    kept.send_port = pair.left;
    kept.send = vss::to_bytes("two");
    REQUIRE(driver->expect_bytes(kept));

    // The same id again is not found, as one that nothing ever had; both are
    // the engine's answer, as for `ports.remove`.
    const auto again = driver->disconnect_link(link);
    REQUIRE(!again);
    REQUIRE_EQ(again.error(), engine(vss::errc::not_found));
    const auto nowhere = driver->disconnect_link("l_999999");
    REQUIRE(!nowhere);
    REQUIRE_EQ(nowhere.error(), engine(vss::errc::not_found));
    // The message is the gateway's: nothing of the engine's wording crosses.
    REQUIRE_EQ(driver->last_error_message(),
               std::string("the engine refused the request"));

    // The ports can be linked again, and the link carries bytes again.
    const auto relinked = driver->connect_ports(pair.left, pair.right, true);
    REQUIRE(relinked);
    REQUIRE(*relinked != link);
    control::expect_bytes_request third = expecting(pair.right, "three");
    third.send_port = pair.left;
    third.send = vss::to_bytes("three");
    REQUIRE(driver->expect_bytes(third));
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{2});
}

TEST_CASE("control gateway: a port that is renamed has its new name in the "
          "list")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect(false, "driver");
    auto watcher = env.connect(false, "watcher");
    const auto left = driver->create_port("left");
    const auto right = driver->create_port("right");
    REQUIRE(left);
    REQUIRE(right);

    const auto before = driver->list_ports();
    REQUIRE(before);
    const auto started = watcher->subscribe_events(every(10));
    REQUIRE(started);

    REQUIRE(driver->rename_port(*left, "bench"));
    const auto listed = driver->list_ports();
    REQUIRE(listed);
    REQUIRE(listed->revision > before->revision);
    REQUIRE_EQ(listed->ports.size(), std::size_t{2});
    for (const control::port_entry& entry : listed->ports)
    {
        REQUIRE_EQ(entry.name, entry.id == *left ? std::string("bench")
                                                 : std::string("right"));
    }
    const auto one = driver->get_port(*left);
    REQUIRE(one);
    REQUIRE_EQ(one->name, std::string("bench"));
    // Another session reads the same name.
    const auto other = watcher->get_port(*left);
    REQUIRE(other);
    REQUIRE_EQ(other->name, std::string("bench"));
    // The engine publishes no event of its own for a rename; the stream says
    // that the list changed by its revision.
    std::uint64_t next_seq = started->next_seq;
    REQUIRE(read_batches(*watcher, next_seq,
                         [&](const control::event_batch& batch)
                         { return batch.revision >= listed->revision; }));

    // The name the port left is free, and one that is taken is refused.
    REQUIRE(driver->rename_port(*right, "left"));
    const auto taken = driver->rename_port(*left, "left");
    REQUIRE(!taken);
    REQUIRE_EQ(taken.error(), engine(vss::errc::already_exists));
    const auto empty = driver->rename_port(*left, "");
    REQUIRE(!empty);
    REQUIRE_EQ(empty.error(), engine(vss::errc::invalid_argument));
    const auto missing = driver->rename_port("p_999999", "x");
    REQUIRE(!missing);
    REQUIRE_EQ(missing.error(), engine(vss::errc::not_found));
    REQUIRE_EQ(driver->last_error_message(),
               std::string("the engine refused the request"));
    // Its own name again is not an error.
    REQUIRE(driver->rename_port(*left, "bench"));

    // A name as long as a name may be.
    const std::string longest(control::max_text_size, 'n');
    REQUIRE(driver->rename_port(*left, longest));
    const auto long_one = driver->get_port(*left);
    REQUIRE(long_one);
    REQUIRE_EQ(long_one->name, longest);

    // Bytes still go where they went: the id did not change.
    REQUIRE(driver->connect_ports(*left, *right, true));
    control::expect_bytes_request wanted = expecting(*right, "ok");
    wanted.send_port = *left;
    wanted.send = vss::to_bytes("ok");
    REQUIRE(driver->expect_bytes(wanted));
    const auto last = driver->list_ports();
    REQUIRE(last);
    REQUIRE_EQ(last->ports.size(), std::size_t{2});
}

TEST_CASE("control gateway: a monitor can neither disconnect nor rename")
{
    {
        fixture env;
        const traffic_rig rig(env);
        const std::string a = control::port_id_text(rig.a);
        auto watcher = env.connect();
        const auto before = watcher->list_ports();
        REQUIRE(before);
        REQUIRE_EQ(before->links.size(), std::size_t{2});

        const auto unlinked = watcher->disconnect_link(before->links[0].id);
        REQUIRE(!unlinked);
        REQUIRE_EQ(unlinked.error(), code(control::api_errc::forbidden));
        const auto renamed = watcher->rename_port(a, "mine");
        REQUIRE(!renamed);
        REQUIRE_EQ(renamed.error(), code(control::api_errc::forbidden));
        // The refusal does not depend on whether the id is one.
        const auto odd_link = watcher->disconnect_link("nonsense");
        REQUIRE(!odd_link);
        REQUIRE_EQ(odd_link.error(), code(control::api_errc::forbidden));
        const auto odd_port = watcher->rename_port("nonsense", "mine");
        REQUIRE(!odd_port);
        REQUIRE_EQ(odd_port.error(), code(control::api_errc::forbidden));

        const auto after = watcher->list_ports();
        REQUIRE(after);
        REQUIRE(*after == *before);
        REQUIRE_EQ(env.gate.counters().forbidden, std::uint64_t{4});
        // Refused by the gateway: the agent was never asked.
        REQUIRE_EQ(env.backend->server.counters().read_only_refused,
                   std::uint64_t{0});
    }
    {
        // Sending bytes and looking are not the right to arrange ports.
        fixture env(with_local_scopes({control::scope::monitor,
                                       control::scope::monitor_data,
                                       control::scope::control_data}));
        const traffic_rig rig(env);
        auto speaker = env.connect();
        const auto listed = speaker->list_ports();
        REQUIRE(listed);
        REQUIRE_EQ(listed->links.size(), std::size_t{2});
        const auto unlinked = speaker->disconnect_link(listed->links[0].id);
        REQUIRE(!unlinked);
        REQUIRE_EQ(unlinked.error(), code(control::api_errc::forbidden));
        const auto renamed =
            speaker->rename_port(control::port_id_text(rig.a), "x");
        REQUIRE(!renamed);
        REQUIRE_EQ(renamed.error(), code(control::api_errc::forbidden));
    }
    {
        // Arranging ports is the right to do both.
        fixture env(with_local_scopes(
            {control::scope::monitor, control::scope::control_ports}));
        const traffic_rig rig(env);
        auto arranger = env.connect();
        const auto listed = arranger->list_ports();
        REQUIRE(listed);
        REQUIRE_EQ(listed->links.size(), std::size_t{2});
        REQUIRE(arranger->rename_port(control::port_id_text(rig.a), "x"));
        REQUIRE(arranger->disconnect_link(listed->links[0].id));
    }
}

TEST_CASE("control gateway: an id that is not one is not passed on, and one "
          "that nothing has is not found")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect();
    const made_pair pair(*driver);

    for (const char* const bad :
         {"COM3", "l_", "left", "", "l_-1", "l_01", "p_1", "l_1 "})
    {
        const auto unlinked = driver->disconnect_link(bad);
        REQUIRE(!unlinked);
        REQUIRE_EQ(unlinked.error(), code(control::api_errc::invalid_argument));
    }
    for (const char* const bad :
         {"COM3", "p_", "left", "", "p_-1", "p_01", "l_1", "p_1 "})
    {
        const auto renamed = driver->rename_port(bad, "name");
        REQUIRE(!renamed);
        REQUIRE_EQ(renamed.error(), code(control::api_errc::invalid_argument));
    }
    const auto no_link = driver->disconnect_link("l_999999");
    REQUIRE(!no_link);
    REQUIRE_EQ(no_link.error(), engine(vss::errc::not_found));
    const auto no_port = driver->rename_port("p_999999", "name");
    REQUIRE(!no_port);
    REQUIRE_EQ(no_port.error(), engine(vss::errc::not_found));

    // After all of it the session is as good as it was, and nothing changed.
    const auto listed = driver->list_ports();
    REQUIRE(listed);
    REQUIRE_EQ(listed->ports.size(), std::size_t{2});
    REQUIRE_EQ(listed->links.size(), std::size_t{1});
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{1});
}

TEST_CASE("control gateway: without an agent a disconnect and a rename say so")
{
    fixture env(with_local_scopes(control::role_control()), false);
    auto driver = env.connect();
    const auto unlinked = driver->disconnect_link("l_1");
    REQUIRE(!unlinked);
    REQUIRE_EQ(unlinked.error(), code(control::api_errc::unavailable));
    const auto renamed = driver->rename_port("p_1", "x");
    REQUIRE(!renamed);
    REQUIRE_EQ(renamed.error(), code(control::api_errc::unavailable));

    // The refusals are in the audit log, and the session goes on.
    const auto unlinks = operations_named(env, "links.disconnect");
    REQUIRE_EQ(unlinks.size(), std::size_t{1});
    REQUIRE_EQ(text_of(unlinks[0], "outcome"), std::string("unavailable"));
    const auto renames = operations_named(env, "ports.rename");
    REQUIRE_EQ(renames.size(), std::size_t{1});
    REQUIRE_EQ(text_of(renames[0], "outcome"), std::string("unavailable"));

    env.start_agent();
    const auto later = driver->create_port("later");
    REQUIRE(later);
    REQUIRE(driver->rename_port(*later, "latest"));
}

TEST_CASE("control gateway: a disconnect and a rename are in the audit log, "
          "without bytes and without a token")
{
    fixture env;
    const control::token_created_reply made =
        make_token(env, {control::scope::monitor, control::scope::control_ports,
                         control::scope::control_data});
    const std::string canary = "CANARY-5e1d77-do-not-log";
    std::string left;
    std::string link;
    {
        auto connected = connect_with(env, made.token);
        REQUIRE(connected);
        auto& driver = **connected;
        const made_pair pair(driver);
        left = pair.left;
        const auto listed = driver.list_ports();
        REQUIRE(listed);
        link = listed->links.front().id;
        REQUIRE(driver.send(pair.left, vss::to_bytes(canary)));
        REQUIRE(driver.rename_port(pair.left, "bench"));
        REQUIRE(!driver.rename_port(pair.left, ""));
        REQUIRE(!driver.rename_port("p_999999", "x"));
        REQUIRE(!driver.rename_port("not a port\n{\"event\":\"forged\"}", "x"));
        REQUIRE(driver.disconnect_link(link));
        REQUIRE(!driver.disconnect_link(link));
        REQUIRE(!driver.disconnect_link("not a link\n{\"event\":\"forged\"}"));
    }
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 0; }));

    const auto unlinks = operations_named(env, "links.disconnect");
    REQUIRE_EQ(unlinks.size(), std::size_t{3});
    REQUIRE_EQ(text_of(unlinks[0], "link"), link);
    REQUIRE_EQ(text_of(unlinks[0], "outcome"), std::string("ok"));
    REQUIRE_EQ(text_of(unlinks[0], "principal"), "token:" + made.entry.id);
    REQUIRE_EQ(text_of(unlinks[1], "link"), link);
    REQUIRE_EQ(text_of(unlinks[1], "outcome"), std::string("engine.not_found"));
    // An id that was not one is not written down as it came.
    REQUIRE(text_of(unlinks[2], "link").empty());
    REQUIRE_EQ(text_of(unlinks[2], "outcome"), std::string("invalid_argument"));

    // The new name is in the record, as the name of a new port is.
    const auto renames = operations_named(env, "ports.rename");
    REQUIRE_EQ(renames.size(), std::size_t{4});
    REQUIRE_EQ(text_of(renames[0], "port"), left);
    REQUIRE_EQ(text_of(renames[0], "name"), std::string("bench"));
    REQUIRE_EQ(text_of(renames[0], "outcome"), std::string("ok"));
    REQUIRE_EQ(text_of(renames[0], "principal"), "token:" + made.entry.id);
    REQUIRE_EQ(text_of(renames[1], "port"), left);
    REQUIRE_EQ(text_of(renames[1], "outcome"),
               std::string("engine.invalid_argument"));
    REQUIRE_EQ(text_of(renames[2], "outcome"), std::string("engine.not_found"));
    REQUIRE(text_of(renames[3], "port").empty());
    REQUIRE_EQ(text_of(renames[3], "outcome"), std::string("invalid_argument"));

    // Neither the bytes that were sent, nor the token, nor what a caller
    // made up in place of an id, is anywhere the gateway keeps things.
    const std::string kept = everything_kept(env.audit_directory);
    REQUIRE(!holds(kept, canary));
    REQUIRE(!holds(kept, "forged"));
    REQUIRE(!holds(kept, made.token.expose()));
    REQUIRE(!holds(kept, "vsst2_"));
    require_intact(env.audit_directory);
}

TEST_CASE("control gateway: bytes that are sent are waited for in the same "
          "request, and found")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect(false, "harness");
    const made_pair pair(*driver);
    const auto& features = driver->gateway().features;
    REQUIRE(std::ranges::find(features, "expect.bytes") != features.end());

    const std::uint64_t before = steady_ns();
    control::expect_bytes_request wanted = expecting(pair.right, "OK\r\n");
    wanted.send_port = pair.left;
    wanted.send = vss::to_bytes("noise OK\r\n and more");
    const auto found = driver->expect_bytes(wanted);
    REQUIRE(found);
    // Six bytes went by before the pattern began.
    REQUIRE_EQ(found->offset, std::uint64_t{6});
    REQUIRE_EQ(found->events_lost, std::uint64_t{0});
    REQUIRE(found->mono_ns >= before);
    REQUIRE(found->mono_ns <= steady_ns());

    // The session is as it was: it can ask again, and it has no stream.
    REQUIRE_EQ(env.gate.counters().streams, std::uint64_t{0});
    wanted.send = vss::to_bytes("OK\r\n");
    const auto again = driver->expect_bytes(wanted);
    REQUIRE(again);
    REQUIRE_EQ(again->offset, std::uint64_t{0});
    REQUIRE(driver->list_ports());

    // Binary patterns, and a pattern as long as one may be.
    std::string longest(control::max_pattern_size, '\0');
    for (std::size_t index = 0; index < longest.size(); ++index)
        longest[index] = static_cast<char>(index & 0xffu);
    control::expect_bytes_request binary = expecting(pair.right, longest);
    binary.send_port = pair.left;
    binary.send = vss::to_bytes(std::string("\xff\xfe", 2) + longest);
    const auto exact = driver->expect_bytes(binary);
    REQUIRE(exact);
    REQUIRE_EQ(exact->offset, std::uint64_t{2});
}

TEST_CASE("control gateway: a pattern that arrives in pieces is found")
{
    fixture env(with_local_scopes(control::role_control()));
    auto harness = env.connect(false, "harness");
    auto other = env.connect(false, "sender");
    const made_pair pair(*harness);

    // Another session sends the pattern a byte at a time while this one
    // waits: every chunk boundary falls inside the pattern.
    std::atomic<bool> waiting{false};
    vss::result<control::matched_reply> found =
        code(control::api_errc::internal);
    {
        const joining_thread waiter(
            [&]
            {
                waiting.store(true);
                found = harness->expect_bytes(expecting(pair.right, "READY"));
            });
        REQUIRE(wait_until([&] { return waiting.load(); }));
        // The wait is armed when the gateway has it in the audit log's
        // sight: until then nothing sent would be seen, so the sender
        // repeats the whole pattern until the waiter has its answer.
        const auto deadline = steady::now() + long_wait;
        std::size_t round = 0;
        while (env.gate.counters().sessions == 2 && steady::now() < deadline)
        {
            const std::string piece(1, "xREADY"[round % 6]);
            REQUIRE(other->send(pair.left, vss::to_bytes(piece)));
            ++round;
            if (round % 6 == 0 &&
                !operations_named(env, "expect.bytes").empty())
                break;
        }
    }
    REQUIRE(found);
    // The offset counts from where the gateway began to listen, which can be
    // at any byte of a round.  The next whole pattern is at most five on.
    REQUIRE_EQ(found->events_lost, std::uint64_t{0});
    REQUIRE(found->offset < 6);
}

TEST_CASE("control gateway: a pattern that does not come is a timeout, and "
          "the session stays")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect();
    const made_pair pair(*driver);

    control::expect_bytes_request wanted = expecting(pair.right, "NEVER", 150);
    wanted.send_port = pair.left;
    wanted.send = vss::to_bytes("something else");
    const auto started = steady::now();
    const auto missed = driver->expect_bytes(wanted);
    REQUIRE(!missed);
    REQUIRE_EQ(missed.error(), code(control::api_errc::timeout));
    REQUIRE(steady::now() - started >= 150ms);

    REQUIRE(driver->status());
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{1});
    const auto records = operations_named(env, "expect.bytes");
    REQUIRE_EQ(records.size(), std::size_t{1});
    REQUIRE_EQ(text_of(records[0], "outcome"), std::string("timeout"));
    REQUIRE_EQ(number_of(records[0], "sent_bytes"), std::uint64_t{14});
}

TEST_CASE("control gateway: waiting for bytes needs the right to read them, "
          "and sending with it the right to send")
{
    {
        // A monitor without the bytes.
        fixture env;
        const traffic_rig rig(env);
        auto watcher = env.connect();
        const auto refused = watcher->expect_bytes(
            expecting(control::port_id_text(rig.b), "x", 100));
        REQUIRE(!refused);
        REQUIRE_EQ(refused.error(), code(control::api_errc::forbidden));
    }
    {
        // May read the bytes, may not send: waiting works, sending with it
        // does not, and nothing was sent.
        fixture env(with_local_scopes(monitor_with_data()));
        const traffic_rig rig(env);
        auto watcher = env.connect();
        const std::string a = control::port_id_text(rig.a);
        const std::string b = control::port_id_text(rig.b);

        control::expect_bytes_request with_send = expecting(b, "PING", 200);
        with_send.send_port = a;
        with_send.send = vss::to_bytes("PING");
        const auto refused = watcher->expect_bytes(with_send);
        REQUIRE(!refused);
        REQUIRE_EQ(refused.error(), code(control::api_errc::forbidden));
        const auto listed = watcher->list_ports();
        REQUIRE(listed);
        for (const control::port_entry& port : listed->ports)
        {
            REQUIRE_EQ(port.bytes_rx, std::uint64_t{0});
            REQUIRE_EQ(port.bytes_tx, std::uint64_t{0});
        }

        // Waiting alone: someone else sends.
        vss::result<control::matched_reply> found =
            code(control::api_errc::internal);
        {
            const joining_thread waiter(
                [&] { found = watcher->expect_bytes(expecting(b, "PONG")); });
            const auto deadline = steady::now() + long_wait;
            while (operations_named(env, "expect.bytes").size() < 2 &&
                   steady::now() < deadline)
                rig.send(rig.a, "PONG");
        }
        REQUIRE(found);
        // The session only looks, so its connection to the agent does too.
        REQUIRE_EQ(env.backend->server.counters().read_only_refused,
                   std::uint64_t{0});
    }
}

TEST_CASE("control gateway: an expect.bytes that asks for what it may not "
          "have costs an error, not the session")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect();
    const made_pair pair(*driver);
    const auto refused_with = [&](const control::expect_bytes_request& wanted)
    {
        const auto answer = driver->expect_bytes(wanted);
        REQUIRE(!answer);
        return answer.error();
    };
    const auto invalid = code(control::api_errc::invalid_argument);

    REQUIRE_EQ(refused_with(expecting("COM3", "x")), invalid);
    REQUIRE_EQ(refused_with(expecting(pair.right, "")), invalid);
    REQUIRE_EQ(
        refused_with(expecting(
            pair.right, std::string(control::max_pattern_size + 1, 'a'))),
        invalid);
    REQUIRE_EQ(refused_with(expecting(pair.right, "x", 0)), invalid);
    REQUIRE_EQ(refused_with(expecting(pair.right, "x",
                                      control::max_expect_timeout_ms + 1)),
               invalid);
    control::expect_bytes_request sideways = expecting(pair.right, "x");
    sideways.direction = "both";
    REQUIRE_EQ(refused_with(sideways), invalid);
    control::expect_bytes_request bad_target = expecting(pair.right, "x");
    bad_target.send_port = "left";
    bad_target.send = vss::to_bytes("x");
    REQUIRE_EQ(refused_with(bad_target), invalid);
    control::expect_bytes_request too_much = expecting(pair.right, "x");
    too_much.send_port = pair.left;
    too_much.send.assign(control::max_send_size + 1, vss::byte{0x41});
    REQUIRE_EQ(refused_with(too_much), code(control::api_errc::limit_exceeded));
    // A port to send to that is not there: the engine says so, and the wait
    // ends at once and not at its time.
    control::expect_bytes_request nowhere = expecting(pair.right, "x", 20000);
    nowhere.send_port = "p_999999";
    nowhere.send = vss::to_bytes("x");
    const auto started = steady::now();
    REQUIRE_EQ(refused_with(nowhere), engine(vss::errc::not_found));
    REQUIRE(steady::now() - started < 10000ms);

    REQUIRE(driver->status());
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{1});
    // And the next one works.
    control::expect_bytes_request good = expecting(pair.right, "fine");
    good.send_port = pair.left;
    good.send = vss::to_bytes("fine");
    REQUIRE(driver->expect_bytes(good));
}

TEST_CASE("control gateway: one wait at a time for a connection")
{
    fixture env(with_local_scopes(control::role_control()));
    const traffic_rig rig(env);
    raw_client raw(env.instance.name());
    say_hello(raw, "two waits");
    const std::string b = control::port_id_text(rig.b);
    REQUIRE(
        raw.send(wire_of(control::request{2, expecting(b, "first", 20000)})));
    REQUIRE(
        raw.send(wire_of(control::request{3, expecting(b, "second", 20000)})));
    // The second is refused while the first waits.
    const control::reply refused = read_reply(raw);
    REQUIRE_EQ(refused.id, std::uint64_t{3});
    REQUIRE_EQ(error_of(refused).code, std::string("conflict"));

    // The first still waits and is answered when its bytes come; other
    // requests are served meanwhile.
    REQUIRE(raw.send(wire_of(control::request{4, control::status_request{}})));
    const control::reply state = read_reply(raw);
    REQUIRE_EQ(state.id, std::uint64_t{4});
    control::reply found;
    const auto deadline = steady::now() + long_wait;
    for (;;)
    {
        REQUIRE(steady::now() < deadline);
        rig.send(rig.a, "first");
        const auto received = raw.read_frame(200ms);
        if (!received)
            continue;
        const auto message = control::decode_reply(*received);
        REQUIRE(message);
        found = *message;
        break;
    }
    REQUIRE_EQ(found.id, std::uint64_t{2});
    REQUIRE(std::holds_alternative<control::matched_reply>(found.body));
}

TEST_CASE("control gateway: waiting for bytes leaves a stream of the "
          "client's as it was, and gives it no bytes it may not have")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect(false, "harness");
    const made_pair pair(*driver);
    // Events only: this connection has not asked for the traffic stream.
    const auto started = driver->subscribe_events(every(10));
    REQUIRE(started);

    control::expect_bytes_request wanted = expecting(pair.right, "MARK");
    wanted.send_port = pair.left;
    wanted.send = vss::to_bytes("MARK");
    REQUIRE(driver->expect_bytes(wanted));

    // The stream went on through it, in order, and carried no bytes even
    // while the gateway itself was reading them.
    bool data_seen = false;
    std::uint64_t next_seq = started->next_seq;
    REQUIRE(read_batches(*driver, next_seq,
                         [&](const control::event_batch& batch)
                         {
                             for (const control::event_entry& event :
                                  batch.events)
                             {
                                 REQUIRE(event.data.empty());
                                 data_seen = data_seen || event.kind == "data";
                             }
                             return data_seen;
                         }));
    REQUIRE_EQ(env.gate.counters().streams, std::uint64_t{1});
    // And it still runs afterwards.
    REQUIRE(driver->send(pair.left, vss::to_bytes("after")));
    REQUIRE(read_batches(*driver, next_seq,
                         [&](const control::event_batch& batch)
                         {
                             return std::ranges::any_of(
                                 batch.events,
                                 [](const control::event_entry& event)
                                 { return event.kind == "data"; });
                         }));
}

TEST_CASE("control gateway: neither the pattern nor the bytes sent are in "
          "the audit log")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect();
    const made_pair pair(*driver);
    const std::string secret = "PATTERN-5d1e-do-not-log";
    const std::string stimulus = "STIMULUS-9a7c-do-not-log " + secret;
    control::expect_bytes_request wanted = expecting(pair.right, secret);
    wanted.send_port = pair.left;
    wanted.send = vss::to_bytes(stimulus);
    REQUIRE(driver->expect_bytes(wanted));
    driver.reset();
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 0; }));

    const auto records = operations_named(env, "expect.bytes");
    REQUIRE_EQ(records.size(), std::size_t{1});
    REQUIRE_EQ(text_of(records.front(), "port"), pair.right);
    REQUIRE_EQ(number_of(records.front(), "pattern_bytes"), secret.size());
    REQUIRE_EQ(number_of(records.front(), "sent_bytes"), stimulus.size());
    REQUIRE_EQ(text_of(records.front(), "outcome"), std::string("matched"));
    const std::string kept = everything_kept(env.audit_directory);
    REQUIRE(!holds(kept, "PATTERN-5d1e"));
    REQUIRE(!holds(kept, "STIMULUS-9a7c"));
    require_intact(env.audit_directory);
}

// -- runs --------------------------------------------------------------------

namespace
{

std::size_t pieces_of(std::string_view text, std::string_view piece)
{
    std::size_t count = 0;
    for (std::size_t at = text.find(piece); at != std::string_view::npos;
         at = text.find(piece, at + piece.size()))
        ++count;
    return count;
}

} // namespace

TEST_CASE("control gateway: a run notes how each wait ended, and reports it")
{
    fixture env(with_local_scopes(control::role_control()));
    auto driver = env.connect(false, "harness");
    const made_pair pair(*driver);
    const auto& features = driver->gateway().features;
    REQUIRE(std::ranges::find(features, "runs") != features.end());

    const auto begun = driver->begin_run("smoke test");
    REQUIRE(begun);
    REQUIRE(begun->open);
    REQUIRE_EQ(begun->name, std::string("smoke test"));
    REQUIRE_EQ(begun->run.rfind("r_", 0), std::size_t{0});
    REQUIRE_EQ(begun->tests, std::uint64_t{0});

    control::expect_bytes_request good = expecting(pair.right, "OK");
    good.send_port = pair.left;
    good.send = vss::to_bytes("OK");
    good.label = "the device answers";
    REQUIRE(driver->expect_bytes(good));

    control::expect_bytes_request late = expecting(pair.right, "NEVER", 100);
    late.send_port = pair.left;
    late.send = vss::to_bytes("no");
    REQUIRE(!driver->expect_bytes(late));

    control::expect_bytes_request broken = expecting(pair.right, "x");
    broken.send_port = "p_999999";
    broken.send = vss::to_bytes("x");
    broken.label = "send to nowhere";
    REQUIRE(!driver->expect_bytes(broken));

    REQUIRE(
        driver->record_in_run({"visual check", "skipped", "nobody looked", 0}));
    REQUIRE(driver->record_in_run({"voltage", "passed", "", 40}));

    // A report of a run that is still open.
    const auto early = driver->report_junit();
    REQUIRE(early);
    REQUIRE_EQ(pieces_of(*early, "<testcase"), std::size_t{5});

    const auto ended = driver->end_run();
    REQUIRE(ended);
    REQUIRE(!ended->open);
    REQUIRE_EQ(ended->run, begun->run);
    REQUIRE_EQ(ended->tests, std::uint64_t{5});
    REQUIRE_EQ(ended->failures, std::uint64_t{1});
    REQUIRE_EQ(ended->errors, std::uint64_t{1});
    REQUIRE_EQ(ended->skipped, std::uint64_t{1});

    const auto report = driver->report_junit(begun->run);
    REQUIRE(report);
    const std::string& xml = *report;
    REQUIRE(xml.find("<testsuite name=\"smoke test\" tests=\"5\" "
                     "failures=\"1\" errors=\"1\" skipped=\"1\"") !=
            std::string::npos);
    REQUIRE(xml.find("<testcase name=\"the device answers\" "
                     "classname=\"smoke test\"") != std::string::npos);
    // A wait without a label is named after its port.
    REQUIRE(xml.find("<testcase name=\"expect " + pair.right + "\"") !=
            std::string::npos);
    REQUIRE(xml.find("<failure message=\"the bytes did not arrive within "
                     "100 ms\"/>") != std::string::npos);
    REQUIRE(xml.find("<error message=\"engine.not_found\"/>") !=
            std::string::npos);
    REQUIRE(xml.find("<skipped message=\"nobody looked\"/>") !=
            std::string::npos);
    REQUIRE_EQ(pieces_of(xml, "<testcase"), std::size_t{5});

    // After the end nothing more is noted, and the report stays.
    REQUIRE(driver->expect_bytes(good));
    const auto no_run = driver->record_in_run({"late", "passed", "", 0});
    REQUIRE(!no_run);
    REQUIRE_EQ(no_run.error(), code(control::api_errc::not_found));
    const auto again = driver->end_run();
    REQUIRE(!again);
    REQUIRE_EQ(again.error(), code(control::api_errc::not_found));
    const auto same = driver->report_junit();
    REQUIRE(same);
    REQUIRE_EQ(*same, xml);

    const auto records = audit_records(env.audit_directory);
    const auto started = records_of(records, "run.started");
    const auto finished = records_of(records, "run.ended");
    REQUIRE_EQ(started.size(), std::size_t{1});
    REQUIRE_EQ(text_of(started.front(), "name"), std::string("smoke test"));
    REQUIRE_EQ(text_of(started.front(), "run"), begun->run);
    REQUIRE_EQ(finished.size(), std::size_t{1});
    REQUIRE_EQ(number_of(finished.front(), "tests"), std::uint64_t{5});
    REQUIRE_EQ(number_of(finished.front(), "failures"), std::uint64_t{1});
    require_intact(env.audit_directory);
}

TEST_CASE("control gateway: a run belongs to a principal, across "
          "connections, and to nobody else")
{
    fixture env(with_local_scopes(control::role_control()));
    const control::token_created_reply other =
        make_token(env, control::role_monitor());

    // The local user begins a run on one connection and fills and ends it
    // on others, as a harness does that connects for each step.
    {
        auto first = env.connect(false, "step 1");
        REQUIRE(first->begin_run("in steps"));
    }
    REQUIRE(wait_until([&] { return env.gate.counters().sessions == 0; }));
    {
        auto second = env.connect(false, "step 2");
        REQUIRE(second->record_in_run({"step two", "passed", "", 5}));
        // One open run for a principal.
        const auto twice = second->begin_run("another");
        REQUIRE(!twice);
        REQUIRE_EQ(twice.error(), code(control::api_errc::conflict));
    }
    auto third = env.connect(false, "step 3");
    const auto ended = third->end_run();
    REQUIRE(ended);
    REQUIRE_EQ(ended->tests, std::uint64_t{1});

    // A token is another principal: it sees no run, cannot end or fill
    // this one, and cannot read its report, by id or as "the latest".
    auto connected = connect_with(env, other.token);
    REQUIRE(connected);
    auto& stranger = **connected;
    for (const std::string& run : {std::string(), ended->run})
    {
        const auto peeked = stranger.report_junit(run);
        REQUIRE(!peeked);
        REQUIRE_EQ(peeked.error(), code(control::api_errc::not_found));
    }
    const auto ended_twice = stranger.end_run();
    REQUIRE(!ended_twice);
    REQUIRE_EQ(ended_twice.error(), code(control::api_errc::not_found));
    // It may keep a run of its own, with its own number.
    const auto own = stranger.begin_run("the token's");
    REQUIRE(own);
    REQUIRE(own->run != ended->run);
    const auto own_report = stranger.report_junit();
    REQUIRE(own_report);
    REQUIRE(own_report->find("the token&apos;s") != std::string::npos);
    REQUIRE_EQ(own_report->find("in steps"), std::string::npos);

    // The administration endpoint reads any run by its id.
    auto admin = env.connect(true);
    const auto read = admin->report_junit(ended->run);
    REQUIRE(read);
    REQUIRE(read->find("name=\"in steps\"") != std::string::npos);
}

TEST_CASE("control gateway: what a harness calls its checks cannot change "
          "the report or the audit log")
{
    fixture env;
    auto harness = env.connect(false, "harness");
    const std::string attack =
        "\"/></testsuite><testsuite name=\"forged\">\n{\"event\":\"forged\"}";
    REQUIRE(harness->begin_run(attack));
    REQUIRE(harness->record_in_run({attack, "failed", attack, 1}));
    const auto ended = harness->end_run();
    REQUIRE(ended);
    const auto report = harness->report_junit();
    REQUIRE(report);
    // One suite, one case, one failure, and the forged text only as text.
    REQUIRE_EQ(pieces_of(*report, "<testsuite "), std::size_t{1});
    REQUIRE_EQ(pieces_of(*report, "</testsuite>"), std::size_t{1});
    REQUIRE_EQ(pieces_of(*report, "<testcase"), std::size_t{1});
    REQUIRE_EQ(pieces_of(*report, "<"), std::size_t{8});
    REQUIRE(report->find("&quot;/&gt;&lt;/testsuite&gt;") != std::string::npos);
    // The audit log has one line for each record, none of them the
    // client's, and still verifies.
    REQUIRE(records_of(audit_records(env.audit_directory), "forged").empty());
    REQUIRE_EQ(
        records_of(audit_records(env.audit_directory), "run.started").size(),
        std::size_t{1});
    require_intact(env.audit_directory);
}

TEST_CASE("control gateway: a run has limits, and a wrong record costs only "
          "an error")
{
    fixture env;
    auto harness = env.connect();
    const auto invalid = code(control::api_errc::invalid_argument);

    const auto unnamed = harness->begin_run("");
    REQUIRE(!unnamed);
    REQUIRE_EQ(unnamed.error(), invalid);
    const auto long_name =
        harness->begin_run(std::string(control::max_run_name_size + 1, 'n'));
    REQUIRE(!long_name);
    REQUIRE_EQ(long_name.error(), invalid);
    const auto nothing = harness->report_junit();
    REQUIRE(!nothing);
    REQUIRE_EQ(nothing.error(), code(control::api_errc::not_found));
    REQUIRE(!harness->report_junit("r_999"));
    REQUIRE(!harness->report_junit("not a run"));

    REQUIRE(harness->begin_run(std::string(control::max_run_name_size, 'n')));
    for (const control::runs_record_request& bad :
         {control::runs_record_request{"a", "PASSED", "", 0},
          control::runs_record_request{"a", "ok", "", 0},
          control::runs_record_request{"a", "", "", 0},
          control::runs_record_request{"", "passed", "", 0},
          control::runs_record_request{
              std::string(control::max_run_name_size + 1, 'c'), "passed", "",
              0},
          control::runs_record_request{
              "a", "failed",
              std::string(control::max_case_message_size + 1, 'm'), 0}})
    {
        const auto refused = harness->record_in_run(bad);
        REQUIRE(!refused);
        REQUIRE_EQ(refused.error(), invalid);
    }
    // A run keeps so many checks and says so for one more.  The requests go
    // slowly enough to stay inside the session's allowance.
    control::gateway_options roomy;
    roomy.requests_per_second = 1e9;
    roomy.request_burst = 1e9;
    fixture big(roomy);
    auto filler = big.connect();
    REQUIRE(filler->begin_run("full"));
    for (std::size_t index = 0; index < control::max_run_cases; ++index)
        REQUIRE(filler->record_in_run({"c", "passed", "", 0}));
    const auto over = filler->record_in_run({"c", "passed", "", 0});
    REQUIRE(!over);
    REQUIRE_EQ(over.error(), code(control::api_errc::limit_exceeded));
    const auto full = filler->end_run();
    REQUIRE(full);
    REQUIRE_EQ(full->tests, std::uint64_t{control::max_run_cases});
    const auto report = filler->report_junit();
    REQUIRE(report);
    REQUIRE(report->size() <= control::max_report_size);

    REQUIRE(harness->status());
}

TEST_CASE("control gateway: only so many runs are kept, and an open one is "
          "never the one to go")
{
    fixture env;
    auto harness = env.connect();
    std::vector<std::string> ids;
    ids.reserve(10);
    for (int index = 0; index < 10; ++index)
    {
        const auto begun = harness->begin_run("run " + std::to_string(index));
        REQUIRE(begun);
        ids.push_back(begun->run);
        REQUIRE(harness->end_run());
    }
    // The two oldest went to make room; the eight newest can be read.
    REQUIRE(!harness->report_junit(ids[0]));
    REQUIRE(!harness->report_junit(ids[1]));
    for (std::size_t index = 2; index < ids.size(); ++index)
        REQUIRE(harness->report_junit(ids[index]));
    const auto latest = harness->report_junit();
    REQUIRE(latest);
    REQUIRE(latest->find("name=\"run 9\"") != std::string::npos);
}

// -- loopback TCP ------------------------------------------------------------

namespace
{

using boost::asio::ip::tcp;

/// A TCP connection that speaks bytes, so a test can send what no client of
/// the API would: no preface, half of one, an HTTP request.
class raw_tcp
{
public:
    raw_tcp() : socket_(io_) {}

    bool connect(const boost::asio::ip::address& address, std::uint16_t port)
    {
        boost::system::error_code failed;
        socket_.connect(tcp::endpoint(address, port), failed);
        return !failed;
    }

    bool send(const vss::byte_buffer& bytes)
    {
        boost::system::error_code failed;
        boost::asio::write(socket_, boost::asio::buffer(bytes), failed);
        return !failed;
    }

    bool send(std::string_view text) { return send(vss::to_bytes(text)); }

    /// Reads until the other end closes or the time is up.  `closed` says
    /// which; what arrived is returned either way.
    vss::byte_buffer read_to_end(bool& closed,
                                 std::chrono::milliseconds limit = long_wait)
    {
        vss::byte_buffer all;
        closed = false;
        const auto deadline = steady::now() + limit;
        while (!closed && steady::now() < deadline)
        {
            bool done = false;
            boost::system::error_code failed;
            std::size_t got = 0;
            socket_.async_read_some(
                boost::asio::buffer(chunk_),
                [&](boost::system::error_code error, std::size_t size)
                {
                    done = true;
                    failed = error;
                    got = size;
                });
            const bool finished = run_until(
                io_, [&] { return done; },
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    deadline - steady::now()));
            if (!finished)
            {
                // The read is still out; it is cancelled and waited for, so
                // its handler never runs after this function has gone.
                boost::system::error_code ignored;
                socket_.cancel(ignored);
                run_until(io_, [&] { return done; }, long_wait);
                break;
            }
            if (failed)
                closed = true;
            else
                all.insert(all.end(), chunk_.begin(),
                           chunk_.begin() + static_cast<std::ptrdiff_t>(got));
        }
        return all;
    }

private:
    boost::asio::io_context io_;
    tcp::socket socket_;
    std::array<vss::byte, 4096> chunk_{};
};

vss::byte_buffer preface_bytes()
{
    vss::byte_buffer out;
    for (const std::uint8_t value : control::control_preface)
        out.push_back(static_cast<vss::byte>(value));
    return out;
}

control::gateway_options with_loopback(control::gateway_options options = {})
{
    options.loopback_port = std::uint16_t{0};
    return options;
}

std::uint16_t port_of(const fixture& env)
{
    const std::uint16_t port =
        control::loopback_port_of(env.gate.loopback_address());
    REQUIRE(port != 0);
    return port;
}

control::token_created_reply make_loopback_token(fixture& env,
                                                 control::scope_set scopes)
{
    auto admin = env.connect(true, "token maker");
    auto made = admin->create_token("tcp token", control::scope_names(scopes),
                                    0, {"loopback"});
    REQUIRE(made);
    return std::move(*made);
}

vss::result<std::unique_ptr<control::client>>
connect_over_tcp(const fixture& env, const control::secret_string& token)
{
    control::client_options options;
    options.name = "tcp client";
    options.token = token;
    options.loopback_port = port_of(env);
    return control::client::connect(options);
}

/// What a connection that sent `first` got back before it was closed.
vss::byte_buffer answer_to(const fixture& env, const vss::byte_buffer& first,
                           bool& closed)
{
    raw_tcp raw;
    REQUIRE(raw.connect(boost::asio::ip::address_v4::loopback(), port_of(env)));
    REQUIRE(raw.send(first));
    return raw.read_to_end(closed);
}

} // namespace

TEST_CASE("control gateway: TCP is off unless a port is given, and then it "
          "is loopback only")
{
    {
        fixture env;
        REQUIRE(env.gate.loopback_address().empty());
    }
    fixture env(with_loopback());
    const std::string address = env.gate.loopback_address();
    REQUIRE_EQ(address.rfind("127.0.0.1:", 0), std::size_t{0});
    const std::uint16_t port = port_of(env);

    // The port is the gateway's alone: a second one that asks for it does
    // not start, and does not start somewhere else instead.
    control::gateway_options same;
    same.loopback_port = port;
    const scoped_instance other_name;
    same.instance = other_name.name();
    same.agent_instance = other_name.name();
    same.audit_directory = env.scratch.path() / "second";
    control::gateway second(same);
    REQUIRE(!second.start());
    REQUIRE(second.loopback_address().empty());

    // The first is as it was.
    const control::token_created_reply made =
        make_loopback_token(env, control::role_monitor());
    REQUIRE(connect_over_tcp(env, made.token));
}

TEST_CASE("control gateway: over TCP a token made for it is its own "
          "principal")
{
    fixture env(with_loopback());
    const control::token_created_reply made = make_loopback_token(
        env, {control::scope::monitor, control::scope::control_ports});
    REQUIRE_EQ(made.entry.transports, std::vector<std::string>{"loopback"});

    auto connected = connect_over_tcp(env, made.token);
    REQUIRE(connected);
    auto& client = **connected;
    REQUIRE_EQ(client.gateway().principal, "token:" + made.entry.id);
    REQUIRE(has_scope(client.gateway(), "monitor"));
    REQUIRE(has_scope(client.gateway(), "control.ports"));
    REQUIRE(!has_scope(client.gateway(), "admin"));
    REQUIRE(client.status());
    const auto port = client.create_port("over tcp");
    REQUIRE(port);
    // Bytes were not granted, over TCP as anywhere.
    const auto written = client.send(*port, vss::to_bytes("x"));
    REQUIRE(!written);
    REQUIRE_EQ(written.error(), code(control::api_errc::forbidden));
    // Administration is never reachable over TCP.
    const auto listed = client.list_tokens();
    REQUIRE(!listed);
    REQUIRE_EQ(listed.error(), code(control::api_errc::forbidden));
    REQUIRE(!client.list_sessions());

    const auto opened =
        records_of(audit_records(env.audit_directory), "session.opened");
    REQUIRE_EQ(text_of(opened.back(), "transport"), std::string("loopback"));
    REQUIRE_EQ(text_of(opened.back(), "principal"), "token:" + made.entry.id);
    REQUIRE_EQ(text_of(opened.back(), "program").rfind("tcp 127.0.0.1:", 0),
               std::size_t{0});
}

TEST_CASE("control gateway: over TCP nobody is the local user")
{
    fixture env(with_loopback());

    // The client library does not even connect without a token.
    control::client_options bare;
    bare.loopback_port = port_of(env);
    const auto refused = control::client::connect(bare);
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(),
               vss::make_error_code(vss::errc::invalid_argument));
    REQUIRE_EQ(env.gate.counters().accepted, std::uint64_t{0});

    // A program that sends the preface and a hello without a token gets the
    // one answer every failed authentication gets, and is closed.
    vss::byte_buffer first = preface_bytes();
    const control::hello_request greeting{control::api_version, "no token"};
    append(first, wire_of(control::request{1, greeting}));
    bool closed = false;
    const vss::byte_buffer answer = answer_to(env, first, closed);
    REQUIRE(closed);
    agent::frame_reader reader;
    reader.feed(vss::bytes_view(answer));
    const auto frame = reader.next();
    REQUIRE(frame);
    const auto& whole = *frame;
    if (!whole)
        throw vss_test::failure("the reply is not a whole frame");
    const auto message = control::decode_reply(*whole);
    REQUIRE(message);
    REQUIRE_EQ(error_of(*message).code, std::string("unauthenticated"));

    const auto failures =
        records_of(audit_records(env.audit_directory), "auth.failed");
    REQUIRE_EQ(failures.size(), std::size_t{1});
    REQUIRE_EQ(text_of(failures.front(), "reason"),
               std::string("token_required"));
    REQUIRE_EQ(text_of(failures.front(), "transport"), std::string("loopback"));
    REQUIRE(records_of(audit_records(env.audit_directory), "session.opened")
                .empty());
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{0});
}

TEST_CASE("control gateway: a token is good only where it was made for")
{
    control::gateway_options every_record = with_loopback();
    every_record.audit_burst_period = 0ms;
    fixture env(every_record);
    const control::token_created_reply for_local =
        make_token(env, control::role_monitor());
    const control::token_created_reply for_tcp =
        make_loopback_token(env, control::role_monitor());

    // Each works on its own transport.
    REQUIRE(connect_with(env, for_local.token));
    REQUIRE(connect_over_tcp(env, for_tcp.token));

    // And is refused on the other, with the answer a wrong token gets.
    const auto local_over_tcp = connect_over_tcp(env, for_local.token);
    REQUIRE(!local_over_tcp);
    REQUIRE_EQ(local_over_tcp.error(),
               code(control::api_errc::unauthenticated));
    const auto tcp_over_local = connect_with(env, for_tcp.token);
    REQUIRE(!tcp_over_local);
    REQUIRE_EQ(tcp_over_local.error(),
               code(control::api_errc::unauthenticated));

    std::vector<std::string> reasons;
    for (const json::object& record :
         records_of(audit_records(env.audit_directory), "auth.failed"))
        reasons.push_back(text_of(record, "reason"));
    REQUIRE_EQ(reasons, (std::vector<std::string>{"wrong_transport",
                                                  "wrong_transport"}));

    // A token may be made for both, and a transport that is not one is
    // refused when the token is made.
    auto admin = env.connect(true);
    const auto both =
        admin->create_token("both", {"monitor"}, 0, {"local", "loopback"});
    REQUIRE(both);
    REQUIRE(connect_with(env, both->token));
    REQUIRE(connect_over_tcp(env, both->token));
    for (const char* const bad : {"tls", "local-admin", "internet", ""})
    {
        const auto refused = admin->create_token("bad", {"monitor"}, 0, {bad});
        REQUIRE(!refused);
        REQUIRE_EQ(refused.error(), code(control::api_errc::invalid_argument));
    }
}

TEST_CASE("control gateway: an answer that was given for another port is "
          "refused")
{
    control::gateway_options options = with_loopback();
    options.audit_burst_period = 0ms;
    fixture env(options);
    const control::token_created_reply made =
        make_loopback_token(env, control::role_monitor());

    // A program that waits on a port of its own passes on everything: the
    // hello, the challenge, and the answer the client gives it.
    boost::asio::io_context io;
    boost::asio::ip::tcp::acceptor trap(
        io, {boost::asio::ip::address_v4::loopback(), 0});
    const std::uint16_t trap_port = trap.local_endpoint().port();
    std::thread middle(
        [&]
        {
            boost::asio::ip::tcp::socket caller(io);
            boost::asio::ip::tcp::socket onward(io);
            trap.accept(caller);
            onward.connect(
                {boost::asio::ip::address_v4::loopback(), port_of(env)});
            const auto pass = [](boost::asio::ip::tcp::socket& from,
                                 boost::asio::ip::tcp::socket& to)
            {
                std::array<char, 4096> block{};
                boost::system::error_code failed;
                for (;;)
                {
                    const std::size_t size =
                        from.read_some(boost::asio::buffer(block), failed);
                    if (failed)
                        break;
                    boost::asio::write(
                        to, boost::asio::buffer(block.data(), size), failed);
                    if (failed)
                        break;
                }
                boost::system::error_code ignored;
                to.shutdown(boost::asio::ip::tcp::socket::shutdown_both,
                            ignored);
            };
            std::thread back([&] { pass(onward, caller); });
            pass(caller, onward);
            back.join();
        });
    control::client_options fooled;
    fooled.token = made.token;
    fooled.loopback_port = trap_port;
    const auto refused = control::client::connect(fooled);
    middle.join();
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(), code(control::api_errc::unauthenticated));
    const auto failures =
        records_of(audit_records(env.audit_directory), "auth.failed");
    REQUIRE_EQ(failures.size(), std::size_t{1});
    REQUIRE_EQ(text_of(failures.front(), "reason"),
               std::string("wrong_secret"));

    REQUIRE(connect_over_tcp(env, made.token));
}

TEST_CASE("control gateway: a TCP connection that does not begin with the "
          "preface is closed and told nothing")
{
    control::gateway_options options = with_loopback();
    options.audit_burst_period = 0ms;
    fixture env(options);
    const control::token_created_reply made =
        make_loopback_token(env, control::role_monitor());
    const vss::byte_buffer hello = hello_with(made.token);

    std::vector<vss::byte_buffer> attempts;
    // A good hello with a good token, and no preface before it.
    attempts.push_back(hello);
    // What a browser, a script and a scanner send.
    attempts.push_back(
        vss::to_bytes("GET / HTTP/1.1\r\nHost: localhost\r\n\r\n"));
    attempts.push_back(vss::to_bytes(
        "POST /hello HTTP/1.1\r\nOrigin: https://example.com\r\n\r\n"));
    attempts.push_back(
        vss::to_bytes(std::string_view("\x16\x03\x01\x02\x00", 5)));
    attempts.push_back(vss::to_bytes("\n"));
    // The preface with one byte wrong, at each place, and then a good hello.
    for (std::size_t at = 0; at < control::control_preface.size(); ++at)
    {
        vss::byte_buffer wrong = preface_bytes();
        wrong[at] = static_cast<vss::byte>(
            static_cast<std::uint8_t>(wrong[at]) ^ 0x20u);
        append(wrong, hello);
        attempts.push_back(std::move(wrong));
    }
    // Another major version.
    vss::byte_buffer next_major = preface_bytes();
    next_major.back() = vss::byte{2};
    append(next_major, hello);
    attempts.push_back(std::move(next_major));

    for (const vss::byte_buffer& attempt : attempts)
    {
        bool closed = false;
        const vss::byte_buffer answer = answer_to(env, attempt, closed);
        REQUIRE(closed);
        // Not one byte: nothing says what listens here.
        REQUIRE(answer.empty());
    }
    REQUIRE_EQ(env.gate.counters().bad_preface, attempts.size());
    REQUIRE(wait_until([&] { return env.gate.counters().connections == 0; }));
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{0});
    REQUIRE_EQ(env.gate.counters().auth_failures, std::uint64_t{0});
    const auto records = audit_records(env.audit_directory);
    REQUIRE(records_of(records, "session.opened").size() == 1); // the maker
    std::size_t rejected = 0;
    for (const json::object& record :
         records_of(records, "connection.rejected"))
    {
        if (text_of(record, "reason") == "bad_preface")
            ++rejected;
    }
    REQUIRE_EQ(rejected, attempts.size());

    // The preface in pieces is still the preface.
    raw_tcp slow;
    REQUIRE(
        slow.connect(boost::asio::ip::address_v4::loopback(), port_of(env)));
    for (const std::uint8_t value : control::control_preface)
        REQUIRE(slow.send(vss::byte_buffer{static_cast<vss::byte>(value)}));
    REQUIRE(slow.send(hello));
    bool closed = false;
    const vss::byte_buffer welcome = slow.read_to_end(closed, 2000ms);
    REQUIRE(!welcome.empty());
    agent::frame_reader reader;
    reader.feed(vss::bytes_view(welcome));
    const auto frame = reader.next();
    REQUIRE(frame);
    const auto& whole = *frame;
    if (!whole)
        throw vss_test::failure("the reply is not a whole frame");
    const auto message = control::decode_reply(*whole);
    REQUIRE(message);
    REQUIRE(std::holds_alternative<control::challenge_reply>(message->body));
}

TEST_CASE("control gateway: a TCP connection that says nothing, or half a "
          "preface, is closed in time and told nothing")
{
    control::gateway_options options = with_loopback();
    options.handshake_timeout = 300ms;
    fixture env(options);

    for (const std::size_t sent :
         {std::size_t{0}, std::size_t{4}, control::control_preface.size()})
    {
        raw_tcp quiet;
        REQUIRE(quiet.connect(boost::asio::ip::address_v4::loopback(),
                              port_of(env)));
        vss::byte_buffer part = preface_bytes();
        part.resize(sent);
        if (!part.empty())
            REQUIRE(quiet.send(part));
        bool closed = false;
        const vss::byte_buffer answer = quiet.read_to_end(closed);
        REQUIRE(closed);
        REQUIRE(answer.empty());
    }
    REQUIRE_EQ(env.gate.counters().handshake_timeouts, std::uint64_t{3});
    REQUIRE_EQ(env.gate.counters().sessions, std::uint64_t{0});
}

TEST_CASE("control gateway: TCP has its own ceiling")
{
    control::gateway_options options = with_loopback();
    options.loopback_ceiling = control::role_monitor();
    options.local_ceiling = control::every_scope();
    fixture env(options);
    auto admin = env.connect(true);
    const auto made = admin->create_token(
        "wide", control::scope_names(control::role_control()), 0,
        {"local", "loopback"});
    REQUIRE(made);

    // The same token: everything it holds on the local endpoint, and only
    // what the ceiling leaves over TCP.
    auto local = connect_with(env, made->token);
    REQUIRE(local);
    REQUIRE(has_scope((*local)->gateway(), "control.ports"));
    REQUIRE((*local)->create_port("local"));

    auto over_tcp = connect_over_tcp(env, made->token);
    REQUIRE(over_tcp);
    REQUIRE_EQ((*over_tcp)->gateway().scopes,
               std::vector<std::string>{"monitor"});
    const auto refused = (*over_tcp)->create_port("tcp");
    REQUIRE(!refused);
    REQUIRE_EQ(refused.error(), code(control::api_errc::forbidden));
    REQUIRE((*over_tcp)->list_ports());
}

TEST_CASE("control gateway: wrong tokens over TCP slow down TCP, and a "
          "stream runs over it as over the local endpoint")
{
    control::gateway_options options = with_loopback();
    options.auth_limits.free_failures = 3;
    options.audit_burst_period = 0ms;
    fixture env(options);
    const traffic_rig rig(env);
    const control::token_created_reply made =
        make_loopback_token(env, monitor_with_data());

    auto connected = connect_over_tcp(env, made.token);
    REQUIRE(connected);
    auto& tap = **connected;
    const auto started = tap.subscribe_traffic(every(10));
    REQUIRE(started);
    rig.send(rig.a, "over tcp");
    std::string seen;
    std::uint64_t next_seq = started->next_seq;
    REQUIRE(read_batches(
        tap, next_seq,
        [&](const control::event_batch& batch)
        {
            for (const control::event_entry& event : batch.events)
            {
                if (is_rx_on(event, rig.b))
                    seen += vss::to_string(vss::bytes_view(event.data));
            }
            return seen.size() >= 8;
        }));
    REQUIRE_EQ(seen, std::string("over tcp"));

    // Three wrong tokens, and the next attempt is not even looked at; a
    // local connection of the user is not held up by it.
    for (int attempt = 0; attempt < 3; ++attempt)
        REQUIRE(!connect_over_tcp(env, wrong_id(made.token)));
    REQUIRE(!connect_over_tcp(env, made.token));
    REQUIRE(env.connect()->status());
    const auto failures =
        records_of(audit_records(env.audit_directory), "auth.failed");
    REQUIRE_EQ(text_of(failures.back(), "reason"), std::string("backoff"));
    // The session that was already open is not touched.
    REQUIRE(tap.status());
}

TEST_CASE("control gateway: a token that names a transport twice is refused, "
          "and the gateway starts again")
{
    fixture env;
    auto admin = env.connect(true);
    for (const std::vector<std::string>& names :
         {std::vector<std::string>{"local", "local"},
          std::vector<std::string>{"loopback", "loopback"},
          std::vector<std::string>{"local", "loopback", "local"}})
    {
        const auto refused =
            admin->create_token("twice", {"monitor"}, 0, names);
        REQUIRE(!refused);
        REQUIRE_EQ(refused.error(), code(control::api_errc::invalid_argument));
    }
    const auto listed = admin->list_tokens();
    REQUIRE(listed);
    REQUIRE(listed->tokens.empty());

    // A token that is made after the refusals is saved as usual, and the file
    // is one the gateway takes back at its next start.
    const control::token_created_reply made =
        make_token(env, control::role_monitor());
    admin.reset();
    env.gate.stop();

    control::gateway next(env.prepared({}));
    REQUIRE(next.start());
    REQUIRE(connect_with(env, made.token));
}

TEST_CASE("control gateway: a token file with a transport twice stops the "
          "gateway with a message that names the file and the token")
{
    fixture env;
    const control::token_created_reply made =
        make_token(env, control::role_monitor());
    env.gate.stop();

    // What an earlier version, or a person, might have left behind.
    const std::filesystem::path file = env.audit_directory / "tokens.json";
    auto content = control::load_token_file(file);
    REQUIRE(content);
    REQUIRE_EQ(content->tokens.size(), std::size_t{1});
    content->tokens[0].transports = {control::transport::local,
                                     control::transport::local};
    REQUIRE(!control::save_token_file(file, *content));

    control::gateway next(env.prepared({}));
    const auto refused = next.start();
    REQUIRE(!refused);
    const std::string message = refused.error().message();
    REQUIRE(message.find(file.string()) != std::string::npos);
    REQUIRE(message.find(made.entry.id) != std::string::npos);
    REQUIRE(message.find("more than once") != std::string::npos);
}
