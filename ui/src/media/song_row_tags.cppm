module;
#include <rstd/macro.hpp>

export module qcm.vui_ui:media.song_row_tags;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;
using rstd::cmp::max;
using rstd::cmp::min;

constexpr Scalar label_gap             = 4;
constexpr Scalar tag_padding           = 2;
constexpr Scalar subtitle_readable_min = 64;

struct SongLabelFrame {
    using Node = SongLabelFrame;
    static constexpr bool auto_invalidate = false;
    Option<Color> outline;

    auto create() const -> cx::ComposeResult<Node> { return Ok(Node(*this)); }

    auto update(Node& node, cx::BehaviorContext& context) const -> cx::ComposeResult<empty> {
        if (node.outline == outline) return Ok(empty {});
        const bool layout = bool(node.outline) != bool(outline);
        node.outline      = outline;
        if (layout) context.invalidate_layout();
        context.invalidate_draw();
        return Ok(empty {});
    }

    auto measure(ModifierMeasureContext& context, LayoutConstraints limits)
        -> Result<Size, UiError> {
        if (! outline) return context.measure_content(limits);
        const auto inset = [](Scalar width) {
            return max(Scalar(0), width - 2 * tag_padding);
        };
        const auto inner_width = limits.max_width ? Some(inset(*limits.max_width)) : None<Scalar>();
        auto       size        = rstd_try(context.measure_content(
            { inner_width, limits.max_height, inset(limits.min_width), limits.min_height }));
        size.width += 2 * tag_padding;
        size.width = min(size.width, limits.max_width.unwrap_or(size.width));
        return Ok(size);
    }

    auto arrange(ModifierArrangeContext& context, Size size) -> Result<empty, UiError> {
        const auto inset = outline ? min(tag_padding, size.width / 2) : Scalar(0);
        const Rect slot { inset, 0, size.width - 2 * inset, size.height };
        return context.place_content({ slot, { slot.width, slot.height }, {} });
    }

    auto draw(ModifierDrawContext& context) -> Result<empty, UiError> {
        auto&      paint = context.paint();
        const auto size  = paint.size();
        if (size.width == 0 || size.height == 0) return Ok(empty {});

        auto&      canvas = paint.canvas();
        const Rect bounds { 0, 0, size.width, size.height };
        canvas.save();
        canvas.clip(Shape::rectangle(bounds));
        if (outline) canvas.border(Shape::rounded_rect(bounds, Scalar(1)), 1, *outline);
        auto result = context.draw_content();
        canvas.restore();
        return result;
    }
};

struct SongSupportingLayout {
    auto operator==(const SongSupportingLayout&) const -> bool = default;

    auto measure(LayoutMeasureContext& context, LayoutConstraints limits) -> Result<Size, UiError> {
        const auto              subtitle_index = context.child_count() - usize(1);
        const LayoutConstraints natural { None<Scalar>(), limits.max_height };
        auto                    subtitle = rstd_try(context.measure_child(subtitle_index, natural));
        const auto              separator = subtitle.width > 0 ? label_gap : Scalar(0);

        // Give long subtitles at least half the row, without reserving space beyond short ones.
        auto tag_budget = limits.max_width;
        if (tag_budget) {
            const auto reserved = min(subtitle.width, max(subtitle_readable_min, *tag_budget / 2));
            tag_budget          = Some(max(Scalar(0), *tag_budget - reserved - separator));
        }

        Scalar width {}, height {};
        for (usize i {}; i < subtitle_index; ++i) {
            const auto tag = rstd_try(context.measure_child(i, natural));
            const auto end = width + (width > 0 ? label_gap : 0) + tag.width;
            if (tag_budget && end > *tag_budget) {
                rstd_try(context.measure_child(i, { Some(Scalar(0)), Some(Scalar(0)) }));
                continue;
            }
            width  = end;
            height = max(height, tag.height);
        }
        if (width > 0) width += separator;
        auto subtitle_width = subtitle.width;
        if (limits.max_width)
            subtitle_width = min(subtitle_width, max(Scalar(0), *limits.max_width - width));
        if (subtitle_width < subtitle.width)
            subtitle = rstd_try(
                context.measure_child(subtitle_index, { Some(subtitle_width), limits.max_height }));
        return Ok(Size { width + subtitle_width, max(height, subtitle.height) });
    }

    auto arrange(LayoutArrangeContext& context, Size size) -> Result<empty, UiError> {
        const auto subtitle_index = context.child_count() - usize(1);
        Scalar     x {};
        for (usize i {}; i < subtitle_index; ++i) {
            const auto tag = rstd_try(context.desired_child(i));
            if (tag.width == 0) {
                rstd_try(context.arrange_child(i, Rect {}));
                continue;
            }
            if (x > 0) x += label_gap;
            const auto height = min(tag.height, size.height);
            rstd_try(
                context.arrange_child(i, { x, (size.height - height) / 2, tag.width, height }));
            x += tag.width;
        }

        const auto subtitle = rstd_try(context.desired_child(subtitle_index));
        if (x > 0 && subtitle.width > 0) x += label_gap;
        const auto height = min(subtitle.height, size.height);
        return context.arrange_child(
            subtitle_index,
            { x, (size.height - height) / 2, max(Scalar(0), size.width - x), height });
    }

    auto prepare(cx::PrepareContext& context, Option<UiId> previous, NodeStyle style)
        -> cx::ComposeResult<UiNodeRef> {
        return Ok(context.layout_adapter(previous, style, *this));
    }
};

auto uppercase_tag(ref<str> text) -> String {
    auto result = String::with_capacity(text.len());
    auto chars  = text.chars();
    while (const auto ch = chars.next()) {
        const auto c = ch->to_primitive();
        result.push(c >= U'a' && c <= U'z' ? c - U'a' + U'A' : c);
    }
    return result;
}

auto song_label(ref<str> text, TextFormat format, Color color, Option<Color> outline)
    -> cx::Element {
    auto label = cx::text(text)
                     .format(format)
                     .color(color)
                     .style(NodeStyleBuilder {}.hit_test_visible(false).build())
                     .behavior(SongLabelFrame { outline });
    return cx::with_semantics(rstd::move(label),
                              { .role = SemanticsRole::Text, .label = String::make(text) });
}
} // namespace

export auto song_row_tags(ref<str> subtitle, slice<rstd::string::SmallStr> tags,
                          const mat::ListItemScope& scope, const mat::Theme& theme) -> cx::Element {
    Vec<cx::Element> children;
    if (! tags.is_empty()) {
        auto format      = theme.typography.get(mat::TypographyRole::LabelSmall).format();
        format.max_lines = 1;
        format.wrap      = TextWrap::None;
        const auto color = theme.colors.tertiary;
        children.reserve(tags.len() + usize(1));
        for (const auto& tag : tags) {
            if (tag.is_empty()) continue;
            const auto label = uppercase_tag(tag.as_str());
            children.push(song_label(label.as_str(), format, color, Some(Color(color))));
        }
    }

    if (subtitle.is_empty()) {
        children.push(cx::native(LayoutKind::Leaf));
    } else {
        auto format      = scope.text_style.view();
        format.max_lines = 1;
        format.wrap      = TextWrap::WordOrCharacter;
        format.overflow  = TextOverflow::Ellipsis;
        children.push(song_label(subtitle, format, scope.color, None<Color>()));
    }

    return cx::element(SongSupportingLayout {}, rstd::move(children))
        .style(NodeStyleBuilder {}.hit_test_visible(false).build());
}
} // namespace qcm::vui_ui
