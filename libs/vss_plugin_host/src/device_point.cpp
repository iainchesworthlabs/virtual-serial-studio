//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/host/device_point.hpp>

#include <vss/core/bytes.hpp>
#include <vss/plugin/api_message.hpp>
#include <vss/plugin/protocol.hpp>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/thread_pool.hpp>

#include <algorithm>
#include <array>
#include <deque>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <utility>

namespace vss::plugin::host
{

namespace
{

namespace asio = boost::asio;
using clock_type = std::chrono::steady_clock;
using std::chrono::milliseconds;

/// How long the operating system may take to accept the bytes of one write.
constexpr milliseconds write_limit{10000};
/// A board that restarts needs a moment before its old port is gone.
constexpr milliseconds reopen_pause{300};
constexpr milliseconds reopen_poll{100};
/// A port that was just let go can refuse to open for a moment.
constexpr milliseconds open_patience{1500};

class device_session;

} // namespace

struct device_hub::shared
{
    explicit shared(device_owner owner_in) : owner(std::move(owner_in)) {}

    /// One session for a device at a time.
    bool claim(const std::string& path)
    {
        const std::scoped_lock lock(mutex);
        return held.insert(path).second;
    }

    void release(const std::string& path)
    {
        const std::scoped_lock lock(mutex);
        held.erase(path);
    }

    const device_owner owner;
    /// Lists devices, which can take long.
    asio::thread_pool lister{1};

    std::mutex mutex;
    std::set<std::string> held;
    std::vector<std::shared_ptr<device_session>> sessions;
    std::uint64_t next = 1;
    bool closing = false;
};

namespace
{

using shared_hub = std::shared_ptr<device_hub::shared>;

/// How a handler reaches its plugin from another thread.
struct way_home
{
    asio::any_io_executor home;
    plugin_link link;

    void answer(std::uint64_t id, api_message message) const
    {
        asio::post(home, [link = link, id, message = std::move(message)]
                   { link.answer(id, message); });
    }

    void refuse(std::uint64_t id, api_errc code, const std::string& text) const
    {
        answer(id, error_answer(code, text));
    }

    template <class M> void answer_with(std::uint64_t id, const M& body) const
    {
        auto written = encode_as(body, id);
        if (written)
            answer(id, std::move(*written));
        else
            refuse(id, api_errc::refused, "the answer could not be written");
    }
};

/// One open device.  Everything but `post`, `join` and `holds` runs on the
/// session's own thread.
class device_session : public std::enable_shared_from_this<device_session>
{
public:
    device_session(shared_hub hub, way_home home, std::uint64_t number)
        : hub_(std::move(hub)), home_(std::move(home)), number_(number)
    {
    }

    std::uint64_t number() const noexcept { return number_; }

    void start(std::uint64_t id, device_open_message asked)
    {
        asio::post(io_, [self = shared_from_this(), id,
                         asked = std::move(asked)] { self->open(id, asked); });
        thread_ = std::thread([self = shared_from_this()] { self->run(); });
    }

    void join()
    {
        if (thread_.joinable())
            thread_.join();
    }

    /// Runs `work` on the session's thread.  False when the session is over.
    bool post(std::function<void(device_session&)> work)
    {
        const std::scoped_lock lock(mutex_);
        if (ended_)
            return false;
        asio::post(io_, [self = shared_from_this(), work = std::move(work)]
                   { work(*self); });
        return true;
    }

    bool over()
    {
        const std::scoped_lock lock(mutex_);
        return ended_;
    }

    bool holds(const std::string& path)
    {
        const std::scoped_lock lock(mutex_);
        return !ended_ && path_ == path;
    }

    // -- what the plugin asks for ---------------------------------------------

    void write(std::uint64_t id, byte_buffer data)
    {
        if (!usable(id))
            return;
        writes_.push_back(pending_write{
            id, std::make_shared<const byte_buffer>(std::move(data)), 0});
        if (writes_.size() == 1)
            write_more();
    }

    void set(std::uint64_t id, const device_set_message& asked)
    {
        if (!usable(id))
            return;
        if (!apply(asked.dtr, asked.rts, asked.baud))
        {
            home_.refuse(id, api_errc::refused,
                         "the device does not take this speed");
            return;
        }
        if (asked.discard)
            discard();
        home_.answer(id, ok_answer());
    }

    void steps(std::uint64_t id, std::vector<device_step> steps)
    {
        if (!usable(id))
            return;
        if (steps_id_ != 0)
        {
            home_.refuse(id, api_errc::busy, "other steps are under way");
            return;
        }
        steps_ = std::move(steps);
        steps_id_ = id;
        next_step_ = 0;
        step_time_ = clock_type::now();
        step();
    }

    void reopen(std::uint64_t id, milliseconds patience)
    {
        if (state_ != state::open && state_ != state::lost)
        {
            home_.refuse(id, api_errc::refused, "no such session");
            return;
        }
        if (steps_id_ != 0)
        {
            home_.refuse(id, api_errc::busy, "steps are under way");
            return;
        }
        grace_.cancel();
        state_ = state::reopening;
        reopen_id_ = id;
        reopen_until_ = clock_type::now() + patience;
        let_go();
        wait_to_reopen(reopen_pause);
    }

    void ack(std::uint32_t bytes)
    {
        unacknowledged_ -= std::min<std::size_t>(unacknowledged_, bytes);
        if (read_paused_ && unacknowledged_ < device_window)
        {
            read_paused_ = false;
            read_more();
        }
    }

    void close(std::uint64_t id)
    {
        if (state_ == state::closed)
        {
            home_.refuse(id, api_errc::refused, "no such session");
            return;
        }
        finish();
        home_.answer(id, ok_answer());
    }

    /// Ends the session from the host's side.  `tell` the plugin or not.
    void end(device_closed_code code, const std::string& reason, bool tell)
    {
        if (state_ == state::closed)
            return;
        const bool told = state_ != state::opening && tell;
        finish();
        if (!told)
            return;
        device_closed_message body;
        body.session = number_;
        body.code = code;
        body.reason = reason;
        if (auto written = encode_as(body))
            notify(std::move(*written));
    }

private:
    enum class state
    {
        opening,
        open,
        /// The device went away; waiting for the plugin to reopen it.
        lost,
        reopening,
        closed
    };

    struct pending_write
    {
        std::uint64_t id = 0;
        /// Shared with the handler: a transport that was closed can read them
        /// until that runs.
        std::shared_ptr<const byte_buffer> data;
        std::size_t sent = 0;
    };

    /// Bytes on their way to the plugin.  While one delivery waits for the
    /// service's strand, what arrives joins the next.
    struct delivery
    {
        std::mutex mutex;
        byte_buffer data;
        bool line_error = false;
        std::uint64_t t_ns = 0;
        bool posted = false;
    };

    void run()
    {
        io_.run();
        {
            const std::scoped_lock lock(mutex_);
            ended_ = true;
        }
        // What was posted in between finds the session closed and says so.
        io_.restart();
        io_.poll();
    }

    void notify(api_message message) const
    {
        asio::post(home_.home, [link = home_.link, message = std::move(message)]
                   { link.notify(message); });
    }

    bool usable(std::uint64_t id) const
    {
        if (state_ == state::open)
            return true;
        home_.refuse(id, api_errc::refused,
                     state_ == state::closed ? "no such session"
                                             : "the device is not there");
        return false;
    }

    static const listed_device* find(const std::vector<listed_device>& devices,
                                     const std::string& path)
    {
        const auto found =
            std::ranges::find(devices, path, &listed_device::path);
        return found == devices.end() ? nullptr : &*found;
    }

    std::vector<listed_device> list() const
    {
        return hub_->owner.list ? hub_->owner.list()
                                : std::vector<listed_device>{};
    }

    void fail_open(std::uint64_t id, api_errc code, const std::string& text)
    {
        finish();
        home_.refuse(id, code, text);
    }

    void open(std::uint64_t id, const device_open_message& asked)
    {
        if (state_ != state::opening)
        {
            home_.refuse(id, api_errc::refused, "Studio is closing");
            return;
        }
        const std::vector<listed_device> devices = list();
        const listed_device* const device = find(devices, asked.path);
        if (device == nullptr)
            return fail_open(id, api_errc::refused, "there is no such device");
        if (!asked.identity.empty() && asked.identity != device->identity)
            return fail_open(id, api_errc::refused,
                             "another device is at this path now");
        if (!take_path(asked.path))
            return fail_open(id, api_errc::busy,
                             "the device is in use by a plugin");
        identity_ = device->identity;
        baud_ = asked.baud;
        if (!device->held_by.empty())
        {
            if (!asked.take_over || !hub_->owner.stop_port)
                return fail_open(id, api_errc::refused,
                                 "the port " + device->held_by +
                                     " uses the device");
            if (const auto stopped = hub_->owner.stop_port(device->held_by);
                !stopped)
                return fail_open(id, api_errc::refused,
                                 "the port " + device->held_by +
                                     " could not be stopped");
            took_over_ = device->held_by;
        }
        const auto until = clock_type::now() + open_patience;
        error_code ec = open_transport();
        while (ec && clock_type::now() < until)
        {
            std::this_thread::sleep_for(reopen_poll);
            ec = open_transport();
        }
        if (ec)
            return fail_open(id, api_errc::refused,
                             "the device could not be opened: " + ec.message());
        static_cast<void>(apply(asked.dtr, asked.rts, std::nullopt));
        began_ = clock_type::now();
        opened(id);
    }

    void opened(std::uint64_t id)
    {
        state_ = state::open;
        device_opened_message body;
        body.session = number_;
        body.path = path_;
        body.identity = identity_;
        body.took_over = took_over_;
        home_.answer_with(id, body);
        read_more();
    }

    error_code open_transport()
    {
        if (!hub_->owner.open)
            return make_error_code(errc::unsupported);
        auto made = hub_->owner.open(io_.get_executor(), path_, baud_);
        if (!made)
            return made.error();
        transport_ = std::move(*made);
        return {};
    }

    bool take_path(const std::string& path)
    {
        if (!hub_->claim(path))
            return false;
        const std::scoped_lock lock(mutex_);
        path_ = path;
        return true;
    }

    bool apply(std::optional<bool> dtr, std::optional<bool> rts,
               std::optional<std::uint32_t> baud)
    {
        if (baud && *baud != baud_)
        {
            line_format format;
            format.baud_rate = *baud;
            transport_->apply_peer_format(format);
            const auto now = transport_->peer_format();
            if (!now || now->baud_rate != *baud)
                return false;
            baud_ = *baud;
        }
        // DTR first.  On the usual ESP32 board the way from reset to
        // bootloader must not pass through "RTS off, DTR off".
        if (dtr)
            transport_->set_control_line(control_line::dtr, *dtr);
        if (rts)
            transport_->set_control_line(control_line::rts, *rts);
        return true;
    }

    // -- reading --------------------------------------------------------------

    void read_more()
    {
        if (reading_ || state_ != state::open)
            return;
        if (unacknowledged_ >= device_window)
        {
            read_paused_ = true;
            return;
        }
        reading_ = true;
        transport_->async_read_some(
            asio::buffer(*input_),
            [self = shared_from_this(), from = transport_,
             into = input_](boost::system::error_code ec, std::size_t size)
            { self->on_read(from, ec, size); });
    }

    void on_read(const std::shared_ptr<transport>& from,
                 boost::system::error_code ec, std::size_t size)
    {
        if (from != transport_)
            return; // of a port that was closed since
        reading_ = false;
        const bool line_error = ec && from->is_line_error(ec);
        if (size != 0 || line_error)
            deliver(size, line_error);
        // A write that took too long cancels the read with it.
        const bool carry_on =
            !ec || line_error ||
            (ec == asio::error::operation_aborted && from->is_open());
        if (carry_on)
            read_more();
        else
            lose();
    }

    void deliver(std::size_t size, bool line_error)
    {
        unacknowledged_ += size;
        const std::scoped_lock lock(out_->mutex);
        if (out_->data.empty() && !out_->line_error)
            out_->t_ns = static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    clock_type::now() - began_)
                    .count());
        const auto* const first =
            reinterpret_cast<const std::uint8_t*>(input_->data());
        out_->data.insert(out_->data.end(), first, first + size);
        out_->line_error = out_->line_error || line_error;
        if (std::exchange(out_->posted, true))
            return;
        asio::post(home_.home,
                   [out = out_, link = home_.link, session = number_]
                   { send(*out, link, session); });
    }

    static void send(delivery& out, const plugin_link& link,
                     std::uint64_t session)
    {
        byte_buffer data;
        device_data_message body;
        {
            const std::scoped_lock lock(out.mutex);
            data.swap(out.data);
            body.line_error = std::exchange(out.line_error, false);
            body.t_ns = out.t_ns;
            out.posted = false;
        }
        body.session = session;
        std::size_t at = 0;
        while (at < data.size() || body.line_error)
        {
            const std::size_t size =
                std::min(data.size() - at, max_device_data);
            const auto from = data.begin() + static_cast<std::ptrdiff_t>(at);
            body.data.assign(from, from + static_cast<std::ptrdiff_t>(size));
            if (auto written = encode_as(body))
                link.notify(std::move(*written));
            body.line_error = false;
            at += size;
        }
    }

    void discard()
    {
        std::size_t dropped = 0;
        {
            const std::scoped_lock lock(out_->mutex);
            dropped = out_->data.size();
            out_->data.clear();
            out_->line_error = false;
        }
        // The plugin never saw these, so it will not acknowledge them.
        if (dropped != 0)
            ack(static_cast<std::uint32_t>(dropped));
    }

    // -- writing --------------------------------------------------------------

    void write_more()
    {
        pending_write& now = writes_.front();
        if (now.sent == 0)
        {
            write_timer_.expires_after(write_limit);
            write_timer_.async_wait(
                [self = shared_from_this()](boost::system::error_code ec)
                {
                    if (!ec && self->transport_)
                        self->transport_->cancel();
                });
        }
        transport_->async_write_some(
            asio::buffer(now.data->data() + now.sent,
                         now.data->size() - now.sent),
            [self = shared_from_this(), from = transport_,
             kept = now.data](boost::system::error_code ec, std::size_t size)
            { self->on_written(from, ec, size); });
    }

    void on_written(const std::shared_ptr<transport>& from,
                    boost::system::error_code ec, std::size_t size)
    {
        if (from != transport_ || writes_.empty())
            return; // of a port that was closed since
        pending_write& now = writes_.front();
        now.sent += size;
        if (!ec && now.sent < now.data->size())
        {
            write_more();
            return;
        }
        write_timer_.cancel();
        const std::uint64_t id = now.id;
        writes_.pop_front();
        if (!ec)
            home_.answer(id, ok_answer());
        else if (ec == asio::error::operation_aborted)
            home_.refuse(id, api_errc::timeout, "the device takes no more");
        else
            home_.refuse(id, api_errc::refused, "the device took no bytes");
        if (!writes_.empty())
            write_more();
    }

    // -- steps ----------------------------------------------------------------

    void step()
    {
        while (next_step_ < steps_.size())
        {
            const device_step& now = steps_[next_step_++];
            if (!apply(now.dtr, now.rts, now.baud))
            {
                home_.refuse(std::exchange(steps_id_, 0), api_errc::refused,
                             "the device does not take this speed");
                return;
            }
            if (now.wait_ms == 0)
                continue;
            // Each wait counts from the step before, so delays do not add up.
            step_time_ = std::max(clock_type::now(), step_time_) +
                         milliseconds(now.wait_ms);
            step_timer_.expires_at(step_time_);
            step_timer_.async_wait(
                [self = shared_from_this()](boost::system::error_code ec)
                {
                    if (!ec && self->steps_id_ != 0)
                        self->step();
                });
            return;
        }
        home_.answer(std::exchange(steps_id_, 0), ok_answer());
    }

    // -- a device that goes away ----------------------------------------------

    void lose()
    {
        if (state_ != state::open)
            return;
        state_ = state::lost;
        let_go();
        grace_.expires_after(device_grace);
        grace_.async_wait(
            [self = shared_from_this()](boost::system::error_code ec)
            {
                if (ec || self->state_ != state::lost)
                    return;
                const bool there = find(self->list(), self->path_) != nullptr;
                self->end(there ? device_closed_code::failed
                                : device_closed_code::unplugged,
                          there ? "the device stopped answering"
                                : "the device was unplugged",
                          true);
            });
    }

    /// Closes the transport and answers what waited for it.
    void let_go()
    {
        write_timer_.cancel();
        step_timer_.cancel();
        for (const pending_write& each : writes_)
            home_.refuse(each.id, api_errc::refused, "the device went away");
        writes_.clear();
        if (steps_id_ != 0)
        {
            // A board with its own USB port goes away in the middle of the
            // reset it was asked for.
            home_.answer(std::exchange(steps_id_, 0), ok_answer());
        }
        reading_ = false;
        if (transport_)
        {
            const auto old = std::exchange(transport_, nullptr);
            // RTS first.  Closing drops both lines, and a driver that drops
            // DTR first restarts an ESP32, whose reset is RTS without DTR.
            old->set_control_line(control_line::rts, false);
            old->set_control_line(control_line::dtr, false);
            old->close();
            input_ = std::make_shared<input_buffer>();
        }
    }

    void wait_to_reopen(milliseconds pause)
    {
        step_timer_.expires_after(pause);
        step_timer_.async_wait(
            [self = shared_from_this()](boost::system::error_code ec)
            {
                if (!ec && self->state_ == state::reopening)
                    self->try_reopen();
            });
    }

    void try_reopen()
    {
        const std::vector<listed_device> devices = list();
        const auto found =
            std::ranges::find_if(devices,
                                 [this](const listed_device& each)
                                 {
                                     return identity_.empty()
                                                ? each.path == path_
                                                : each.identity == identity_;
                                 });
        if (found != devices.end() && move_to(found->path) && !open_transport())
        {
            opened(std::exchange(reopen_id_, 0));
            return;
        }
        if (clock_type::now() < reopen_until_)
        {
            wait_to_reopen(reopen_poll);
            return;
        }
        const std::uint64_t id = std::exchange(reopen_id_, 0);
        finish();
        home_.refuse(id, api_errc::timeout, "the device did not come back");
    }

    bool move_to(const std::string& path)
    {
        if (path == path_)
            return true;
        const std::string old = path_;
        if (!take_path(path))
            return false;
        hub_->release(old);
        return true;
    }

    void finish()
    {
        state_ = state::closed;
        grace_.cancel();
        let_go();
        if (reopen_id_ != 0)
            home_.refuse(std::exchange(reopen_id_, 0), api_errc::refused,
                         "the session was closed");
        if (!path_.empty())
            hub_->release(path_);
        if (!took_over_.empty() && hub_->owner.start_port)
            hub_->owner.start_port(std::exchange(took_over_, {}));
        work_.reset();
    }

    const shared_hub hub_;
    const way_home home_;
    const std::uint64_t number_;

    asio::io_context io_{1};
    asio::executor_work_guard<asio::io_context::executor_type> work_{
        io_.get_executor()};
    std::thread thread_;

    /// Guards `ended_`, and `path_` for a reader on another thread.
    std::mutex mutex_;
    bool ended_ = false;
    std::string path_;

    state state_ = state::opening;
    std::string identity_;
    std::string took_over_;
    std::uint32_t baud_ = 0;
    std::shared_ptr<transport> transport_;
    clock_type::time_point began_;

    /// Shared with the handler, as the bytes of a write are.
    using input_buffer = std::array<char, 16384>;
    std::shared_ptr<input_buffer> input_ = std::make_shared<input_buffer>();
    bool reading_ = false;
    bool read_paused_ = false;
    std::size_t unacknowledged_ = 0;
    std::shared_ptr<delivery> out_ = std::make_shared<delivery>();

    std::deque<pending_write> writes_;
    asio::steady_timer write_timer_{io_};

    std::vector<device_step> steps_;
    std::size_t next_step_ = 0;
    std::uint64_t steps_id_ = 0;
    clock_type::time_point step_time_;
    /// Also the wait between two tries to reopen: never both at once.
    asio::steady_timer step_timer_{io_};

    asio::steady_timer grace_{io_};
    std::uint64_t reopen_id_ = 0;
    clock_type::time_point reopen_until_;
};

class device_point final : public extension_handler
{
public:
    device_point(const extension_context& context, shared_hub hub)
        : context_(context), home_{context.executor, context.link},
          hub_(std::move(hub))
    {
    }

    ~device_point() override
    {
        try
        {
            end_all();
        }
        catch (...)
        {
            // best effort: nobody is left to tell.
        }
    }

    bool take(const api_message& message) override
    {
        if (message.op == device_list_message::op())
            list(message);
        else if (message.op == device_open_message::op())
            open(message);
        else if (message.op == device_write_message::op())
            pass<device_write_message>(
                message, [id = message.id](device_session& to,
                                           device_write_message& asked)
                { to.write(id, std::move(asked.data)); });
        else if (message.op == device_ack_message::op())
            pass<device_ack_message>(
                message, [](device_session& to, const device_ack_message& asked)
                { to.ack(asked.bytes); });
        else if (message.op == device_set_message::op())
            pass<device_set_message>(
                message, [id = message.id](device_session& to,
                                           const device_set_message& asked)
                { to.set(id, asked); });
        else if (message.op == device_steps_message::op())
            pass<device_steps_message>(
                message, [id = message.id](device_session& to,
                                           device_steps_message& asked)
                { to.steps(id, std::move(asked.steps)); });
        else if (message.op == device_reopen_message::op())
            pass<device_reopen_message>(
                message, [id = message.id](device_session& to,
                                           const device_reopen_message& asked)
                { to.reopen(id, milliseconds(asked.timeout_ms)); });
        else if (message.op == device_close_message::op())
            pass<device_close_message>(
                message,
                [id = message.id](device_session& to, device_close_message&)
                { to.close(id); });
        else
            return false;
        return true;
    }

    void plugin_gone() override { end_all(); }

private:
    void refuse(std::uint64_t id, api_errc code, const std::string& text) const
    {
        if (id != 0)
            context_.link.answer(id, error_answer(code, text));
    }

    void list(const api_message& message)
    {
        if (!decode_as<device_list_message>(message))
            return refuse(message.id, api_errc::bad_request,
                          "the devices were not asked for as they must be");
        if (!context_.may(permission::serial_devices))
            return refuse(message.id, api_errc::not_granted,
                          "the plugin may not see the serial devices");
        asio::post(hub_->lister,
                   [hub = std::weak_ptr(hub_), home = home_, id = message.id]
                   {
                       const auto locked = hub.lock();
                       if (!locked)
                           return;
                       device_list_result_message body;
                       if (locked->owner.list)
                           body.devices = locked->owner.list();
                       if (body.devices.size() > max_listed_devices)
                           body.devices.resize(max_listed_devices);
                       home.answer_with(id, body);
                   });
    }

    void open(const api_message& message)
    {
        std::string problem;
        auto asked = decode_as<device_open_message>(message, &problem);
        if (!asked)
            return refuse(message.id, api_errc::bad_request, problem);
        if (!context_.may(permission::serial_session))
            return refuse(message.id, api_errc::not_granted,
                          "the plugin may not use a serial device");
        std::erase_if(sessions_,
                      [](const auto& each) { return each.second->over(); });
        if (sessions_.size() >= max_device_sessions)
            return refuse(message.id, api_errc::busy,
                          "the plugin has too many devices open");

        std::vector<std::shared_ptr<device_session>> done;
        std::shared_ptr<device_session> made;
        {
            const std::scoped_lock lock(hub_->mutex);
            if (hub_->closing)
                return refuse(message.id, api_errc::refused,
                              "Studio is closing");
            std::erase_if(hub_->sessions,
                          [&done](const std::shared_ptr<device_session>& each)
                          {
                              if (!each->over())
                                  return false;
                              done.push_back(each);
                              return true;
                          });
            made = std::make_shared<device_session>(hub_, home_, hub_->next++);
            // Inside the lock: the hub joins what it finds in the list.
            made->start(message.id, std::move(*asked));
            hub_->sessions.push_back(made);
        }
        // These have left their work already, so this does not wait.
        for (const auto& each : done)
            each->join();
        sessions_.emplace(made->number(), made);
    }

    template <class M, class Work>
    void pass(const api_message& message, Work work)
    {
        std::string problem;
        auto asked = decode_as<M>(message, &problem);
        if (!asked)
            return refuse(message.id, api_errc::bad_request, problem);
        const auto found = sessions_.find(asked->session);
        if (found != sessions_.end() &&
            found->second->post(
                [work, asked = std::move(*asked)](device_session& to) mutable
                { work(to, asked); }))
            return;
        refuse(message.id, api_errc::refused, "no such session");
    }

    void end_all()
    {
        for (const auto& [number, session] : sessions_)
            static_cast<void>(session->post(
                [](device_session& each)
                { each.end(device_closed_code::host_stopped, {}, false); }));
        sessions_.clear();
    }

    const extension_context context_;
    const way_home home_;
    const shared_hub hub_;
    std::map<std::uint64_t, std::shared_ptr<device_session>> sessions_;
};

} // namespace

device_hub::device_hub(std::shared_ptr<shared> state) : state_(std::move(state))
{
}

std::shared_ptr<device_hub> device_hub::create(device_owner owner)
{
    return std::shared_ptr<device_hub>(
        new device_hub(std::make_shared<shared>(std::move(owner))));
}

device_hub::~device_hub()
{
    try
    {
        std::vector<std::shared_ptr<device_session>> all;
        {
            const std::scoped_lock lock(state_->mutex);
            state_->closing = true;
            all.swap(state_->sessions);
        }
        for (const auto& each : all)
            static_cast<void>(each->post(
                [](device_session& session) {
                    session.end(device_closed_code::host_stopped,
                                "Studio is closing", true);
                }));
        for (const auto& each : all)
            each->join();
        state_->lister.join();
    }
    catch (...)
    {
        // best effort: nothing more can be done at the end of the program.
    }
}

std::unique_ptr<extension_handler>
device_hub::make_point(const extension_context& context)
{
    return std::make_unique<device_point>(context, state_);
}

bool device_hub::take_back(const std::string& path)
{
    const std::scoped_lock lock(state_->mutex);
    return std::ranges::any_of(
        state_->sessions,
        [&path](const std::shared_ptr<device_session>& each)
        {
            return each->holds(path) &&
                   each->post(
                       [](device_session& session)
                       {
                           session.end(device_closed_code::taken_back,
                                       "the device was taken back in Studio",
                                       true);
                       });
        });
}

} // namespace vss::plugin::host
