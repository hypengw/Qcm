export module qcm.vui_ui:pages.artist;
import :components.page_context;
import :l10n.browse;
import :media.browse;
import :images.covers;
import :media.description;
import :memory;
import :icons;
import :pages.library;
import :pages.library.display;
import :pages.library.page_state;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
enum class ArtistAlbumSort
{
    Title,
    SortTitle,
    Year,
    TrackCount,
    DiscCount,
    PublishTime,
    AddedTime
};

struct ArtistAlbumOrder {
    ArtistAlbumSort sort { ArtistAlbumSort::PublishTime };
    bool            ascending {};

    auto operator==(const ArtistAlbumOrder&) const -> bool = default;
};

struct ArtistDetails {
    MediaKey     key;
    SmallStr     name, description;
    Option<bool> favorite;
};

using ArtistDetailsData = rstd::rc::Rc<const ArtistDetails>;
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

constexpr Scalar cover_extent = 240;
constexpr Scalar wide_width   = cover_extent * (1 + 1.5) + 8;
constexpr Scalar header_inset = 16;
constexpr Scalar profile_gap  = 16;
constexpr Scalar toolbar_gap  = 8;
constexpr Scalar action_gap   = 4;

using SortAlbums = cx::Action<void(ArtistAlbumOrder)>;

enum class ArtistPopup
{
    Sort,
    Display
};

struct ArtistPopupRequest {
    ArtistPopup         kind;
    Option<cx::NodeRef> anchor;
};
struct PopupRequest {
    rstd::rc::Rc<const ArtistPopupRequest> request;

    explicit operator bool() const { return bool(request); }
    auto     operator->() const -> const ArtistPopupRequest* { return request.get(); }
    auto     operator==(const PopupRequest& other) const -> bool {
        return request.get() == other.request.get();
    }
};
using PopupState = cx::State<PopupRequest>;

[[vui::compose]]
auto sort_label(ArtistAlbumSort field) -> String {
    switch (field) {
    case ArtistAlbumSort::Title: return l10n::browse::field_title();
    case ArtistAlbumSort::SortTitle: return l10n::browse::field_sort_title();
    case ArtistAlbumSort::Year: return l10n::browse::field_year();
    case ArtistAlbumSort::TrackCount: return l10n::browse::field_track_count();
    case ArtistAlbumSort::DiscCount: return l10n::browse::field_disc_count();
    case ArtistAlbumSort::PublishTime: return l10n::browse::field_publish_time();
    case ArtistAlbumSort::AddedTime: return l10n::browse::field_added_time();
    }
    rstd::unreachable();
}

auto direction_mark(Scalar side, Color color, bool ascending) -> cx::Element {
    return mat::symbol(ascending ? icons::arrow_upward() : icons::arrow_downward(), side, color)
        .unwrap();
}

auto close_popup(PopupState popup, ArtistPopup kind) -> bool {
    const auto current = vui::state::read(popup.value());
    return current && current->value() && current->value()->kind == kind &&
           popup.set(PopupRequest {}).is_ok();
}

auto dismiss_request(PopupState popup, ArtistPopup kind) -> cx::Action<void(PopupCloseReason)> {
    return [popup, kind](PopupCloseReason) {
        (void)close_popup(popup, kind);
    };
}

auto open_popup(PopupState popup, ArtistPopup kind, Option<cx::NodeRef> anchor = {})
    -> mat::ClickAction {
    return [popup, kind, anchor = rstd::move(anchor)] {
        if (close_popup(popup, kind)) return;
        if (anchor && anchor->id().is_err()) return;
        (void)popup.set(
            { rstd::rc::make_rc<ArtistPopupRequest>(
                  ArtistPopupRequest { kind, anchor ? Some(cx::NodeRef(*anchor)) : None() })
                  .to_const() });
    };
}

auto artist_title(ref<str> name, Scalar width, bool wide, const mat::Theme& theme) -> cx::Element {
    auto format      = theme.typography.get(mat::TypographyRole::HeadlineMedium).format();
    format.wrap      = TextWrap::WordOrCharacter;
    format.max_lines = 2;
    format.overflow  = TextOverflow::Ellipsis;
    if (! wide) format.alignment = TextAlignment::Center;
    return cx::text(name)
        .format(format)
        .color(theme.colors.on_background)
        .width(width)
        .hit_test_visible(false);
}

[[vui::compose]]
auto artist_cover(const MediaKey& key, Scalar side, const mat::Theme& theme) -> cx::Element {
    if (side <= 0) return cx::native(LayoutKind::Leaf);
    auto mark = mat::symbol(icons::person(), side / 4, theme.colors.on_surface_variant)
                    .unwrap()
                    .align_x(Alignment::Center)
                    .align_y(Alignment::Center);
    auto placeholder =
        cx::Stack { rstd::move(mark) }.width(side).height(side).hit_test_visible(false);
    auto style              = mat::card_style(theme, mat::CardVariant::Elevated);
    style.shape             = mat::ShapeSpec::rounded(side / 2);
    style.colors.container  = theme.colors.surface_container_highest;
    style.elevation.resting = 3;
    return mat::card({
                         .variant = mat::CardVariant::Elevated,
                         .style   = Some(style),
                         .content =
                             [key, side, placeholder = rstd::move(placeholder)] {
                                 return cover_art(key, side, placeholder, side / 2);
                             },
                     })
        .width(side)
        .height(side)
        .align_x(Alignment::Center)
        .align_y(Alignment::Start);
}

[[vui::compose]]
auto artist_profile(ArtistDetailsData artist, Scalar width, bool wide, bool compact,
                    OpenDescription open) -> cx::Element {
    const auto theme       = mat::current_theme();
    const auto inner       = rstd::cmp::max(Scalar(0), width - 2 * header_inset);
    const auto side        = rstd::cmp::min(cover_extent, inner);
    const auto text_width  = rstd::cmp::max(Scalar(0), inner - (wide ? side + profile_gap : 0));
    const auto description = artist->description.as_str().trim();
    auto words = cx::elements({ artist_title(artist->name.as_str(), text_width, wide, theme) });
    if (! description.is_empty()) {
        words.push(description_preview(description, [artist, open] {
                       open(String::make(artist->description.as_str().trim()));
                   }).align_x(Alignment::Stretch));
    }
    auto metadata = cx::column(rstd::move(words))
                        .width(text_width)
                        .align_y(Alignment::Start)
                        .gap(12)
                        .hit_self(false);
    return cx::Column {
        cx::native(wide ? LayoutKind::Row : LayoutKind::Column,
                   cx::elements({ artist_cover(artist->key, side, theme), rstd::move(metadata) }))
            .width(inner)
            .align_x(Alignment::Center)
            .gap(profile_gap)
            .hit_self(false)

    }
        .style(detail_profile_style(theme, width, compact, 12).build());
}

[[vui::compose]]
auto favorite_button(Option<bool> favorite, bool pending, cx::Action<void()> toggle)
    -> cx::Element {
    const auto selected = favorite && *favorite;
    auto       label =
        selected ? l10n::browse::remove_from_favorites() : l10n::browse::add_to_favorites();
    auto button = mat::icon_toggle_button({
        .label   = label.clone(),
        .checked = selected,
        .on_change =
            [toggle](bool) {
                toggle();
            },
        .enabled = favorite.is_some() && ! pending,
        .content =
            [selected, pending](const mat::ButtonContentScope& scope) {
                if (pending)
                    return mat::circular_progress_indicator(
                        { .extent    = Some(Scalar(18)),
                          .thickness = Some(Scalar(2)),
                          .label     = l10n::browse::saving_favorite() });
                return mat::symbol(
                           icons::favorite(), scope.icon_size, scope.color, selected ? 1 : 0)
                    .unwrap();
            },
    });
    return mat::tooltip_box({
        .anchor = rstd::move(button),
        .content =
            [label = rstd::move(label)] {
                return mat::plain_tooltip({ .label = label.clone() });
            },
    });
}

[[vui::compose]]
auto artist_toolbar(Scalar width, ArtistAlbumOrder order, LibraryDisplay display,
                    ArtistDetailsData artist, PopupState popup, cx::NodeRef sort_anchor,
                    cx::NodeRef display_anchor, cx::Action<void()> toggle, bool pending)
    -> cx::Element {
    const auto button       = mat::icon_button_style(mat::current_theme());
    const auto button_width = rstd::cmp::max(button.minimum_width, button.minimum_interactive_size);
    const auto row_height =
        rstd::cmp::max(button.container_height, button.minimum_interactive_size);
    const auto actions_width = 2 * button_width + action_gap;
    const bool stack_actions = width < actions_width;
    const bool stack_toolbar = width < button_width + toolbar_gap + actions_width;
    const auto sort_width    = stack_toolbar ? width : width - actions_width - toolbar_gap;
    auto       order_chip =
        mat::assist_chip(
            {
                .label    = sort_label(order.sort),
                .on_click = open_popup(popup, ArtistPopup::Sort, Some(cx::NodeRef(sort_anchor))),
                .content_padding = Some(Insets { 8, 0, 8, 0 }),
                .spacing         = Some(Scalar(4)),
                .trailing =
                    [ascending = order.ascending](const mat::ChipContentScope& scope) {
                        return direction_mark(scope.icon_size, scope.color, ascending);
                    },
            })
            .reference(sort_anchor)
            .align_y(Alignment::Center);
    auto sort_slot =
        cx::Stack { rstd::move(order_chip) }.width(sort_width).height(row_height).hit_self(false);
    auto layout = mat::icon_button(
                      {
                          .label    = l10n::browse::display_mode(),
                          .on_click = open_popup(
                              popup, ArtistPopup::Display, Some(cx::NodeRef(display_anchor))),
                          .content =
                              [icon = library_display_icon(display.layout)](
                                  const mat::ButtonContentScope& scope) {
                                  return mat::symbol(icon, scope.icon_size, scope.color).unwrap();
                              },
                      })
                      .reference(display_anchor);
    auto actions =
        cx::native(stack_actions ? LayoutKind::Column : LayoutKind::Row,
                   cx::elements({
                       mat::tooltip_box({
                           .anchor = rstd::move(layout),
                           .content =
                               [] {
                                   return mat::plain_tooltip(
                                       { .label = l10n::browse::change_display_mode() });
                               },
                       }),
                       favorite_button(artist->favorite, pending, toggle),
                   }))
            .width(stack_actions ? rstd::cmp::min(width, button_width) : actions_width)
            .gap(action_gap)
            .align_x(Alignment::End)
            .align_y(Alignment::Center)
            .hit_self(false);

    return cx::native(stack_toolbar ? LayoutKind::Column : LayoutKind::Row,
                      cx::elements({ rstd::move(sort_slot), rstd::move(actions) }))
        .width(width)
        .align_x(Alignment::Center)
        .gap(toolbar_gap)
        .hit_self(false);
}

[[vui::compose]]
auto artist_sort_menu(ArtistAlbumOrder order, SortAlbums sort, PopupState popup) -> cx::Element {
    Vec<cx::Element> items;
    for (Index i {}; i < 7; ++i) {
        const auto                 field   = static_cast<ArtistAlbumSort>(i);
        const bool                 current = field == order.sort;
        items.push(
            mat::dropdown_menu_item(
                {
                    .label = sort_label(field),
                    .on_click =
                        [current, order, field, sort, popup] {
                            if (close_popup(popup, ArtistPopup::Sort))
                                sort({ field, current ? ! order.ascending : order.ascending });
                        },
                    .position = { i, 7 },
                    .leading =
                        [current,
                         ascending = order.ascending](const mat::ButtonContentScope& scope) {
                            if (current)
                                return direction_mark(scope.icon_size, scope.color, ascending);
                            return cx::native(LayoutKind::Leaf)
                                .width(scope.icon_size)
                                .height(scope.icon_size);
                        },
                })
                .key(cx::Key { Serial(i) }));
    }
    return mat::dropdown_menu_group({ .items = rstd::move(items) });
}

[[vui::compose]]
void observe_artist_menu_anchors(PopupState popup, cx::NodeRef sort, cx::NodeRef display) {
    cx::effect({ sort, display }, [popup, sort, display] {
        return cx::EffectLease([popup, sort, display] {
            const auto current = vui::state::read(popup.value());
            if (! current || ! current->value() || ! current->value()->anchor) return;
            const auto& request = current->value();
            const auto& anchor  = request->kind == ArtistPopup::Sort ? sort : display;
            if (request->anchor->link().get() == anchor.link().get()) (void)popup.set({});
        });
    });
}

[[vui::compose]]
auto artist_controls(ArtistDetailsData artist, Scalar width, ArtistAlbumOrder order,
                     LibraryDisplay display, PopupState popup, cx::Action<void()> toggle_favorite,
                     bool favorite_pending) -> cx::Element {
    const auto sort_anchor   = cx::node();
    const auto layout_anchor = cx::node();
    observe_artist_menu_anchors(popup, sort_anchor, layout_anchor);
    return cx::Stack {
        artist_toolbar(rstd::cmp::max(Scalar(0), width - 2 * header_inset),
                       order,
                       display,
                       artist,
                       popup,
                       sort_anchor,
                       layout_anchor,
                       toggle_favorite,
                       favorite_pending),
    }
        .width(width)
        .hit_self(false);
}
} // namespace

export struct ArtistDetailArgs {
    ArtistDetailsData                  artist;
    AlbumResults                       albums;
    cx::LazyState                      scroll;
    OpenAlbum                          open;
    ArtistAlbumOrder                   order;
    cx::Action<void(ArtistAlbumOrder)> sort;
    LibraryDisplay                     display;
    ChangeLibraryDisplay               change_display;
    cx::Action<void()>                 toggle_favorite;
    bool                               favorite_pending;
    AlbumLibraryFooter                 footer;
    RetryAlbumAppend                   retry;
    vui::Size                          size;
    bool                               compact;
    OpenDescription                    description;
    MediaFocusTarget                   focus {};
};

namespace
{
[[vui::compose]]
auto artist_album_options(const ArtistDetailArgs& args, PopupState popup) -> AlbumLibraryOptions {
    const auto display      = args.display;
    const auto page_margins = cx::read(page_context).value.margins();
    auto       options      = AlbumLibraryOptions {
        .mode =
            display.layout == LibraryLayout::List ? AlbumLibraryMode::List : AlbumLibraryMode::Grid,
        .footer            = args.footer,
        .bottom_padding    = page_margins.bottom,
        .focus             = args.focus,
        .retry             = args.retry,
        .grid_spacing      = Scalar(display.spacing),
        .card_background   = display.layout == LibraryLayout::CardGrid,
        .grid_subtitle     = AlbumGridSubtitle::PublicationYear,
        .list_empty_tracks = AlbumListEmptyTracks::NoTrack,
        .horizontal_insets =
            Some(AlbumLibraryOptions::HorizontalInsets { page_margins.left, page_margins.right }),
        .top_padding = page_margins.top,
    };
    if (const auto& artist = args.artist) {
        const auto item_spacing = options.mode == AlbumLibraryMode::Grid
                                      ? options.grid_spacing
                                      : mat::list_item_segment_gap();
        const auto wide         = args.size.width >= wide_width;
        const auto decoration   = detail_pane_decoration(mat::current_theme(), args.compact);
        options.detail_header   = cx::remember(
            { cx::by_identity(artist),
              wide,
              args.compact,
              item_spacing,
              args.description,
              cx::StableValue { args.order },
              cx::StableValue { display },
              cx::StableValue { popup.value().id() },
              args.toggle_favorite,
              args.favorite_pending,
              cx::StableValue { decoration } },
            [&] {
                using Header = AlbumLibraryOptions::DetailHeader;
                return rstd::rc::make_rc<Header>(
                           Header {
                               .profile =
                                   [artist,
                                    wide,
                                    compact = args.compact,
                                    item_spacing,
                                    description = args.description] {
                                       return cx::with_constraints(
                                           cx::Key { "artist-album-header"_str },
                                           [artist, wide, compact, item_spacing, description](
                                               cx::CompositionContext&,
                                               LayoutConstraints limits) -> cx::Element {
                                               const auto width =
                                                   limits.max_width.unwrap_or(limits.min_width);
                                               return detail_metadata(
                                                   artist_profile(
                                                       artist, width, wide, compact, description),
                                                   width,
                                                   item_spacing);
                                           });
                                   },
                               .controls =
                                   [artist,
                                    order = args.order,
                                    display,
                                    popup,
                                    toggle_favorite  = args.toggle_favorite,
                                    favorite_pending = args.favorite_pending] {
                                       return cx::with_constraints(
                                           cx::Key { "artist-album-controls"_str },
                                           [artist,
                                            order,
                                            display,
                                            popup,
                                            toggle_favorite,
                                            favorite_pending](
                                               cx::CompositionContext&,
                                               LayoutConstraints limits) -> cx::Element {
                                               return artist_controls(
                                                   artist,
                                                   limits.max_width.unwrap_or(limits.min_width),
                                                   order,
                                                   display,
                                                   popup,
                                                   toggle_favorite,
                                                   favorite_pending);
                                           });
                                   },
                               .pane = decoration })
                    .to_const();
            });
    }
    return options;
}
} // namespace

export [[vui::compose]]
auto artist_detail(ArtistDetailArgs args) -> cx::Element {
    const auto       popup   = cx::state(PopupRequest {});
    const auto       active  = popup.get();
    const auto       options = artist_album_options(args, popup);
    Vec<cx::Element> overlays;
    if (active && active->anchor && active->anchor->id().is_ok()) {
        if (active->kind == ArtistPopup::Sort)
            overlays.push(mat::dropdown_menu({
                .expanded           = true,
                .anchor             = *active->anchor,
                .on_dismiss_request = dismiss_request(popup, ArtistPopup::Sort),
                .content =
                    [order = args.order, sort = args.sort, popup] {
                        return artist_sort_menu(order, sort, popup);
                    },
            }));
        else
            overlays.push(mat::dropdown_menu({
                .expanded           = true,
                .anchor             = *active->anchor,
                .on_dismiss_request = dismiss_request(popup, ArtistPopup::Display),
                .content =
                    [display = args.display, change_display = args.change_display, popup] {
                        return library_display_menu(display, change_display, [popup] {
                            return close_popup(popup, ArtistPopup::Display);
                        });
                    },
            }));
    }
    return cx::window_popup_host(
        album_library(rstd::move(args.albums), args.scroll, args.open, args.size, options),
        rstd::move(overlays));
}
} // namespace qcm::vui_ui
