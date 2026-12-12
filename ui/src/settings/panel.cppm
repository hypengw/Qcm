export module qcm.vui_ui:settings.panel;
import :components.nav_edge_back;
import :components.page_popup;
import :components.page_scrollbar;
import :l10n.settings;
import rstd;
import vui.controls;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::make_rc;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
struct SettingsPanelViewport {
    vui::Size   size;
    cx::NodeRef scroll;
    bool        fit_height {};
};

struct SettingsPanelArgs {
    vui::Size        window, pane;
    cx::NavSnapshot  snapshot;
    cx::PopAction    on_pop;
    mat::ClickAction dismiss;
    vui::SpringSpec  settle;
    bool             compact {};
};

struct SettingsPanelPage {
    String                                title;
    cx::ContentFor<SettingsPanelViewport> content;
    Option<mat::ButtonSlot>               actions;
    bool                                  content_ready { true };
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
struct SettingsDestination {
    SettingsPanelViewport viewport;
    mat::ClickAction      back;
    bool                  scrolled;
};

[[vui::compose]]
auto remember_settings_destination(vui::Size window, vui::Size pane, bool content_ready,
                                   bool has_parent, mat::ClickAction dismiss)
    -> SettingsDestination {
    const auto scope = cx::current_page();
    cx::require(bool(scope), "Settings destination requires a page scope"_str);
    const auto scroll   = cx::node();
    const auto scrolled = cx::bind_saveable_scroll(
        cx::Key { "settings-scroll-offset"_str },
        scroll,
        { .content_ready = content_ready, .write = scope->phase == cx::PagePhase::Current });
    auto back = has_parent ? mat::ClickAction { [request = scope->request_back] {
        (void)request(cx::BackSource::Action);
    } }
                           : dismiss;
    return { { page_popup_content(pane), scroll, page_popup_corner_radius(window) > 0 },
             rstd::move(back),
             cx::read(scrolled) };
}

[[vui::compose]]
auto settings_destination(vui::Size window, vui::Size pane,
                          const Rc<const SettingsPanelPage>& model, bool has_parent,
                          mat::ClickAction dismiss) -> cx::Element {
    const auto state =
        remember_settings_destination(window, pane, model->content_ready, has_parent, dismiss);
    auto body = model->content.compose(cx::Key { "settings-page-body"_str }, state.viewport);
    return page_popup_face({
        .window      = window,
        .pane        = pane,
        .title       = model->title.clone(),
        .back_label  = l10n::settings::back(),
        .back        = state.back,
        .content     = page_scrollbar(rstd::move(body), state.viewport.scroll),
        .actions     = model->actions.clone(),
        .scrolled    = state.scrolled,
        .fit_content = state.viewport.fit_height,
    });
}
} // namespace

export auto settings_panel_entry(vui::PageId id, vui::Size window, vui::Size pane,
                                 SettingsPanelPage page, bool has_parent, mat::ClickAction dismiss)
    -> cx::PageEntry {
    return { id,
             cx::Content { [window,
                            pane,
                            page = make_rc<SettingsPanelPage>(rstd::move(page)).to_const(),
                            has_parent,
                            dismiss] [[vui::compose]] {
                 return settings_destination(window, pane, page, has_parent, dismiss);
             } } };
}

export [[vui::compose]]
auto settings_panel(SettingsPanelArgs args) -> cx::Element {
    auto& [window, pane, snapshot, on_pop, dismiss, settle, compact] = args;
    const auto edge       = cx::remember([] {
        return NavEdgeBack {};
    });
    auto       decorators = make_rc<Vec<cx::PageDecorator>>();
    decorators.get()->push(nav_edge_back_decorator(edge));
    auto body = cx::nav_display(
        snapshot,
        rstd::move(on_pop),
        { .transitions = page_stack_motion(settle, compact), .decorators = decorators.to_const() });
    if (compact) body = nav_edge_back(edge, pane.width, false, rstd::move(body));
    return page_stack_dialog(
        window,
        pane,
        l10n::settings::settings(),
        rstd::move(body),
        cx::Action<void(vui::PopupCloseReason)> {
            [edge, dismiss, back = snapshot.back.clone()](vui::PopupCloseReason reason) {
                if (back == Some(cx::BackDisposition::Block)) return;
                if (reason == vui::PopupCloseReason::Escape) {
                    const auto handled = edge.request_back(cx::BackSource::Keyboard);
                    if (! handled || *handled) return;
                }
                dismiss();
            } },
        page_popup_corner_radius(window) > 0);
}
} // namespace qcm::vui_ui
