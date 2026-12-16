export module qcm.vui_ui:provider.icon;
import :icons;
import :icons.svg_icon;
import rstd;
import vui.compose;
import vui.material3;
import vui.svg;

using namespace rstd::prelude;
namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
export auto provider_logo(const Option<vui::svg::Picture>& picture, vui::Scalar extent,
                          vui::Color foreground) -> cx::Element {
    if (extent <= 0) return {};
    if (picture)
        return svg_icon(*picture,
                        foreground,
                        { .style    = { .layout           = { .vertical = vui::Alignment::Center },
                                        .hit_test_visible = false },
                          .modifier = cx::Modifier {}.size(extent, extent) });
    return mat::symbol(icons::hard_drive(), extent, foreground)
        .unwrap()
        .align_y(vui::Alignment::Center)
        .hit_test_visible(false);
}
} // namespace qcm::vui_ui
