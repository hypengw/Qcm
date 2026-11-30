module qcm.vui_ui;
import :pages.comments;
import :l10n.browse;
import :memory;
import :images.covers;
import :icons;
import :components.page_popup;
import :components.page_scrollbar;
import rstd;
import vui.compose;
import vui.controls;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;
using rstd::cmp::max;
using rstd::cmp::min;

constexpr Scalar row_margin    = 16;
constexpr Scalar row_padding   = 12;
constexpr Scalar avatar_side   = 36;
constexpr Scalar reaction_gap  = 4;
constexpr auto   reaction_size = mat::ButtonSize::ExtraSmall;

struct CommentPageLayout {
    auto operator==(const CommentPageLayout&) const -> bool = default;

    auto measure(LayoutMeasureContext& context, LayoutConstraints limits) -> Result<Size, UiError> {
        const Size size { limits.max_width.unwrap_or(limits.min_width),
                          limits.max_height.unwrap_or(limits.min_height) };
        auto       header =
            context.measure_child(usize(), { Some(Scalar(size.width)), Some(Scalar(size.height)) });
        if (header.is_err()) return Err(header.unwrap_err());
        const auto height = max(Scalar(0), size.height - header->height);
        auto       list   = context.measure_child(
            usize(1), { Some(Scalar(size.width)), Some(Scalar(height)), size.width, height });
        if (list.is_err()) return Err(list.unwrap_err());
        return Ok(size);
    }

    auto arrange(LayoutArrangeContext& context, Size size) -> Result<empty, UiError> {
        auto header = context.desired_child(usize());
        if (header.is_err()) return Err(header.unwrap_err());
        auto placed = context.arrange_child(usize(), { 0, 0, size.width, header->height });
        if (placed.is_err()) return Err(placed.unwrap_err());
        return context.arrange_child(
            usize(1),
            { 0, header->height, size.width, max(Scalar(0), size.height - header->height) });
    }

    auto prepare(cx::PrepareContext& context, Option<UiId> previous, NodeStyle style)
        -> cx::ComposeResult<UiNodeRef> {
        return Ok(context.layout_adapter(previous, style, *this));
    }
};

struct CommentControlsLayout {
    auto operator==(const CommentControlsLayout&) const -> bool = default;

    Scalar gap;

    // Wrap without reparenting the controls or changing their focus order.
    auto wraps(Size leading, Size trailing, Scalar width) const -> bool {
        return leading.width > 0 && leading.width + gap + trailing.width > width;
    }

    auto measure(LayoutMeasureContext& context, LayoutConstraints limits) -> Result<Size, UiError> {
        const auto              width = limits.max_width.unwrap_or(limits.min_width);
        const LayoutConstraints child_limits { Some(Scalar(width)), limits.max_height };
        auto                    leading = context.measure_child(usize(), child_limits);
        if (leading.is_err()) return Err(leading.unwrap_err());
        auto trailing = context.measure_child(usize(1), child_limits);
        if (trailing.is_err()) return Err(trailing.unwrap_err());
        const auto height = wraps(*leading, *trailing, width)
                                ? leading->height + gap + trailing->height
                                : max(leading->height, trailing->height);
        return Ok(Size { width, height });
    }

    auto arrange(LayoutArrangeContext& context, Size size) -> Result<empty, UiError> {
        auto leading = context.desired_child(usize());
        if (leading.is_err()) return Err(leading.unwrap_err());
        auto trailing = context.desired_child(usize(1));
        if (trailing.is_err()) return Err(trailing.unwrap_err());
        const bool wrap   = wraps(*leading, *trailing, size.width);
        const auto height = max(leading->height, trailing->height);
        const auto y      = wrap ? 0 : (height - leading->height) / 2;
        auto placed = context.arrange_child(usize(), { 0, y, leading->width, leading->height });
        if (placed.is_err()) return Err(placed.unwrap_err());
        return context.arrange_child(
            usize(1),
            { size.width - trailing->width,
              wrap ? leading->height + gap : (height - trailing->height) / 2,
              trailing->width,
              trailing->height });
    }

    auto prepare(cx::PrepareContext& context, Option<UiId> previous, NodeStyle style)
        -> cx::ComposeResult<UiNodeRef> {
        return Ok(context.layout_adapter(previous, style, *this));
    }
};

auto comment_controls(cx::Element leading, cx::Element trailing, Scalar width, Scalar gap)
    -> cx::Element {
    return cx::element(CommentControlsLayout { gap },
                       cx::elements({ rstd::move(leading), rstd::move(trailing) }))
        .style(NodeStyleBuilder {}.width(width).hit_self(false).build());
}

struct CommentViewport {
    cx::LazyState     scroll;
    cx::State<String> saved_origin;
    SmallStr          focus_target;
    vui::PageId       page;

    void record_reply_origin(ref<str> id) {
        (void)saved_origin.set(String::make(id));
        focus_target = store_text(id);
    }
};
using Viewport = Rc<CommentViewport>;

struct CommentRowRef {
    Rc<const StoreVector<CommentEntry>> rows;
    Rc<const CommentEntry>      parent;
    Index                       index {};

    auto entry() const -> const CommentEntry& {
        return parent ? *parent.get() : (*rows.get())[usize(index)];
    }
};

auto text_label(ref<str> text, const mat::Theme& theme, mat::TypographyRole role, Color color,
                Index lines = 0, bool centered = false) -> cx::Element {
    auto format      = theme.typography.get(role).format();
    format.wrap      = TextWrap::WordOrCharacter;
    format.max_lines = lines;
    if (lines) format.overflow = TextOverflow::Ellipsis;
    if (centered) format.alignment = TextAlignment::Center;
    return cx::with_semantics(cx::text(text).format(format).color(color),
                              { .role = SemanticsRole::Text, .label = String::make(text) })
        .style(NodeStyleBuilder {}.hit_test_visible(false).build());
}

[[vui::compose]]
auto spinner(ref<str> label, Scalar extent) -> cx::Element {
    return mat::circular_progress_indicator(
        { .extent = Some(Scalar(extent)), .label = String::make(label) });
}

[[vui::compose]]
auto refresh_button(mat::ClickAction refresh, bool busy) -> cx::Element {
    return mat::tooltip_box(
        mat::icon_button(
            l10n::browse::refresh(),
            mat::ButtonSlot { [busy] [[vui::compose]] (const mat::ButtonContentScope& style) {
                if (busy) return spinner(l10n::browse::loading_comments().as_str(), 20);
                return mat::symbol(icons::refresh(), style.icon_size, style.color).unwrap();
            } },
            refresh,
            { .enabled = ! busy }),
        mat::TooltipContent { [] [[vui::compose]] (const mat::TooltipScope&) {
            return mat::plain_tooltip(l10n::browse::refresh());
        } });
}

[[vui::compose]]
auto avatar(const CommentRowRef& row, const mat::Theme& theme, bool interactive) -> cx::Element {
    auto fallback = mat::symbol(icons::person(), 24, theme.colors.on_surface_variant)
                        .unwrap()
                        .style(NodeStyleBuilder {}
                                   .width(24)
                                   .height(24)
                                   .horizontal(Alignment::Center)
                                   .vertical(Alignment::Center)
                                   .hit_test_visible(false)
                                   .build());
    auto art = interactive ? avatar_art(String::make(row.entry().avatar.as_str()),
                                        avatar_side,
                                        rstd::move(fallback))
                           : cached_avatar_art(String::make(row.entry().avatar.as_str()),
                                               avatar_side,
                                               rstd::move(fallback));
    return cx::Stack { rstd::move(art) }.style(NodeStyleBuilder {}
                                                   .width(avatar_side)
                                                   .height(avatar_side)
                                                   .vertical(Alignment::Start)
                                                   .hit_test_visible(false)
                                                   .build());
}

[[vui::compose]]
auto like_button(const CommentRowRef& row, bool can_like, cx::Action<void(String)> toggle)
    -> cx::Element {
    const auto& entry = row.entry();
    const bool  liked = entry.liked && *entry.liked;
    const auto  label = liked ? l10n::browse::unlike : l10n::browse::like;
    return mat::tooltip_box(
        mat::icon_toggle_button(
            label(),
            mat::ButtonSlot { [liked, pending = entry.pending] [[vui::compose]] (
                                  const mat::ButtonContentScope& style) {
                if (pending) return spinner(l10n::browse::updating_like().as_str(), 18);
                return mat::symbol(icons::thumb_up(),
                                   style.icon_size,
                                   style.color,
                                   liked ? Scalar(1) : Scalar(0))
                    .unwrap();
            } },
            liked,
            cx::Action<void(bool)> { [row, toggle](bool) {
                toggle(String::make(row.entry().id.as_str()));
            } },
            { .enabled = can_like && bool(entry.liked) && ! entry.deleted && ! entry.pending &&
                         ! entry.uncertain,
              .size    = reaction_size }),
        mat::TooltipContent { [label] [[vui::compose]] (const mat::TooltipScope&) {
            return mat::plain_tooltip(label());
        } });
}

[[vui::compose]]
auto reply_button(const CommentRowRef& row, const mat::Theme& theme, const Viewport& viewport,
                  const cx::Action<bool(vui::PageId, String)>& replies, bool interactive)
    -> cx::Element {
    auto format       = mat::button_metrics(theme, reaction_size).typography.format();
    format.max_lines  = 1;
    format.overflow   = TextOverflow::Ellipsis;
    const auto& entry = row.entry();
    auto        open  = mat::ClickAction { [row, replies, viewport = viewport]() mutable {
        const auto& id = row.entry().id;
        if (replies(viewport->page, String::make(id.as_str())))
            viewport.get()->record_reply_origin(id.as_str());
    } };
    auto        button =
        mat::button(l10n::browse::reply_count(rstd::format("{}", *entry.reply_count).as_str()),
                    rstd::move(open),
                    { .size         = Some(mat::ButtonSize(reaction_size)),
                      .label_format = Some(TextFormatValue(format)) });
    if (! interactive || viewport->focus_target.as_str() != entry.id.as_str()) return button;

    const auto node = cx::node();
    cx::on_page_active(
        {},
        cx::ActivePageEffect {
            [viewport, node](cx::CommittedContext& ctx) -> cx::ComposeResult<cx::EffectLease> {
                const auto origin = vui::state::read(viewport->saved_origin.value());
                if (! origin || origin->value().as_str() != viewport->focus_target.as_str())
                    return Ok(cx::EffectLease {});
                auto target = ctx.resolve(node);
                if (target.is_err()) return Err(target.unwrap_err());
                auto& session = ctx.session();
                auto  binding = session.document().bindings().make();
                if (session.input()
                        .focus_when_ready(*target, None<ScopeId>(), binding.guard())
                        .is_err())
                    return Ok(cx::EffectLease {});
                (void)viewport->saved_origin.set({});
                return Ok(cx::EffectLease([binding = rstd::move(binding)]() mutable {
                    binding.disconnect();
                }));
            } });
    return rstd::move(button).reference(node);
}

auto summary_text(const CommentSummary& summary) -> String {
    const auto author  = summary.author.is_empty() ? l10n::browse::unknown_user() : String();
    const auto deleted = summary.deleted ? l10n::browse::comment_deleted() : String();
    return l10n::browse::comment_summary(
        summary.author.is_empty() ? author.as_str() : summary.author.as_str(),
        summary.deleted ? deleted.as_str() : summary.content.as_str());
}

[[vui::compose]]
auto comment_row(const CommentRowRef& row, Scalar width, bool can_like, bool can_reply,
                 const Viewport& viewport, const CommentDialogActions& actions, bool interactive)
    -> cx::Element {
    const auto& entry       = row.entry();
    const auto  theme       = cx::require(mat::current_theme());
    const auto  inset       = min(row_margin, width / 10);
    const bool  show_avatar = width >= 120;
    const auto  text_width =
        max(Scalar(0), width - 2 * inset - (show_avatar ? avatar_side + row_padding : 0));
    using Role = mat::TypographyRole;
    auto body  = cx::elements({
        text_label(entry.author.is_empty() ? l10n::browse::unknown_user().as_str()
                                           : entry.author.as_str(),
                   theme,
                   Role::LabelLarge,
                   theme.colors.on_surface,
                   2),
    });
    if (! entry.time.is_empty())
        body.push(text_label(
            entry.time.as_str(), theme, Role::LabelSmall, theme.colors.on_surface_variant));
    body.push(text_label(entry.deleted ? l10n::browse::comment_deleted().as_str()
                                       : entry.content.as_str(),
                         theme,
                         Role::BodyLarge,
                         theme.colors.on_surface));
    if (entry.quote_summary || ! entry.quote.is_empty()) {
        const auto quote       = entry.quote_summary ? summary_text(*entry.quote_summary)
                                                     : String::make(entry.quote.as_str());
        const auto quote_width = max(Scalar(0), text_width - 12);
        body.push(cx::Stack {
            text_label(quote.as_str(), theme, Role::BodyMedium, theme.colors.on_surface_variant, 4)
                .style(NodeStyleBuilder {}
                           .width(quote_width)
                           .horizontal(Alignment::End)
                           .hit_test_visible(false)
                           .build()) }
                      .style(NodeStyleBuilder {}.width(text_width).hit_self(false).build()));
    }
    if (entry.preview_summaries) {
        for (const auto& preview : entry.preview_summaries->as_slice())
            body.push(text_label(summary_text(preview).as_str(),
                                 theme,
                                 Role::BodyMedium,
                                 theme.colors.on_surface,
                                 2));
    } else {
        for (const auto& preview : entry.previews.as_slice())
            body.push(
                text_label(preview.as_str(), theme, Role::BodyMedium, theme.colors.on_surface, 2));
    }

    auto reaction = cx::elements({ like_button(row, can_like, actions.toggle_like) });
    if (entry.like_count) {
        const auto count = rstd::format("{}", *entry.like_count);
        const auto style =
            mat::icon_button_style(theme, mat::IconButtonVariant::Standard, reaction_size);
        const auto like_width = max(style.minimum_width, style.minimum_interactive_size);
        reaction.push(
            text_label(count.as_str(), theme, Role::LabelMedium, theme.colors.on_surface)
                .style(NodeStyleBuilder {}
                           .max_width(max(Scalar(0), text_width - like_width - reaction_gap))
                           .vertical(Alignment::Center)
                           .hit_test_visible(false)
                           .build()));
    }
    auto leading = cx::row(rstd::move(reaction))
                       .style(NodeStyleBuilder {}.gap(reaction_gap).hit_self(false).build());
    if (can_reply && entry.reply_count && *entry.reply_count > u64())
        body.push(comment_controls(rstd::move(leading),
                                   reply_button(row, theme, viewport, actions.replies, interactive),
                                   text_width,
                                   reaction_gap));
    else
        body.push(rstd::move(leading));
    auto items = cx::elements({});
    if (show_avatar) items.push(avatar(row, theme, interactive));
    items.push(cx::column(rstd::move(body))
                   .style(NodeStyleBuilder {}.width(text_width).gap(6).hit_self(false).build()));
    return cx::Column { cx::row(rstd::move(items))
                            .style(NodeStyleBuilder {}
                                       .gap(row_padding)
                                       .horizontal(Alignment::Center)
                                       .hit_self(false)
                                       .build()) }
        .style(NodeStyleBuilder {}
                   .width(width)
                   .padding(min(row_padding, inset))
                   .hit_self(false)
                   .build());
}

[[vui::compose]]
auto sort_chip(ref<str> label, CommentOrder order, CommentOrder current,
               cx::Action<void(CommentOrder)> change) -> cx::Element {
    return mat::filter_chip({ .label = String::make(label) },
                            current == order,
                            mat::ClickAction { [order, current, change] {
                                if (current != order) change(order);
                            } });
}

[[vui::compose]]
auto comment_header(const Rc<const CommentDialogView>& model, Scalar width,
                    cx::Action<void(CommentOrder)> change) -> cx::Element {
    const auto& view   = *model.get();
    const auto& page   = view.page;
    const auto  theme  = cx::require(mat::current_theme());
    auto        header = cx::elements({});
    if (! view.title.is_empty()) {
        const auto inner = max(Scalar(0), width - 2 * row_margin);
        header.push(
            cx::Column { cx::native(LayoutKind::Item)
                             .style(NodeStyleBuilder {}.height(8).hit_test_visible(false).build()),
                         text_label(view.title.as_str(),
                                    theme,
                                    mat::TypographyRole::TitleMedium,
                                    theme.colors.on_surface,
                                    2)
                             .style(NodeStyleBuilder {}
                                        .width(inner)
                                        .horizontal(Alignment::Center)
                                        .hit_test_visible(false)
                                        .build()) }
                .style(NodeStyleBuilder {}.width(width).hit_self(false).build()));
    }
    if (page.supported) {
        const bool show_orders = view.depth == u32();
        auto       chips       = cx::elements({});
        if (show_orders && page.latest)
            chips.push(sort_chip(
                l10n::browse::latest().as_str(), CommentOrder::Latest, page.order, change));
        if (show_orders && page.hot)
            chips.push(
                sort_chip(l10n::browse::hot().as_str(), CommentOrder::Hot, page.order, change));

        if (! chips.is_empty() || page.total) {
            const auto inner = max(Scalar(0), width - 2 * row_padding);
            auto line = (inner < 160 ? cx::column(rstd::move(chips)) : cx::row(rstd::move(chips)))
                            .style(NodeStyleBuilder {}.gap(8).hit_self(false).build());
            if (page.total) {
                const auto count =
                    l10n::browse::comment_count(rstd::format("{}", *page.total).as_str());
                line             = comment_controls(rstd::move(line),
                                                    text_label(count.as_str(),
                                                               theme,
                                                               mat::TypographyRole::LabelMedium,
                                                               theme.colors.on_surface),
                                                    inner,
                                                    8);
            }
            header.push(cx::Column { rstd::move(line) }.style(
                NodeStyleBuilder {}.width(width).padding(row_padding).hit_self(false).build()));
        }
    }
    return cx::column(rstd::move(header))
        .style(NodeStyleBuilder {}.width(width).hit_self(false).build());
}

auto comment_error_text(const CommentPageView& page) -> String {
    switch (page.local_error) {
    case CommentPageError::None: return String::make(page.error.as_str());
    case CommentPageError::ContextChanged: return l10n::browse::comments_context_changed();
    case CommentPageError::ContinuationFailed: return l10n::browse::comment_continuation_failed();
    case CommentPageError::Unavailable: return l10n::browse::comments_unavailable();
    }
    rstd::unreachable();
}

[[vui::compose]]
auto comment_footer(const Rc<const CommentDialogView>& model, bool replies, bool empty_page,
                    Scalar width, const CommentDialogActions& actions) -> cx::Element {
    const auto& page     = model->page;
    const auto  theme    = cx::require(mat::current_theme());
    auto        children = cx::elements({});
    if (replies && page.loaded && empty_page && ! page.busy && ! page.failed())
        children.push(text_label(page.supported ? l10n::browse::no_replies().as_str()
                                                : l10n::browse::replies_unsupported().as_str(),
                                 theme,
                                 mat::TypographyRole::BodyMedium,
                                 theme.colors.on_surface));
    if (replies && page.busy)
        children.push(spinner(l10n::browse::loading_replies().as_str(), 24)
                          .style(NodeStyleBuilder {}.horizontal(Alignment::Center).build()));
    const bool failed = page.failed();
    if (failed)
        children.push(text_label(comment_error_text(page).as_str(),
                                 theme,
                                 mat::TypographyRole::BodyMedium,
                                 theme.colors.error));
    if (page.has_more || failed) {
        mat::ButtonSlots slots { .label =
                                     failed ? l10n::browse::retry() : l10n::browse::load_more() };
        if (page.busy)
            slots.content =
                Some(mat::ButtonSlot { [] [[vui::compose]] (const mat::ButtonContentScope&) {
                    return spinner(l10n::browse::loading_more_comments().as_str(), 20);
                } });
        children.push(
            mat::button(rstd::move(slots),
                        page.has_more ? actions.more : actions.refresh,
                        { .enabled = ! page.busy })
                .style(NodeStyleBuilder {}
                           .width(min(Scalar(128), max(Scalar(0), width - 2 * row_margin)))
                           .horizontal(Alignment::Center)
                           .build()));
    }
    return cx::column(rstd::move(children))
        .style(NodeStyleBuilder {}.width(width).padding(row_margin).gap(8).hit_self(false).build());
}

[[vui::compose]]
auto comment_list(const Rc<const CommentDialogView>& model, Scalar width, const Viewport& viewport,
                  const CommentDialogActions& actions, bool interactive) -> cx::Element {
    const auto& view    = *model.get();
    const auto& page    = view.page;
    const auto  rows    = page.rows;
    const auto  count   = rows ? rows->len() : usize();
    const bool  replies = view.depth != u32();
    cx::require(count < usize(~Index {}) - usize(3), "Too many comments"_str);

    cx::LazyContent content;
    if (replies && page.parent && *page.parent)
        cx::require(content.item(
            [model, viewport, actions, width, interactive, parent = *page.parent] [[vui::compose]] {
                return comment_row({ .parent = parent },
                                   width,
                                   model->page.can_like,
                                   false,
                                   viewport,
                                   actions,
                                   interactive);
            },
            Some(cx::Key { Serial(2) })));
    if (count != usize())
        cx::require(content.items(
            Index(count.to_primitive()),
            [model, rows, width, viewport, actions, interactive] [[vui::compose]] (Index i) {
                return comment_row({ .rows = rows, .index = i },
                                   width,
                                   model->page.can_like,
                                   model->page.can_reply,
                                   viewport,
                                   actions,
                                   interactive);
            },
            [rows](Index i) {
                return cx::LazyItemInfo {
                    .key          = Some(cx::Key { (*rows.get())[usize(i)].id.as_str() }),
                    .content_type = Some(cx::Key { "comment"_str }),
                };
            }));
    if (page.has_more || page.failed() ||
        (replies && (page.busy || (page.loaded && count == usize()))))
        cx::require(content.item(
            [model, actions, replies, empty_page = count == usize(), width] [[vui::compose]] {
                return comment_footer(model, replies, empty_page, width, actions);
            },
            Some(cx::Key { Serial(3) })));

    const auto node = cx::node();
    if (page.has_more && ! page.busy && ! page.failed())
        cx::on_page_active(
            { cx::Key { Serial(content.count()) } },
            cx::ActivePageEffect { [node, more = actions.more](cx::CommittedContext& context)
                                       -> cx::ComposeResult<cx::EffectLease> {
                auto id = context.resolve(node);
                if (id.is_err()) return Err(id.unwrap_err());
                auto binding = ScrollView::on_user_scrolled(
                    context.session().document(), id.unwrap(), [more](UserScroll scroll) {
                        if (scroll.maximum.y > 0 && scroll.offset.y >= scroll.maximum.y - 1) more();
                    });
                if (binding.is_err())
                    return Err(
                        cx::ComposeError(cx::ComposeStage::Effect, Some(binding.unwrap_err())));
                return Ok(cx::EffectLease([binding = binding.unwrap()]() mutable {
                    binding.disconnect();
                }));
            } });
    auto list   = cx::lazy_column(rstd::move(content),
                                  { .padding                 = { 0, 0, 0, 16 },
                                    .user_scroll_enabled     = interactive,
                                    .estimated_extent        = 128,
                                    .max_materialized        = 96,
                                    .retained_slots_per_type = 4 },
                                  viewport->scroll)
                      .style(NodeStyleBuilder {}.width(width).vertical(Alignment::Stretch).build())
                      .reference(node);
    list        = page_scrollbar(rstd::move(list), node);
    auto layers = cx::elements({ rstd::move(list) });
    if (replies || count != usize() || page.failed() || (! page.busy && ! page.loaded))
        return cx::stack(rstd::move(layers));

    const auto theme = cx::require(mat::current_theme());
    auto state = page.busy
                     ? spinner(l10n::browse::loading_comments().as_str(), 32)
                     : text_label(page.supported ? l10n::browse::no_comments().as_str()
                                                 : l10n::browse::comments_unsupported().as_str(),
                                  theme,
                                  mat::TypographyRole::BodyLarge,
                                  theme.colors.on_surface,
                                  0,
                                  true);
    layers.push(cx::Stack {
        rstd::move(state).style(
            NodeStyleBuilder {}.horizontal(Alignment::Center).hit_test_visible(false).build()) }
                    .style(NodeStyleBuilder {}
                               .max_width(max(Scalar(0), width - 48))
                               .horizontal(Alignment::Center)
                               .vertical(Alignment::Center)
                               .hit_test_visible(false)
                               .build()));
    return cx::stack(rstd::move(layers));
}

[[vui::compose]]
auto comment_destination(const Rc<const CommentDialogView>& model,
                         const CommentDialogActions& actions, Size window, Size pane)
    -> cx::Element {
    const auto scope = cx::current_page();
    cx::require(bool(scope), "Comments destination requires a page scope"_str);
    const auto& view          = *model.get();
    const bool  replies       = view.depth != u32();
    const bool  interactive   = scope->phase == cx::PagePhase::Current;
    const auto  scroll        = cx::remember_saveable_lazy_state(cx::Key { "comment-scroll"_str });
    const auto  origin_memory = cx::saved_state(cx::Key { "comment-reply-origin"_str }, String {});
    const auto  origin        = cx::read(origin_memory.value());
    const auto  viewport      = *cx::require(cx::remember<Viewport>([=] {
                                           return make_store_rc<CommentViewport>(CommentViewport {
                                               scroll,
                                               origin_memory,
                                               store_text(origin.value().as_str()),
                                               model->id,
                                           });
                                             }).get());
    const auto  size          = page_popup_content(pane);
    const auto  layout        = cx::read(viewport->scroll.layout_info_value().unwrap()).value();
    auto        title         = replies ? l10n::browse::replies() : l10n::browse::comments();
    auto        label         = replies ? l10n::browse::back() : l10n::browse::close_comments();
    auto        back          = actions.dismiss;
    if (replies)
        back = mat::ClickAction { [request = scope->request_back] {
            (void)request(cx::BackSource::Action);
        } };
    auto body =
        cx::element(
            CommentPageLayout {},
            cx::elements({ comment_header(model, size.width, actions.order),
                           comment_list(model, size.width, viewport, actions, interactive) }))
            .style(
                NodeStyleBuilder {}.width(size.width).height(size.height).hit_self(false).build());
    const auto tools =
        mat::ButtonSlot { [refresh = actions.refresh, busy = view.page.busy] [[vui::compose]] (
                              const mat::ButtonContentScope&) {
            return refresh_button(refresh, busy);
        } };
    return page_popup_face(window,
                           pane,
                           rstd::move(title),
                           rstd::move(label),
                           back,
                           rstd::move(body),
                           Some(mat::ButtonSlot(tools)),
                           layout.can_scroll_backward,
                           false);
}

[[vui::compose]]
auto projected_comment_destination(Rc<const CommentDialogView> model, vui::PageId id,
                                   Serial revision, const CommentPageProjector& project,
                                   const CommentDialogActions& actions, Size window, Size pane)
    -> cx::Element {
    if (! model) {
        const auto projected = cx::remember<Rc<const CommentDialogView>>(
            cx::EffectKeys { cx::Key { revision } }, [id, revision, project] {
                auto view = project(id, revision);
                if (! view) return Rc<const CommentDialogView> {};
                return make_store_rc<CommentDialogView>(rstd::move(view).unwrap()).to_const();
            });
        model = *cx::require(projected.get());
    }
    if (! model) return cx::fragment();
    return comment_destination(model, actions, window, pane);
}
} // namespace

auto comments_navigation(const Rc<const CommentNavigationView>& view, CommentDialogActions actions,
                         CommentPageProjector project, cx::PopAction on_pop, vui::Size window,
                         vui::Size pane, const cx::NavDisplayOptions& options) -> cx::Element {
    if (! view || ! view->pages || ! view->current) return cx::fragment();
    auto pages = make_store_rc<Vec<cx::PageEntry>>();
    pages.get()->reserve(view->pages->len());
    for (const auto id : view->pages->as_slice()) {
        auto current = id == view->current->id ? view->current : Rc<const CommentDialogView> {};
        pages.get()->push({
            id,
            cx::Content { [id,
                           revision = view->revision,
                           current  = rstd::move(current),
                           project,
                           actions,
                           window,
                           pane] [[vui::compose]] {
                return projected_comment_destination(
                    current, id, revision, project, actions, window, pane);
            } },
        });
    }
    return cx::nav_display({ pages.to_const(), None() }, rstd::move(on_pop), options);
}
} // namespace qcm::vui_ui
