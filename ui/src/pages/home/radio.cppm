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
    return cx::Stack {
        rstd::move(icon).style(
            NodeStyleBuilder {}.horizontal(Alignment::Center).vertical(Alignment::Center).build())
    }
        .style(NodeStyleBuilder {}
                   .width(36)
                   .height(36)
                   .radius(8)
                   .background(background)
                   .hit_test_visible(false)
                   .build());
}

[[vui::compose]]
auto radio_row(RadioKind kind, RadioCards radio, ActivateRadio activate, bool show_icon)
    -> cx::Element {
    const bool personal = kind == RadioKind::Personal;
    const bool enabled  = personal || radio.similar_available;
    const bool active   = radio.active && *radio.active == kind;
    mat::ListItemSlots slots {
        .headline   = personal ? l10n::browse::personal_radio() : l10n::browse::similar_radio(),
        .supporting = active    ? l10n::browse::active()
                      : enabled ? l10n::browse::play_radio()
                                : l10n::browse::no_current_song(),
        .state_description = ! enabled ? l10n::browse::no_current_song()
                             : active  ? l10n::browse::active()
                                       : String(),
    };
    mat::ListItemOptions options { .enabled = enabled,
                                   .segment = mat::list_item_segment(personal ? 0 : 1, 2) };
    if (show_icon) {
        const auto theme = cx::require(mat::current_theme());
        slots.leading    = Some(mat::ListItemSlot {
            [background = theme.colors.surface_container_highest](const mat::ListItemScope& scope) {
                return radio_art(scope, background);
            } });
    } else {
        options.padding = Some(Insets { 8, 8, 8, 8 });
    }
    return mat::selectable_list_item(rstd::move(slots),
                                     active,
                                     mat::ClickAction { [kind, activate] {
                                         activate(kind);
                                     } },
                                     options);
}
} // namespace

export [[vui::compose]]
auto radio_section(RadioCards radio, ActivateRadio activate, vui::Scalar width, vui::Scalar margin)
    -> cx::Element {
    const auto theme         = cx::require(mat::current_theme());
    const auto inner_width   = width - 2 * margin;
    const bool show_icon     = inner_width >= 224;
    auto       format        = theme.typography.get(mat::TypographyRole::TitleLarge).format();
    format.character_spacing = 0;
    format.max_lines         = 1;
    format.overflow          = TextOverflow::Ellipsis;
    auto heading             = cx::text(l10n::browse::radio().as_str())
                                   .format(format)
                                   .color(theme.colors.on_surface)
                                   .style(NodeStyleBuilder {}
                                              .height(32)
                                              .horizontal(Alignment::Stretch)
                                              .hit_test_visible(false)
                                              .build());
    auto rows    = cx::Column { radio_row(RadioKind::Personal, radio, activate, show_icon),
                                radio_row(RadioKind::Similar, radio, activate, show_icon) }
                       .style(NodeStyleBuilder {}
                                  .horizontal(Alignment::Stretch)
                                  .gap(mat::list_item_segment_gap())
                                  .hit_self(false)
                                  .build());
    auto section = cx::with_semantics(cx::Column { rstd::move(heading), rstd::move(rows) }.style(
                                          NodeStyleBuilder {}
                                              .width(inner_width)
                                              .horizontal(Alignment::Center)
                                              .gap(8)
                                              .hit_self(false)
                                              .build()),
                                      { .label = l10n::browse::radio() });
    return cx::Stack { rstd::move(section) }.style(
        NodeStyleBuilder {}.width(width).hit_self(false).build());
}
} // namespace qcm::vui_ui
