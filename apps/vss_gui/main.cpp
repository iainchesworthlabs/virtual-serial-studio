//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "backend/agent_link.hpp"
#include "backend/engine_studio_backend.hpp"
#include "backend/licence_store.hpp"
#include "backend/plugin_places.hpp"
#include "backend/service_plugin_backend.hpp"
#include "language/language_choice.hpp"
#include "profiling/profiled_application.hpp"
#include "profiling/profiling_controller.hpp"
#include "profiling/stall_watchdog.hpp"
#include "rendering/render_mode.hpp"
#include "rendering/render_state.hpp"
#include "shell/shell_window.hpp"
#include "shell/single_instance.hpp"
#include "shell/studio_tray.hpp"
#include "support/app_identity.hpp"
#include "support/build_info.hpp"
#include "support/console.hpp"
#include "support/debug_access.hpp"
#include "support/running_setup.hpp"
#include "support/settings.hpp"
#include "support/stall_probe.hpp"
#include "theme/icon_provider.hpp"
#include "theme/theme.hpp"
#include "updates/network_transport.hpp"
#include "updates/program_updates.hpp"
#include "widgets/gallery.hpp"

#include <vss/core/profile.hpp>
#include <vss/core/profiling.hpp>
#include <vss/license/license.hpp>
#include <vss/license/store.hpp>
#include <vss/studio/studio.hpp>
#include <vss/studio/studio_access.hpp>

#include <QAction>
#include <QApplication>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPixmap>
#include <QSettings>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <thread>
#include <utility>

namespace
{

/// Ends the Tracy session when the program is about to exit. It sits after the
/// application object and before everything that owns threads, so by the time
/// it runs the studio and the window are gone.
struct ProfilingSession
{
    ~ProfilingSession() { vss::profiling::shutdown(); }
};

} // namespace

int main(int argc, char* argv[])
try
{
    // First of all, so that anything printed from here on reaches the
    // terminal that ran us (Windows builds the program without a console).
    vss::gui::support::attach_parent_console();

    bool selftest = false;
    bool screenshot = false;
    for (int index = 1; index < argc; ++index)
    {
        if (std::strcmp(argv[index], "--selftest") == 0)
            selftest = true;
        if (std::strncmp(argv[index], "--screenshot", 12) == 0)
            screenshot = true;
    }

    // Profiling is off unless asked for: --profile, --profile=PORT,
    // --profile-remote, VSS_PROFILE=1. Debug builds ask for it themselves,
    // except for the unattended self-test and screenshot runs, which start it
    // only when it was asked for in so many words.
    auto profile = vss::profiling::request_from_environment(
        vss::profiling::default_on() && !selftest && !screenshot);
    for (int index = 1; index < argc; ++index)
        static_cast<void>(vss::profiling::take_argument(argv[index], profile));

    // The self-test and the documentation screenshot are headless by
    // contract: set the platform plugin before QApplication reads it.  The
    // accessibility pass also runs at 200 percent scale through a separate
    // CTest entry, which sets QT_SCALE_FACTOR before this process starts.
    if (selftest || screenshot)
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));

    // Fractional display scales (125, 150 percent) must reach the renderer
    // unrounded.  Rounding 150 percent up to 200 or down to 100 resamples
    // every glyph and icon, which is the main cause of soft text.  Qt 6
    // defaults to this; say so explicitly so a Qt default change or an
    // environment override cannot bring the rounding back.
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    vss::gui::ProfiledApplication application(argc, argv);
    const ProfilingSession profiling_session;
    vss::gui::ProfiledApplication::install_loop_marks();
    VSS_PROFILE_THREAD("gui.main");
    if (profile.enable)
    {
        const auto started = vss::profiling::start(profile);
        if (started)
        {
            std::fprintf(stderr, "%s\n",
                         vss::profiling::describe(*started).c_str());
            VSS_PROFILE_MESSAGE("gui.startup");
        }
        else
        {
            std::fprintf(stderr, "vss_gui: cannot start profiling: %s\n",
                         started.error().message().c_str());
        }
    }
    vss::gui::support::apply_application_identity();
    QApplication::setApplicationDisplayName(
        vss::gui::support::application_name());
    QApplication::setApplicationVersion(
        vss::gui::support::current_version_string());
    // Settings, Performance, Profiling is remembered here, as soon as the
    // settings store has its name. An explicit --no-profile or VSS_PROFILE=0
    // wins over it, and so do the unattended runs.
    if (!profile.enable && !selftest && !screenshot)
    {
        bool declined =
            qEnvironmentVariable("VSS_PROFILE") == QLatin1String("0");
        for (int index = 1; index < argc; ++index)
            declined = declined ||
                       std::strcmp(argv[index], "--no-profile") == 0;
        if (!declined &&
            vss::gui::support::load_ui_settings().profile_on_start)
        {
            auto remembered = profile;
            remembered.enable = true;
            const auto started = vss::profiling::start(remembered);
            if (started)
            {
                std::fprintf(stderr, "%s\n",
                             vss::profiling::describe(*started).c_str());
                VSS_PROFILE_MESSAGE("gui.startup");
            }
        }
    }
    // How the canvas is drawn: GPU or CPU. The command line (--render=auto,
    // hardware or software) wins over VSS_RENDER, which wins over the saved
    // setting. The GPU is confirmed later, when the canvas has a device; if it
    // has none the canvas falls back to the CPU and says so.
    {
        vss::gui::rendering::initialise(
            vss::gui::support::load_ui_settings().render_mode,
            qEnvironmentVariable("VSS_RENDER"),
            vss::gui::rendering::render_argument(application.arguments()));
        // Qt only asks the graphics device for GPU timings when it is told
        // to when the device is made, at the first window. Reading them makes
        // the canvas wait for the GPU in every frame (several milliseconds a
        // frame while the window is resized), so the GPU zone (gui.gpu.frame)
        // is recorded only when VSS_PROFILE_GPU=1 asks for it and the profiler
        // is already recording by then. Timings only; nothing leaves this
        // computer.
        if (qEnvironmentVariable("VSS_PROFILE_GPU") == QLatin1String("1") &&
            vss::profiling::current().current ==
                vss::profiling::state::recording &&
            !qEnvironmentVariableIsSet("QSG_RHI_PROFILE"))
        {
            qputenv("QSG_RHI_PROFILE", QByteArrayLiteral("1"));
        }
    }
    // The icon of every window and of the taskbar or dock entry, from the Qt
    // resource. The desktop file name lets a Linux desktop pair the window with
    // the icon in the hicolor theme that vss_gui.desktop names.
    QGuiApplication::setDesktopFileName(QStringLiteral("vss_gui"));
    QGuiApplication::setWindowIcon(
        vss::gui::IconProvider::instance().app_icon());
    vss::gui::apply_language();

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Virtual Serial Studio - a tool for real, virtual "
                       "and networked serial ports."));
    const QCommandLineOption help_option = parser.addHelpOption();
    const QCommandLineOption version_option = parser.addVersionOption();
    const QCommandLineOption selftest_option(
        QStringLiteral("selftest"),
        QStringLiteral("Run the headless end-to-end check (offscreen "
                       "platform), print the result and exit."));
    parser.addOption(selftest_option);
    const QCommandLineOption screenshot_option(
        QStringLiteral("screenshot"),
        QStringLiteral("Render the main window to <file> and exit (headless)."),
        QStringLiteral("file"));
    parser.addOption(screenshot_option);
    const QCommandLineOption background_option(
        QStringLiteral("background"),
        QStringLiteral("Start in the notification area and start the ports "
                       "that were running before. Quits at once when there "
                       "are none. This is what start at sign-in runs."));
    parser.addOption(background_option);
    // What the release job asks of an installed copy: a package that came
    // without a TLS backend could never check for updates, and that is
    // found there and not at a person's first check (docs/updates.md,
    // section 7.4).
    const QCommandLineOption check_tls_option(
        QStringLiteral("check-tls"),
        QStringLiteral("Say whether this copy can make a secure connection, "
                       "which the check for updates needs, and exit. It "
                       "makes no connection."));
    parser.addOption(check_tls_option);
    // A restart as administrator starts the new Studio before the old one has
    // quit; this waits for the old one instead of handing it the window.
    QCommandLineOption replace_option(QStringLiteral("replace"),
                                      QStringLiteral("Wait for a running "
                                                     "Studio to quit, then "
                                                     "take its place."));
    replace_option.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(replace_option);
    // Read before the parser runs, by rendering::initialise; declared here so
    // that --help lists it and the parser accepts it.
    const QCommandLineOption render_option(
        QStringLiteral("render"),
        QStringLiteral("Draw the canvas with the GPU or the CPU: auto, "
                       "hardware or software. Wins over VSS_RENDER and the "
                       "setting."),
        QStringLiteral("mode"));
    parser.addOption(render_option);
    // The profiling options are read before the parser runs; they are declared
    // here so --help lists them, and filtered out of what the parser sees.
    const QCommandLineOption profile_option(
        QStringLiteral("profile"),
        QStringLiteral("Start the Tracy profiler listener on this computer "
                       "only (--profile=<port> picks the port; VSS_PROFILE=1 "
                       "does the same)."));
    parser.addOption(profile_option);
    const QCommandLineOption profile_remote_option(
        QStringLiteral("profile-remote"),
        QStringLiteral("Start the profiler and let other computers connect."));
    parser.addOption(profile_remote_option);
    const QCommandLineOption no_profile_option(
        QStringLiteral("no-profile"),
        QStringLiteral("Do not start the profiler, even where it is on by "
                       "default."));
    parser.addOption(no_profile_option);
    {
        QStringList arguments = application.arguments();
        arguments.erase(std::remove_if(arguments.begin() + 1, arguments.end(),
                                       [](const QString& argument)
                                       {
                                           vss::profiling::request ignored;
                                           return vss::profiling::take_argument(
                                               argument.toStdString(), ignored);
                                       }),
                        arguments.end());
        // process() would show --help, --version and a bad argument in a
        // message box on Windows when no console is attached (a pipe in CI, a
        // double click), and a message box has nobody to click it in a script.
        // They are printed to the standard streams instead, whatever the
        // platform, with the exit codes process() gives them.
        if (!parser.parse(arguments))
        {
            std::fprintf(stderr, "%s\n",
                         parser.errorText().toLocal8Bit().constData());
            return 1;
        }
        if (parser.isSet(version_option))
        {
            std::fprintf(stdout, "%s %s\n",
                         QCoreApplication::applicationName()
                             .toLocal8Bit()
                             .constData(),
                         QCoreApplication::applicationVersion()
                             .toLocal8Bit()
                             .constData());
            std::fflush(stdout);
            return 0;
        }
        if (parser.isSet(help_option))
        {
            std::fprintf(stdout, "%s",
                         parser.helpText().toLocal8Bit().constData());
            std::fflush(stdout);
            return 0;
        }
        if (parser.isSet(check_tls_option))
        {
            const bool available =
                vss::gui::updates::NetworkTransport::tls_available();
            std::fputs(available ? "TLS is available.\n"
                                 : "TLS is not available.\n",
                       available ? stdout : stderr);
            std::fflush(available ? stdout : stderr);
            return available ? 0 : 1;
        }
    }

    const bool headless = parser.isSet(selftest_option) ||
                          parser.isSet(screenshot_option) ||
                          qEnvironmentVariableIsSet("VSS_WIDGET_GALLERY");
    const bool hidden_start = parser.isSet(background_option);

    // One Studio per user.  A second one shows the first and leaves, so the
    // Start menu brings back a Studio that runs in the notification area.
    vss::gui::SingleInstance instance(vss::gui::SingleInstance::default_name());
    if (!headless)
    {
        const bool replace = parser.isSet(replace_option);
        if (!replace && instance.activate_running())
            return 0;
        static_cast<void>(instance.listen(replace ? 15000 : 0));
    }

    if (qEnvironmentVariableIsSet("VSS_WIDGET_GALLERY"))
    {
        vss::gui::Theme::instance().initialise();
        vss::gui::WidgetGallery gallery;
        gallery.resize(1240, 900);
        gallery.show();
        return application.exec();
    }

    try
    {
        // The ports run in this process, or in the background agent when the
        // person chose that.  An agent that cannot be had is no reason to run
        // nothing: the ports then run here, and the window says so.
        std::unique_ptr<vss::studio> studio;
        std::unique_ptr<vss::gui::AgentLink> agent;
        std::unique_ptr<vss::studio_access> access;
        QString agent_failure;
        if (!headless && vss::gui::support::load_ui_settings().ports_in_agent)
        {
            agent = std::make_unique<vss::gui::AgentLink>();
            auto connected = agent->connect_studio();
            if (connected)
            {
                access = std::move(*connected);
            }
            else
            {
                agent_failure = vss::gui::error_text(connected.error());
                agent.reset();
            }
        }
        if (!access)
        {
            studio = std::make_unique<vss::studio>(vss::studio_options{});
            access = vss::make_local_access(*studio);
        }
        vss::gui::EngineStudioBackend backend(std::move(access));
        if (agent)
        {
            backend.set_background_agent(true);
            QObject::connect(agent.get(), &vss::gui::AgentLink::lost, &backend,
                             &vss::gui::EngineStudioBackend::note_engine_lost);
            QObject::connect(agent.get(), &vss::gui::AgentLink::back, &backend,
                             &vss::gui::EngineStudioBackend::note_engine_back);
        }
        {
            // The licence files on this computer. They are read from disk
            // and checked here; nothing is fetched or sent.
            vss::license::store_options licences =
                vss::license::default_store_options();
            const auto built =
                vss::license::parse_time(vss::gui::support::current_build_info()
                                             .build_time.toStdString());
            if (built)
                licences.build_time = *built;
            backend.set_licence_store(
                std::make_unique<vss::gui::licence_store>(std::move(licences)));
        }
        // The plugin service of this process: it finds, checks, starts and
        // stops plugins on threads of its own, never the GUI thread. The
        // licence in use tells it whether an official plugin is licensed.
        // A plugin works on a hub in this process, so with the ports in the
        // agent there are none.
        vss::gui::ServicePluginBackend* plugin_host = nullptr;
        if (studio)
        {
            vss::gui::service_plugin_options plugin_options =
                vss::gui::default_service_plugin_options();
            // A plugin that was granted it records from Studio's own hub.
            plugin_options.hub = &studio->engine();
            plugin_options.studio = studio.get();
            const vss::license::store_options licence_folders =
                vss::license::default_store_options();
            plugin_options.licence_user_directory =
                licence_folders.user_directory;
            plugin_options.licence_machine_directory =
                licence_folders.machine_directory;
            auto plugins = std::make_unique<vss::gui::ServicePluginBackend>(
                std::move(plugin_options));
            vss::gui::ServicePluginBackend* host = plugins.get();
            plugin_host = host;
            // The places a plugin may record are published from here, on the
            // GUI thread, whenever the setup changes. One short timer joins
            // a burst of changes into one table.
            auto* places_timer = new QTimer(host);
            places_timer->setSingleShot(true);
            places_timer->setInterval(100);
            vss::hub* const hub = &studio->engine();
            const auto publish_places = [&backend, host, hub]
            {
                host->set_places(vss::gui::make_plugin_place_table(backend));
                host->set_writable_ports(
                    vss::gui::make_plugin_endpoint_table(backend, *hub));
            };
            QObject::connect(places_timer, &QTimer::timeout, host,
                             publish_places);
            for (auto signal : {&vss::gui::StudioBackend::ports_changed,
                                &vss::gui::StudioBackend::links_changed})
            {
                QObject::connect(&backend, signal, places_timer,
                                 qOverload<>(&QTimer::start));
            }
            QObject::connect(&backend, &vss::gui::StudioBackend::lines_changed,
                             places_timer, qOverload<>(&QTimer::start));
            publish_places();
            const auto tell_plugins_of_licence = [&backend, host]
            {
                const vss::gui::licence_view now = backend.licence();
                host->set_licence(now.status,
                                  vss::gui::licence_file_in_use(now));
            };
            tell_plugins_of_licence();
            QObject::connect(&backend,
                             &vss::gui::StudioBackend::licence_changed, host,
                             tell_plugins_of_licence);
            backend.set_plugin_backend(std::move(plugins));
        }
        // Debug access (docs/debug-api.md): off until a person turns it on in
        // Settings. Not for a run that shows no window to a person.
        if (!headless && studio)
        {
            vss::gui::support::DebugAccess::instance().attach(
                *studio, backend.plugin_backend());
        }
        if (parser.isSet(screenshot_option))
        {
            // Review images must be repeatable regardless of the user's saved
            // mode; this path never runs on normal startup.
            QSettings().setValue(
                QStringLiteral("ui/advanced"),
                qEnvironmentVariableIsSet("VSS_SCREENSHOT_ADVANCED"));
        }
        // The check for updates (docs/updates.md). It is made before the
        // window so that it outlives it, and not at all for a run that shows
        // no window to a person. Making it sends nothing: a request is made
        // only when the person asks for a check or has turned the automatic
        // check on.
        std::unique_ptr<vss::gui::updates::ProgramUpdates> updates;
        if (!headless)
        {
            updates = std::make_unique<vss::gui::updates::ProgramUpdates>(
                vss::gui::support::current_build_info().version);
        }
        vss::gui::ShellWindow window(backend);
        if (updates)
        {
            window.set_update_service(&updates->service());
            QObject::connect(&window,
                             &vss::gui::ShellWindow::update_dialog_requested,
                             &window,
                             &vss::gui::ShellWindow::show_update_dialog);
            // The installer has started: Studio closes as Quit does, which
            // stops the running ports.
            QObject::connect(&updates->service(),
                             &vss::gui::updates::UpdateService::quit_requested,
                             &window, &vss::gui::ShellWindow::quit_studio,
                             Qt::QueuedConnection);
        }

        // The probe plots every stretch in which the GUI thread did not return
        // to its event loop (see docs/profiling.md). It follows the profiler:
        // it runs while Tracy is recording and stops when it is paused, so a
        // dormant program carries no extra timer.
        vss::gui::support::StallProbe stall_probe;
        bool stall_probe_running = false;
        const auto follow_profiler = [&stall_probe, &stall_probe_running]
        {
            const bool recording =
                vss::gui::ProfilingController::instance().status().current ==
                vss::profiling::state::recording;
            if (recording == stall_probe_running)
                return;
            stall_probe_running = recording;
            if (recording)
                stall_probe.start();
            else
                stall_probe.stop();
        };
        QObject::connect(&vss::gui::ProfilingController::instance(),
                         &vss::gui::ProfilingController::changed, &stall_probe,
                         follow_profiler);
        follow_profiler();

        if (parser.isSet(selftest_option))
        {
            const bool passed = window.run_selftest();
            if (passed)
            {
                std::fputs("selftest ok\n", stdout);
                std::fflush(stdout);
                return 0;
            }
            std::fflush(stderr);
            return 1;
        }

        if (parser.isSet(screenshot_option))
        {
            if (qEnvironmentVariable("VSS_SCREENSHOT_THEME") ==
                QLatin1String("dark"))
                vss::gui::Theme::instance().set_mode(
                    vss::gui::theme_mode::dark);
            else if (qEnvironmentVariable("VSS_SCREENSHOT_THEME") ==
                     QLatin1String("light"))
                vss::gui::Theme::instance().set_mode(
                    vss::gui::theme_mode::light);

            // A representative topology so the documentation image shows the
            // real application rather than an empty window.
            if (!qEnvironmentVariableIsSet("VSS_SCREENSHOT_EMPTY"))
            {
                const auto console = backend.create_virtual_port(
                    QStringLiteral("console"), vss::virtual_port_kind::loopback,
                    true);
                if (!qEnvironmentVariableIsSet("VSS_SCREENSHOT_ONE"))
                {
                    const auto logger = backend.create_virtual_port(
                        QStringLiteral("logger"),
                        vss::virtual_port_kind::loopback, true);
                    if (console && logger)
                    {
                        static_cast<void>(
                            backend.connect_ports(*console, *logger, {}));
                        static_cast<void>(backend.send(
                            *console, QByteArrayLiteral("AT+VERSION\r\n")));
                    }
                    static_cast<void>(
                        backend.create_mock_port(QStringLiteral("modem"), {},
                                                 QStringLiteral("scripted")));
                }
            }

            if (qEnvironmentVariableIsSet("VSS_SCREENSHOT_COMPACT"))
                window.resize(960, 640);
            else
                window.resize(1280, 800);
            window.show();
            for (int frame = 0; frame < 8; ++frame)
            {
                application.processEvents();
                std::this_thread::sleep_for(std::chrono::milliseconds(40));
            }
            application.processEvents();

            const QPixmap image = window.grab();
            const QString path = parser.value(screenshot_option);
            if (!image.save(path))
            {
                std::fprintf(stderr, "cannot write %s\n",
                             path.toUtf8().constData());
                return 1;
            }
            std::printf("wrote %s (%dx%d)\n", path.toUtf8().constData(),
                        image.width(), image.height());
            return 0;
        }

        const bool use_tray = vss::gui::StudioTray::available();
        window.enable_background(vss::gui::support::running_setup_path(),
                                 use_tray);
        QObject::connect(&instance,
                         &vss::gui::SingleInstance::activation_requested,
                         &window, &vss::gui::ShellWindow::bring_to_front);
        if (!agent_failure.isEmpty())
            window.show_agent_missing(agent_failure);
        if (hidden_start)
        {
            // Start at sign-in with nothing to run has nothing to do.  Ports
            // that could not start are a reason to stay: the notification
            // that says so goes with the process, and the banner that offers
            // them again is in the window.
            if (!window.needed_in_background())
                return 0;
            if (!use_tray)
                window.showMinimized();
        }
        else
        {
            window.show();
            VSS_PROFILE_MESSAGE("gui.window_shown");
        }
        // From here the 60 seconds before the first automatic check run.
        if (updates)
            updates->service().start();
        // Writes a line to stalls.log in the local data folder when the
        // window stops answering for two seconds, naming the event it was
        // inside. Local only; see docs/profiling.md.
        const vss::gui::StallWatchdog stall_watchdog;
        const int exit_code = application.exec();
        if (agent && window.stops_ports())
            agent->stop_at_end();
        VSS_PROFILE_MESSAGE("gui.shutdown");
        // The window is gone from the screen: every plugin is asked to stop
        // and ended, which takes at most a few seconds, and nothing the
        // person sees waits for it.
        window.hide();
        if (plugin_host != nullptr)
            plugin_host->shut_down();
        return exit_code;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "vss_gui: fatal: %s\n", error.what());
        if (!selftest)
        {
            QMessageBox::critical(nullptr,
                                  QStringLiteral("Virtual Serial Studio"),
                                  QString::fromUtf8(error.what()));
        }
        return 1;
    }
}
catch (const std::exception& error)
{
    std::fprintf(stderr, "error: %s\n", error.what());
    return 2;
}
catch (...)
{
    std::fputs("error: unknown exception\n", stderr);
    return 2;
}
