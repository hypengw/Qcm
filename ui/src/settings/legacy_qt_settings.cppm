export module qcm.vui_ui:settings.legacy_qt_settings;
import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;

export namespace qcm::vui_ui
{
struct LegacyQtSettings {
    Option<u32>  window_width, window_height;
    Option<i32>  color_scheme, palette_type, playbar_background_style;
    Option<bool> use_system_color_scheme, use_system_accent_color;
    Option<i32>  decode_capacity_mib, gpu_capacity_mib;
};

auto read_legacy_qt_settings(ref<str> input) -> LegacyQtSettings {
    enum class Group
    {
        Other,
        Window,
        Theme,
        ImageCache
    };
    auto             group = Group::Other;
    LegacyQtSettings settings;
    while (! input.is_empty()) {
        auto       split = input.split_once("\n"_str);
        const auto line  = (split ? rstd::get<0>(*split) : input).trim_ascii();
        input            = split ? rstd::get<1>(*split) : ""_str;
        if (line.starts_with("["_str)) {
            group = line == "[window]"_str        ? Group::Window
                    : line == "[theme]"_str       ? Group::Theme
                    : line == "[image_cache]"_str ? Group::ImageCache
                                                  : Group::Other;
            continue;
        }
        if (group == Group::Other) continue;
        auto entry = line.split_once("="_str);
        if (! entry) continue;
        const auto key     = rstd::get<0>(*entry).trim_ascii();
        const auto value   = rstd::get<1>(*entry).trim_ascii();
        const auto integer = [value] {
            auto number = rstd::from_str<i32>(value);
            return number ? Some(i32(*number)) : None<i32>();
        };
        const auto boolean = [value] {
            if (value == "true"_str || value == "1"_str) return Some(true);
            if (value == "false"_str || value == "0"_str) return Some(false);
            return None<bool>();
        };
        switch (group) {
        case Group::Window: {
            if (key != "width"_str && key != "height"_str) break;
            auto  number = rstd::from_str<u32>(value);
            auto& size   = key == "width"_str ? settings.window_width : settings.window_height;
            size         = number ? Some(u32(*number)) : None<u32>();
            break;
        }
        case Group::Theme:
            if (key == "color_scheme"_str)
                settings.color_scheme = integer();
            else if (key == "palette_type"_str)
                settings.palette_type = integer();
            else if (key == "playbar_background_style"_str)
                settings.playbar_background_style = integer();
            else if (key == "use_system_color_scheme"_str)
                settings.use_system_color_scheme = boolean();
            else if (key == "use_system_accent_color"_str)
                settings.use_system_accent_color = boolean();
            break;
        case Group::ImageCache:
            if (key == "decode_capacity_mib"_str)
                settings.decode_capacity_mib = integer();
            else if (key == "gpu_capacity_mib"_str)
                settings.gpu_capacity_mib = integer();
            break;
        case Group::Other: break;
        }
    }
    return settings;
}
} // namespace qcm::vui_ui
