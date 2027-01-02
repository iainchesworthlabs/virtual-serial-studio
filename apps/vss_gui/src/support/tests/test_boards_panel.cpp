//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Boards plugin (plugins/boards) as a person has it: the program itself,
// started by Studio's own plugin backend, its panel as Studio draws it, and a
// pseudo terminal with a simulated Beken chip where the serial device would
// be.  A pseudo terminal has no control lines, so the "person" takes the power
// off the chip, as with a real module on a bare adapter.
//

#include "qt_wait.hpp"
#include "test_framework.hpp"

#include "backend/service_plugin_backend.hpp"
#include "support/plugin_panel.hpp"

#include <simulated_chip.hpp>
#include <vss/ports/virtual_port.hpp>
#include <vss/studio/studio.hpp>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>

#include <array>
#include <chrono>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace vss::gui;
using namespace vss::gui::support;
namespace plug = vss::plugin;
namespace fs = std::filesystem;

namespace
{

constexpr const char* kPluginId = "com.iainchesworthlabs.boards";
constexpr std::uint32_t kFlashSize = 2U << 20;

/// A chip on the far side of a pseudo terminal, with a thread of its own.
class ChipOnTerminal
{
public:
    explicit ChipOnTerminal(board_flasher::simulated_kind kind)
        : chip_(board_flasher::simulated_chip::make(kind, kFlashSize))
    {
        auto made = vss::create_virtual_port(
            io_.get_executor(), vss::virtual_port_kind::pty, "chip");
        REQUIRE(made);
        port_ = made->port;
        path_ = made->path;
        for (std::size_t at = 0; at < kFlashSize; ++at)
            chip_->flash()[at] = static_cast<std::uint8_t>(at * 7 + at / 4096);
        read();
        look();
        runner_ = std::thread([this] { io_.run(); });
    }
    ~ChipOnTerminal()
    {
        try
        {
            boost::asio::post(io_,
                              [this]
                              {
                                  ending_ = true;
                                  port_->close();
                                  timer_.cancel();
                              });
            runner_.join();
        }
        catch (...)
        {
            // best effort, as at the end of any test.
        }
    }
    ChipOnTerminal(const ChipOnTerminal&) = delete;
    ChipOnTerminal& operator=(const ChipOnTerminal&) = delete;

    const std::string& path() const noexcept { return path_; }

    void power_cycle()
    {
        boost::asio::post(io_, [this] { chip_->power_cycle(); });
    }

    std::vector<std::uint8_t> flash()
    {
        std::promise<std::vector<std::uint8_t>> out;
        boost::asio::post(io_, [&] { out.set_value(chip_->flash()); });
        return out.get_future().get();
    }

private:
    void read()
    {
        port_->async_read_some(
            boost::asio::buffer(into_),
            [this](boost::system::error_code ec, std::size_t size)
            {
                if (ec || ending_)
                    return;
                speed();
                chip_->receive(into_.data(), size);
                read();
            });
    }

    /// The computer's speed is in the settings of the terminal.
    void speed()
    {
        const auto format = port_->peer_format();
        if (format && format->baud_rate != 0 && format->baud_rate != baud_)
        {
            baud_ = format->baud_rate;
            chip_->set_speed(baud_);
        }
    }

    void look()
    {
        if (!writing_)
        {
            speed();
            const auto fresh = chip_->take_output();
            out_.insert(out_.end(), fresh.begin(), fresh.end());
            if (!out_.empty())
                write();
        }
        timer_.expires_after(std::chrono::milliseconds(1));
        timer_.async_wait(
            [this](boost::system::error_code ec)
            {
                if (!ec && !ending_)
                    look();
            });
    }

    void write()
    {
        writing_ = true;
        part_.assign(out_.begin(), out_.end());
        port_->async_write_some(
            boost::asio::buffer(part_),
            [this](boost::system::error_code ec, std::size_t size)
            {
                writing_ = false;
                if (!ec)
                    out_.erase(out_.begin(),
                               out_.begin() +
                                   static_cast<std::ptrdiff_t>(size));
            });
    }

    boost::asio::io_context io_{1};
    boost::asio::steady_timer timer_{io_};
    std::unique_ptr<board_flasher::simulated_chip> chip_;
    std::shared_ptr<vss::transport> port_;
    std::string path_;
    std::uint32_t baud_ = 0;
    std::array<std::uint8_t, 4096> into_{};
    std::deque<std::uint8_t> out_;
    std::vector<std::uint8_t> part_;
    bool writing_ = false;
    bool ending_ = false;
    std::thread runner_;
};

std::vector<std::uint8_t> bytes_of(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

const plugin_view* find_view(const ServicePluginBackend& backend)
{
    const auto snapshot = backend.snapshot();
    for (const plugin_view& each : snapshot->plugins)
        if (each.id == QLatin1String(kPluginId))
            return &each;
    return nullptr;
}

/// Lets the plugin run, as the person does on the Plugins page.
void allow(ServicePluginBackend& backend)
{
    REQUIRE(vss_test::wait_until(
        [&]
        {
            const auto* const view = find_view(backend);
            return view != nullptr &&
                   view->state == plugin_state::needs_decision &&
                   !view->panels.empty();
        },
        30000));
    plugin_decision_request request;
    request.plugin_id = find_view(backend)->id;
    request.hash = find_view(backend)->hash;
    request.granted = {QStringLiteral("serial.devices"),
                       QStringLiteral("serial.session"),
                       QStringLiteral("fs.read"), QStringLiteral("fs.write")};
    request.switch_on = true;
    backend.decide(request);
    REQUIRE(vss_test::wait_until(
        [&]
        {
            const auto state = find_view(backend)->state;
            return state == plugin_state::available ||
                   state == plugin_state::needs_isolation;
        },
        60000));
    if (find_view(backend)->state == plugin_state::needs_isolation)
        backend.set_no_isolation(request.plugin_id, request.hash, true);
    REQUIRE(vss_test::wait_until(
        [&] { return find_view(backend)->state == plugin_state::available; },
        60000));
}

} // namespace

TEST_CASE("boards panel: a Beken module is identified, backed up and written "
          "in Studio's own panel")
{
    if (!vss::supports(vss::virtual_port_kind::pty))
        VSS_SKIP("no pseudo terminal to stand in for a device here");
    QTemporaryDir dir;
    const fs::path root = fs::path(dir.path().toStdWString());
    const fs::path plugins = root / "plugins";
    fs::create_directories(plugins);
    fs::copy(fs::path(VSS_BOARDS_PLUGIN_FOLDER), plugins / kPluginId,
             fs::copy_options::recursive);

    ChipOnTerminal chip(board_flasher::simulated_kind::bk7231n);
    vss::studio studio;
    service_plugin_options options;
    plug::plugin_root user;
    user.directory = plugins;
    user.scope = plug::plugin_scope::for_user;
    options.roots.push_back(user);
    options.trust_file = root / "settings" / "trust.json";
    options.data_root = root / "data";
    options.user_root = plugins;
    options.seed = 1;
    options.studio = &studio;
    options.hub = &studio.engine();
    options.serial_devices = [path = chip.path()]
    {
        vss::serial_device_info device;
        device.path = path;
        device.description = "USB serial adapter";
        device.identity = "usb:1a86:7523@1-2:00:";
        return std::vector<vss::serial_device_info>{device};
    };
    ServicePluginBackend backend(std::move(options));
    allow(backend);

    const QString id = QString::fromLatin1(kPluginId);
    PluginPanel panel(backend, id, QStringLiteral("boards"));
    panel.resize(1280, 800);
    panel.show();
    backend.open_panel(id, QStringLiteral("boards"));
    panel.set_confirmer([](const QString&, const QString&, bool)
                        { return true; });
    std::string answer;
    panel.set_asker([&](const plugin_panel_ask&, const QString&)
                    { return QString::fromStdString(answer); });

    const auto shown =
        [&](const std::function<bool()>& wanted, const char* what)
    {
        const bool seen = vss_test::wait_until(
            [&]
            {
                panel.refresh();
                return wanted();
            },
            30000);
        if (!seen)
            throw vss_test::failure(
                std::string("never saw ") + what + "; the status is \"" +
                panel.status_label()->text().toStdString() + "\"");
    };
    const auto status = [&](const char* start)
    {
        shown(
            [&] {
                return panel.status_label()->text().startsWith(
                    QLatin1String(start));
            },
            start);
    };
    const auto picture = [&](const char* name)
    {
        // For a person who looks at the panel; not part of the test.
        const QString folder = qEnvironmentVariable("VSS_TEST_PICTURES");
        if (folder.isEmpty())
            return;
        // The page is laid out again in the next turns of the event loop.
        vss_test::wait_until([] { return false; }, 100);
        panel.grab().save(folder + QLatin1Char('/') + QLatin1String(name) +
                          QStringLiteral(".png"));
    };
    const auto press = [&](const char* action)
    {
        const QString name = QString::fromLatin1(action);
        shown(
            [&]
            {
                auto* const button = panel.action_button(name);
                return button != nullptr && button->isEnabled();
            },
            action);
        panel.action_button(name)->click();
    };
    const auto with_power_cycle = [&](const char* result)
    {
        // A chip that is still in its start-up program needs no power cycle.
        const auto cycle_until =
            std::chrono::steady_clock::now() + std::chrono::seconds(20);
        bool pictured = false;
        while (
            !panel.status_label()->text().startsWith(QLatin1String(result)) &&
            std::chrono::steady_clock::now() < cycle_until)
        {
            if (panel.status_label()->text().startsWith(
                    QLatin1String("Waiting for the board")))
            {
                if (!std::exchange(pictured, true))
                    picture("waiting");
                chip.power_cycle();
            }
            vss_test::wait_until(
                [&]
                {
                    panel.refresh();
                    return panel.status_label()->text().startsWith(
                        QLatin1String(result));
                },
                3000);
        }
        status(result);
    };

    shown(
        [&]
        {
            auto* const table = panel.list_table(QStringLiteral("devices"));
            return table != nullptr && table->rowCount() == 1;
        },
        "the device");
    panel.list_table(QStringLiteral("devices"))->selectRow(0);
    auto* const family =
        qobject_cast<QComboBox*>(panel.control(QStringLiteral("family")));
    REQUIRE(family != nullptr);
    family->setCurrentIndex(1);
    Q_EMIT family->activated(1);
    // The speed that a chip starts at: through a pseudo terminal, its answer
    // to a change of speed comes before the change.
    auto* const speed =
        qobject_cast<QComboBox*>(panel.control(QStringLiteral("speed")));
    REQUIRE(speed != nullptr);
    speed->setCurrentIndex(0);
    Q_EMIT speed->activated(0);
    picture("chosen");

    press("identify");
    with_power_cycle("Found a BK7231N");
    picture("identified");

    const auto before = chip.flash();
    answer = (root / "backup.bin").generic_string();
    press("back_up");
    with_power_cycle("Saved all 2 MB of the BK7231N");
    REQUIRE(bytes_of(root / "backup.bin") == before);
    picture("saved");

    answer = (root / "backup.bin").generic_string();
    press("erase");
    with_power_cycle("Erased the flash memory");
    REQUIRE(chip.flash() == std::vector<std::uint8_t>(kFlashSize, 0xFF));
    press("restore");
    with_power_cycle("Restored backup.bin");
    REQUIRE(chip.flash() == before);
    picture("restored");
}
