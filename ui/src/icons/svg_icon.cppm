export module qcm.vui_ui:icons.svg_icon;
import rstd;
import vui.compose;
import vui.svg;

using namespace rstd::prelude;
using namespace rstd::literals;
namespace cx = vui::compose;

namespace qcm::vui_ui
{
namespace
{
struct SvgIconPainter {
    using Node = SvgIconPainter;

    vui::svg::Picture picture;
    vui::Color        foreground;

    auto create() const -> cx::ComposeResult<Node> { return Ok(Node(*this)); }
    auto update(Node& node, cx::BehaviorContext&) const -> cx::ComposeResult<empty> {
        node = *this;
        return Ok(empty {});
    }

    auto draw(vui::ModifierDrawContext& context) -> Result<empty, vui::UiError> {
        auto&      paint = context.paint();
        const auto size  = paint.size();
        return vui::svg::draw(paint.canvas(),
                              picture,
                              { 0, 0, size.width, size.height },
                              { .current_color = foreground });
    }
};
} // namespace

export auto prepare_svg_icon(slice<u8> source) -> Option<vui::svg::Picture> {
    if (source.is_empty()) return None();
    auto document = vecsvg::read_icon(source);
    if (document.is_err() || document->draws().is_empty()) return None();
    return vui::svg::prepare(*document).ok();
}

export auto svg_icon(const vui::svg::Picture& picture, vui::Color foreground = {},
                     cx::NativeOptions options = {}) -> cx::Element {
    return cx::native(vui::LayoutKind::Leaf, rstd::move(options), {})
        .behavior(SvgIconPainter { picture, foreground });
}
} // namespace qcm::vui_ui
