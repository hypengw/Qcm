export module qcm.vui_ui:window.chrome_layout;
import :components.page_context;
import rstd;
import vui;
import vui.compose;

using namespace rstd::prelude;
using rstd::cmp::max;
using rstd::cmp::min;

namespace cx = vui::compose;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

constexpr Scalar rail_gap = 8;

struct MainChromeLayout {
    Size          window;
    Scalar        navigation_height;
    bool          has_rail;
    PaddingValues content_padding;
    Insets        overlay;
    auto          operator==(const MainChromeLayout&) const -> bool = default;

    auto body_index() const -> usize { return usize(has_rail ? 1 : 0); }

    auto body_bounds(Size size, Scalar rail_width) const -> Rect {
        const Scalar x = has_rail ? rail_width + rail_gap : 0;
        return {
            x, 0, max(Scalar(0), size.width - x), max(Scalar(0), size.height - navigation_height)
        };
    }

    auto measure(LayoutMeasureContext& context, LayoutConstraints limits) -> Result<Size, UiError> {
        const Size size {
            max(limits.min_width, min(window.width, limits.max_width.unwrap_or(window.width))),
            max(limits.min_height, min(window.height, limits.max_height.unwrap_or(window.height))),
        };
        Scalar rail_width {};
        if (has_rail) {
            const auto width = max(Scalar(0), size.width - rail_gap);
            auto       rail  = context.measure_child(
                usize(), { Some<Scalar>(width), Some<Scalar>(size.height), 0, size.height });
            if (rail.is_err()) return Err(rail.unwrap_err());
            rail_width = rail->width;
        }
        const auto              body = body_bounds(size, rail_width);
        const LayoutConstraints body_limits {
            Some<Scalar>(body.width), Some<Scalar>(body.height), body.width, body.height
        };
        auto measured =
            context.measure_child_with_padding(body_index(), body_limits, content_padding, overlay);
        if (measured.is_err()) return Err(measured.unwrap_err());
        return Ok(size);
    }

    auto arrange(LayoutArrangeContext& context, Size size) -> Result<empty, UiError> {
        Scalar rail_width {};
        if (has_rail) {
            auto rail = context.desired_child(usize());
            if (rail.is_err()) return Err(rail.unwrap_err());
            rail_width  = rail->width;
            auto placed = context.arrange_child(usize(), { 0, 0, rail_width, size.height });
            if (placed.is_err()) return Err(placed.unwrap_err());
        }
        return context.arrange_child(body_index(), body_bounds(size, rail_width));
    }

    auto prepare(cx::PrepareContext& context, Option<UiId> previous, NodeStyle style)
        -> cx::ComposeResult<UiNodeRef> {
        return Ok(context.layout_adapter(previous, style, *this));
    }
};
} // namespace

export struct [[pmacro::derive("rstd::Clone")]] MainChromeArgs {
    vui::Size           size;
    vui::Scalar         navigation_height;
    bool                compact;
    vui::Insets         overlay;
    Option<cx::Element> rail;
    cx::Element         body;
};

export [[vui::compose]]
auto main_chrome_layout(MainChromeArgs args) -> cx::Element {
    const auto        padding  = cx::remember([] {
        return vui::PaddingValues::measured();
    });
    const auto        vertical = args.compact ? vui::Scalar(0) : vui::Scalar(16);
    const PageContext page { .margins = { 4, vertical, 12, vertical }, .content_padding = padding };
    const MainChromeLayout layout {
        args.size, args.navigation_height, args.rail.is_some(), padding, args.overlay
    };
    Vec<cx::Element> children;
    if (args.rail) children.push(rstd::move(args.rail).unwrap());
    children.push(
        cx::provide({ page_context.provides(cx::StableValue { page }) }, rstd::move(args.body)));
    return cx::element(layout, { .style = { .hit_self = false } }, rstd::move(children));
}
} // namespace qcm::vui_ui
