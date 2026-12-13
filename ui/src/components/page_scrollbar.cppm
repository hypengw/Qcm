export module qcm.vui_ui:components.page_scrollbar;
import rstd;
import vui.material3;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
[[vui::compose]]
auto page_scrollbar(cx::Element viewport, cx::NodeRef scroll) -> cx::Element {
    return mat::interactive_scrollbar(
        { .viewport = rstd::move(viewport), .scroll = rstd::move(scroll) });
}
} // namespace qcm::vui_ui
