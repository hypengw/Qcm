export module qcm.vui_ui:icons.brand;
import :icons.svg_icon;
import rstd;
import vui.compose;

using namespace rstd::prelude;
namespace cx = vui::compose;

export namespace qcm::vui_ui
{
auto qcm_logo(vui::Scalar extent) -> Option<cx::Element> {
    static constexpr unsigned char source[] = {
#embed "../../assets/Qcm.svg"
    };
    static const auto logo = prepare_svg_icon(
        slice<u8>::from_raw_parts(reinterpret_cast<const byte*>(source), usize(sizeof source)));
    if (! logo) return None();
    return Some(svg_icon(*logo).style(vui::NodeStyleBuilder {}
                                          .width(extent)
                                          .height(extent)
                                          .horizontal(vui::Alignment::Center)
                                          .hit_test_visible(false)
                                          .build()));
}
} // namespace qcm::vui_ui
