export module qcm.vui_ui:components.chip_flow;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using rstd::cmp::max;
namespace cx = vui::compose;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

struct ChipFlow {
    auto operator==(const ChipFlow&) const -> bool = default;

    Scalar gap;

    struct Cursor {
        Scalar gap;
        Scalar right {}, y {}, line_height {};

        auto next(Size child, Option<Scalar> width) -> Rect {
            auto x = right > 0 ? right + gap : 0;
            if (x > 0 && width && x + child.width > *width) {
                x = 0;
                y += line_height + gap;
                line_height = 0;
            }
            right       = x + child.width;
            line_height = max(line_height, child.height);
            return { x, y, child.width, child.height };
        }
    };

    auto measure(LayoutMeasureContext& context, LayoutConstraints limits) -> Result<Size, UiError> {
        Cursor cursor { gap };
        Scalar width {};
        for (usize index; index < context.child_count(); ++index) {
            auto child = context.measure_child(index, { limits.max_width, limits.max_height });
            if (child.is_err()) return Err(child.unwrap_err());
            cursor.next(child.unwrap(), limits.max_width);
            width = max(width, cursor.right);
        }
        return Ok(Size { width, cursor.y + cursor.line_height });
    }

    auto arrange(LayoutArrangeContext& context, Size size) -> Result<empty, UiError> {
        Cursor cursor { gap };
        for (usize index; index < context.child_count(); ++index) {
            auto child = context.desired_child(index);
            if (child.is_err()) return Err(child.unwrap_err());
            auto placed =
                context.arrange_child(index, cursor.next(child.unwrap(), Some(size.width)));
            if (placed.is_err()) return Err(placed.unwrap_err());
        }
        return Ok(empty {});
    }

    auto prepare(cx::PrepareContext& context, Option<UiId> previous, NodeStyle style)
        -> cx::ComposeResult<UiNodeRef> {
        return Ok(context.layout_adapter(previous, style, *this));
    }
};
} // namespace

export auto chip_flow(Vec<cx::Element> chips, vui::Scalar width, vui::Scalar gap = 8)
    -> cx::Element {
    return cx::element(ChipFlow { gap },
                       { .style = { .layout = { .width = Some(width) }, .hit_self = false } },
                       rstd::move(chips));
}
} // namespace qcm::vui_ui
