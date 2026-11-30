export module qcm.vui_ui:pages.library.filter_dialog;
import :pages.library.page_state;
import vui.compose;

namespace cx = vui::compose;

export namespace qcm::vui_ui
{
[[vui::compose]]
auto library_filter_dialog(LibraryCategory category, LibraryRules applied,
                           cx::Action<void(LibraryRules)>          apply,
                           cx::Action<void(vui::PopupCloseReason)> dismiss, vui::Size size)
    -> cx::Element;
} // namespace qcm::vui_ui
