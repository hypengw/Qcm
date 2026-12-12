export module qcm.vui_ui:components.page_scrollbar;
import rstd;
import vui.material3;

using namespace rstd::prelude;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
[[vui::compose]]
auto page_scrollbar(cx::Element viewport, cx::NodeRef scroll, bool flickable_geometry = false)
    -> cx::Element {
    auto style             = mat::interactive_scrollbar_style(mat::current_theme());
    style.fade_delay_ns    = 2'450'000'000;
    style.cross_axis_inset = 0;
    style.idle_thickness   = 2;
    if (flickable_geometry) {
        style.main_axis_inset     = 1;
        style.thumb_cross_padding = Some(vui::Scalar(1));
    }
    return mat::interactive_scrollbar({ .viewport = rstd::move(viewport),
                                        .scroll   = rstd::move(scroll),
                                        .options  = { .style = Some(style) } });
}
} // namespace qcm::vui_ui
