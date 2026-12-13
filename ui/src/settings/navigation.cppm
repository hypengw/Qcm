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
struct SettingsSearchState {
    cx::State<bool>             expanded;
    rstd::rc::Rc<vui::TextEdit> query;
    cx::NodeRef                 anchor;

    auto set_expanded(bool value) const -> mat::ClickAction {
        return [expanded = expanded, value] {
            (void)expanded.set(value);
        };
    }
};

[[vui::compose]]
auto remember_settings_search(bool locked) -> SettingsSearchState {
    const auto query    = cx::remember([] {
        return rstd::rc::make_rc<vui::TextEdit>(vui::TextEdit::create(""_str).unwrap());
    });
    const auto expanded = cx::state(false);
    const auto open     = expanded.get();
    cx::on_change({ locked, open }, [expanded, locked, open, query] {
        if (open && locked) (void)expanded.set(false);
        if (! open) (void)query->clone().set_text(""_str);
    });
    return { expanded, query, cx::node() };
}

[[vui::compose]]
auto settings_header(SettingsSearchState state, vui::Scalar width, bool wide, bool locked,
                     mat::ClickAction dismiss) -> cx::Element {
    using namespace vui;
    const auto       theme  = mat::current_theme();
    const auto       search = state.set_expanded(true);
    const auto       center = Alignment::Center;
    Vec<cx::Element> children;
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
                              .expanded        = Some(state.expanded.get()),
                              .size            = settings_search_size,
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
auto settings_search(SettingsSearchState state, SettingsDirectory choices) -> cx::Element {
    using namespace vui;
    const auto dismiss = state.set_expanded(false);
    choices.select     = [dismiss, select = choices.select](SettingsRoute route) {
        dismiss();
        select(route);
    };
    auto edit    = cx::read(state.query->value());
    auto matches = settings_category_matches(choices.backend_available, edit.display.text());
    Option<SettingsRoute> first;
    for (const auto& item : matches->as_slice()) {
        if (settings_category_available(item.route, choices.backend_available)) {
            first = Some(SettingsRoute(item.route));
            break;
        }
    }
    return mat::search_view({
        .expanded           = state.expanded.get(),
        .anchor             = state.anchor,
        .query              = state.query->clone(),
        .on_dismiss_request = dismiss,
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
} // namespace qcm::vui_ui
