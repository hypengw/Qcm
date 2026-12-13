export module qcm.vui_ui:settings.navigation;
import :icons;
import :l10n.settings;
import :settings;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace
{
constexpr auto settings_search_size = mat::SearchBarSize::ExtraSmall;
}

export namespace qcm::vui_ui
{
enum class SettingsOverlay
{
    Closed,
    Menu,
    Search
};

struct SettingsHeaderState {
    cx::State<SettingsOverlay>  overlay;
    rstd::rc::Rc<vui::TextEdit> query;
    cx::NodeRef                 anchor, viewport;

    auto show(SettingsOverlay value) const -> mat::ClickAction {
        return [overlay = overlay, value] {
            (void)overlay.set(value);
        };
    }

    auto choices(SettingsDirectory directory) const -> SettingsDirectory {
        directory.select = [overlay = overlay, select = directory.select](SettingsRoute route) {
            (void)overlay.set(SettingsOverlay::Closed);
            select(route);
        };
        return directory;
    }
};

[[vui::compose]]
auto remember_settings_header(bool menu_available, bool locked) -> SettingsHeaderState {
    const auto query   = cx::remember([] {
        return rstd::rc::make_rc<vui::TextEdit>(vui::TextEdit::create(""_str).unwrap());
    });
    const auto active  = cx::state(SettingsOverlay::Closed);
    const auto showing = active.get();
    cx::on_change({ menu_available, locked, showing }, [active, menu_available, locked, showing] {
        if (showing != SettingsOverlay::Closed &&
            (locked || (! menu_available && showing == SettingsOverlay::Menu)))
            (void)active.set(SettingsOverlay::Closed);
    });
    cx::on_change({ showing }, [showing, query] {
        if (showing == SettingsOverlay::Closed) (void)query->clone().set_text(""_str);
    });
    return { active, query, cx::node(), cx::node() };
}

[[vui::compose]]
auto settings_header(SettingsHeaderState state, vui::Scalar width, bool wide, bool menu_available,
                     bool locked, mat::ClickAction dismiss) -> cx::Element {
    using namespace vui;
    const auto       theme  = mat::current_theme();
    const auto       search = state.show(SettingsOverlay::Search);
    const auto       center = Alignment::Center;
    Vec<cx::Element> children;
    if (menu_available)
        children.push(mat::icon_button({
                                           .label    = l10n::settings::settings_menu(),
                                           .on_click = state.show(SettingsOverlay::Menu),
                                           .enabled  = ! locked,
                                           .content  = mat::button_icon_slot(icons::menu()),
                                       })
                          .align_y(center));
    else
        children.push(cx::native(LayoutKind::Leaf).width(wide ? 20 : 12).hit_self(false));

    auto title = cx::text(l10n::settings::settings())
                     .color(theme.colors.primary)
                     .format(theme.typography.get(mat::TypographyRole::TitleLarge).format());
    children.push(rstd::move(title).align_y(center));
    children.push(cx::native(LayoutKind::Leaf).weight(1).hit_self(false));
    if (wide) {
        children.push(mat::search_bar(
                          {
                              .query           = state.query->clone(),
                              .anchor          = state.anchor,
                              .on_open         = search,
                              .placeholder     = l10n::settings::search_settings(),
                              .semantic_label  = l10n::settings::search_settings(),
                              .enabled         = ! locked,
                              .container_color = Some(Color(theme.colors.surface_container_lowest)),
                              .expanded = Some(state.overlay.get() == SettingsOverlay::Search),
                              .size     = settings_search_size,
                          })
                          .width(360)
                          .align_y(center));
        children.push(cx::native(LayoutKind::Leaf).width(68).hit_self(false));
    } else {
        children.push(mat::icon_button({
                                           .label    = l10n::settings::search_settings(),
                                           .on_click = search,
                                           .enabled  = ! locked,
                                           .content  = mat::button_icon_slot(icons::search()),
                                       })
                          .align_y(center));
    }
    children.push(mat::icon_button({
                                       .label    = l10n::settings::close_settings(),
                                       .on_click = dismiss,
                                       .enabled  = ! locked,
                                       .content  = mat::button_icon_slot(icons::close()),
                                   })
                      .align_y(center));
    auto row = cx::row(rstd::move(children)).width(width).height(60).padding(4);
    if (! wide) row = rstd::move(row).reference(state.anchor);
    return rstd::move(row).key(
        cx::Key { wide ? "settings-search-bar"_str : "settings-search-button"_str });
}

[[vui::compose]]
auto settings_search(SettingsHeaderState state, SettingsDirectory directory) -> cx::Element {
    using namespace vui;
    const auto open    = state.overlay.get() == SettingsOverlay::Search;
    auto       choices = state.choices(rstd::move(directory));
    auto       edit    = cx::read(state.query->value());
    auto       matches = settings_category_matches(choices.backend_available, edit.display.text());
    Option<SettingsRoute> first;
    for (const auto& item : matches->as_slice()) {
        if (settings_category_available(item.route, choices.backend_available)) {
            first = Some(SettingsRoute(item.route));
            break;
        }
    }
    return mat::search_view({
        .expanded           = open,
        .anchor             = state.anchor,
        .query              = state.query->clone(),
        .on_dismiss_request = state.show(SettingsOverlay::Closed),
        .on_submit =
            [first, choices](ref<str>) {
                if (first && ! choices.locked) choices.select(*first);
            },
        .placeholder    = l10n::settings::search_settings(),
        .semantic_label = l10n::settings::search_settings(),
        .mode           = mat::SearchViewMode::Docked,
        .size           = settings_search_size,
        .content =
            [choices, matches] {
                return cx::scroll_view(settings_category_rows(choices, matches).padding(8),
                                       { .motion = { .enabled = true } })
                    .align_x(Alignment::Stretch)
                    .align_y(Alignment::Stretch);
            },
    });
}

[[vui::compose]]
auto settings_menu(SettingsHeaderState state, SettingsDirectory directory, bool available)
    -> cx::Element {
    return mat::modal_navigation_drawer({
        .open               = available && state.overlay.get() == SettingsOverlay::Menu,
        .viewport           = state.viewport,
        .on_dismiss_request = state.show(SettingsOverlay::Closed),
        .sheet =
            [choices = state.choices(rstd::move(directory))] {
                return mat::navigation_drawer_sheet({
                    .children = cx::elements({ settings_category_rows(
                        choices, settings_category_matches(choices.backend_available)) }),
                    .options  = { .width = Some(vui::Scalar(288)) },
                });
            },
    });
}
} // namespace qcm::vui_ui
