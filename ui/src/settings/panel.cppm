export module qcm.vui_ui:settings.panel;
import :components.nav_edge_back;
import :components.page_popup;
import :components.page_scrollbar;
import :icons;
import :l10n.settings;
import :settings;
import :settings.navigation;
import rstd;
import vui.controls;
import vui.material3;
import vui.material3.adaptive;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::make_rc;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
constexpr vui::Scalar expanded_width = mat::ListPanePreferredWidth + settings_max_width;
} // namespace
} // namespace qcm::vui_ui

export namespace qcm::vui_ui
{
struct SettingsPanelLayout {
    vui::Size                           window, pane;
    mat::adaptive::WindowWidthSizeClass width_class;

    constexpr auto compact() const -> bool {
        return width_class == mat::adaptive::WindowWidthSizeClass::Compact;
    }
    constexpr auto fit_height() const -> bool {
        return width_class == mat::adaptive::WindowWidthSizeClass::Medium;
    }
    constexpr auto two_pane() const -> bool {
        return width_class == mat::adaptive::WindowWidthSizeClass::Expanded;
    }

    constexpr auto can_pop(usize depth) const -> bool { return depth > usize(two_pane() ? 1 : 0); }
};

auto settings_panel_layout(vui::Size window) -> SettingsPanelLayout {
    SettingsPanelLayout layout { .window = window,
                                 .width_class =
                                     mat::adaptive::window_width_size_class(window.width) };
    const auto          width = layout.two_pane() ? expanded_width : settings_panel_width;
    layout.pane               = page_popup_size(window, width, window.height);
    return layout;
}

struct SettingsPanelPage {
    String                    title;
    cx::ContentFor<vui::Size> content;
    mat::OptionalButtonSlot   actions {};
    bool                      content_ready { true };
};

struct SettingsPanelEntry {
    vui::PageId                 id;
    Rc<const SettingsPanelPage> page;
};

struct SettingsPanelArgs {
    SettingsPanelLayout               layout;
    vui::PageId                       root;
    SettingsDirectory                 directory;
    Rc<const Vec<SettingsPanelEntry>> details;
    cx::BackDisposition               back;
    cx::PopAction                     on_pop;
    mat::ClickAction                  dismiss;
    vui::SpringSpec                   settle;
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
constexpr vui::Scalar detail_radius = 20;
constexpr vui::Insets single_detail_padding { .left = 12, .right = 12, .bottom = 12 };
constexpr vui::Insets split_detail_padding { .right = 16, .bottom = 16 };

auto detail_surface(const mat::Theme& theme) -> cx::Modifier {
    return cx::Modifier {}
        .background(theme.colors.surface_container_low, detail_radius)
        .clip(detail_radius);
}

[[vui::compose]]
auto detail_header(Rc<const SettingsPanelPage> model, mat::ClickAction back, bool show_back,
                   bool locked) -> cx::Element {
    using namespace vui;
    const auto              theme  = mat::current_theme();
    const auto              height = show_back || model->actions ? Scalar(56) : Scalar(40);
    mat::OptionalButtonSlot navigation;
    if (show_back)
        navigation = [back, locked] {
            return mat::icon_button({ .label    = l10n::settings::back(),
                                      .on_click = back,
                                      .enabled  = ! locked,
                                      .content  = mat::button_icon_slot(icons::arrow_back()) });
        };
    return mat::top_app_bar({
        .title      = model->title.clone(),
        .options    = { .insets           = { .left = show_back ? Scalar(0) : Scalar(8), .right = 8 },
                        .collapsed_height = Some(Scalar(height)),
                        .container_color  = Some(Color(theme.colors.surface_container_low)),
                        .navigation_color = Some(Color(theme.colors.primary)),
                        .title_color      = Some(Color(theme.colors.primary)) },
        .navigation = rstd::move(navigation),
        .actions    = model->actions,
        .title_content =
            [model](const mat::ButtonContentScope& slot) {
                const auto theme  = mat::current_theme();
                auto       format = theme.typography.get(mat::TypographyRole::TitleMedium).format();
                format.max_lines  = 1;
                format.overflow   = TextOverflow::Ellipsis;
                return slot.text(model->title.as_str()).format(format);
            },
    });
}

[[vui::compose]]
auto settings_detail(Rc<const SettingsPanelPage> model, vui::Size card, bool fit_height,
                     mat::ClickAction back, bool show_back, bool locked) -> cx::Element {
    using namespace vui;
    auto header = detail_header(model, rstd::move(back), show_back, locked);
    auto body   = model->content.compose(cx::Key { "settings-page-body"_str }, card);
    auto detail = cx::column(
        { .modifier =
              cx::Modifier {}.width(card.width).then(detail_surface(mat::current_theme())) },
        { rstd::move(header),
          cx::column({ .modifier = cx::Modifier {}.width(card.width).padding(settings_inset) },
                     { rstd::move(body) }) });
    if (! fit_height) return rstd::move(detail).min_height(card.height);
    return detail;
}

[[vui::compose]]
auto settings_destination(SettingsPanelLayout layout, Rc<const SettingsPanelPage> model,
                          usize depth, bool locked) -> cx::Element {
    using namespace vui;
    const auto scope = cx::current_page();
    cx::require(bool(scope), "Settings destination requires a page scope"_str);
    const auto scroll = cx::node();
    (void)cx::bind_saveable_scroll(
        cx::Key { "settings-scroll-offset"_str },
        scroll,
        { .content_ready = model->content_ready, .write = scope->interactive() });
    Insets      padding;
    cx::Element content;
    if (depth == usize()) {
        padding = layout.two_pane() ? settings_sidebar_padding : settings_content_padding;
        content = model->content.compose(cx::Key { "settings-page-body"_str }, layout.pane);
    } else {
        padding = layout.two_pane() ? split_detail_padding : single_detail_padding;
        const Size card {
            rstd::cmp::max(Scalar(0), layout.pane.width - padding.left - padding.right),
            rstd::cmp::max(Scalar(0), layout.pane.height - padding.top - padding.bottom),
        };
        content = settings_detail(
            model,
            card,
            layout.fit_height(),
            [request = scope->request_back] {
                (void)request(cx::BackSource::Action);
            },
            layout.can_pop(depth),
            locked);
    }
    auto viewport =
        settings_scroll_view(rstd::move(content), layout.pane, layout.fit_height(), padding)
            .reference(scroll);
    auto page = page_scrollbar(rstd::move(viewport), scroll);
    if (layout.fit_height() && scope->phase == cx::PagePhase::Current)
        return rstd::move(page).modifier(
            cx::Modifier {}.animate_content_size(mat::page_dialog_height_animation()));
    return page;
}

auto settings_entry(SettingsPanelLayout layout, SettingsPanelEntry entry, usize depth, bool locked)
    -> cx::PageEntry {
    return { entry.id, [layout, page = entry.page, depth, locked] {
                return cx::with_constraints(
                    cx::Key { "settings-viewport"_str },
                    [layout, page, depth, locked](cx::CompositionContext&,
                                                  vui::LayoutConstraints limits) {
                        auto measured = layout;
                        if (limits.max_width) measured.pane.width = *limits.max_width;
                        if (limits.max_height) measured.pane.height = *limits.max_height;
                        return settings_destination(measured, page, depth, locked);
                    });
            } };
}

[[vui::compose]]
auto settings_snapshot(const SettingsPanelArgs& args) -> cx::NavSnapshot {
    auto       pages  = make_rc<Vec<cx::PageEntry>>();
    const auto locked = args.back == cx::BackDisposition::Block;
    auto       root =
        SettingsPanelPage { l10n::settings::settings(),
                            [directory = args.directory,
                             wide      = args.layout.two_pane()](vui::Size viewport) {
                                return settings_directory_content(directory, viewport.height, wide);
                            } };
    pages.get()->push(
        settings_entry(args.layout,
                       { args.root, make_rc<SettingsPanelPage>(rstd::move(root)).to_const() },
                       usize(),
                       locked));
    for (const auto& entry : args.details->as_slice())
        pages.get()->push(settings_entry(args.layout, entry, pages->len(), locked));
    return { pages.to_const(), Some(cx::BackDisposition(args.back)) };
}
} // namespace

export [[vui::compose]]
auto settings_panel(SettingsPanelArgs args) -> cx::Element {
    using namespace vui;
    const auto layout     = args.layout;
    const auto wide       = layout.two_pane();
    const auto locked     = args.back == cx::BackDisposition::Block;
    const auto state      = remember_settings_search(locked);
    const auto theme      = mat::current_theme();
    const auto edge       = cx::remember([] {
        return NavEdgeBack {};
    });
    auto       decorators = make_rc<Vec<cx::PageDecorator>>();
    decorators.get()->push(nav_edge_back_decorator(edge));
    cx::NavDisplayOptions options {
        .transitions    = page_stack_motion(args.settle, layout.compact()),
        .decorators     = decorators.to_const(),
        .scene_strategy = mat::list_detail_scene_strategy({
            .key      = cx::Key { "settings"_str },
            .list     = args.root,
            .expanded = wide,
            .placeholder =
                [] {
                    return cx::stack({ .modifier = cx::Modifier {}
                                                       .padding(split_detail_padding)
                                                       .then(detail_surface(mat::current_theme())),
                                       .hit_self = false },
                                     {})
                        .align_x(Alignment::Stretch)
                        .align_y(Alignment::Stretch);
                },
            .resizable = false,
        }),
    };
    if (wide && options.transitions.replace)
        options.transitions.reset = Some(cx::TimedTransition(*options.transitions.replace));
    if (layout.fit_height()) options.size_transform = mat::page_dialog_height_transform();
    auto body = cx::nav_display(settings_snapshot(args), rstd::move(args.on_pop), options);
    body = nav_edge_back(edge, layout.compact() ? layout.pane.width : 0, false, rstd::move(body));
    auto dialog = page_stack_dialog(
        layout.window,
        layout.pane,
        l10n::settings::settings(),
        rstd::move(body),
        [edge, dismiss = args.dismiss, locked](PopupCloseReason reason) {
            if (locked) return;
            if (reason == PopupCloseReason::Escape) {
                const auto handled = edge.request_back(cx::BackSource::Keyboard);
                if (! handled || *handled) return;
            }
            dismiss();
        },
        layout.fit_height(),
        { .app_bar =
              [state, width = layout.pane.width, wide, locked, dismiss = args.dismiss] {
                  return settings_header(state, width, wide, locked, dismiss);
              },
          .container_color = Some(Color(theme.colors.surface_container_high)),
          .input           = { .focus = Some(FocusBoundary::Contained) } });
    return cx::fragment({ rstd::move(dialog), settings_search(state, args.directory) });
}
} // namespace qcm::vui_ui
