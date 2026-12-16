export module qcm.vui_ui:pages.home.radio;
import :l10n.browse;
import :icons;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
export enum class RadioKind { Personal, Similar };

export struct RadioCards {
    Option<RadioKind> active;
    bool              similar_available {};
};

export using ActivateRadio = cx::Action<void(RadioKind)>;

namespace
{
using namespace vui;

auto radio_art(const mat::ListItemScope& scope, Color background) -> cx::Element {
    auto icon = mat::symbol(icons::radio(), scope.icon_size, scope.color).unwrap();
    return cx::stack({ .modifier         = cx::Modifier {}.size(36, 36).background(background, 8),
                       .hit_test_visible = false },
                     { rstd::move(icon).align_x(Alignment::Center).align_y(Alignment::Center) });
}

[[vui::compose]]
auto radio_row(RadioKind kind, RadioCards radio, ActivateRadio activate, bool show_icon)
    -> cx::Element {
    const bool                  personal = kind == RadioKind::Personal;
    const bool                  enabled  = personal || radio.similar_available;
    const bool                  active   = radio.active && *radio.active == kind;
    mat::SelectableListItemArgs args {
        .headline   = personal ? l10n::browse::personal_radio() : l10n::browse::similar_radio(),
        .supporting = active    ? l10n::browse::active()
                      : enabled ? l10n::browse::play_radio()
                                : l10n::browse::no_current_song(),
        .state_description = ! enabled ? l10n::browse::no_current_song()
                             : active  ? l10n::browse::active()
                                       : String(),
        .selected          = active,
        .on_click =
            [kind, activate] {
                activate(kind);
            },
        .enabled = enabled,
        .segment = mat::list_item_segment(personal ? 0 : 1, 2),
    };
    if (show_icon) {
        const auto theme = mat::current_theme();
        args.leading =
            [background = theme.colors.surface_container_highest](const mat::ListItemScope& scope) {
                return radio_art(scope, background);
            };
    } else {
        args.padding = Some(Insets { 8, 8, 8, 8 });
    }
    return mat::selectable_list_item(rstd::move(args));
}
} // namespace

export [[vui::compose]]
auto radio_section(RadioCards radio, ActivateRadio activate, vui::Scalar width, vui::Scalar margin)
    -> cx::Element {
    const auto theme         = mat::current_theme();
    const auto inner_width   = width - 2 * margin;
    const bool show_icon     = inner_width >= 224;
    auto       format        = theme.typography.get(mat::TypographyRole::TitleLarge).format();
    format.character_spacing = 0;
    auto heading             = mat::text({
        .value     = l10n::browse::radio(),
        .color     = Some(Color(theme.colors.on_surface)),
        .modifier  = cx::Modifier {}.height(32),
        .max_lines = Some(Index(1)),
        .overflow  = Some(TextOverflow::Ellipsis),
        .style     = Some(TextFormatValue(format)),
    });
    auto rows    = cx::column({ .gap = mat::list_item_segment_gap(), .hit_self = false },
                              { radio_row(RadioKind::Personal, radio, activate, show_icon),
                                radio_row(RadioKind::Similar, radio, activate, show_icon) });
    auto section = cx::with_semantics(cx::column({ .modifier   = cx::Modifier {}.width(inner_width),
                                                   .gap        = 8,
                                                   .horizontal = Some(Alignment::Stretch),
                                                   .hit_self   = false },
                                                 { rstd::move(heading), rstd::move(rows) })
                                          .align_x(Alignment::Center),
                                      { .label = l10n::browse::radio() });
    return cx::stack({ .modifier = cx::Modifier {}.width(width), .hit_self = false },
                     { rstd::move(section) });
}
} // namespace qcm::vui_ui
