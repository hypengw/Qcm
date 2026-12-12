export module qcm.vui_ui:provider.sync;
import :backend.provider_admin;
import :components.chip_flow;
import :icons;
import :components.page_popup;
import :components.page_scrollbar;
import :l10n.provider;
import :provider.icon;
import :provider.status;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::cmp::max;
using rstd::cmp::min;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

constexpr Scalar list_margin  = 12;
constexpr Scalar card_padding = 12;

[[vui::compose]]
auto issue_label(const ProviderSyncIssue& issue) -> String {
    using Issue = ProviderSyncIssueKind;
    switch (issue.kind) {
    case Issue::None: return {};
    case Issue::NotAuthenticated: return l10n::provider::sync_not_authenticated();
    case Issue::Network: return l10n::provider::sync_network_error();
    case Issue::Database: return l10n::provider::sync_database_error();
    case Issue::Io: return l10n::provider::sync_io_error();
    case Issue::Unknown: return l10n::provider::sync_unknown_error();
    case Issue::RequestFailed: return l10n::provider::sync_request_failed(issue.detail.as_str());
    case Issue::ResponseFailed: return l10n::provider::sync_response_failed(issue.detail.as_str());
    case Issue::Remote: return String::make(issue.detail.as_str());
    }
    rstd::unreachable();
}

auto status_text(ref<str> text, const mat::Theme& theme, mat::TypographyRole role, Color color,
                 Scalar width, Alignment horizontal = Alignment::Start) -> cx::Element {
    auto format = theme.typography.get(role).format();
    format.wrap = TextWrap::WordOrCharacter;
    auto label  = cx::text(text).format(format).color(color).style(NodeStyleBuilder {}
                                                                       .width(width)
                                                                       .horizontal(horizontal)
                                                                       .vertical(Alignment::Center)
                                                                       .hit_test_visible(false)
                                                                       .build());
    return cx::with_semantics(rstd::move(label),
                              { .role = SemanticsRole::Text, .label = String::make(text) });
}

auto vertical_space(Scalar height) -> cx::Element {
    return cx::native(LayoutKind::Leaf)
        .style(NodeStyleBuilder {}.height(height).hit_test_visible(false).build());
}

struct SyncCountsSurface {
    using Node = SyncCountsSurface;
    Color color;

    auto create() const -> cx::ComposeResult<Node> { return Ok(Node(*this)); }
    auto update(Node& node, cx::BehaviorContext&) const -> cx::ComposeResult<empty> {
        node = *this;
        return Ok(empty {});
    }

    auto draw(ModifierDrawContext& context) -> Result<empty, UiError> {
        auto&      paint = context.paint();
        const auto size  = paint.size();
        paint.canvas().fill(
            Shape::rounded_rect({ 0, 0, size.width, size.height },
                                { .top_left = card_padding, .top_right = card_padding }),
            color);
        return context.draw_content();
    }
};

[[vui::compose]]
auto sync_counts(ProviderStatusSnapshot providers, Index index, Scalar width) -> cx::Element {
    const auto syncing = (*providers)[usize(index)].syncing;
    return mat::list_item_expansion(
               {
                   .expanded    = syncing,
                   .alignment   = Alignment::Start,
                   .duration_ns = Some(Serial(300'000'000)),
                   .content =
                       [providers, index, width] {
                           const auto& provider = (*providers)[usize(index)];
                           const auto  theme    = mat::current_theme();
                           const auto  counts =
                               l10n::provider::sync_counts(i64(provider.albums.to_primitive()),
                                                           i64(provider.artists.to_primitive()),
                                                           i64(provider.songs.to_primitive()));
                           const auto inset = min(card_padding, width / 4);
                           return cx::Stack { status_text(counts.as_str(),
                                                          theme,
                                                          mat::TypographyRole::LabelMedium,
                                                          theme.colors.on_primary,
                                                          width - 2 * inset,
                                                          Alignment::Center) }
                               .style(NodeStyleBuilder {}
                                          .width(width)
                                          .padding(min(Scalar(4), inset))
                                          .hit_self(false)
                                          .build())
                               .behavior(SyncCountsSurface { theme.colors.primary });
                       },
               })
        .style(NodeStyleBuilder {}.width(width).hit_self(false).build());
}

[[vui::compose]]
auto sync_button(i64 id, bool busy, Scalar width, cx::Action<void(i64)> sync) -> cx::Element {
    mat::OptionalButtonSlot progress;
    if (busy)
        progress = [] {
            return mat::circular_progress_indicator(
                { .extent    = Some(Scalar(16)),
                  .thickness = Some(Scalar(2)),
                  .label     = l10n::provider::syncing_provider() });
        };
    return mat::button({
                           .label = busy ? l10n::provider::syncing() : l10n::provider::sync(),
                           .on_click =
                               [sync, id] {
                                   sync(id);
                               },
                           .enabled = ! busy,
                           .variant = mat::ButtonVariant::Outlined,
                           .size    = Some(mat::ButtonSize::ExtraSmall),
                           .content = rstd::move(progress),
                       })
        .style(NodeStyleBuilder {}
                   .width(width)
                   .horizontal(Alignment::End)
                   .vertical(Alignment::Center)
                   .build());
}

[[vui::compose]]
auto library_chips(ProviderStatusSnapshot providers, Index index, Scalar width,
                   cx::Action<void(i64, bool)> toggle_library) -> cx::Element {
    const auto&      libraries = (*providers)[usize(index)].libraries;
    Vec<cx::Element> chips;
    chips.reserve(libraries.len());
    for (const auto& library : libraries) {
        const auto key   = cx::Key { Serial(library.id.to_primitive()) };
        auto       group = cx::group(key);
        chips.push(
            mat::filter_chip({
                                 .label    = library.name.clone(),
                                 .selected = library.active,
                                 .on_click =
                                     [toggle_library, id = library.id, active = ! library.active] {
                                         toggle_library(id, active);
                                     },
                             })
                .key(key));
    }
    return chip_flow(rstd::move(chips), width);
}

[[vui::compose]]
auto provider_card(ProviderStatusSnapshot providers, const ProviderKinds& kinds, Index index,
                   Scalar width, cx::Action<void(i64)> sync,
                   cx::Action<void(i64, bool)> toggle_library) -> cx::Element {
    constexpr Scalar logo_extent      = 24;
    constexpr Scalar header_gap       = 8;
    constexpr Scalar min_name_width   = 56;
    constexpr Scalar max_button_width = 72;

    const auto& provider           = (*providers)[usize(index)];
    const auto  theme              = mat::current_theme();
    const auto  inner              = max(Scalar(0), width - 2 * card_padding);
    const auto  button_width       = min(inner, max_button_width);
    const auto  inline_title_width = logo_extent + header_gap + min_name_width;
    const bool  inline_button      = inner >= inline_title_width + header_gap + button_width;
    const auto  title_width        = inline_button ? inner - button_width - header_gap : inner;
    const bool  inline_logo        = title_width >= inline_title_width;

    Vec<cx::Element> title;
    if (title_width >= logo_extent)
        title.push(provider_logo(provider_kind_icon(kinds, provider.type.as_str()),
                                 logo_extent,
                                 theme.colors.on_surface));
    title.push(status_text(provider.name.as_str(),
                           theme,
                           mat::TypographyRole::TitleMedium,
                           theme.colors.on_surface,
                           inline_logo ? title_width - logo_extent - header_gap : title_width));
    auto title_layout = (inline_logo ? cx::row(rstd::move(title)) : cx::column(rstd::move(title)))
                            .style(NodeStyleBuilder {}
                                       .width(title_width)
                                       .gap(header_gap)
                                       .vertical(Alignment::Center)
                                       .hit_self(false)
                                       .build());

    Vec<cx::Element> header;
    header.push(rstd::move(title_layout));
    header.push(
        sync_button(provider.id, provider.syncing || provider.sync_pending, button_width, sync));

    Vec<cx::Element> content;
    content.push(
        (inline_button ? cx::row(rstd::move(header)) : cx::column(rstd::move(header)))
            .style(NodeStyleBuilder {}.width(inner).gap(header_gap).hit_self(false).build())
            .key(cx::Key { "provider-header"_str }));

    if (! provider.syncing && ! provider.error.is_empty()) {
        constexpr Scalar icon_size = 16;
        content.push(cx::Row { mat::symbol(icons::info(), icon_size, theme.colors.error)
                                   .unwrap()
                                   .style(NodeStyleBuilder {}
                                              .vertical(Alignment::Center)
                                              .hit_test_visible(false)
                                              .build()),
                               status_text(issue_label(provider.error).as_str(),
                                           theme,
                                           mat::TypographyRole::BodyMedium,
                                           theme.colors.error,
                                           max(Scalar(0), inner - icon_size - 8)) }
                         .style(NodeStyleBuilder {}.gap(8).hit_self(false).build())
                         .key(cx::Key { "provider-error"_str }));
    }
    if (! provider.libraries.is_empty())
        content.push(library_chips(providers, index, inner, toggle_library)
                         .key(cx::Key { "provider-libraries"_str }));

    auto body = cx::column(rstd::move(content))
                    .style(NodeStyleBuilder {}
                               .width(inner)
                               .horizontal(Alignment::Center)
                               .gap(4)
                               .hit_self(false)
                               .build());
    return cx::Column { sync_counts(providers, index, width),
                        vertical_space(provider.syncing ? Scalar(8) : card_padding),
                        rstd::move(body),
                        vertical_space(card_padding) }
        .style(NodeStyleBuilder {}
                   .width(width)
                   .radius(card_padding)
                   .background(theme.colors.surface_container)
                   .hit_self(false)
                   .build());
}

[[vui::compose]]
auto provider_list(ProviderStatusSnapshot providers, ProviderKinds kinds, Size size,
                   cx::LazyState scroll, cx::Action<void(i64)> sync,
                   cx::Action<void(i64, bool)> toggle_library) -> cx::Element {
    auto       content  = cx::lazy_content([&](cx::LazyListScope& list) {
        if (! providers || providers->is_empty()) return;
        const auto width = max(Scalar(0), size.width - 2 * list_margin);
        list.items(Index(providers->len().to_primitive()),
                   { .key =
                         [providers](Index i) {
                             return cx::Key { Serial((*providers)[usize(i)].id.to_primitive()) };
                         },
                     .content_type =
                         [](Index) {
                             return cx::Key { "provider-card"_str };
                         } },
                   [providers, kinds, width, sync, toggle_library](Index i) {
                       return provider_card(providers, kinds, i, width, sync, toggle_library);
                   });
    });
    const auto viewport = cx::node();
    auto       list = cx::lazy_column({ .state            = rstd::move(scroll),
                                        .padding          = { list_margin, 8, list_margin, 8 },
                                        .spacing          = 8,
                                        .estimated_extent = 120 },
                                      rstd::move(content))
                          .style(NodeStyleBuilder {}.width(size.width).height(size.height).build())
                          .key(cx::Key { "provider-sync-list"_str })
                          .reference(viewport);
    return page_scrollbar(rstd::move(list), viewport);
}

auto provider_pane(Size viewport, usize count, const cx::LazyLayoutInfo& layout) -> Size {
    auto pane = page_popup_size(viewport, 400, viewport.height);
    if (! page_popup_corner_radius(viewport)) return pane;
    auto       body_height = Scalar(72);
    const auto items       = layout.visible_items();
    if (count != usize() &&
        (layout.viewport_size.width != pane.width || layout.can_scroll_backward ||
         usize(layout.item_count) != count || items.len() != count))
        return pane;
    for (const auto& item : items)
        body_height =
            max(body_height, item.bounds.y + item.bounds.height + layout.after_content_padding);
    pane.height = min(pane.height, mat::top_app_bar_collapsed_height() + body_height);
    return pane;
}
} // namespace

export struct ProviderSyncPopupArgs {
    ProviderStatusSnapshot      providers;
    ProviderKinds               kinds;
    vui::Size                   viewport;
    mat::ClickAction            close;
    cx::Action<void(i64)>       sync;
    cx::Action<void(i64, bool)> toggle_library;
};

export [[vui::compose]]
auto provider_sync_popup(ProviderSyncPopupArgs args) -> cx::Element {
    auto& [providers, kinds, viewport, close, sync, toggle_library] = args;
    const auto scroll = cx::remember_lazy_state();
    const auto  held   = cx::snapshot(cx::require(scroll.layout_info_value(), cx::state_error));
    const auto& layout = held.value();
    const auto  pane   = provider_pane(viewport, providers ? providers->len() : usize(), layout);
    return page_popup({
        .window     = viewport,
        .pane       = pane,
        .title      = l10n::provider::provider(),
        .back_label = l10n::provider::back(),
        .back       = close,
        .dismiss    = close,
        .content    = provider_list(rstd::move(providers),
                                    rstd::move(kinds),
                                    page_popup_content(pane),
                                    scroll,
                                    sync,
                                    toggle_library),
        .scrolled   = layout.can_scroll_backward,
    });
}
} // namespace qcm::vui_ui
