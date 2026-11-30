module;
#include <rstd/macro.hpp>

export module qcm.vui_ui:window.size;
import :settings.legacy_qt_settings;
import rstd;
import rstd.json;
import rstd.serde;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::path::PathBuf;

export namespace qcm::vui_ui
{
struct WindowSize {
    static constexpr vui::Index minimum_width  = 360;
    static constexpr vui::Index minimum_height = 420;

    vui::Index width { 900 }, height { 600 };

    friend auto operator==(const WindowSize&, const WindowSize&) -> bool = default;
};

class WindowSizeSettings {
    Option<PathBuf> path_;
    WindowSize      restored_, current_;
    bool            imported_ {}, observed_ {};

public:
    static auto restore() -> Result<WindowSizeSettings, String>;
    static auto load(PathBuf path, Option<PathBuf> legacy = {})
        -> Result<WindowSizeSettings, String>;
    auto size() const -> WindowSize { return current_; }
    void observe(vui::Size logical_size);
    auto save() const -> Result<empty, String>;
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]]
SavedWindowSize {
    u32 version, width, height;
};

namespace
{
constexpr auto       schema_version  = u32(1);
constexpr vui::Index dimension_limit = 16384;

auto legacy_dimensions(ref<str> text) -> Option<WindowSize> {
    const auto  settings = read_legacy_qt_settings(text);
    const auto& width    = settings.window_width;
    const auto& height   = settings.window_height;
    const auto  valid    = [](const Option<u32>& size) {
        return size && *size != u32() && *size <= u32(dimension_limit);
    };
    if (! valid(width) || ! valid(height)) return None();
    return Some(WindowSize { rstd::cmp::max(width->to_primitive(), WindowSize::minimum_width),
                             rstd::cmp::max(height->to_primitive(), WindowSize::minimum_height) });
}
} // namespace

auto WindowSizeSettings::restore() -> Result<WindowSizeSettings, String> {
    const auto dirs = rstd::dirs::BaseDirs::detect();
    if (! dirs) return Ok(WindowSizeSettings {});
    const auto config = dirs->config_dir();
    if (! config) return Ok(WindowSizeSettings {});
    const auto      root = PathBuf::from(*config);
    Option<PathBuf> legacy;
#if defined(__linux__) && ! defined(__ANDROID__)
    legacy = Some(root.join("Qcm/Qcm.conf"_str));
#endif
    return load(root.join("Qcm/Qcm/vui-window.json"_str), rstd::move(legacy));
}

auto WindowSizeSettings::load(PathBuf path, Option<PathBuf> legacy)
    -> Result<WindowSizeSettings, String> {
    WindowSizeSettings settings;
    auto               input = rstd::fs::read_to_string(path.as_path());
    if (input) {
        const auto record = rstd_try(rstd::json::decode_direct<SavedWindowSize>(input->as_str()),
                                     rstd::format("Could not decode window size: {}", _e));
        if (record.version != schema_version) return Err("Unsupported window size version"_Str);
        const WindowSize saved { record.width.to_primitive(), record.height.to_primitive() };
        if (saved.width < WindowSize::minimum_width || saved.height < WindowSize::minimum_height ||
            saved.width > dimension_limit || saved.height > dimension_limit)
            return Err("Invalid saved window size"_Str);
        settings.restored_ = saved;
    } else {
        const auto error = rstd::move(input).unwrap_err();
        if (error.kind() != rstd::io::ErrorKind { rstd::io::ErrorKind::NotFound })
            return Err(rstd::format("Could not read window size: {}", error));
        if (legacy) {
            auto qt = rstd::fs::read_to_string(legacy->as_path());
            if (qt) {
                if (const auto dimensions = legacy_dimensions(qt->as_str())) {
                    settings.restored_ = *dimensions;
                    settings.imported_ = true;
                }
            }
        }
    }
    settings.current_ = settings.restored_;
    settings.path_    = Some(rstd::move(path));
    return Ok(rstd::move(settings));
}

void WindowSizeSettings::observe(vui::Size logical_size) {
    const auto width  = logical_size.width;
    const auto height = logical_size.height;
    if (! vui::finite(width) || ! vui::finite(height) || width < WindowSize::minimum_width ||
        height < WindowSize::minimum_height || width > dimension_limit || height > dimension_limit)
        return;
    current_  = { vui::Index(width), vui::Index(height) };
    observed_ = true;
}

auto WindowSizeSettings::save() const -> Result<empty, String> {
    if (! path_ || ! observed_ || (! imported_ && current_ == restored_)) return Ok(empty {});
    const auto path   = path_->as_path();
    auto       output = rstd_try(rstd::json::encode(SavedWindowSize {
                                     schema_version, u32(current_.width), u32(current_.height) }),
                                 rstd::format("Could not encode window size: {}", _e));
    if (auto parent = path.parent())
        rstd_try(rstd::fs::create_dir_all(*parent),
                 rstd::format("Could not create window settings directory: {}", _e));
    rstd_try(rstd::fs::write_atomic(path, output.as_str().as_bytes()),
             rstd::format("Could not save window size: {}", _e));
    return Ok(empty {});
}
} // namespace qcm::vui_ui
