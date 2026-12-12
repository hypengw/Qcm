export module qcm.vui_ui:pages.library.display;
import :l10n.browse;
import :icons;
import :pages.library.page_state;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
using ChangeLibraryDisplay = cx::Action<void(LibraryDisplay)>;

auto library_display_icon(LibraryLayout layout) -> mat::VectorIcon {
    switch (layout) {
    case LibraryLayout::List: return icons::view_list();
    case LibraryLayout::Grid: return icons::grid_on();
    case LibraryLayout::CardGrid: return icons::grid_view();
    }
    rstd::unreachable();
}

[[vui::compose]]
auto library_display_menu(LibraryDisplay display, ChangeLibraryDisplay change,
                          cx::Action<bool()> close) -> cx::Element {
    using namespace vui;
    String     labels[] { l10n::browse::list(), l10n::browse::grid(), l10n::browse::card_grid() };
    const auto theme = mat::current_theme();
    Vec<cx::Element>   modes;
    for (Index i {}; i < 3; ++i) {
        const auto mode = static_cast<LibraryLayout>(i);
        modes.push(
            mat::dropdown_menu_item(
                {
                    .label = rstd::move(labels[i]),
                    .on_click =
                        [display, mode, change, close] {
                            if (close() && mode != display.layout)
                                change({ mode, display.spacing });
                        },
                    .selected = Some(mode == display.layout),
                    .position = { i, 3 },
                    .leading =
                        [icon = library_display_icon(mode)](const mat::ButtonContentScope& scope) {
                            return mat::symbol(icon, scope.icon_size, scope.color).unwrap();
                        },
                })
                .key(cx::Key { Serial(mode) }));
    }
    const auto text  = l10n::browse::grid_spacing_value(i64(display.spacing));
    auto       style = mat::slider_style(theme, mat::SliderVariant::Legacy);
    style.length     = 208;
    auto spacing =
        cx::Column { cx::text(text.as_str())
                         .format(theme.typography.get(mat::TypographyRole::LabelLarge).format())
                         .color(theme.colors.on_surface),
                     mat::slider({
                         .label = l10n::browse::grid_spacing(),
                         .value = Scalar(display.spacing),
                         .on_change =
                             [change, display](Scalar value) {
                                 const auto next = unsigned(value);
                                 if (next != display.spacing) change({ display.layout, next });
                             },
                         .input            = { .maximum = 16, .step = 1, .keyboard_step = 1 },
                         .style            = Some(style),
                         .variant          = mat::SliderVariant::Legacy,
                         .label_visibility = mat::SliderLabelVisibility::Never,
                         .enabled          = display.layout != LibraryLayout::List,
                     }) }
            .width(240)
            .padding(16)
            .gap(8)
            .hit_self(false);
    return cx::fragment({ mat::dropdown_menu_group(
                              { .items = rstd::move(modes), .options = { .position = { 0, 2 } } }),
                          mat::dropdown_menu_group({
                              .items   = cx::elements({ rstd::move(spacing) }),
                              .options = { .position = { 1, 2 } },
                          }) });
}
} // namespace qcm::vui_ui
