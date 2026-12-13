module;
#include <rstd/macro.hpp>

export module qcm.vui_ui:settings.ui_preferences;
import :settings.language;
import :settings.legacy_qt_settings;
import :settings.preferences;
import :settings;
import rstd;
import rstd.json;
import rstd.serde;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using FsPath = rstd::path::Path;
using rstd::path::PathBuf;

namespace mat = vui::material3;

export namespace qcm::vui_ui
{
// An empty value means the platform did not provide that preference.
struct SystemAppearance {
    Option<bool>       dark;
    Option<vui::Color> accent_color;

    friend auto operator==(const SystemAppearance&, const SystemAppearance&) -> bool = default;
};

struct LiveUiPreferences {
    UiLanguage              language { Preferences {}.language };
    ThemeMode               theme_mode { Preferences {}.theme_mode };
    AccentMode              accent_mode { Preferences {}.accent_mode };
    vui::Color              accent_color { Preferences {}.accent_color };
    mat::ColorSchemeVariant palette { Preferences {}.palette };
    PlaybarBackground       playbar_background { Preferences {}.playbar_background };
    unsigned                decode_cache_mib { Preferences {}.decode_cache_mib };
    unsigned                gpu_cache_mib { Preferences {}.gpu_cache_mib };
    unsigned                image_disk_cache_mib { Preferences {}.image_disk_cache_mib };
    bool                    diagnostics_enabled {};

    static auto path() -> Option<PathBuf>;
    static auto load(ref<FsPath>) -> Result<LiveUiPreferences, String>;
    auto        save(ref<FsPath>) const -> Result<empty, String>;

    auto        clone() const -> LiveUiPreferences { return *this; }
    friend auto operator==(const LiveUiPreferences&, const LiveUiPreferences&) -> bool = default;

    auto apply(SettingsRoute, PreferencesCommand) -> bool;
    auto ui_projection(Preferences base = {}) const -> Preferences;
    auto resolved_theme_mode(const SystemAppearance& = {}) const -> ThemeMode;
    auto theme_projection(const SystemAppearance& = {}) const -> mat::Theme;
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]]
SavedLinearRgb {
    f64 r, g, b;
};

struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]]
SavedLiveUiPreferences {
    u32            version;
    String         theme_mode, accent_mode;
    SavedLinearRgb accent_color;
    String         palette, playbar_background;
    u32            decode_cache_mib, gpu_cache_mib;

    [[pmacro::helper("serde::derive", default)]] Option<String> language;
    [[pmacro::helper("serde::derive", default)]] Option<bool>   diagnostics_enabled;
    [[pmacro::helper("serde::derive", default)]] Option<u32>    image_disk_cache_mib;
};

struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]]
SavedLegacyQtUi {
    u32                                                       version;
    [[pmacro::helper("serde::derive", default)]] Option<i32>  color_scheme;
    [[pmacro::helper("serde::derive", default)]] Option<bool> use_system_color_scheme;
    [[pmacro::helper("serde::derive", default)]] Option<bool> use_system_accent_color;
    [[pmacro::helper("serde::derive", default)]] Option<u32>  primary_rgb;
    [[pmacro::helper("serde::derive", default)]] Option<i32>  palette_type;
    [[pmacro::helper("serde::derive", default)]] Option<i32>  playbar_background_style;
    [[pmacro::helper("serde::derive", default)]] Option<i32>  decode_capacity_mib;
    [[pmacro::helper("serde::derive", default)]] Option<i32>  gpu_capacity_mib;
};

namespace
{
using Palette                 = mat::ColorSchemeVariant;
constexpr auto schema_version = u32(1);

template<class T>
struct SavedChoice {
    T        value;
    ref<str> name;
};

constexpr SavedChoice<ThemeMode> theme_modes[] {
    { ThemeMode::System, "system"_str },
    { ThemeMode::Light, "light"_str },
    { ThemeMode::Dark, "dark"_str },
};
constexpr SavedChoice<AccentMode> accent_modes[] {
    { AccentMode::System, "system"_str },
    { AccentMode::Custom, "custom"_str },
};
constexpr SavedChoice<Palette> palettes[] {
    { Palette::TonalSpot, "tonal_spot"_str },   { Palette::Neutral, "neutral"_str },
    { Palette::Vibrant, "vibrant"_str },        { Palette::Expressive, "expressive"_str },
    { Palette::Monochrome, "monochrome"_str },  { Palette::Rainbow, "rainbow"_str },
    { Palette::FruitSalad, "fruit_salad"_str }, { Palette::Fidelity, "fidelity"_str },
    { Palette::Content, "content"_str },
};
constexpr SavedChoice<PlaybarBackground> playbar_backgrounds[] {
    { PlaybarBackground::PageBlur, "page_blur"_str },
    { PlaybarBackground::AlbumArt, "album_art"_str },
};

template<class T, unsigned N>
auto decode_choice(const SavedChoice<T> (&choices)[N], ref<str> name) -> Option<T> {
    for (auto choice : choices)
        if (choice.name == name) return Some(choice.value);
    return None();
}

template<class T, unsigned N>
auto encode_choice(const SavedChoice<T> (&choices)[N], T value) -> Option<ref<str>> {
    for (auto choice : choices)
        if (choice.value == value) return Some(choice.name);
    return None();
}

void copy_local_preferences(auto& to, const auto& from) {
    to.language             = from.language;
    to.theme_mode           = from.theme_mode;
    to.accent_mode          = from.accent_mode;
    to.accent_color         = from.accent_color;
    to.palette              = from.palette;
    to.playbar_background   = from.playbar_background;
    to.decode_cache_mib     = from.decode_cache_mib;
    to.gpu_cache_mib        = from.gpu_cache_mib;
    to.image_disk_cache_mib = from.image_disk_cache_mib;
    to.diagnostics_enabled  = from.diagnostics_enabled;
}

auto valid_seed(vui::Color color) -> bool { return color.a == 1 && color.valid(); }

auto valid_channel(f64 value) -> bool { return value >= 0_f64 && value <= 1_f64; }

template<class T>
auto prefer(const Option<T>& exported, const Option<T>& scalar) -> const Option<T>& {
    return exported ? exported : scalar;
}

auto legacy_ordinal(const Option<i32>& exported, const Option<i32>& scalar, i32 count)
    -> Option<i32> {
    const auto valid = [count](const Option<i32>& value) {
        return value && *value >= i32() && *value < count;
    };
    if (valid(exported)) return Some(i32(*exported));
    if (valid(scalar)) return Some(i32(*scalar));
    return None();
}

auto legacy_ui_preferences(ref<FsPath> path) -> LiveUiPreferences {
    LiveUiPreferences prefs;
    const auto        parent = path.parent();
    if (! parent) return prefs;
    const auto      directory = PathBuf::from(*parent);
    const auto      snapshot  = directory.join("legacy-qt-ui.json"_str);
    SavedLegacyQtUi exported {};
    if (auto json = rstd::fs::read_to_string(snapshot.as_path())) {
        auto value = rstd::json::decode_direct<SavedLegacyQtUi>(json->as_str());
        if (value && value->version == u32(1)) exported = rstd::move(value).unwrap();
    }

    LegacyQtSettings scalar;
#if defined(__linux__) && ! defined(__ANDROID__)
    if (auto root = (*parent).parent()) {
        const auto file = PathBuf::from(*root).join("Qcm.conf"_str);
        if (auto content = rstd::fs::read_to_string(file.as_path()))
            scalar = read_legacy_qt_settings(content->as_str());
    }
#endif
    const auto& system_theme =
        prefer(exported.use_system_color_scheme, scalar.use_system_color_scheme);
    const auto mode = legacy_ordinal(exported.color_scheme, scalar.color_scheme, i32(2));
    if (system_theme && ! *system_theme)
        prefs.theme_mode = mode && *mode == i32(1) ? ThemeMode::Dark : ThemeMode::Light;
    const auto& system_accent =
        prefer(exported.use_system_accent_color, scalar.use_system_accent_color);
    if (system_accent && ! *system_accent) prefs.accent_mode = AccentMode::Custom;
    if (exported.primary_rgb && *exported.primary_rgb <= u32(0xffffff)) {
        const auto rgb = exported.primary_rgb->to_primitive();
        prefs.accent_color =
            vui::Color::from_srgba8(rgb >> 16, (rgb >> 8) & 255, rgb & 255).unwrap();
    }

    // Qt stored ordinals from MD.Enum.PaletteType, not Vui's enum values.
    constexpr Palette old_palettes[] {
        Palette::Neutral,    Palette::Rainbow,    Palette::TonalSpot,
        Palette::Monochrome, Palette::Vibrant,    Palette::Content,
        Palette::Fidelity,   Palette::Expressive, Palette::FruitSalad
    };
    const auto palette = legacy_ordinal(exported.palette_type,
                                        scalar.palette_type,
                                        i32(sizeof(old_palettes) / sizeof(old_palettes[0])));
    if (palette) prefs.palette = old_palettes[palette->to_primitive()];
    const auto background =
        legacy_ordinal(exported.playbar_background_style, scalar.playbar_background_style, i32(2));
    if (background && *background == i32(1)) prefs.playbar_background = PlaybarBackground::AlbumArt;

    const auto migrate_capacity = [&](const Option<i32>& value, PreferencesAction action) {
        if (value && *value >= i32())
            (void)prefs.apply(
                SettingsRoute::Performance,
                { action, normalize_image_cache_mib(unsigned(value->to_primitive())) });
    };
    migrate_capacity(scalar.decode_capacity_mib, PreferencesAction::SetDecodeCache);
    migrate_capacity(scalar.gpu_capacity_mib, PreferencesAction::SetGpuCache);
    migrate_capacity(exported.decode_capacity_mib, PreferencesAction::SetDecodeCache);
    migrate_capacity(exported.gpu_capacity_mib, PreferencesAction::SetGpuCache);
    return prefs;
}
} // namespace

auto LiveUiPreferences::path() -> Option<PathBuf> {
    auto dirs = rstd::dirs::BaseDirs::detect();
    if (dirs.is_err()) return None();
    const auto config = dirs->config_dir();
    if (! config) return None();
    return Some(PathBuf::from(*config).join("Qcm/Qcm/vui-ui.json"_str));
}

auto LiveUiPreferences::load(ref<FsPath> path) -> Result<LiveUiPreferences, String> {
    auto input = rstd::fs::read_to_string(path);
    if (input.is_err()) {
        auto error = rstd::move(input).unwrap_err();
        if (error.kind() == rstd::io::ErrorKind { rstd::io::ErrorKind::NotFound })
            return Ok(legacy_ui_preferences(path));
        return Err(rstd::format("Could not read UI preferences: {}", error));
    }
    auto saved = rstd_try(rstd::json::decode_direct<SavedLiveUiPreferences>(input->as_str()),
                          rstd::format("Could not decode UI preferences: {}", _e));
    if (saved.version != schema_version) return Err("Unsupported UI preferences version"_Str);

    const auto theme_mode  = decode_choice(theme_modes, saved.theme_mode.as_str());
    const auto accent_mode = decode_choice(accent_modes, saved.accent_mode.as_str());
    const auto palette     = decode_choice(palettes, saved.palette.as_str());
    const auto playbar     = decode_choice(playbar_backgrounds, saved.playbar_background.as_str());
    if (! theme_mode || ! accent_mode || ! palette || ! playbar)
        return Err("Invalid UI preference choice"_Str);

    const auto [r, g, b] = saved.accent_color;
    if (! valid_channel(r) || ! valid_channel(g) || ! valid_channel(b))
        return Err("Invalid UI accent color"_Str);
    const auto decode = saved.decode_cache_mib.to_primitive();
    const auto gpu    = saved.gpu_cache_mib.to_primitive();
    const auto disk   = saved.image_disk_cache_mib ? saved.image_disk_cache_mib->to_primitive()
                                                   : Preferences {}.image_disk_cache_mib;
    if (decode > image_cache_maximum_mib || gpu > image_cache_maximum_mib ||
        ! valid_image_disk_cache_mib(disk))
        return Err("Invalid UI image cache capacity"_Str);

    return Ok(LiveUiPreferences {
        .language =
            saved.language ? ui_language_from_id(saved.language->as_str()) : UiLanguage::System,
        .theme_mode           = *theme_mode,
        .accent_mode          = *accent_mode,
        .accent_color         = { float(r.to_primitive()),
                                  float(g.to_primitive()),
                                  float(b.to_primitive()),
                                  1 },
        .palette              = *palette,
        .playbar_background   = *playbar,
        .decode_cache_mib     = normalize_image_cache_mib(decode),
        .gpu_cache_mib        = normalize_image_cache_mib(gpu),
        .image_disk_cache_mib = disk,
        .diagnostics_enabled  = saved.diagnostics_enabled.unwrap_or(false),
    });
}

auto LiveUiPreferences::save(ref<FsPath> path) const -> Result<empty, String> {
    const auto theme   = encode_choice(theme_modes, theme_mode);
    const auto accent  = encode_choice(accent_modes, accent_mode);
    const auto variant = encode_choice(palettes, palette);
    const auto playbar = encode_choice(playbar_backgrounds, playbar_background);
    if (! theme || ! accent || ! variant || ! playbar)
        return Err("Invalid UI preference choice"_Str);
    if (! valid_seed(accent_color)) return Err("Invalid UI accent color"_Str);
    if (decode_cache_mib != normalize_image_cache_mib(decode_cache_mib) ||
        gpu_cache_mib != normalize_image_cache_mib(gpu_cache_mib) ||
        ! valid_image_disk_cache_mib(image_disk_cache_mib))
        return Err("Invalid UI image cache capacity"_Str);

    const SavedLiveUiPreferences saved {
        .version              = schema_version,
        .theme_mode           = String::make(*theme),
        .accent_mode          = String::make(*accent),
        .accent_color         = { f64(accent_color.r), f64(accent_color.g), f64(accent_color.b) },
        .palette              = String::make(*variant),
        .playbar_background   = String::make(*playbar),
        .decode_cache_mib     = u32(decode_cache_mib),
        .gpu_cache_mib        = u32(gpu_cache_mib),
        .language             = Some(String::make(ui_language_id(language))),
        .diagnostics_enabled  = Some(bool(diagnostics_enabled)),
        .image_disk_cache_mib = Some(u32(image_disk_cache_mib)),
    };
    const auto output = rstd_try(rstd::json::encode(saved),
                                 rstd::format("Could not encode UI preferences: {}", _e));
    if (auto parent = path.parent())
        rstd_try(rstd::fs::create_dir_all(*parent),
                 rstd::format("Could not create UI preferences directory: {}", _e));
    rstd_try(rstd::fs::write_atomic(path, output.as_str().as_bytes()),
             rstd::format("Could not save UI preferences: {}", _e));
    return Ok(empty {});
}

auto LiveUiPreferences::apply(SettingsRoute route, PreferencesCommand command) -> bool {
    if (route != SettingsRoute::Language && route != SettingsRoute::Theme &&
        route != SettingsRoute::Performance && route != SettingsRoute::Storage)
        return false;
    auto prefs = ui_projection();
    if (! apply_preferences(prefs, route, command)) return false;
    copy_local_preferences(*this, prefs);
    return true;
}

auto LiveUiPreferences::ui_projection(Preferences base) const -> Preferences {
    copy_local_preferences(base, *this);
    return base;
}

auto LiveUiPreferences::resolved_theme_mode(const SystemAppearance& system) const -> ThemeMode {
    const auto dark = theme_mode == ThemeMode::Dark ||
                      (theme_mode == ThemeMode::System && system.dark && *system.dark);
    return dark ? ThemeMode::Dark : ThemeMode::Light;
}

auto LiveUiPreferences::theme_projection(const SystemAppearance& system) const -> mat::Theme {
    const auto dark     = resolved_theme_mode(system) == ThemeMode::Dark;
    auto       theme    = dark ? mat::dark_theme() : mat::light_theme();
    const auto fallback = Preferences {}.accent_color;
    const auto seed     = accent_mode == AccentMode::Custom ? accent_color
                          : system.accent_color             ? *system.accent_color
                                                            : fallback;
    auto       scheme   = mat::color_scheme_from_seed(valid_seed(seed) ? seed : fallback,
                                                      { .variant = palette, .dark = dark });
    if (scheme.is_ok()) theme.colors = rstd::move(scheme).unwrap();
    return theme;
}
} // namespace qcm::vui_ui
