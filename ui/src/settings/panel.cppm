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
[[vui::compose]]
auto settings_destination(vui::Size window, vui::Size pane, const Rc<const SettingsPanelPage>& model,
                          bool has_parent, mat::ClickAction dismiss) -> cx::Element {
    const auto& page  = *model;
    const auto scope = cx::current_page();
    cx::require(bool(scope), "Settings destination requires a page scope"_str);
    const auto fit_height = page_popup_corner_radius(window) > 0;
    const auto scroll     = cx::node();
    const bool ready      = page.content_ready;
    const bool active     = scope->phase == cx::PagePhase::Current;
    const auto scrolled   = cx::bind_saveable_scroll(
        cx::Key { "settings-scroll-offset"_str }, scroll, { .content_ready = ready, .write = active });
    const auto back = has_parent ? mat::ClickAction { [request = scope->request_back] {
        (void)request(cx::BackSource::Action);
    } }
                                 : dismiss;
    auto       body = page.content.compose(cx::Key { "settings-page-body"_str },
                                           { page_popup_content(pane), scroll, fit_height });
    return page_popup_face(window,
                           pane,
                           page.title.clone(),
                           l10n::settings::back(),
                           back,
                           page_scrollbar(rstd::move(body), scroll),
                           page.actions.clone(),
                           cx::read(scrolled).value(),
                           fit_height);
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
auto settings_panel(vui::Size window, vui::Size pane, const cx::NavSnapshot& snapshot,
                    cx::PopAction on_pop, mat::ClickAction dismiss, vui::SpringSpec settle,
                    bool compact) -> cx::Element {
    const auto edge       = *cx::require(cx::remember<NavEdgeBack>([] {
                                       return NavEdgeBack {};
                                         }).get());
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
