export module qcm.vui_ui:pages.mix.choice_list;
import :backend.presentation_message;
import :l10n.browse;
import :media.browse;
import :images.covers;
import :components.page_scrollbar;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::cmp::max;
using rstd::cmp::min;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
struct MixChoiceList {
    BrowseRows                       rows;
    Rc<const ClientMessage>          load_error;
    Rc<const rstd::string::SmallStr> write_error;
    bool                            loading {}, has_more {}, submitting {}, unrequested {};
    bool                            enabled { true }, show_covers {};
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

constexpr Scalar row_estimate  = 76;
constexpr Scalar list_padding  = 8;
constexpr Index  prefetch_rows = 2;

struct ChoiceBodyLayout {
    auto operator==(const ChoiceBodyLayout&) const -> bool = default;

    auto measure(LayoutMeasureContext& context, LayoutConstraints limits) -> Result<Size, UiError> {
        auto status = context.measure_child(usize(0), { limits.max_width, limits.max_height });
        if (! status) return Err(status.unwrap_err());
        const auto room = limits.max_height
                              ? Some(max(Scalar(0), *limits.max_height - status->height))
                              : None<Scalar>();
        auto       list = context.measure_child(usize(1), { limits.max_width, room });
        if (! list) return Err(list.unwrap_err());
        return Ok(Size { max(status->width, list->width), status->height + list->height });
    }

    auto arrange(LayoutArrangeContext& context, Size size) -> Result<empty, UiError> {
        auto status = context.desired_child(usize(0));
        if (! status) return Err(status.unwrap_err());
        const auto top    = min(size.height, status->height);
        auto       placed = context.arrange_child(usize(0), { 0, 0, size.width, top });
        if (! placed) return Err(placed.unwrap_err());
        return context.arrange_child(usize(1), { 0, top, size.width, size.height - top });
    }

    auto prepare(cx::PrepareContext& context, Option<UiId> previous, NodeStyle style)
        -> cx::ComposeResult<UiNodeRef> {
        return Ok(context.layout_adapter(previous, style, *this));
    }
};

auto status_label(ref<str> text, const mat::DialogContentStyle& style) -> cx::Element {
    auto format = style.text.view();
    format.wrap = TextWrap::WordOrCharacter;
    return cx::with_semantics(cx::text(text).format(format).color(style.color),
                              { .role = SemanticsRole::Text, .label = String::make(text) });
}

[[vui::compose]]
auto choice_row(BrowseRows rows, Index index, Index count, ActivateMedia activate, bool enabled,
                bool show_cover) -> cx::Element {
    const auto&        entry = (*rows)[usize(index)];
    mat::ListItemArgs  args {
        .headline   = browse_title(entry),
        .supporting = browse_subtitle(entry),
        .on_click =
            [key = entry.key, activate] {
                activate({ .key = key });
            },
        .enabled = enabled,
        .segment = mat::list_item_segment(index, count),
        .content =
            [](const mat::ListItemScope& scope) {
                auto format      = scope.text_style.view();
                format.wrap      = TextWrap::WordOrCharacter;
                format.max_lines = 2;
                format.overflow  = TextOverflow::Ellipsis;
                return cx::text(scope.headline())
                    .format(format)
                    .color(scope.color)
                    .hit_test_visible(false);
            },
    };
    if (show_cover) {
        const auto theme = mat::current_theme();
        args.leading = [key   = entry.key,
                        color = theme.colors.surface_container_highest](const mat::ListItemScope&) {
            constexpr Scalar side = 48;
            return cover_art(key,
                             side,
                             cx::native(LayoutKind::Leaf)
                                 .style(NodeStyleBuilder {}
                                            .width(side)
                                            .height(side)
                                            .radius(8)
                                            .background(color)
                                            .hit_test_visible(false)
                                            .build()));
        };
    }
    return mat::list_item(rstd::move(args));
}

[[vui::compose]]
auto choice_footer(const MixChoiceList& choices, cx::OptionalAction<void()> load,
                   const mat::DialogContentStyle& style) -> cx::Element {
    const bool       empty = ! choices.rows || choices.rows->is_empty();
    Vec<cx::Element> parts;
    if (choices.loading) {
        parts.push(mat::circular_progress_indicator(
                       { .extent = Some(Scalar(24)), .label = l10n::browse::loading_mixes() })
                       .align_x(Alignment::Center));
    } else if (choices.load_error) {
        parts.push(status_label(present_message(*choices.load_error).as_str(), style));
        if (load)
            parts.push(mat::button({
                .label    = l10n::browse::retry(),
                .on_click = *load,
                .enabled  = ! choices.submitting,
                .variant  = mat::ButtonVariant::Text,
            }));
    } else if (empty) {
        if (load && (choices.unrequested || choices.has_more))
            parts.push(mat::button({
                .label = choices.has_more ? l10n::browse::load_more() : l10n::browse::load_mixes(),
                .on_click = *load,
                .enabled  = ! choices.submitting,
                .variant  = mat::ButtonVariant::Text,
            }));
        else
            parts.push(status_label(choices.show_covers ? l10n::browse::no_linkable_mixes().as_str()
                                                        : l10n::browse::no_playlists().as_str(),
                                    style));
    }
    return cx::column(rstd::move(parts)).align_x(Alignment::Stretch).gap(4).padding(4);
}

[[vui::compose]]
void observe_choice_end(cx::LazyState scroll, Index expected, cx::Action<void()> load) {
    const auto held = cx::snapshot(cx::require(scroll.layout_info_value(), cx::state_error));
    const auto& layout = held.value();
    if (layout.item_count != expected || ! layout.near_end(prefetch_rows)) return;
    cx::on_commit([scroll, expected, load] {
        const auto current = scroll.current_layout_info();
        if (current && current->item_count == expected && current->near_end(prefetch_rows)) load();
    });
}

[[vui::compose]]
auto bounded_choices(const MixChoiceList& choices, const Rc<const cx::RemountContent>& header,
                     ActivateMedia activate, cx::OptionalAction<void()> load,
                     const mat::DialogContentStyle& style, cx::LazyState scroll,
                     LayoutConstraints limits) -> cx::Element {
    const auto rows   = choices.rows ? choices.rows->len() : usize();
    const bool footer = choices.loading || bool(choices.load_error) || rows == usize();
    const auto extra  = unsigned(bool(header)) + unsigned(footer);
    cx::require(rows <= usize(~Index {}) - usize(extra), "Too many mix choices"_str);
    const auto count     = Index(rows.to_primitive());
    const auto width     = limits.max_width.unwrap_or(limits.min_width);
    const auto preferred = Scalar(count) * row_estimate + 2 * list_padding +
                           (header ? 48 : 0) + (footer ? 72 : 0);
    const auto height    = min(preferred, limits.max_height.unwrap_or(Scalar(320)));
    if (width <= 0 || height <= 0) return {};

    const auto node = cx::node();
    auto       content =
        cx::remember_lazy_content(
            { cx::by_identity(header),
              cx::by_identity(choices.rows),
              choices.enabled,
              choices.submitting,
              choices.show_covers,
              choices.loading,
              choices.has_more,
              choices.unrequested,
              cx::by_identity(choices.load_error),
              activate,
              load,
              style.color,
              cx::StableValue { style.text } },
            [&](cx::LazyListScope& list) {
                if (header)
                    list.item({ .key = Some(cx::Key { "mix-choices-header"_str }) }, *header);
                if (count)
                    list.items(choices.rows,
                               { .key =
                                     [](const BrowseEntry& entry) {
                                         return cx::Key { entry.key.id.as_str() };
                                     } },
                               [rows        = choices.rows,
                                enabled     = choices.enabled && ! choices.submitting,
                                show_covers = choices.show_covers,
                                activate,
                                count](Index index, const BrowseEntry&) {
                                   return choice_row(
                                       rows, index, count, activate, enabled, show_covers);
                               });
                if (footer)
                    list.item({ .key = Some(cx::Key { "mix-choices-footer"_str }) },
                              [choices, load, style] {
                                  return choice_footer(choices, load, style);
                              });
            });
    auto       list    = cx::lazy_column(
                             {
                                 .state            = scroll,
                                 .padding          = { 0, list_padding, 0, list_padding },
                                 .spacing          = mat::list_item_segment_gap(),
                                 .estimated_extent = row_estimate,
                             },
                             rstd::move(content))
                             .reference(node)
                             .width(width)
                             .height(height);
    const bool advance = choices.has_more && count && ! choices.loading && ! choices.submitting &&
                         ! choices.load_error;
    if (advance && load) observe_choice_end(scroll, count + Index(extra), *load);
    return page_scrollbar(rstd::move(list), node).width(width).height(height).hit_self(false);
}
} // namespace

export [[vui::compose]]
auto mix_choice_list(const MixChoiceList& choices, ActivateMedia activate,
                     cx::OptionalAction<void()> load, const mat::DialogContentStyle& style,
                     const Rc<const cx::RemountContent>& header = {}) -> cx::Element {
    const auto       scroll = cx::remember_lazy_state();
    Vec<cx::Element> status;
    if (choices.submitting)
        status.push(mat::linear_progress_indicator({ .label = l10n::browse::updating_mix() }));
    else if (choices.write_error) {
        auto error  = style;
        error.color = mat::current_theme().colors.error;
        status.push(status_label(choices.write_error->as_str(), error));
    }
    return cx::element(ChoiceBodyLayout {},
                       cx::elements({ cx::stack(rstd::move(status)),
                                      cx::with_constraints(
                                          cx::Key { "mix-choices-viewport"_str },
                                          [choices, header, activate, load, style, scroll](
                                              cx::CompositionContext&, LayoutConstraints limits) {
                                              return bounded_choices(choices,
                                                                     header,
                                                                     activate,
                                                                     load,
                                                                     style,
                                                                     scroll,
                                                                     limits);
                                          }) }))
        .align_x(Alignment::Stretch)
        .hit_self(false);
}
} // namespace qcm::vui_ui
