module qcm.vui_ui;
import :window.view;
import :window.collect_stats;
import :window.title_bar;
import :preview.connection;
import :preview.engagement_preview;
import :pages.library;
import :preview;
import :preview.screen;
import :preview.smoke;
import rstd;
import rstd.argparse;
import rstd.log;
import vectext;
import vui.host;
import vui.host.chrome;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

extern "C++" int main(int argc, char** argv) {
    using rstd::argparse::Arg;
    auto command = rstd::argparse::Command::make("qcm-ui-vui"_str);
    auto port = command.add_arg(Arg<u16>::value("port"_str, rstd::argparse::from_str_parser<u16>())
                                    .short_name(u8('p'))
                                    .long_name("port"_str));
    auto debug_port_option =
        command.add_arg(Arg<u16>::value("debug-port"_str, rstd::argparse::from_str_parser<u16>())
                            .long_name("debug-port"_str)
                            .value_name("PORT"_str)
                            .help("Enable local diagnostics (0 chooses an available port)"_str));
    auto cache = command.add_arg(
        Arg<String>::value("cache"_str, rstd::argparse::string_parser()).long_name("cache"_str));
    auto preview_option = command.add_arg(Arg<bool>::flag("preview"_str).long_name("preview"_str));
    auto smoke_option   = command.add_arg(Arg<bool>::flag("smoke"_str).long_name("smoke"_str));
    auto diagnostics_option =
        command.add_arg(Arg<bool>::flag("diagnostics"_str).long_name("diagnostics"_str));
    auto disconnected_option = command.add_arg(
        Arg<bool>::flag("preview-disconnected"_str).long_name("preview-disconnected"_str));
    rstd::env::args_init(argc, argv);
    static const auto logger = rstd::env::var("RSTD_LOG"_str).is_ok()
                                   ? rstd::log::EnvLogger {}
                                   : rstd::log::EnvLogger { "vui.compose.transition=warn"_str };
    if (rstd::log::set_logger(logger)) rstd::log::set_max_level(logger.filter());
    auto args   = rstd::iter::from_iter<Vec<rstd::ffi::OsString>>(rstd::env::args_os());
    auto parser = rstd::move(command).build().unwrap();
    auto parsed = parser.parse_from(rstd::move(args));
    if (parsed.is_err()) {
        rstd::io::eprintln("{}", parser.render_error(parsed.as_ref().unwrap_err()).text());
        return 2;
    }
    if (parsed->is_Display()) {
        rstd::io::println("{}", parsed->as_Display().request.text());
        return parsed->as_Display().request.exit_code().to_primitive();
    }
    auto       matches       = rstd::move(*parsed).as_Parsed().value;
    const auto selected_port = matches.get_one(port).unwrap().map([](auto value) {
        return *value;
    });
    if (selected_port && *selected_port == u16()) {
        rstd::io::eprintln("--port requires a nonzero port");
        return 2;
    }
    const auto debug_port = matches.get_one(debug_port_option).unwrap().map([](auto value) {
        return *value;
    });
    const auto preview    = matches.get_one(preview_option).unwrap().is_some_and([](auto value) {
        return *value;
    });
    const auto smoke      = matches.get_one(smoke_option).unwrap().is_some_and([](auto value) {
        return *value;
    });
    const auto diagnostics =
        matches.get_one(diagnostics_option).unwrap().is_some_and([](auto value) {
            return *value;
        });
    const auto disconnected =
        matches.get_one(disconnected_option).unwrap().is_some_and([](auto value) {
            return *value;
        });
    const bool show_preview = preview || smoke || disconnected;
    if (selected_port && show_preview) {
        rstd::io::eprintln("--port cannot be combined with preview options");
        return 2;
    }
    if (debug_port && show_preview) {
        rstd::io::eprintln("--debug-port cannot be combined with preview options");
        return 2;
    }
    if (! show_preview) {
        auto cache_root = matches.get_one(cache).unwrap().map([](auto value) {
            return value->clone();
        });
        auto token      = rstd::env::var("XDG_ACTIVATION_TOKEN"_str);
        if (token.is_err() || token->is_empty()) token = rstd::env::var("DESKTOP_STARTUP_ID"_str);
        rstd::env::remove_var("XDG_ACTIVATION_TOKEN"_str);
        rstd::env::remove_var("DESKTOP_STARTUP_ID"_str);
        return qcm::vui_ui::run_backend_ui(selected_port,
                                           rstd::move(cache_root),
                                           rstd::move(token).unwrap_or(String {}),
                                           diagnostics,
                                           debug_port);
    }

    vui::host::Application        app;
    vui::host::ApplicationOptions options;
    options.title                = "Qcm";
    options.width                = 1100;
    options.height               = 740;
    options.validation           = false;
    options.decoration           = vui::host::WindowDecoration::Client;
    options.client_corner_radius = vui::material3::window_corner_radius;
    options.diagnostics          = diagnostics;
    auto opened                  = app.open(options);
    if (opened.is_err()) {
        auto error = opened.unwrap_err();
        rstd::io::eprintln(
            "Qcm window open failed: stage={} vk={}", unsigned(error.stage), int(error.result));
        return 1;
    }
    if (app.window().set_minimum_size(360, 420).is_err()) return 1;

    auto& session = app.session();
    auto& ui      = session.document();
    auto  service =
        Box<vectext::SystemTextService>::make(vui::memory_allocator(vui::MemoryKind::Text));
    ui.set_text_service(Box<vui::TextService>::from_raw(
                            rstd::move(service).into_raw().template cast<vui::TextService>()))
        .unwrap();
    auto root = ui.create<vui::Stack>().unwrap();
    ui.mount(root).unwrap();
    vui::state::Graph        window_state;
    vui::host::WindowCaption title_bar(app, window_state, options.decoration);
    auto                     viewport =
        window_state.cell(qcm::vui_ui::qcm_content_size(title_bar, { 1100, 740 })).unwrap();
    auto append  = window_state.cell(qcm::vui_ui::AlbumLibraryFooter::End).unwrap();
    auto library = qcm::vui_ui::preview::library();
    auto writer  = rstd::rc::make_rc<qcm::vui_ui::preview::MediaWriter>(
        window_state.cell(qcm::vui_ui::preview::MediaWrites {}).unwrap(), library);
    auto engagement = rstd::rc::make_rc<qcm::vui_ui::preview::EngagementPreview>(
        window_state.cell(qcm::vui_ui::preview::EngagementState {}).unwrap());
    using qcm::vui_ui::ConnectionPhase;
    auto connection = rstd::rc::make_rc<qcm::vui_ui::preview::Connection>(
        window_state.cell(disconnected ? ConnectionPhase::Disconnected : ConnectionPhase::Ready)
            .unwrap());
    if (connection.get()->attach(session, connection.downgrade()).is_err()) return 1;
    auto composition = vui::compose::Composition::create(session, root).unwrap();
    qcm::vui_ui::WindowCompositionStats composition_stats(composition);
    composition
        .set_content(qcm::vui_ui::screen({
            .title_bar  = &title_bar,
            .viewport   = viewport.value(),
            .append     = { append.value(),
                            [&append] {
                            (void)append.set(qcm::vui_ui::AlbumLibraryFooter::Loading);
                            } },
            .library    = library,
            .writer     = writer,
            .engagement = engagement,
            .connection = connection,
        }))
        .unwrap();

    qcm::vui_ui::Smoke scenario;
    vui::Serial        surface_generation {};
    auto               hooks = vui::host::callback_hooks(
        [&](const vui::host::HostEvents& events) -> Result<empty, vui::UiError> {
            surface_generation = events.surface.generation;
            const auto size    = events.surface.logical_size;
            if (size.width <= 0 || size.height <= 0) return Ok(empty {});
            if (viewport.set(qcm::vui_ui::qcm_content_size(title_bar, size)).is_err())
                return Err(vui::UiError::InvalidValue);
            return ui.set_layout(
                root, vui::LayoutStyleBuilder {}.width(size.width).height(size.height).build());
        },
        [&](const vui::AdvanceResult&) -> Result<empty, vui::UiError> {
            auto status = composition.last_result();
            if (status && status->is_err()) {
                auto       error = status->unwrap_err();
                const auto source =
                    rstd::ffi::CStr::from_ptr(error.source.file_name()).to_str().unwrap_or(""_str);
                rstd::io::eprintln("Qcm composition failed: stage={} op={} path={} source={}:{}",
                                   unsigned(error.stage),
                                   error.operation.as_str(),
                                   error.path.as_str(),
                                   source,
                                   error.source.line());
                if (smoke) rstd::io::eprintln("Qcm Vui smoke stopped at {}", scenario.current());
                return Err(error.ui.unwrap_or(vui::UiError::InvalidValue));
            }
            (void)title_bar.publish(surface_generation);
            return Ok(empty {});
        },
        [&](const vui::host::FrameEvent& event) -> Result<empty, vui::UiError> {
            if (auto frame = event.completed_view()) {
                if (smoke && ! scenario.complete()) {
                    auto result = scenario.inspect(app, *frame, append, *connection.get());
                    if (result.is_err()) return result;
                }
                const auto media_changed = writer.get()->present();
                if (engagement.get()->present() || media_changed) app.request_redraw();
            }
            return Ok(empty {});
        },
        [] {
            return true;
        });
    auto run = app.run(hooks);
    composition_stats.finish();
    if (run.is_err()) {
        rstd::io::eprintln("Qcm window run failed: stage={}", unsigned(run.unwrap_err().stage));
        return 1;
    }
    if (smoke && scenario.complete())
        rstd::io::println("Qcm Vui settings, reconnection and existing flows verified");
    return smoke && ! scenario.complete() ? 1 : 0;
}
