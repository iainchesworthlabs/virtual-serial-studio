//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The studio's side of the vsscom driver. A hosted runner has no driver, so
// most of these cases pin the protocol the guest scripts and the driver share,
// and what the client reports when the driver is absent. One case runs the
// client against the real driver; it is skipped unless VSS_TEST_DRIVER=1, which
// the Windows guest script sets.
//

#include <vss/ports/loopback_transport.hpp>
#include <vss/ports/vcom_driver.hpp>
#include <vss/studio/studio.hpp>

#include "platform/windows/device_control.hpp"
#include <vss/testkit/harness.hpp>

#include "test_framework.hpp"

#include <boost/asio/buffer.hpp>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <windows.h>
#include <winioctl.h>
#include <devpropdef.h>
#include <ntddser.h>

#include <vsscom/public.h>
#include <vsscom_helper/protocol.h>

using namespace vss;

TEST_CASE("driver client: the control codes are the ones the guest scripts use")
{
    // test-driver.ps1 spells these out; a change here must change it too.
    REQUIRE_EQ(static_cast<unsigned long>(IOCTL_VSSCOM_GET_VERSION), 0x80002000ul);
    REQUIRE_EQ(static_cast<unsigned long>(IOCTL_VSSCOM_HUB_GET_STATE), 0x80002004ul);
    REQUIRE_EQ(static_cast<unsigned long>(IOCTL_VSSCOM_HUB_WAIT_STATE), 0x80002008ul);
    REQUIRE_EQ(static_cast<unsigned long>(IOCTL_VSSCOM_HUB_SET_LINES), 0x8000200Cul);
    REQUIRE_EQ(static_cast<unsigned long>(IOCTL_VSSCOM_HUB_REVOKE), 0x80002010ul);
    REQUIRE_EQ(static_cast<unsigned long>(IOCTL_VSSCOM_HUB_LINE_ERROR),
               0x80002014ul);
    REQUIRE_EQ(static_cast<unsigned long>(IOCTL_VSSCOM_HUB_READ_BREAKS),
               0x80002018ul);
    REQUIRE_EQ(static_cast<int>(VSSCOM_VERSION), 6);
}

TEST_CASE("driver client: a line error has the layout and the bits the driver reads")
{
    // Three 32-bit words, and the bits of SERIAL_ERROR_* in ntddser.h, which
    // the driver hands to ClearCommError as they are.
    REQUIRE_EQ(sizeof(VSSCOM_HUB_LINE_ERROR), 12u);
    REQUIRE_EQ(offsetof(VSSCOM_HUB_LINE_ERROR, Errors), 0u);
    REQUIRE_EQ(offsetof(VSSCOM_HUB_LINE_ERROR, HasByte), 4u);
    REQUIRE_EQ(offsetof(VSSCOM_HUB_LINE_ERROR, Byte), 8u);
    REQUIRE_EQ(static_cast<unsigned long>(VSSCOM_LINE_ERROR_BREAK),
               static_cast<unsigned long>(SERIAL_ERROR_BREAK));
    REQUIRE_EQ(static_cast<unsigned long>(VSSCOM_LINE_ERROR_FRAMING),
               static_cast<unsigned long>(SERIAL_ERROR_FRAMING));
    REQUIRE_EQ(static_cast<unsigned long>(VSSCOM_LINE_ERROR_OVERRUN),
               static_cast<unsigned long>(SERIAL_ERROR_OVERRUN));
    REQUIRE_EQ(static_cast<unsigned long>(VSSCOM_LINE_ERROR_QUEUE_OVERRUN),
               static_cast<unsigned long>(SERIAL_ERROR_QUEUEOVERRUN));
    REQUIRE_EQ(static_cast<unsigned long>(VSSCOM_LINE_ERROR_PARITY),
               static_cast<unsigned long>(SERIAL_ERROR_PARITY));
}

TEST_CASE("driver client: a line error for a transport that is not a driver port is refused")
{
    boost::asio::io_context io;
    auto loopback = loopback_transport::create(io.get_executor(), "x");
    const auto raised =
        raise_driver_line_error(*loopback, driver_line_error::parity);
    REQUIRE(!raised.has_value());
    REQUIRE_EQ(raised.error(), make_error_code(errc::invalid_argument));
}

TEST_CASE("driver client: the break and write marks have the layout the driver fills")
{
    // The driver copies its own records over these structures, so the sizes and
    // places must be the ones vsscom_core.h has.
    REQUIRE_EQ(sizeof(VSSCOM_BREAK_MARK), std::size_t{40});
    REQUIRE_EQ(offsetof(VSSCOM_BREAK_MARK, OnTime), std::size_t{0});
    REQUIRE_EQ(offsetof(VSSCOM_BREAK_MARK, OffTime), std::size_t{8});
    REQUIRE_EQ(offsetof(VSSCOM_BREAK_MARK, OnOffset), std::size_t{16});
    REQUIRE_EQ(offsetof(VSSCOM_BREAK_MARK, OffOffset), std::size_t{24});
    REQUIRE_EQ(offsetof(VSSCOM_BREAK_MARK, Flags), std::size_t{32});
    REQUIRE_EQ(sizeof(VSSCOM_WRITE_MARK), std::size_t{24});
    REQUIRE_EQ(offsetof(VSSCOM_WRITE_MARK, Offset), std::size_t{8});
    REQUIRE_EQ(offsetof(VSSCOM_WRITE_MARK, Parity), std::size_t{16});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_MARKS, QpcFrequency), std::size_t{0});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_MARKS, BreakCount), std::size_t{8});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_MARKS, WriteCount), std::size_t{12});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_MARKS, BreaksDropped), std::size_t{16});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_MARKS, WritesMerged), std::size_t{20});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_MARKS, Breaks), std::size_t{24});
    REQUIRE_EQ(sizeof(VSSCOM_HUB_MARKS), std::size_t{24 + 40 * 64 + 24 * 256});
    REQUIRE_EQ(static_cast<unsigned>(VSSCOM_BREAK_MARK_OPEN), 1u);
}

TEST_CASE("driver client: the hub state has the layout the driver fills")
{
    // Thirteen 32-bit words, in the order the guest script reads them.
    REQUIRE_EQ(sizeof(VSSCOM_HUB_STATE), std::size_t{52});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_STATE, Generation), std::size_t{0});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_STATE, AppOpen), std::size_t{4});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_STATE, Dtr), std::size_t{24});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_STATE, Lines), std::size_t{36});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_STATE, TxQueued), std::size_t{40});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_STATE, AppProcessId), std::size_t{44});
    REQUIRE_EQ(offsetof(VSSCOM_HUB_STATE, BreakCount), std::size_t{48});
    REQUIRE_EQ(sizeof(VSSCOM_VERSION_INFO), std::size_t{8});

    // The line bits are the modem status bits Windows uses.
    REQUIRE_EQ(static_cast<unsigned>(VSSCOM_LINE_MASK), 0xF0u);
    REQUIRE_EQ(static_cast<unsigned>(VSSCOM_LINE_CTS), static_cast<unsigned>(MS_CTS_ON));
    REQUIRE_EQ(static_cast<unsigned>(VSSCOM_LINE_DSR), static_cast<unsigned>(MS_DSR_ON));
    REQUIRE_EQ(static_cast<unsigned>(VSSCOM_LINE_RI), static_cast<unsigned>(MS_RING_ON));
    REQUIRE_EQ(static_cast<unsigned>(VSSCOM_LINE_DCD), static_cast<unsigned>(MS_RLSD_ON));
}

TEST_CASE("driver client: the control device has the codes and layout the guest scripts use")
{
    // test-driver.ps1 spells these out in CtlIo; a change here must change it too.
    REQUIRE_EQ(static_cast<unsigned long>(IOCTL_VSSCOM_CTL_GET_VERSION), 0x80002040ul);
    REQUIRE_EQ(static_cast<unsigned long>(IOCTL_VSSCOM_CTL_CREATE_PORT), 0x80002044ul);
    REQUIRE_EQ(static_cast<unsigned long>(IOCTL_VSSCOM_CTL_DESTROY_PORT), 0x80002048ul);
    REQUIRE_EQ(static_cast<unsigned long>(IOCTL_VSSCOM_CTL_LIST_PORTS), 0x8000204Cul);
    REQUIRE_EQ(static_cast<unsigned long>(IOCTL_VSSCOM_CTL_GET_OWNER), 0x80002050ul);
    REQUIRE_EQ(sizeof(VSSCOM_CTL_OWNER), std::size_t{8 + VSSCOM_CTL_MAX_SID_BYTES});
    REQUIRE_EQ(offsetof(VSSCOM_CTL_OWNER, Sid), std::size_t{8});

    REQUIRE_EQ(sizeof(VSSCOM_CTL_VERSION_INFO), std::size_t{8});
    REQUIRE_EQ(sizeof(VSSCOM_CTL_CREATE), std::size_t{8});
    REQUIRE_EQ(sizeof(VSSCOM_CTL_PORT), std::size_t{4});
    REQUIRE_EQ(sizeof(VSSCOM_CTL_LIST_ENTRY), std::size_t{8});
    REQUIRE_EQ(offsetof(VSSCOM_CTL_LIST, Ports), std::size_t{4});
    REQUIRE_EQ(sizeof(VSSCOM_CTL_LIST),
               std::size_t{4 + 8 * VSSCOM_CTL_MAX_PORTS});
    REQUIRE_EQ(static_cast<int>(VSSCOM_CTL_MAX_PORTS), 32);
    REQUIRE_EQ(static_cast<int>(VSSCOM_CTL_MAX_PORTS_PER_USER), 16);
    REQUIRE_EQ(static_cast<int>(VSSCOM_CTL_VERSION), 1);
}

TEST_CASE("driver client: the instance id of a port made on demand is predictable")
{
    // The client looks for this device instance id after CREATE_PORT.
    wchar_t suffix[16]{};
    std::swprintf(suffix, 16, VSSCOM_PORT_INSTANCE_FORMAT, 10ul);
    REQUIRE(std::wstring(suffix) == L"000A");
    REQUIRE(std::wstring(VSSCOM_PORT_HARDWARE_ID) == L"VSSCOM\\PORT");
}

namespace
{

using namespace std::chrono_literals;

/// Reads once from a transport and waits for the answer on this thread.
std::size_t transport_read(transport& port, void* data, std::size_t size)
{
    using answer = std::pair<boost::system::error_code, std::size_t>;
    auto promise = std::make_shared<std::promise<answer>>();
    auto future = promise->get_future();
    port.async_read_some(boost::asio::buffer(data, size),
                         [promise](boost::system::error_code ec, std::size_t n)
                         { promise->set_value({ec, n}); });
    REQUIRE(future.wait_for(10s) == std::future_status::ready);
    const answer got = future.get();
    REQUIRE(!got.first);
    return got.second;
}

void transport_write(transport& port, const char* text)
{
    using answer = std::pair<boost::system::error_code, std::size_t>;
    auto promise = std::make_shared<std::promise<answer>>();
    auto future = promise->get_future();
    port.async_write_some(boost::asio::buffer(text, std::strlen(text)),
                          [promise](boost::system::error_code ec, std::size_t n)
                          { promise->set_value({ec, n}); });
    REQUIRE(future.wait_for(10s) == std::future_status::ready);
    const answer got = future.get();
    REQUIRE(!got.first);
    REQUIRE_EQ(got.second, std::strlen(text));
}

/// Shows a break to the program and waits until the transport is done with it.
void transport_break(transport& port)
{
    auto promise = std::make_shared<std::promise<boost::system::error_code>>();
    auto future = promise->get_future();
    port.async_write_break(line_break{},
                           [promise](boost::system::error_code ec, std::size_t)
                           { promise->set_value(ec); });
    REQUIRE(future.wait_for(10s) == std::future_status::ready);
    REQUIRE(!future.get());
}

HANDLE open_com(const std::string& name)
{
    return ::CreateFileA(("\\\\.\\" + name).c_str(), GENERIC_READ | GENERIC_WRITE,
                         0, nullptr, OPEN_EXISTING, 0, nullptr);
}

/// Waits until the COM name cannot be opened any more.
bool wait_gone(const std::string& name)
{
    const auto until = std::chrono::steady_clock::now() + 60s;
    while (std::chrono::steady_clock::now() < until)
    {
        const auto handle = open_com(name);
        if (handle == INVALID_HANDLE_VALUE)
            return true;
        ::CloseHandle(handle);
        std::this_thread::sleep_for(250ms);
    }
    return false;
}

/// Ends the requests a program has waiting on `handle` when the case has not
/// finished with it in `limit`.  A wait for an event that never comes then
/// fails the case (`ERROR_OPERATION_ABORTED`) instead of holding it for ever.
class io_deadline
{
public:
    io_deadline(HANDLE handle, std::chrono::seconds limit)
        : watcher_([this, handle, limit] { watch(handle, limit); })
    {
    }

    io_deadline(const io_deadline&) = delete;
    io_deadline& operator=(const io_deadline&) = delete;

    ~io_deadline()
    {
        {
            const std::lock_guard lock(mutex_);
            finished_ = true;
        }
        changed_.notify_one();
        watcher_.join();
    }

private:
    void watch(HANDLE handle, std::chrono::seconds limit)
    {
        std::unique_lock lock(mutex_);
        const auto until = std::chrono::steady_clock::now() + limit;
        // After the limit every request the case starts is ended as well, so
        // the case reaches a failing check whichever call it was in.
        while (!finished_)
        {
            if (changed_.wait_until(lock, until) == std::cv_status::timeout)
            {
                ::CancelIoEx(handle, nullptr);
                changed_.wait_for(lock, 100ms);
            }
        }
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    bool finished_ = false;
    std::thread watcher_;
};

} // namespace

// The one case that needs the driver. It runs in a Windows guest with the
// driver installed (drivers/windows/test/test-client.ps1 sets the variable) and
// is skipped everywhere else.
TEST_CASE("driver client: against the real driver, a port is made, carries bytes and goes")
{
    char enabled[8]{};
    const DWORD length = ::GetEnvironmentVariableA("VSS_TEST_DRIVER", enabled,
                                                   sizeof(enabled));
    if (length != 1 || enabled[0] != '1')
        VSS_SKIP("needs the driver: set VSS_TEST_DRIVER=1 in a guest that has it");

    REQUIRE(driver_available());
    REQUIRE(!driver_version().empty());

    boost::asio::io_context io;
    auto guard = boost::asio::make_work_guard(io);
    std::thread runner([&io] { io.run(); });
    auto stop = [&]
    {
        guard.reset();
        io.stop();
        runner.join();
    };

    try
    {
        auto first = create_driver_port(io.get_executor(), "guest test one");
        REQUIRE(first.has_value());
        const std::string name = first->path;
        REQUIRE(name.rfind("COM", 0) == 0);
        REQUIRE(first->kind == virtual_port_kind::windows_driver);
        transport& hub = *first->port;
        REQUIRE(hub.is_open());

        // A second request makes another port, and the two do not meet.
        auto second = create_driver_port(io.get_executor(), "guest test two");
        REQUIRE(second.has_value());
        REQUIRE(second->path != name);

        const auto app = open_com(name);
        REQUIRE(app != INVALID_HANDLE_VALUE);
        COMMTIMEOUTS timeouts{};
        timeouts.ReadIntervalTimeout = 100;
        timeouts.ReadTotalTimeoutConstant = 5000;
        REQUIRE(::SetCommTimeouts(app, &timeouts) != FALSE);

        // Application to hub.
        DWORD done = 0;
        REQUIRE(::WriteFile(app, "hello hub", 9, &done, nullptr) != FALSE);
        REQUIRE_EQ(done, DWORD{9});
        char buffer[64]{};
        std::size_t got = 0;
        while (got < 9)
            got += transport_read(hub, buffer + got, sizeof(buffer) - got);
        REQUIRE(std::string(buffer, got) == "hello hub");

        // Hub to application.
        transport_write(hub, "hello app");
        char reply[64]{};
        REQUIRE(::ReadFile(app, reply, 9, &done, nullptr) != FALSE);
        REQUIRE_EQ(done, DWORD{9});
        REQUIRE(std::string(reply, done) == "hello app");

        // The lines the application drives reach the hub, and the hub's reach
        // the application.
        REQUIRE(hub.supports_control_lines());
        REQUIRE(::EscapeCommFunction(app, SETDTR) != FALSE);
        hub.refresh_lines();
        REQUIRE(hub.lines().dtr());
        REQUIRE(!hub.lines().rts());
        hub.set_control_line(control_line::cts, true);
        DWORD status = 0;
        REQUIRE(::GetCommModemStatus(app, &status) != FALSE);
        REQUIRE((status & MS_CTS_ON) != 0);

        // Closing the transport takes its port away.
        ::CloseHandle(app);
        hub.close();
        REQUIRE(wait_gone(name));

        // The other port is untouched.
        REQUIRE(second->port->is_open());
        const std::string other = second->path;
        second->port->close();
        REQUIRE(wait_gone(other));
    }
    catch (...)
    {
        stop();
        throw;
    }
    stop();
}

// Needs the driver too (test-client.ps1, test C3): a line error raised through
// the transport reaches a program as it would on hardware.
TEST_CASE("driver client: against the real driver, a line error reaches the program")
{
    char enabled[8]{};
    const DWORD length = ::GetEnvironmentVariableA("VSS_TEST_DRIVER", enabled,
                                                   sizeof(enabled));
    if (length != 1 || enabled[0] != '1')
        VSS_SKIP("needs the driver: set VSS_TEST_DRIVER=1 in a guest that has it");

    boost::asio::io_context io;
    auto guard = boost::asio::make_work_guard(io);
    std::thread runner([&io] { io.run(); });
    auto stop = [&]
    {
        guard.reset();
        io.stop();
        runner.join();
    };

    try
    {
        auto made = create_driver_port(io.get_executor(), "guest line errors");
        REQUIRE(made.has_value());
        const std::string name = made->path;
        transport& hub = *made->port;

        // With no program on the port the error is dropped, and the call still
        // succeeds.
        REQUIRE(raise_driver_line_error(hub, driver_line_error::overrun));
        // An empty write takes its turn, so the driver has dropped the error
        // before the program opens the port.
        transport_write(hub, "");

        const auto app = open_com(name);
        REQUIRE(app != INVALID_HANDLE_VALUE);
        COMMTIMEOUTS timeouts{};
        timeouts.ReadIntervalTimeout = 100;
        timeouts.ReadTotalTimeoutConstant = 5000;
        REQUIRE(::SetCommTimeouts(app, &timeouts) != FALSE);
        REQUIRE(::SetCommMask(app, EV_ERR | EV_BREAK) != FALSE);

        // The waits below have no timeout of their own: an event that is lost
        // must fail the case, not hold it.
        std::optional<io_deadline> deadline;
        deadline.emplace(app, 60s);

        DWORD errors = 0xFFFFFFFFul;
        REQUIRE(::ClearCommError(app, &errors, nullptr) != FALSE);
        REQUIRE_EQ(errors, DWORD{0});

        // A parity error between bytes: the call returns before the driver has
        // raised it, so the event is what says it has arrived.
        transport_write(hub, "ab");
        REQUIRE(raise_driver_line_error(hub, driver_line_error::parity,
                                        std::uint8_t{'x'}));
        transport_write(hub, "cd");
        DWORD events = 0;
        REQUIRE(::WaitCommEvent(app, &events, nullptr) != FALSE);
        REQUIRE_EQ(events, DWORD{EV_ERR});
        REQUIRE(::ClearCommError(app, &errors, nullptr) != FALSE);
        REQUIRE_EQ(errors, DWORD{CE_RXPARITY});
        REQUIRE(::ClearCommError(app, &errors, nullptr) != FALSE);
        REQUIRE_EQ(errors, DWORD{0});
        char text[16]{};
        DWORD done = 0;
        REQUIRE(::ReadFile(app, text, 5, &done, nullptr) != FALSE);
        REQUIRE(std::string(text, done) == "abxcd");

        // Each kind, as the name ClearCommError gives it.
        const std::pair<driver_line_error, DWORD> kinds[] = {
            {driver_line_error::framing, CE_FRAME},
            {driver_line_error::overrun, CE_OVERRUN},
            {driver_line_error::break_condition, CE_BREAK},
        };
        for (const auto& [kind, reported] : kinds)
        {
            REQUIRE(raise_driver_line_error(hub, kind));
            REQUIRE(::WaitCommEvent(app, &events, nullptr) != FALSE);
            const DWORD expected = kind == driver_line_error::break_condition
                                       ? DWORD{EV_BREAK}
                                       : DWORD{EV_ERR};
            REQUIRE_EQ(events, expected);
            REQUIRE(::ClearCommError(app, &errors, nullptr) != FALSE);
            REQUIRE_EQ(errors, reported);
        }

        // A full receive queue raises no event; a break after it says both
        // have arrived, because requests keep their order.
        REQUIRE(raise_driver_line_error(hub, driver_line_error::queue_overrun));
        REQUIRE(raise_driver_line_error(hub, driver_line_error::break_condition));
        REQUIRE(::WaitCommEvent(app, &events, nullptr) != FALSE);
        REQUIRE_EQ(events, DWORD{EV_BREAK});
        REQUIRE(::ClearCommError(app, &errors, nullptr) != FALSE);
        REQUIRE_EQ(errors, DWORD{CE_RXOVER | CE_BREAK});

        deadline.reset();
        ::CloseHandle(app);

        // A closed transport refuses.
        hub.close();
        REQUIRE(!raise_driver_line_error(hub, driver_line_error::parity)
                     .has_value());
        REQUIRE(wait_gone(name));
    }
    catch (...)
    {
        stop();
        throw;
    }
    stop();
}

// The user-mode driver can take requests that are under way together in any
// order. Many rounds, because one round seldom shows it. test-client.ps1 runs it
// as C9.
TEST_CASE("driver client: against the real driver, line errors and breaks keep their place")
{
    char enabled[8]{};
    const DWORD length = ::GetEnvironmentVariableA("VSS_TEST_DRIVER", enabled,
                                                   sizeof(enabled));
    if (length != 1 || enabled[0] != '1')
        VSS_SKIP("needs the driver: set VSS_TEST_DRIVER=1 in a guest that has it");

    boost::asio::io_context io;
    auto guard = boost::asio::make_work_guard(io);
    std::thread runner([&io] { io.run(); });
    auto stop = [&]
    {
        guard.reset();
        io.stop();
        runner.join();
    };

    constexpr int rounds = 2000;
    int wrong_bytes = 0;
    int late_breaks = 0;
    try
    {
        auto made = create_driver_port(io.get_executor(), "guest order test");
        REQUIRE(made.has_value());
        transport& hub = *made->port;
        const auto app = open_com(made->path);
        REQUIRE(app != INVALID_HANDLE_VALUE);
        COMMTIMEOUTS timeouts{};
        timeouts.ReadTotalTimeoutConstant = 5000;
        REQUIRE(::SetCommTimeouts(app, &timeouts) != FALSE);

        for (int round = 0; round < rounds; ++round)
        {
            transport_write(hub, "ab");
            REQUIRE(raise_driver_line_error(hub, driver_line_error::parity,
                                            std::uint8_t{'x'}));
            REQUIRE(raise_driver_line_error(hub, driver_line_error::parity,
                                            std::uint8_t{'y'}));
            transport_write(hub, "cd");
            char text[16]{};
            DWORD done = 0;
            REQUIRE(::ReadFile(app, text, 6, &done, nullptr) != FALSE);
            if (std::string(text, done) != "abxycd")
                ++wrong_bytes;

            // A break is done when the program can see it: what follows it may
            // go out then.
            DWORD errors = 0;
            REQUIRE(::ClearCommError(app, &errors, nullptr) != FALSE);
            transport_break(hub);
            REQUIRE(::ClearCommError(app, &errors, nullptr) != FALSE);
            if (errors != DWORD{CE_BREAK})
                ++late_breaks;
            // The next round starts with the break out of the way.
            transport_write(hub, "");
            REQUIRE(::ClearCommError(app, &errors, nullptr) != FALSE);
        }
        ::CloseHandle(app);
    }
    catch (...)
    {
        stop();
        throw;
    }
    stop();
    std::printf("wrong order in %d and late breaks in %d of %d rounds\n",
                wrong_bytes, late_breaks, rounds);
    REQUIRE_EQ(wrong_bytes, 0);
    REQUIRE_EQ(late_breaks, 0);
}

// The studio's hang-up and disconnect on a driver port, as a program on the
// port sees them. test-client.ps1 runs it as C4.
TEST_CASE("driver client: against the real driver, a hang-up and a disconnect reach the program")
{
    char enabled[8]{};
    const DWORD length = ::GetEnvironmentVariableA("VSS_TEST_DRIVER", enabled,
                                                   sizeof(enabled));
    if (length != 1 || enabled[0] != '1')
        VSS_SKIP("needs the driver: set VSS_TEST_DRIVER=1 in a guest that has it");

    studio app;
    const auto made =
        app.create_virtual_port("guest faults", virtual_port_kind::windows_driver);
    REQUIRE(made.has_value());
    const std::shared_ptr<endpoint> port = *made;
    const endpoint_id id = port->id();
    const auto names = app.driver_ports();
    REQUIRE(names.contains(id));
    const std::string name = names.at(id);

    // With no program on the port both succeed and change nothing.
    REQUIRE(app.inject_fault(id, fault_kind::hangup));
    REQUIRE(app.inject_fault(id, fault_kind::disconnect));
    REQUIRE_EQ(port->state(), endpoint_state::open);

    const HANDLE program = open_com(name);
    REQUIRE(program != INVALID_HANDLE_VALUE);
    HANDLE next = INVALID_HANDLE_VALUE;
    {
        // The waits below have no timeout of their own.
        const io_deadline deadline(program, 60s);

        // The carrier and the ready line are up, as with a modem on line.
        REQUIRE(!port->set_line(control_line::dcd, true));
        REQUIRE(!port->set_line(control_line::dsr, true));
        REQUIRE(!port->set_line(control_line::cts, true));
        DWORD status = 0;
        REQUIRE(::GetCommModemStatus(program, &status) != FALSE);
        REQUIRE_EQ(status & (MS_RLSD_ON | MS_DSR_ON | MS_CTS_ON),
                   DWORD{MS_RLSD_ON | MS_DSR_ON | MS_CTS_ON});
        // Setting the mask drops the events of the lines going up.
        REQUIRE(::SetCommMask(program, EV_RLSD | EV_DSR | EV_CTS) != FALSE);

        // A hang-up drops the carrier and the ready line and nothing else.
        REQUIRE(app.inject_fault(id, fault_kind::hangup));
        REQUIRE(::GetCommModemStatus(program, &status) != FALSE);
        REQUIRE_EQ(status & (MS_RLSD_ON | MS_DSR_ON | MS_CTS_ON),
                   DWORD{MS_CTS_ON});
        // The two lines drop one after the other, so the program is told in
        // one event or in two.
        DWORD seen = 0;
        for (int round = 0;
             round < 2 && seen != DWORD{EV_RLSD | EV_DSR}; ++round)
        {
            DWORD events = 0;
            REQUIRE(::WaitCommEvent(program, &events, nullptr) != FALSE);
            seen |= events;
        }
        REQUIRE_EQ(seen, DWORD{EV_RLSD | EV_DSR});
        REQUIRE(!port->lines().dcd());
        REQUIRE(!port->lines().dsr());
        REQUIRE_EQ(port->state(), endpoint_state::open);

        // A disconnect: the program's handle stops working, as that of an
        // unplugged device does, and the port stays for the next program.
        REQUIRE(app.inject_fault(id, fault_kind::disconnect));
        REQUIRE(::GetCommModemStatus(program, &status) == FALSE);
        char byte = 0;
        DWORD done = 0;
        REQUIRE(::WriteFile(program, &byte, 1, &done, nullptr) == FALSE);
        REQUIRE_EQ(port->state(), endpoint_state::open);

        next = open_com(name);
        REQUIRE(next != INVALID_HANDLE_VALUE);
        REQUIRE(::GetCommModemStatus(next, &status) != FALSE);
    }
    ::CloseHandle(next);
    ::CloseHandle(program);

    REQUIRE(app.remove_port(id));
    REQUIRE(wait_gone(name));
}

// Two driver ports joined as by a null-modem cable, and a program on each: what
// one does with DTR and RTS is what the other sees on DSR, DCD and CTS, with no
// byte sent. test-client.ps1 runs it as C6.
TEST_CASE("driver client: against the real driver, DTR and RTS cross a link between two ports")
{
    char enabled[8]{};
    const DWORD length = ::GetEnvironmentVariableA("VSS_TEST_DRIVER", enabled,
                                                   sizeof(enabled));
    if (length != 1 || enabled[0] != '1')
        VSS_SKIP("needs the driver: set VSS_TEST_DRIVER=1 in a guest that has it");

    studio app;
    const auto left =
        app.create_virtual_port("guest lines a", virtual_port_kind::windows_driver);
    REQUIRE(left.has_value());
    const auto right =
        app.create_virtual_port("guest lines b", virtual_port_kind::windows_driver);
    REQUIRE(right.has_value());
    REQUIRE(app.connect("guest lines a", "guest lines b").has_value());
    const auto names = app.driver_ports();
    const std::string name_a = names.at((*left)->id());
    const std::string name_b = names.at((*right)->id());

    const HANDLE a = open_com(name_a);
    REQUIRE(a != INVALID_HANDLE_VALUE);
    const HANDLE b = open_com(name_b);
    REQUIRE(b != INVALID_HANDLE_VALUE);

    // Waits until the program on `port` sees exactly `wanted` of the lines
    // that a cable drives.
    const auto sees = [](HANDLE port, DWORD wanted)
    {
        const auto until = std::chrono::steady_clock::now() + 5s;
        do
        {
            DWORD status = 0;
            if (::GetCommModemStatus(port, &status) != FALSE &&
                (status & (MS_CTS_ON | MS_DSR_ON | MS_RLSD_ON)) == wanted)
                return true;
            std::this_thread::sleep_for(5ms);
        } while (std::chrono::steady_clock::now() < until);
        return false;
    };
    const DWORD ready = MS_DSR_ON | MS_RLSD_ON;

    for (const auto& [from, to] : {std::pair{a, b}, std::pair{b, a}})
    {
        REQUIRE(::EscapeCommFunction(from, CLRDTR) != FALSE);
        REQUIRE(::EscapeCommFunction(from, CLRRTS) != FALSE);
        REQUIRE(sees(to, 0));
        REQUIRE(::EscapeCommFunction(from, SETDTR) != FALSE);
        REQUIRE(sees(to, ready));
        REQUIRE(::EscapeCommFunction(from, SETRTS) != FALSE);
        REQUIRE(sees(to, ready | MS_CTS_ON));
        REQUIRE(::EscapeCommFunction(from, CLRDTR) != FALSE);
        REQUIRE(sees(to, MS_CTS_ON));
        REQUIRE(::EscapeCommFunction(from, CLRRTS) != FALSE);
        REQUIRE(sees(to, 0));
    }

    // Both ends move at once, again and again: neither is left with a line
    // from before the last change.
    for (int round = 0; round < 100; ++round)
    {
        const bool up = round % 2 == 0;
        std::thread other(
            [b, up]
            {
                ::EscapeCommFunction(b, up ? SETDTR : CLRDTR);
                ::EscapeCommFunction(b, up ? SETRTS : CLRRTS);
            });
        ::EscapeCommFunction(a, up ? SETDTR : CLRDTR);
        ::EscapeCommFunction(a, up ? SETRTS : CLRRTS);
        other.join();
        const DWORD wanted = up ? ready | MS_CTS_ON : DWORD{0};
        REQUIRE(sees(a, wanted));
        REQUIRE(sees(b, wanted));
    }

    // Bytes still cross after all that.
    DWORD done = 0;
    REQUIRE(::WriteFile(a, "x", 1, &done, nullptr) != FALSE);
    COMMTIMEOUTS timeouts{};
    timeouts.ReadTotalTimeoutConstant = 5000;
    REQUIRE(::SetCommTimeouts(b, &timeouts) != FALSE);
    char byte = 0;
    REQUIRE(::ReadFile(b, &byte, 1, &done, nullptr) != FALSE);
    REQUIRE_EQ(done, DWORD{1});
    REQUIRE_EQ(byte, 'x');

    ::CloseHandle(a);
    ::CloseHandle(b);
    REQUIRE(app.remove_port((*left)->id()));
    REQUIRE(app.remove_port((*right)->id()));
    REQUIRE(wait_gone(name_a));
    REQUIRE(wait_gone(name_b));
}

// The wait for a driver's next change can start just after the stop that is
// meant to end it. An opportunistic lock on a file stands in for the driver:
// that request also stays pending until something happens.
TEST_CASE("driver client: a stop also ends a request that starts after it")
{
    wchar_t folder[MAX_PATH + 1]{};
    REQUIRE(::GetTempPathW(MAX_PATH + 1, folder) != 0);
    const std::wstring name = std::wstring(folder) + L"vss-stop-test-" +
                              std::to_wstring(::GetCurrentProcessId());
    const HANDLE file = ::CreateFileW(
        name.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, CREATE_ALWAYS,
        FILE_FLAG_OVERLAPPED | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    const HANDLE stop = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    REQUIRE(stop != nullptr);

    const auto request = [&]
    {
        return detail::control(file, FSCTL_REQUEST_OPLOCK_LEVEL_1, nullptr, 0,
                               nullptr, 0, nullptr, stop);
    };
    const auto ends = [&](std::future<bool>& pending)
    {
        const bool ended = pending.wait_for(5s) == std::future_status::ready;
        // So that the case fails and does not hang.
        while (pending.wait_for(50ms) != std::future_status::ready)
            ::CancelIoEx(file, nullptr);
        return ended;
    };

    auto before = std::async(std::launch::async, request);
    const bool waits = before.wait_for(200ms) == std::future_status::timeout;
    ::SetEvent(stop);
    const bool first_ended = ends(before);
    auto after = std::async(std::launch::async, request);
    const bool second_ended = ends(after);
    ::CloseHandle(stop);
    ::CloseHandle(file);

    REQUIRE(waits);
    REQUIRE(first_ended);
    REQUIRE(second_ended);
    REQUIRE(!before.get());
    REQUIRE(!after.get());
}

// The program changes a line, and the transport closes a moment later: about
// when its thread has reported the change and waits for the next one. The moment
// differs in each round. test-client.ps1 runs it as C7.
TEST_CASE("driver client: against the real driver, a port closes just after its program changes a line")
{
    char enabled[8]{};
    const DWORD length = ::GetEnvironmentVariableA("VSS_TEST_DRIVER", enabled,
                                                   sizeof(enabled));
    if (length != 1 || enabled[0] != '1')
        VSS_SKIP("needs the driver: set VSS_TEST_DRIVER=1 in a guest that has it");

    boost::asio::io_context io;
    auto guard = boost::asio::make_work_guard(io);
    std::thread runner([&io] { io.run(); });

    int made_ports = 0;
    int slow_closes = 0;
    constexpr int rounds = 100;
    for (int round = 0; round < rounds && slow_closes == 0; ++round)
    {
        auto made = create_driver_port(io.get_executor(), "guest close test");
        if (!made)
            break;
        const HANDLE app = open_com(made->path);
        if (app == INVALID_HANDLE_VALUE)
            break;
        ++made_ports;
        ::EscapeCommFunction(app, CLRDTR);
        std::this_thread::sleep_for(5ms);

        std::promise<void> closed;
        auto done = closed.get_future();
        ::EscapeCommFunction(app, SETDTR);
        // Too short for a sleep.
        const auto moment = std::chrono::steady_clock::now() +
                            std::chrono::microseconds(4 * round);
        while (std::chrono::steady_clock::now() < moment)
        {
        }
        std::thread closer(
            [&]
            {
                made->port->close();
                closed.set_value();
            });
        if (done.wait_for(5s) != std::future_status::ready)
        {
            ++slow_closes;
            // One more change ends a wait that the close missed, so that the
            // case fails and does not hang.
            while (done.wait_for(50ms) != std::future_status::ready)
            {
                ::EscapeCommFunction(app, CLRDTR);
                ::EscapeCommFunction(app, SETDTR);
            }
        }
        closer.join();
        ::CloseHandle(app);
    }

    guard.reset();
    io.stop();
    runner.join();
    REQUIRE_EQ(slow_closes, 0);
    REQUIRE_EQ(made_ports, rounds);
}

// A second driver port stands in for a board: one Studio holds its hub end and
// the other opens its COM port as a real device.  A program does the reset that
// an upload tool does, and the board sees it.  test-client.ps1 runs it as C8.
TEST_CASE("driver client: against the real driver, a device gets the DTR and "
          "RTS of the program")
{
    char enabled[8]{};
    const DWORD length =
        ::GetEnvironmentVariableA("VSS_TEST_DRIVER", enabled, sizeof(enabled));
    if (length != 1 || enabled[0] != '1')
        VSS_SKIP(
            "needs the driver: set VSS_TEST_DRIVER=1 in a guest that has it");

    studio bench;
    const auto board = bench.create_virtual_port(
        "guest board", virtual_port_kind::windows_driver);
    REQUIRE(board.has_value());
    const std::string board_name = bench.driver_ports().at((*board)->id());

    studio app;
    serial_settings settings;
    settings.follow_program = true;
    const auto device =
        app.attach_serial("device", "serial://" + board_name, settings);
    REQUIRE(device.has_value());
    const auto port = app.create_virtual_port(
        "guest upload", virtual_port_kind::windows_driver);
    REQUIRE(port.has_value());
    REQUIRE(app.connect("device", "guest upload").has_value());
    const std::string port_name = app.driver_ports().at((*port)->id());

    const auto board_sees = [&board](bool dtr, bool rts)
    {
        return vss::testkit::wait_until(
            [&]
            {
                const auto lines = (*board)->lines();
                return lines.dtr() == dtr && lines.rts() == rts;
            },
            5s);
    };
    REQUIRE(board_sees(true, true));

    const HANDLE program = open_com(port_name);
    REQUIRE(program != INVALID_HANDLE_VALUE);
    const auto set = [program](bool dtr, bool rts)
    {
        return ::EscapeCommFunction(program, dtr ? SETDTR : CLRDTR) != FALSE &&
               ::EscapeCommFunction(program, rts ? SETRTS : CLRRTS) != FALSE;
    };
    for (int round = 0; round < 10; ++round)
    {
        REQUIRE(set(false, true)); // reset
        REQUIRE(board_sees(false, true));
        REQUIRE(set(true, false)); // boot pin held as the reset ends
        REQUIRE(board_sees(true, false));
        REQUIRE(set(false, false));
        REQUIRE(board_sees(false, false));
    }

    // The speed goes with the lines, as it does for a faster upload.
    DCB dcb{};
    dcb.DCBlength = sizeof(dcb);
    REQUIRE(::GetCommState(program, &dcb) != FALSE);
    dcb.BaudRate = 460800;
    REQUIRE(::SetCommState(program, &dcb) != FALSE);
    REQUIRE(vss::testkit::wait_until(
        [&]
        {
            const auto format = (*board)->peer_format();
            return format && format->baud_rate == 460800;
        },
        5s));

    // The program leaves, and Studio holds both lines high again.
    ::CloseHandle(program);
    REQUIRE(board_sees(true, true));

    REQUIRE(app.remove_port((*device)->id()));
    REQUIRE(app.remove_port((*port)->id()));
    REQUIRE(bench.remove_port((*board)->id()));
    REQUIRE(wait_gone(port_name));
    REQUIRE(wait_gone(board_name));
}

TEST_CASE("driver client: without the driver it says so and takes nothing")
{
    if (driver_available())
        return; // a machine with the driver installed: covered in the guests

    boost::asio::io_context io;
    REQUIRE(driver_version().empty());
    REQUIRE_EQ(create_driver_port(io.get_executor(), "x"),
               make_error_code(errc::unsupported));
}

namespace
{

/// A COM number nothing resolves, from `first` up.
unsigned free_com_number(unsigned first)
{
    for (unsigned number = first; number <= 255; ++number)
    {
        char target[256];
        if (::QueryDosDeviceA(("COM" + std::to_string(number)).c_str(), target,
                              sizeof(target)) == 0)
            return number;
    }
    return 0;
}

bool helper_service_present()
{
    return ::WaitNamedPipeW(VssComHelperPipeName, 1) != FALSE ||
           ::GetLastError() != ERROR_FILE_NOT_FOUND;
}

} // namespace

// Needs the driver and the helper service in a guest, like the case above, and
// changes the COM numbers of ports it makes. test-client.ps1 runs it as C2.
TEST_CASE("driver client: COM numbers with the helper service")
{
    char enabled[8]{};
    const DWORD length = ::GetEnvironmentVariableA("VSS_TEST_DRIVER", enabled,
                                                   sizeof(enabled));
    if (length != 1 || enabled[0] != '1')
        VSS_SKIP("needs the driver: set VSS_TEST_DRIVER=1 in a guest that has it");
    if (!helper_service_present())
        VSS_SKIP("needs the helper service (install-driver.ps1 -Helper)");

    const unsigned first = free_com_number(100);
    const unsigned second = free_com_number(first + 1);
    REQUIRE(first != 0 && second != 0);

    boost::asio::io_context io;
    auto guard = boost::asio::make_work_guard(io);
    std::thread runner([&io] { io.run(); });
    auto stop = [&]
    {
        guard.reset();
        io.stop();
        runner.join();
    };

    try
    {
        // A port made with a number has it.
        auto made = create_driver_port(io.get_executor(), "numbered", first);
        REQUIRE(made.has_value());
        const std::string name1 = "COM" + std::to_string(first);
        const std::string name2 = "COM" + std::to_string(second);
        REQUIRE(made->path == name1);
        transport& hub = *made->port;
        REQUIRE(hub.public_path() == name1);

        // A number another device has is refused, and no port is left over.
        auto taken = create_driver_port(io.get_executor(), "taken", first);
        REQUIRE(!taken.has_value());
        REQUIRE_EQ(taken.error(), make_error_code(errc::already_exists));

        // The driver names the program that opens the port, and the transport
        // logs it with the time.
        std::mutex notes_mutex;
        std::vector<std::string> notes;
        hub.set_notice_sink(
            [&](std::string text)
            {
                const std::lock_guard lock(notes_mutex);
                notes.push_back(std::move(text));
            });
        const auto noted = [&](const std::string& what)
        {
            const auto until = std::chrono::steady_clock::now() + 10s;
            while (std::chrono::steady_clock::now() < until)
            {
                {
                    const std::lock_guard lock(notes_mutex);
                    for (const auto& note : notes)
                    {
                        if (note.find(what) != std::string::npos)
                            return true;
                    }
                }
                std::this_thread::sleep_for(50ms);
            }
            return false;
        };

        {
            const auto idle = driver_peer(name1);
            REQUIRE(idle.has_value());
            REQUIRE(!idle->open);
            REQUIRE_EQ(idle->process_id, std::uint32_t{0});
        }
        HANDLE app = open_com(name1);
        REQUIRE(app != INVALID_HANDLE_VALUE);
        REQUIRE(noted("a program opened the port"));
        {
            const auto busy = driver_peer(name1);
            REQUIRE(busy.has_value());
            REQUIRE(busy->open);
            REQUIRE_EQ(busy->process_id, static_cast<std::uint32_t>(::GetCurrentProcessId()));
        }

        // With a program on the port the number cannot change.
        REQUIRE_EQ(set_driver_com_number(hub, second),
                   make_error_code(errc::device_busy));
        ::CloseHandle(app);
        REQUIRE(noted("the program closed the port"));
        REQUIRE(!vss_test::require_value(driver_peer(name1)).open);

        // A read that is waiting survives the change.  A read that ends with
        // no bytes only says that the program's lines or settings changed, so
        // it is started again, as the endpoint does.
        std::promise<std::pair<boost::system::error_code, std::size_t>> answered;
        auto future = answered.get_future();
        char buffer[16]{};
        std::function<void()> arm;
        arm = [&]
        {
            hub.async_read_some(
                boost::asio::buffer(buffer, sizeof(buffer)),
                [&](boost::system::error_code ec, std::size_t n)
                {
                    if (!ec && n == 0)
                        arm();
                    else
                        answered.set_value({ec, n});
                });
        };
        arm();

        const auto renamed = set_driver_com_number(hub, second);
        REQUIRE(renamed.has_value());
        REQUIRE(*renamed == name2);
        REQUIRE(hub.public_path() == name2);
        REQUIRE(driver_peer(name2).has_value());
        REQUIRE(!driver_peer(name1).has_value());

        // The old name is gone, the new one opens, and the read is still ours.
        const auto old_name = open_com(name1);
        REQUIRE(old_name == INVALID_HANDLE_VALUE);
        app = open_com(name2);
        REQUIRE(app != INVALID_HANDLE_VALUE);
        DWORD done = 0;
        REQUIRE(::WriteFile(app, "after", 5, &done, nullptr) != FALSE);
        REQUIRE(future.wait_for(10s) == std::future_status::ready);
        const auto got = future.get();
        REQUIRE(!got.first);
        REQUIRE(std::string(buffer, got.second) == "after");
        ::CloseHandle(app);

        // The number it left is free for the next port.
        auto reused = create_driver_port(io.get_executor(), "reused", first);
        REQUIRE(reused.has_value());
        REQUIRE(reused->path == name1);

        // A number outside the range is refused before anything happens.
        REQUIRE_EQ(set_driver_com_number(hub, 0),
                   make_error_code(errc::invalid_argument));

        reused->port->close();
        hub.close();
        REQUIRE(wait_gone(name2));
        REQUIRE(wait_gone(name1));
    }
    catch (...)
    {
        stop();
        throw;
    }
    stop();
}

TEST_CASE("driver client: against the real driver, a break falls between the bytes written around it")
{
    char enabled[8]{};
    const DWORD length = ::GetEnvironmentVariableA("VSS_TEST_DRIVER", enabled,
                                                   sizeof(enabled));
    if (length != 1 || enabled[0] != '1')
        VSS_SKIP("needs the driver: set VSS_TEST_DRIVER=1 in a guest that has it");

    boost::asio::io_context io;
    auto guard = boost::asio::make_work_guard(io);
    std::thread runner([&io] { io.run(); });
    auto stop = [&]
    {
        guard.reset();
        io.stop();
        runner.join();
    };

    // What the hub saw, in order: the bytes, and a letter for each break item.
    // A break is reported just before the read it comes after completes, so it
    // goes in the log behind that read's bytes.
    struct seen
    {
        std::mutex mutex;
        std::string log;
        std::string reported;
        std::vector<line_break> breaks;
        std::vector<time_point> stamps;
    };
    auto record = std::make_shared<seen>();

    try
    {
        auto made = create_driver_port(io.get_executor(), "guest break test");
        REQUIRE(made.has_value());
        transport& hub = *made->port;
        const auto app = open_com(made->path);
        REQUIRE(app != INVALID_HANDLE_VALUE);

        hub.set_break_sink(
            [record](const line_break& item)
            {
                const std::lock_guard lock(record->mutex);
                record->reported += item.phase == break_phase::begin ? "[b]"
                                    : item.phase == break_phase::end ? "[e]"
                                                                     : "[c]";
                record->breaks.push_back(item);
            });

        // A read that is always waiting, as the endpoint's is.
        auto buffer = std::make_shared<std::array<char, 256>>();
        std::function<void()> arm;
        std::atomic<bool> running{true};
        arm = [&]
        {
            if (!running.load())
                return;
            hub.async_read_some(
                boost::asio::buffer(*buffer),
                [&, record, buffer](boost::system::error_code ec, std::size_t n)
                {
                    if (ec)
                        return;
                    {
                        const std::lock_guard lock(record->mutex);
                        record->log.append(buffer->data(), n);
                        record->log += std::exchange(record->reported, {});
                    }
                    arm();
                });
        };
        arm();

        DWORD done = 0;
        REQUIRE(::WriteFile(app, "AB", 2, &done, nullptr) != FALSE);
        const auto before = clock_type::now();
        REQUIRE(::EscapeCommFunction(app, SETBREAK) != FALSE);
        const auto begun = clock_type::now();
        std::this_thread::sleep_for(5ms);
        REQUIRE(::EscapeCommFunction(app, CLRBREAK) != FALSE);
        const auto ended = clock_type::now();
        REQUIRE(::WriteFile(app, "CD", 2, &done, nullptr) != FALSE);

        const auto until = clock_type::now() + 10s;
        for (;;)
        {
            {
                const std::lock_guard lock(record->mutex);
                if (record->log == "AB[c]CD" || record->log == "AB[b][e]CD")
                    break;
            }
            REQUIRE(clock_type::now() < until);
            std::this_thread::sleep_for(10ms);
        }

        {
            const std::lock_guard lock(record->mutex);
            const line_break& last = record->breaks.back();
            REQUIRE(last.measured);
            // steady_clock and the driver's counter share a base: the start is
            // between the two readings of the clock around the call.
            REQUIRE(record->breaks.front().start >= before);
            REQUIRE(record->breaks.front().start <= begun);
            REQUIRE(last.when() >= begun + 4ms);
            REQUIRE(last.when() <= ended);
            REQUIRE(last.duration >= 4ms);
            REQUIRE(last.duration < 100ms);
        }

        running = false;
        hub.cancel();
        ::CloseHandle(app);
        hub.close();
        REQUIRE(wait_gone(made->path));
    }
    catch (...)
    {
        stop();
        throw;
    }
    stop();
}
