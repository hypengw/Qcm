export module qcm.vui_ui:settings.preferences;
import :icons;
import :l10n.settings;
import :settings;
import :settings.language;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
inline constexpr unsigned image_cache_maximum_mib = 256;
inline constexpr unsigned image_cache_step_mib    = 32;

constexpr auto normalize_image_cache_mib(unsigned value) -> unsigned {
    if (value == 0) return 0;
    const auto bounded = rstd::cmp::min(value, image_cache_maximum_mib);
    const auto steps   = (bounded + image_cache_step_mib / 2) / image_cache_step_mib;
    return rstd::cmp::max(steps, 1u) * image_cache_step_mib;
}

enum class ThemeMode
{
    System,
    Light,
    Dark
};
enum class AccentMode
{
    System,
    Custom
};
enum class PlaybarBackground
{
    PageBlur,
    AlbumArt
};
enum class StreamingQuality
{
    Standard,
    Higher,
    Exhigh,
    Lossless
};

struct Preferences {
    UiLanguage              language { UiLanguage::System };
    ThemeMode               theme_mode { ThemeMode::System };
    AccentMode              accent_mode { AccentMode::System };
    vui::Color              accent_color { .11f, .49f, .61f, 1 };
    mat::ColorSchemeVariant palette { mat::ColorSchemeVariant::Neutral };
    PlaybarBackground       playbar_background { PlaybarBackground::PageBlur };
    unsigned                fade_ms { 500 };
    StreamingQuality        streaming_quality { StreamingQuality::Exhigh };
    bool                    random_playback {};
    unsigned                decode_cache_mib { 32 }, gpu_cache_mib { 32 };
    unsigned                image_disk_cache_mib { 128 };
    bool                    diagnostics_enabled {};

    friend auto operator==(const Preferences&, const Preferences&) -> bool = default;
};

struct StorageUsage {
    Option<u64> media_bytes, image_bytes, database_bytes;
    u64         media_limit_bytes {}, image_limit_bytes {};

    auto total_bytes() const -> Option<u128> {
        if (! media_bytes || ! image_bytes || ! database_bytes) return None();
        return Some(u128(media_bytes->to_primitive()) + u128(image_bytes->to_primitive()) +
                    u128(database_bytes->to_primitive()));
    }
};

struct SettingsPresentation {
    bool fade_enabled { true }, random_enabled { true }, gpu_cache_enabled { true };
    bool storage_loading {};
    rstd::rc::Rc<const String> storage_error;
    bool                       image_storage_loading {};
    rstd::rc::Rc<const String> image_storage_error;
};

enum class PreferencesAction
{
    SetThemeMode,
    SetPlaybarBackground,
    SetAccentMode,
    SetAccentColor,
    SetPalette,
    SetFade,
    SetStreamingQuality,
    SetRandomPlayback,
    SetDecodeCache,
    SetGpuCache,
    SetDiagnostics,
    ReloadStorage,
    ClearMediaCache,
    ClearImageCache,
    SetMediaCacheLimit,
    SetImageCacheLimit,
    SetLanguage
};

struct PreferencesCommand {
    PreferencesAction action {};
    unsigned          value {};
};

using PreferencesActions = cx::Action<void(PreferencesCommand)>;

struct PreferencesViewArgs {
    SettingsRoute        route;
    Preferences          model;
    PreferencesActions   send;
    vui::Size            viewport;
    StorageUsage         usage;
    SettingsPresentation presentation;
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using namespace vui;
using Palette = mat::ColorSchemeVariant;

using SettingsMessages = l10n::settings::Messages;
using Message          = String (SettingsMessages::*)() const;

template<class T>
struct Choice {
    Message label;
    T       value;
};

constexpr Choice<ThemeMode> theme_modes[] {
    { &SettingsMessages::language_system, ThemeMode::System },
    { &SettingsMessages::theme_light, ThemeMode::Light },
    { &SettingsMessages::theme_dark, ThemeMode::Dark },
};
constexpr Choice<PlaybarBackground> playbar_backgrounds[] {
    { &SettingsMessages::playbar_page_blur, PlaybarBackground::PageBlur },
    { &SettingsMessages::playbar_album_art, PlaybarBackground::AlbumArt },
};
constexpr Choice<AccentMode> accent_modes[] {
    { &SettingsMessages::language_system, AccentMode::System },
    { &SettingsMessages::accent_custom, AccentMode::Custom },
};
constexpr Choice<unsigned> accent_colors[] {
    { &SettingsMessages::color_red, 0xF44336 },    { &SettingsMessages::color_pink, 0xE91E63 },
    { &SettingsMessages::color_purple, 0x9C27B0 }, { &SettingsMessages::color_indigo, 0x3F51B5 },
    { &SettingsMessages::color_blue, 0x2196F3 },   { &SettingsMessages::color_cyan, 0x00BCD4 },
    { &SettingsMessages::color_orange, 0xFF9800 },
};
constexpr Choice<Palette> palettes[] {
    { &SettingsMessages::palette_neutral, Palette::Neutral },
    { &SettingsMessages::palette_rainbow, Palette::Rainbow },
    { &SettingsMessages::palette_tonal_spot, Palette::TonalSpot },
    { &SettingsMessages::palette_monochrome, Palette::Monochrome },
    { &SettingsMessages::palette_vibrant, Palette::Vibrant },
    { &SettingsMessages::palette_content, Palette::Content },
    { &SettingsMessages::palette_fidelity, Palette::Fidelity },
    { &SettingsMessages::palette_expressive, Palette::Expressive },
    { &SettingsMessages::palette_fruit_salad, Palette::FruitSalad },
};
constexpr Choice<StreamingQuality> streaming_qualities[] {
    { &SettingsMessages::quality_standard, StreamingQuality::Standard },
    { &SettingsMessages::quality_higher, StreamingQuality::Higher },
    { &SettingsMessages::quality_exhigh, StreamingQuality::Exhigh },
    { &SettingsMessages::quality_lossless, StreamingQuality::Lossless },
};

struct Range {
    unsigned maximum, step;
    auto     accepts(unsigned value) const -> bool { return value <= maximum && value % step == 0; }
};
constexpr Range fade_range { 1000, 20 };
constexpr Range image_cache_range { image_cache_maximum_mib, image_cache_step_mib };

constexpr unsigned media_limits_mib[] { 1024, 2048, 4096, 8192, 16384, 32768, 65536, 131072 };
constexpr unsigned image_limits_mib[] { 32, 64, 128, 256, 512, 1024 };

template<unsigned N>
struct CacheOptions {
    Message caption, calculating, limit;
    const unsigned (&choices)[N];
    PreferencesAction clear, set_limit;

    auto accepts(unsigned value) const -> bool {
        for (auto limit_mib : choices)
            if (limit_mib == value) return true;
        return false;
    }
};

constexpr CacheOptions media_options {
    &SettingsMessages::storage_media_cache, &SettingsMessages::storage_calculating_media_cache,
    &SettingsMessages::storage_media_limit, media_limits_mib,
    PreferencesAction::ClearMediaCache,     PreferencesAction::SetMediaCacheLimit
};
constexpr CacheOptions image_options {
    &SettingsMessages::storage_image_cache, &SettingsMessages::storage_calculating_image_cache,
    &SettingsMessages::storage_image_limit, image_limits_mib,
    PreferencesAction::ClearImageCache,     PreferencesAction::SetImageCacheLimit
};

template<class T, unsigned N>
auto choice_from_value(const Choice<T> (&choices)[N], unsigned value) -> Option<T> {
    for (auto choice : choices)
        if (unsigned(choice.value) == value) return Some(T(choice.value));
    return None();
}

template<class T, unsigned N>
auto apply_choice(T& current, const Choice<T> (&choices)[N], unsigned value) -> bool {
    auto next = choice_from_value(choices, value);
    if (! next || current == *next) return false;
    current = *next;
    return true;
}

auto apply_number(unsigned& current, Range range, unsigned value) -> bool {
    if (current == value || ! range.accepts(value)) return false;
    current = value;
    return true;
}

auto swatch_color(unsigned rgb) -> Color {
    return Color::from_srgba8((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff).unwrap();
}
} // namespace

export auto valid_image_disk_cache_mib(unsigned value) -> bool {
    return image_options.accepts(value);
}

export auto valid_media_disk_cache_mib(unsigned value) -> bool {
    return media_options.accepts(value);
}

export auto apply_preferences(Preferences& model, SettingsRoute route, PreferencesCommand command)
    -> bool {
    const auto value = command.value;
    switch (command.action) {
    case PreferencesAction::ReloadStorage:
    case PreferencesAction::ClearMediaCache:
    case PreferencesAction::ClearImageCache:
    case PreferencesAction::SetMediaCacheLimit: return false;
    case PreferencesAction::SetImageCacheLimit:
        if (route != SettingsRoute::Storage || ! valid_image_disk_cache_mib(value) ||
            model.image_disk_cache_mib == value)
            return false;
        model.image_disk_cache_mib = value;
        return true;
    case PreferencesAction::SetLanguage:
        if (route != SettingsRoute::Language) return false;
        for (const auto& choice : ui_languages) {
            if (unsigned(choice.language) != value || model.language == choice.language) continue;
            model.language = choice.language;
            return true;
        }
        return false;
    case PreferencesAction::SetThemeMode:
        return route == SettingsRoute::Theme && apply_choice(model.theme_mode, theme_modes, value);
    case PreferencesAction::SetPlaybarBackground:
        return route == SettingsRoute::Theme &&
               apply_choice(model.playbar_background, playbar_backgrounds, value);
    case PreferencesAction::SetAccentMode:
        return route == SettingsRoute::Theme &&
               apply_choice(model.accent_mode, accent_modes, value);
    case PreferencesAction::SetAccentColor: {
        if (route != SettingsRoute::Theme || model.accent_mode != AccentMode::Custom ||
            ! choice_from_value(accent_colors, value))
            return false;
        const auto color = swatch_color(value);
        if (model.accent_color == color) return false;
        model.accent_color = color;
        return true;
    }
    case PreferencesAction::SetPalette:
        return route == SettingsRoute::Theme && apply_choice(model.palette, palettes, value);
    case PreferencesAction::SetFade:
        return route == SettingsRoute::Audio && apply_number(model.fade_ms, fade_range, value);
    case PreferencesAction::SetStreamingQuality:
        return route == SettingsRoute::Audio &&
               apply_choice(model.streaming_quality, streaming_qualities, value);
    case PreferencesAction::SetRandomPlayback:
        if (route != SettingsRoute::Queue || value > 1 || model.random_playback == bool(value))
            return false;
        model.random_playback = bool(value);
        return true;
    case PreferencesAction::SetDecodeCache:
        return route == SettingsRoute::Performance &&
               apply_number(model.decode_cache_mib, image_cache_range, value);
    case PreferencesAction::SetGpuCache:
        return route == SettingsRoute::Performance &&
               apply_number(model.gpu_cache_mib, image_cache_range, value);
    case PreferencesAction::SetDiagnostics:
        if (route != SettingsRoute::Performance || value > 1 ||
            model.diagnostics_enabled == bool(value))
            return false;
        model.diagnostics_enabled = bool(value);
        return true;
    }
    return false;
}

namespace
{
auto pick(PreferencesActions send, PreferencesAction action, unsigned value) -> mat::ClickAction {
    return [send, action, value] {
        send({ action, value });
    };
}

[[vui::compose]]
auto language_label(UiLanguage language) -> String {
    switch (language) {
    case UiLanguage::System: return l10n::settings::language_system();
    case UiLanguage::English: return l10n::settings::language_english();
    case UiLanguage::SimplifiedChinese: return l10n::settings::language_simplified_chinese();
    }
    rstd::unreachable();
}

[[vui::compose]]
auto language_page(UiLanguage selected, PreferencesActions send, const mat::Theme& theme)
    -> cx::Element {
    constexpr Index  count  = sizeof(ui_languages) / sizeof(ui_languages[0]);
    const auto       colors = settings_item_colors(theme);
    Vec<cx::Element> rows;
    for (Index i {}; i < count; ++i) {
        const auto choice = ui_languages[i];
        rows.push(mat::selectable_list_item(
                      {
                          .headline = language_label(choice.language),
                          .selected = selected == choice.language,
                          .on_click =
                              pick(send, PreferencesAction::SetLanguage, unsigned(choice.language)),
                          .segment = mat::list_item_segment(i, count),
                          .colors  = Some(mat::ListItemColors(colors)),
                      })
                      .key(cx::Key { choice.id }));
    }
    return cx::column({ .gap = mat::list_item_segment_gap() }, rstd::move(rows));
}

[[vui::compose]]
auto text(ref<str> value, mat::TypographyRole role, Color color) -> cx::Element {
    return mat::text({ .value = String::make(value),
                       .role  = role,
                       .color = Some(color),
                       .wrap  = Some(TextWrap::WordOrCharacter) })
        .align_x(Alignment::Stretch);
}

[[vui::compose]]
auto title(ref<str> value, const mat::Theme& theme) -> cx::Element {
    return text(value, mat::TypographyRole::TitleMedium, theme.colors.on_surface);
}

[[vui::compose]]
auto support(ref<str> value, const mat::Theme& theme) -> cx::Element {
    return text(value, mat::TypographyRole::BodySmall, theme.colors.on_surface_variant);
}

constexpr Insets grouped_row_padding { 16, 8, 16, 8 };
constexpr Scalar choice_height = 32;

auto grouped_content_width(Scalar width) -> Scalar {
    return rstd::cmp::max(Scalar(0), width - grouped_row_padding.left - grouped_row_padding.right);
}

[[vui::compose]]
auto grouped_row(mat::ListItemArgs args, mat::ListItemSegment segment, const mat::Theme& theme)
    -> cx::Element {
    using enum mat::ListItemSegment;
    const bool top    = segment == First || segment == Single;
    const bool bottom = segment == Last || segment == Single;
    const auto medium = theme.shapes.medium.radii;
    const auto shape  = mat::ShapeSpec::rounded(CornerRadii { top ? medium.top_left : 0,
                                                              top ? medium.top_right : 0,
                                                              bottom ? medium.bottom_right : 0,
                                                              bottom ? medium.bottom_left : 0 });
    args.segment      = segment;
    args.padding      = Some(Insets(grouped_row_padding));
    args.colors       = Some(settings_item_colors(theme));
    args.shapes       = Some(mat::ListItemShapes { shape, shape, shape, shape });
    return mat::list_item(rstd::move(args));
}

[[vui::compose]]
auto theme_control_row(String headline, cx::Element control, mat::ListItemSegment segment,
                       const mat::Theme& theme) -> cx::Element {
    // The supporting text slot imposes a three-line minimum height on these controls.
    return grouped_row({ .headline = rstd::move(headline),
                         .content =
                             [control = rstd::move(control)](const mat::ListItemScope& scope) {
                                 return cx::column({ scope.text(scope.headline()), control });
                             } },
                       segment,
                       theme);
}

template<class T, unsigned N>
struct ThemeChoiceOptions {
    Message label;
    const Choice<T> (&choices)[N];
    PreferencesAction action;
};

constexpr ThemeChoiceOptions theme_mode_options { &SettingsMessages::theme_mode,
                                                  theme_modes,
                                                  PreferencesAction::SetThemeMode };
constexpr ThemeChoiceOptions playbar_background_options { &SettingsMessages::playbar_background,
                                                          playbar_backgrounds,
                                                          PreferencesAction::SetPlaybarBackground };
constexpr ThemeChoiceOptions accent_mode_options { &SettingsMessages::accent_color,
                                                   accent_modes,
                                                   PreferencesAction::SetAccentMode };
constexpr ThemeChoiceOptions palette_options { &SettingsMessages::palette,
                                               palettes,
                                               PreferencesAction::SetPalette };

template<const auto& options, class T>
[[vui::compose]]
auto theme_choice_row(T selected, PreferencesActions send, Scalar width,
                      mat::ListItemSegment segment, const mat::Theme& theme) -> cx::Element {
    const auto     messages = l10n::settings::messages();
    constexpr auto count    = sizeof(options.choices) / sizeof(options.choices[0]);
    cx::Element    choices;
    if constexpr (count <= 3) {
        Vec<mat::SegmentedButtonItem> items;
        for (auto choice : options.choices)
            items.push({ .key      = cx::Key { Serial(choice.value) },
                         .label    = (messages.*choice.label)(),
                         .selected = selected == choice.value });
        choices = mat::single_choice_segmented_button_row({
            .items = rstd::move(items),
            .on_selected =
                [selected, send](cx::Key key) {
                    for (auto choice : options.choices) {
                        if (key != cx::Key { Serial(choice.value) }) continue;
                        if (choice.value != selected)
                            send({ options.action, unsigned(choice.value) });
                        return;
                    }
                },
            .options = { .show_default_icon = false, .size = Some(mat::ButtonSize::ExtraSmall) },
        });
    } else {
        Vec<cx::Element> chips;
        for (auto choice : options.choices) {
            auto chip = mat::input_chip({
                .label           = (messages.*choice.label)(),
                .selected        = selected == choice.value,
                .on_click        = pick(send, options.action, unsigned(choice.value)),
                .content_padding = Some(Insets { 16, 0, 16, 0 }),
            });
            chips.push(rstd::move(chip).key(cx::Key { Serial(choice.value) }));
        }
        choices = cx::row({ .gap = 8 }, rstd::move(chips));
    }
    auto strip = cx::scroll_view(rstd::move(choices),
                                 { .axes   = { .horizontal = true, .vertical = false },
                                   .motion = { .enabled = true } })
                     .modifier(cx::Modifier {}.size(width, choice_height));
    return theme_control_row((messages.*options.label)(), rstd::move(strip), segment, theme)
        .key(cx::Key { Serial(options.action) });
}

auto swatch_disk(Scalar diameter, Color color, Vec<cx::Element> children = {}) -> cx::Element {
    return cx::stack({ .modifier =
                           cx::Modifier {}.size(diameter, diameter).background(color, diameter / 2),
                       .hit_test_visible = false },
                     rstd::move(children))
        .align_x(Alignment::Center)
        .align_y(Alignment::Center);
}

auto accent_swatch_face(Color color, Color surface, bool checked) -> cx::Element {
    Vec<cx::Element> ring;
    if (checked) ring.push(swatch_disk(18, surface, cx::elements({ swatch_disk(12, color) })));
    return swatch_disk(24, color, rstd::move(ring));
}

auto accent_swatch_style(const mat::Theme& theme) -> mat::ButtonStyle {
    auto style                     = mat::button_style(theme, mat::ButtonVariant::Text);
    style.content                  = theme.colors.on_surface;
    style.content_padding          = {};
    style.radius                   = choice_height / 2;
    style.minimum_width            = choice_height;
    style.container_height         = choice_height;
    style.minimum_interactive_size = choice_height;
    style.focus_inner              = None();
    return style;
}

[[vui::compose]]
auto custom_accent(Color selected, PreferencesActions send, Scalar width, const mat::Theme& theme)
    -> cx::Element {
    const auto       style      = accent_swatch_style(theme);
    const auto       surface    = theme.colors.surface_container;
    constexpr auto   count      = sizeof(accent_colors) / sizeof(accent_colors[0]);
    const auto       slot_width = width / Scalar(count);
    const auto       messages   = l10n::settings::messages();
    Vec<cx::Element> swatches;
    for (auto choice : accent_colors) {
        const auto color   = swatch_color(choice.value);
        const bool checked = selected == color;

        auto semantics    = Button::default_semantics();
        semantics.role    = SemanticsRole::RadioButton;
        semantics.label   = (messages.*choice.label)();
        semantics.checked = Some(bool(checked));
        auto button =
            mat::button({
                            .label    = semantics.label.clone(),
                            .on_click = pick(send, PreferencesAction::SetAccentColor, choice.value),
                            .style    = Some<mat::ButtonStyle>(style),
                            .indication = { .focus = mat::ButtonFocusIndication::InsetRing },
                            .content =
                                [color, surface, checked] {
                                    return accent_swatch_face(color, surface, checked);
                                },
                        })
                .align_x(Alignment::Center);
        swatches.push(
            cx::stack({ .modifier = cx::Modifier {}.width(slot_width), .hit_self = false },
                      { cx::with_semantics(rstd::move(button), rstd::move(semantics)) })
                .key(cx::Key { Serial(choice.value) }));
    }
    auto row = cx::row({ .modifier = cx::Modifier {}.width(width) }, rstd::move(swatches));
    return theme_control_row(l10n::settings::custom_accent_color(),
                             rstd::move(row),
                             mat::ListItemSegment::Middle,
                             theme)
        .key(cx::Key { Serial(PreferencesAction::SetAccentColor) });
}

[[vui::compose]]
auto theme_page(const Preferences& model, PreferencesActions send, Scalar width,
                const mat::Theme& theme) -> cx::Element {
    using enum mat::ListItemSegment;
    const auto content_width = grouped_content_width(width);
    auto       rows          = cx::elements({
        theme_choice_row<theme_mode_options>(model.theme_mode, send, content_width, First, theme),
        theme_choice_row<playbar_background_options>(
            model.playbar_background, send, content_width, Middle, theme),
        theme_choice_row<accent_mode_options>(
            model.accent_mode, send, content_width, Middle, theme),
    });
    if (model.accent_mode == AccentMode::Custom)
        rows.push(custom_accent(model.accent_color, send, content_width, theme));
    rows.push(theme_choice_row<palette_options>(model.palette, send, content_width, Last, theme));
    return cx::column({ .gap = mat::list_item_segment_gap() }, rstd::move(rows));
}

[[vui::compose]]
auto number_slider(String label, unsigned value, Range range, PreferencesAction action,
                   PreferencesActions send, mat::SliderStyle style, mat::SliderVariant variant,
                   bool enabled) -> cx::Element {
    return mat::slider({
        .label = rstd::move(label),
        .value = Scalar(value),
        .on_change =
            [send, action](Scalar next) {
                send({ action, unsigned(next) });
            },
        .input            = { .maximum       = Scalar(range.maximum),
                              .step          = Scalar(range.step),
                              .keyboard_step = Scalar(range.step) },
        .style            = Some(style),
        .variant          = variant,
        .label_visibility = mat::SliderLabelVisibility::Never,
        .enabled          = enabled,
    });
}

[[vui::compose]]
auto preview_fade_setting(unsigned value, bool enabled, PreferencesActions send, Scalar width,
                          const mat::Theme& theme) -> cx::Element {
    constexpr auto variant = mat::SliderVariant::Legacy;
    auto           style   = mat::slider_style(theme, variant);
    style.length           = width;
    return cx::column({ title(l10n::settings::fade_duration(i64(value)).as_str(), theme),
                        number_slider(l10n::settings::fade_label(),
                                      value,
                                      fade_range,
                                      PreferencesAction::SetFade,
                                      send,
                                      style,
                                      variant,
                                      enabled) });
}

[[vui::compose]]
auto live_fade_setting(unsigned value, bool enabled, PreferencesActions send, Scalar width,
                       const mat::Theme& theme) -> cx::Element {
    auto style = mat::slider_style(theme, mat::SliderVariant::Legacy);
    // The slider measures the track and thumb together along its axis.
    style.length = rstd::cmp::max(Scalar(0), grouped_content_width(width) - style.thumb_size);
    auto slider  = number_slider(l10n::settings::fade_label(),
                                 value,
                                 fade_range,
                                 PreferencesAction::SetFade,
                                 send,
                                 style,
                                 mat::SliderVariant::Legacy,
                                 enabled);
    return grouped_row({ .headline = l10n::settings::fade_duration(i64(value)),
                         .supporting_content =
                             [slider = rstd::move(slider)] {
                                 return slider;
                             } },
                       mat::ListItemSegment::First,
                       theme);
}

auto menu_trailing(String label) -> mat::OptionalListItemSlot {
    return [label = rstd::move(label)](const mat::ListItemScope& scope) {
        return cx::row({ .gap = 4 },
                       { scope.text(label.as_str()),
                         mat::symbol(icons::expand_more(), scope.icon_size, scope.color).unwrap() })
            .align_y(Alignment::Center);
    };
}

[[vui::compose]]
auto quality_setting(StreamingQuality current, SettingsMenu menu, const mat::Theme& theme)
    -> cx::Element {
    const auto messages = l10n::settings::messages();
    String     label;
    for (auto choice : streaming_qualities)
        if (choice.value == current) label = (messages.*choice.label)();
    return mat::list_item({
                              .headline          = l10n::settings::streaming_quality(),
                              .state_description = label.clone(),
                              .on_click          = menu.show(),
                              .segment           = mat::ListItemSegment::Single,
                              .colors            = Some(settings_item_colors(theme)),
                              .trailing          = menu_trailing(rstd::move(label)),
                          })
        .reference(menu.anchor);
}

[[vui::compose]]
auto quality_menu(StreamingQuality current, PreferencesActions send, SettingsMenu menu)
    -> cx::Element {
    return mat::dropdown_menu({
        .expanded           = menu.open.get(),
        .anchor             = menu.anchor,
        .on_dismiss_request = menu.dismiss(),
        .content =
            [current, send, open = menu.open] {
                Vec<cx::Element> items;
                Index            index {};
                constexpr Index  count =
                    sizeof(streaming_qualities) / sizeof(streaming_qualities[0]);
                const auto messages = l10n::settings::messages();
                for (auto choice : streaming_qualities) {
                    items.push(mat::dropdown_menu_item(
                                   {
                                       .label = (messages.*choice.label)(),
                                       .on_click =
                                           [send, open, value = choice.value] {
                                               if (open.set(false).is_ok())
                                                   send({ PreferencesAction::SetStreamingQuality,
                                                          unsigned(value) });
                                           },
                                       .selected = Some(bool(current == choice.value)),
                                       .position = { index++, count },
                                   })
                                   .key(cx::Key { Serial(choice.value) }));
                }
                return mat::dropdown_menu_group({ .items = rstd::move(items) });
            },
    });
}

[[vui::compose]]
auto audio_page(const Preferences& model, PreferencesActions send, Scalar width,
                const mat::Theme& theme, SettingsPresentation presentation) -> cx::Element {
    return cx::column(
        { .gap = mat::list_item_segment_gap() },
        { live_fade_setting(model.fade_ms, presentation.fade_enabled, send, width, theme),
          grouped_row({ .headline   = l10n::settings::streaming_quality(),
                        .supporting = l10n::settings::quality_managed_by_provider() },
                      mat::ListItemSegment::Last,
                      theme) });
}

[[vui::compose]]
auto preview_audio_page(const Preferences& model, PreferencesActions send, Size viewport,
                        const mat::Theme& theme, SettingsPresentation presentation) -> cx::Element {
    const auto width = settings_body_width(viewport);
    auto fade = preview_fade_setting(model.fade_ms, presentation.fade_enabled, send, width, theme);
    const auto menu = remember_settings_menu();
    auto       body = cx::column({ .gap = 8 },
                                 {
                                     rstd::move(fade),
                                     quality_setting(model.streaming_quality, menu, theme),
                                 });
    return cx::window_popup_host(settings_scroll(SettingsRoute::Audio, rstd::move(body), viewport),
                                 { quality_menu(model.streaming_quality, send, menu) });
}

[[vui::compose]]
auto queue_page(bool random_playback, PreferencesActions send, bool enabled,
                const mat::Theme& theme) -> cx::Element {
    return mat::toggleable_list_item({
        .headline   = l10n::settings::random_playback(),
        .supporting = l10n::settings::random_playback_help(),
        .checked    = random_playback,
        .on_change =
            [send](bool value) {
                send({ PreferencesAction::SetRandomPlayback, unsigned(value) });
            },
        .enabled = enabled,
        .segment = mat::ListItemSegment::Single,
        .colors  = Some(settings_item_colors(theme)),
        .trailing =
            [random_playback] {
                return mat::switch_control({ .checked = random_playback });
            },
    });
}

[[vui::compose]]
auto cache_setting(String caption, String label, String help, unsigned value, Range range,
                   PreferencesAction action, PreferencesActions send, Scalar width,
                   mat::ListItemSegment segment, const mat::Theme& theme, bool enabled = true)
    -> cx::Element {
    constexpr Scalar slider_width      = 164;
    constexpr Scalar description_width = 316;
    const auto       available         = grouped_content_width(width);
    const bool       inline_slider     = available >= slider_width + description_width;
    const auto       variant =
        inline_slider ? mat::SliderVariant::Legacy : mat::SliderVariant::Expressive;
    auto style = mat::slider_style(theme, variant);
    style.length =
        rstd::cmp::max(Scalar(0), (inline_slider ? slider_width : available) - style.thumb_size);
    mat::ListItemSlot slider =
        [label = rstd::move(label), value, range, action, send, style, variant, enabled] {
            return number_slider(
                label.clone(), value, range, action, send, style, variant, enabled);
        };
    mat::ListItemArgs row { .headline           = rstd::move(caption),
                            .supporting         = rstd::move(help),
                            .vertical_alignment = mat::ListItemAlignment::Center };
    if (inline_slider)
        row.trailing = rstd::move(slider);
    else
        row.footer = rstd::move(slider);
    return grouped_row(rstd::move(row), segment, theme);
}

[[vui::compose]]
auto performance_page(const Preferences& model, PreferencesActions send, Scalar width,
                      const mat::Theme& theme, bool gpu_enabled) -> cx::Element {
    auto heading = cx::stack({ .modifier = cx::Modifier {}.padding(Insets { 16, 8, 16, 0 }) },
                             { text(l10n::settings::image_memory_cache().as_str(),
                                    mat::TypographyRole::LabelLarge,
                                    theme.colors.primary) })
                       .align_x(Alignment::Stretch);
    auto image_cache =
        cx::column(
            { .modifier = cx::Modifier {}
                              .background(settings_item_colors(theme).normal.container,
                                          theme.shapes.medium.radii.top_left)
                              .clip(theme.shapes.medium.radii.top_left) },
            {
                rstd::move(heading),
                cache_setting(l10n::settings::decode_cache_capacity(i64(model.decode_cache_mib)),
                              l10n::settings::decode_cache(),
                              l10n::settings::decode_cache_help(),
                              model.decode_cache_mib,
                              image_cache_range,
                              PreferencesAction::SetDecodeCache,
                              send,
                              width,
                              mat::ListItemSegment::First,
                              theme),
                mat::horizontal_divider(
                    { .color = Some(theme.colors.outline_variant.opacity(.55f)) }),
                cache_setting(l10n::settings::gpu_cache_capacity(i64(model.gpu_cache_mib)),
                              l10n::settings::gpu_cache(),
                              l10n::settings::gpu_cache_help(),
                              model.gpu_cache_mib,
                              image_cache_range,
                              PreferencesAction::SetGpuCache,
                              send,
                              width,
                              mat::ListItemSegment::Last,
                              theme,
                              gpu_enabled),
            })
            .align_x(Alignment::Stretch);

    const auto enabled = model.diagnostics_enabled;
    return cx::column({ .gap = 8 },
                      {
                          rstd::move(image_cache),
                          mat::toggleable_list_item({
                              .headline   = l10n::settings::diagnostics_panel(),
                              .supporting = l10n::settings::diagnostics_panel_help(),
                              .checked    = enabled,
                              .on_change =
                                  [send](bool value) {
                                      send({ PreferencesAction::SetDiagnostics, unsigned(value) });
                                  },
                              .segment = mat::ListItemSegment::Single,
                              .colors  = Some(settings_item_colors(theme)),
                              .trailing =
                                  [enabled] {
                                      return mat::switch_control({ .checked = enabled });
                                  },
                          }),
                      });
}

[[vui::compose]]
auto pretty_bytes(double bytes) -> String {
    constexpr ref<str> units[] { "B"_str,   "KiB"_str, "MiB"_str, "GiB"_str,
                                 "TiB"_str, "PiB"_str, "EiB"_str };
    usize              unit {};
    while (bytes >= 1024 && unit < usize(6)) {
        bytes /= 1024;
        ++unit;
    }
    const auto amount = rstd::format("{:.1}", bytes);
    return l10n::settings::storage_size(amount.as_str(), units[unit.to_primitive()]);
}

[[vui::compose]]
auto storage_usage_row(String caption, Message loading_label, Option<u64> bytes, bool loading,
                       const mat::Theme& theme, mat::OptionalListItemSlot clear = {})
    -> cx::Element {
    const auto        segment = clear ? mat::ListItemSegment::First : mat::ListItemSegment::Single;
    mat::ListItemArgs row { .headline = rstd::move(caption), .trailing = rstd::move(clear) };
    if (loading) {
        row.state_description  = (l10n::settings::messages().*loading_label)();
        row.supporting_content = [label = row.state_description.clone()] {
            return mat::circular_progress_indicator({ .extent    = Some(Scalar(24)),
                                                      .thickness = Some(Scalar(2)),
                                                      .label     = label.clone() });
        };
    } else {
        row.supporting        = bytes ? pretty_bytes(double(bytes->to_primitive()))
                                      : l10n::settings::storage_unavailable();
        row.state_description = row.supporting.clone();
    }
    return grouped_row(rstd::move(row), segment, theme);
}

template<const auto& options>
[[vui::compose]]
auto cache_limit_menu(u64 limit, PreferencesActions send, SettingsMenu menu) -> cx::Element {
    return mat::dropdown_menu({
        .expanded           = menu.enabled && menu.open.get(),
        .anchor             = menu.anchor,
        .on_dismiss_request = menu.dismiss(),
        .options            = { .presentation = cx::PopupPresentation::Overlay },
        .content =
            [limit, send, open = menu.open] {
                Vec<cx::Element> items;
                Index            index {};
                constexpr Index  count = sizeof(options.choices) / sizeof(options.choices[0]);
                for (auto mib : options.choices) {
                    const auto bytes    = u64(mib) * u64(1024 * 1024);
                    const bool selected = bytes == limit;
                    items.push(mat::dropdown_menu_item(
                                   {
                                       .label = pretty_bytes(double(bytes.to_primitive())),
                                       .on_click =
                                           [send, open, mib, selected] {
                                               if (open.set(false).is_ok() && ! selected)
                                                   send({ options.set_limit, mib });
                                           },
                                       .selected = Some(bool(selected)),
                                       .position = { index++, count },
                                   })
                                   .key(cx::Key { Serial(mib) }));
                }
                return mat::dropdown_menu_group({ .items = rstd::move(items) });
            },
    });
}

template<const auto& options>
[[vui::compose]]
auto cache_pane(Option<u64> bytes, u64 limit, bool loading, PreferencesActions send,
                const mat::Theme& theme) -> cx::Element {
    const auto messages = l10n::settings::messages();
    const auto menu     = remember_settings_menu(! loading && bytes && limit != u64());
    auto       usage =
        storage_usage_row((messages.*options.caption)(),
                          options.calculating,
                          bytes,
                          loading,
                          theme,
                          [enabled = menu.enabled, send] {
                              return mat::button({ .label    = l10n::settings::storage_clear(),
                                                   .on_click = pick(send, options.clear, 0),
                                                   .enabled  = enabled,
                                                   .variant  = mat::ButtonVariant::Outlined });
                          });
    auto value = limit != u64() ? pretty_bytes(double(limit.to_primitive()))
                 : loading      ? l10n::settings::storage_calculating()
                                : l10n::settings::storage_unavailable();
    auto row   = grouped_row(
                     {
                         .headline          = (messages.*options.limit)(),
                         .state_description = value.clone(),
                         .on_click          = menu.show(),
                         .enabled           = menu.enabled,
                         .trailing          = menu_trailing(rstd::move(value)),
                     },
                     mat::ListItemSegment::Last,
                     theme)
                     .reference(menu.anchor);
    return cx::fragment({
        cx::column({ .gap = mat::list_item_segment_gap() }, { rstd::move(usage), rstd::move(row) }),
        cache_limit_menu<options>(limit, send, menu),
    });
}

[[vui::compose]]
auto storage_page(StorageUsage usage, PreferencesActions send, SettingsPresentation presentation,
                  const mat::Theme& theme) -> cx::Element {
    const bool loading = presentation.storage_loading || presentation.image_storage_loading;
    const auto total   = usage.total_bytes();
    const auto value   = loading ? l10n::settings::storage_calculating()
                         : total ? pretty_bytes(double(total->to_primitive()))
                                 : l10n::settings::storage_unavailable();
    auto       rows    = cx::elements({
        cx::column(
            { support(l10n::settings::storage_used_space().as_str(), theme),
              text(value.as_str(), mat::TypographyRole::HeadlineSmall, theme.colors.on_surface) }),
        cache_pane<media_options>(
            usage.media_bytes, usage.media_limit_bytes, presentation.storage_loading, send, theme),
        cache_pane<image_options>(usage.image_bytes,
                                  usage.image_limit_bytes,
                                  presentation.image_storage_loading,
                                  send,
                                  theme),
        storage_usage_row(l10n::settings::storage_database(),
                          &SettingsMessages::storage_calculating_database,
                          usage.database_bytes,
                          presentation.storage_loading,
                          theme),
    });
    if (presentation.storage_error || presentation.image_storage_error) {
        const rstd::rc::Rc<const String> errors[] { presentation.storage_error,
                                                    presentation.image_storage_error };
        for (const auto& error : errors)
            if (error)
                rows.push(
                    text(error->as_str(), mat::TypographyRole::BodyMedium, theme.colors.error));
        rows.push(mat::button({
            .label    = l10n::settings::retry(),
            .on_click = pick(send, PreferencesAction::ReloadStorage, 0),
            .variant  = mat::ButtonVariant::Outlined,
        }));
    }
    return cx::column({ .gap = 12 }, rstd::move(rows));
}
} // namespace

export [[vui::compose]]
auto preferences_content(PreferencesViewArgs args) -> cx::Element {
    const auto& [route, model, send, viewport, usage, presentation] = args;
    const auto theme                                                = mat::current_theme();
    const auto width                                                = settings_body_width(viewport);
    switch (route) {
    case SettingsRoute::Language: return language_page(model.language, send, theme);
    case SettingsRoute::Theme: return theme_page(model, send, width, theme);
    case SettingsRoute::Audio: return audio_page(model, send, width, theme, presentation);
    case SettingsRoute::Queue:
        return queue_page(model.random_playback, send, presentation.random_enabled, theme);
    case SettingsRoute::Performance:
        return performance_page(model, send, width, theme, presentation.gpu_cache_enabled);
    case SettingsRoute::Storage: return storage_page(usage, send, presentation, theme);
    default: return {};
    }
}

export [[vui::compose]]
auto preferences_view(PreferencesViewArgs args) -> cx::Element {
    if (args.route == SettingsRoute::Audio)
        return preview_audio_page(
            args.model, args.send, args.viewport, mat::current_theme(), args.presentation);
    const auto route    = args.route;
    const auto viewport = args.viewport;
    return settings_scroll(route, preferences_content(rstd::move(args)), viewport);
}
} // namespace qcm::vui_ui
