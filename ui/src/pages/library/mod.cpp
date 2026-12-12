module qcm.vui_ui;
import :pages.library;
import :components.page_context;
import :l10n.browse;
import :l10n.album;
import :media.browse;
import :images.covers;
import :media.description;
import :icons;
import :media.actions;
import :media.cards;
import :components.page_scrollbar;
import :media.song_row;
import :memory;
import rstd;
import vui.material3;
import vui.material3.tokens.foundation;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

constexpr Scalar row_extent          = 72;
constexpr Scalar toolbar_height      = 56;
constexpr Scalar detail_cover_extent = 240;
constexpr Scalar detail_wide_width   = 608;

auto item_count(usize count) -> Index {
    cx::require(count <= usize(~Index {}), "Too many lazy items"_str);
    return Index(count.to_primitive());
}

auto label(ref<str> value, const mat::Theme& theme, mat::TypographyRole role, Color color,
           Index max_lines = 1, Alignment alignment = Alignment::Start) -> cx::Element {
    const auto typography = theme.typography.get(role);
    auto       format     = typography.format();
    format.max_lines      = max_lines;
    format.overflow       = TextOverflow::Ellipsis;
    if (alignment == Alignment::Center) format.alignment = TextAlignment::Center;
    return cx::with_semantics(
        cx::text(value).color(color).format(format).style(
            NodeStyleBuilder {}.horizontal(alignment).hit_test_visible(false).build()),
        { .role = SemanticsRole::Text, .label = String::make(value) });
}

auto cover_style(const mat::Theme& theme) -> NodeStyleBuilder {
    return NodeStyleBuilder {}
        .background(theme.colors.surface_container_highest)
        .radius(8)
        .hit_test_visible(false);
}

auto cover_placeholder(Scalar side, const mat::Theme& theme) -> cx::Element {
    return cx::native(LayoutKind::Leaf)
        .style(cover_style(theme).width(side).height(side).horizontal(Alignment::Center).build());
}

[[vui::compose]]
auto sized_album_card(AlbumResults albums, Index index, OpenAlbum open, bool background,
                      AlbumGridSubtitle subtitle_mode, const Option<OpenAlbum>& play_album,
                      Scalar side) -> cx::Element {
    const auto& album = (*albums)[usize(index)];
    const auto  theme = mat::current_theme();
    String fallback;
    ref<str> subtitle = album.artist.as_str();
    if (subtitle_mode == AlbumGridSubtitle::PublicationYear) {
        if (album.publish_year) fallback = rstd::format("{}", *album.publish_year);
        subtitle = fallback.as_str();
    } else if (subtitle.is_empty()) {
        fallback = l10n::album::track_count(i64(album.track_count));
        subtitle = fallback.as_str();
    }
    auto caption  = media_grid_caption(album.title.as_str(), subtitle, side, theme);
    auto appearance  = mat::card_style(theme);
    appearance.shape = mat::ShapeSpec::rounded(8);
    if (! background) {
        appearance.colors.container = appearance.colors.disabled_container = Color { 0, 0, 0, 0 };
        appearance.elevation                                               = {};
    }
    auto card =
        mat::card(
            {
                .on_click =
                    [albums, index, open] {
                        open(String::make((*albums)[usize(index)].id.as_str()));
                    },
                .style = Some(appearance),
                .content =
                    [key = MediaKey { MediaKind::Album, album.id.as_str() },
                     side,
                     theme,
                     caption = rstd::move(caption)] {
                        return cx::Column { cover_art(key, side, cover_placeholder(side, theme)),
                                            caption }
                            .style(NodeStyleBuilder {}.width(side).gap(8).hit_self(false).build());
                    },
            })
            .style(NodeStyleBuilder {}.horizontal(Alignment::Stretch).hit_self(false).build());
    if (! play_album) return card;
    return card_play_overlay(rstd::move(card),
                             side,
                             album.title.as_str(),
                             Some(mat::ClickAction { [albums, index, play = *play_album] {
                                 play(String::make((*albums)[usize(index)].id.as_str()));
                             } }),
                             true);
}

[[vui::compose]]
auto album_card(AlbumResults albums, Index index, OpenAlbum open, bool background,
                AlbumGridSubtitle subtitle_mode, const Option<OpenAlbum>& play_album)
    -> cx::Element {
    return cx::with_constraints(
               cx::Key { "album-card"_str },
               [albums, index, open, background, subtitle_mode, play = play_album.clone()](
                   cx::CompositionContext&, LayoutConstraints limits) {
                   return sized_album_card(albums,
                                           index,
                                           open,
                                           background,
                                           subtitle_mode,
                                           play,
                                           limits.max_width.unwrap_or(limits.min_width));
               })
        .style(NodeStyleBuilder {}.horizontal(Alignment::Stretch).hit_self(false).build());
}

[[vui::compose]]
auto album_row(AlbumResults albums, Index index, Index count, OpenAlbum open,
               const MediaActionsHandle& actions, AlbumListEmptyTracks empty_tracks,
               bool joins_toolbar)
    -> cx::Element {
    const auto& album    = (*albums.get())[usize(index)];
    const auto        theme    = mat::current_theme();
    auto        tracks   = album.track_count == 0 && empty_tracks == AlbumListEmptyTracks::NoTrack
                               ? l10n::browse::no_track()
                               : l10n::album::track_count(i64(album.track_count));
    auto subtitle = album.artist.is_empty()
                        ? rstd::move(tracks)
                        : l10n::browse::artist_and_tracks(album.artist.as_str(), tracks.as_str());
    mat::ListItemArgs args {
        .headline   = String::make(album.title.as_str()),
        .supporting = rstd::move(subtitle),
        .on_click =
            [albums, index, open] {
                open(String::make((*albums.get())[usize(index)].id.as_str()));
            },
        .leading =
            [albums, index, theme](const mat::ListItemScope&) {
                return cover_art({ MediaKind::Album, (*albums.get())[usize(index)].id.as_str() },
                                 48,
                                 cover_placeholder(48, theme));
            },
    };
    style_library_row(args, theme, index, count, joins_toolbar);
    if (actions) {
        args.trailing = [mount = *actions.get(), albums, index](const mat::ListItemScope& scope) {
            const auto& row = (*albums.get())[usize(index)];
            return media_actions_button(
                mount, { MediaKind::Album, row.id.as_str() }, scope.headline());
        };
    }
    return mat::list_item(rstd::move(args));
}

auto status_text(ref<str> value, const mat::Theme& theme) -> cx::Element {
    return cx::Stack { label(value,
                             theme,
                             mat::TypographyRole::BodyMedium,
                             theme.colors.on_surface_variant,
                             2,
                             Alignment::Center) }
        .style(
            NodeStyleBuilder {}.horizontal(Alignment::Stretch).padding(16).hit_self(false).build());
}

[[vui::compose]]
auto library_footer(AlbumLibraryFooter footer, RetryAlbumAppend retry) -> cx::Element {
    const auto theme = mat::current_theme();
    switch (footer) {
    case AlbumLibraryFooter::Loading:
        return cx::Stack { cx::Stack { mat::circular_progress_indicator(
                                           { .extent = Some(Scalar(24)),
                                             .label  = l10n::browse::loading_albums() }) }
                               .style(NodeStyleBuilder {}.horizontal(Alignment::Center).build()) }
            .style(NodeStyleBuilder {}
                       .horizontal(Alignment::Stretch)
                       .padding(16)
                       .hit_self(false)
                       .build());
    case AlbumLibraryFooter::Error: {
        auto message = status_text(l10n::browse::could_not_load_albums().as_str(), theme);
        if (! retry) return message;
        auto button = mat::button({
            .label = l10n::browse::retry_loading_albums(),
            .on_click =
                [retry] {
                    (*retry.get())();
                },
            .variant = mat::ButtonVariant::FilledTonal,
        });
        return cx::Column { rstd::move(message),
                            rstd::move(button).style(
                                NodeStyleBuilder {}.horizontal(Alignment::Center).build()) }
            .style(NodeStyleBuilder {}.padding(8).gap(4).hit_self(false).build());
    }
    case AlbumLibraryFooter::End:
        return status_text(l10n::browse::all_albums_loaded().as_str(), theme);
    case AlbumLibraryFooter::None: break;
    }
    return {};
}

[[vui::compose]]
auto library_mode_switch(AlbumLibraryMode mode, ChangeAlbumLibraryMode change) -> cx::Element {
    Vec<mat::SegmentedButtonItem> items;
    items.push({ .key      = cx::Key { Serial(AlbumLibraryMode::Grid) },
                 .label    = l10n::browse::grid(),
                 .selected = mode == AlbumLibraryMode::Grid });
    items.push({ .key      = cx::Key { Serial(AlbumLibraryMode::List) },
                 .label    = l10n::browse::list(),
                 .selected = mode == AlbumLibraryMode::List });
    return mat::single_choice_segmented_button_row({
        .items = rstd::move(items),
        .on_selected =
            [mode, change](cx::Key key) {
                const auto next = key == cx::Key { Serial(AlbumLibraryMode::Grid) }
                                      ? AlbumLibraryMode::Grid
                                      : AlbumLibraryMode::List;
                if (next != mode) change(next);
            },
        .options = { .show_default_icon = false },
    });
}

[[vui::compose]]
auto library_view(AlbumResults albums, cx::LazyState scroll, OpenAlbum open,
                  const AlbumLibraryOptions& options, Option<ChangeAlbumLibraryMode> change,
                  Size size) -> cx::Element {
    const bool      grid  = options.mode == AlbumLibraryMode::Grid;
    const auto      count = albums ? item_count(albums->len()) : 0;
    auto            content    = cx::lazy_content([&](cx::LazyListScope& list) {
        if (options.detail_header) {
            list.item({ .key          = Some(cx::Key { Serial(1) }),
                        .content_type = Some(cx::Key { "library-header"_str }),
                        .span         = 0 },
                      options.detail_header->profile);
        }
        auto add_albums = [&](cx::LazyListScope& items) {
            items.items(
                count,
                {
                    .key =
                        [albums](Index index) {
                            return cx::Key { (*albums.get())[usize(index)].id.as_str() };
                        },
                    .content_type =
                        [grid](Index) {
                            return cx::Key { grid ? "album-card"_str : "album-row"_str };
                        },
                },
                [albums,
                 count,
                 open,
                 grid,
                 focus         = options.focus,
                 background    = options.card_background,
                 subtitle_mode = options.grid_subtitle,
                 empty_tracks  = options.list_empty_tracks,
                 joins_toolbar = options.list_joins_toolbar,
                 actions       = options.actions,
                 play_album    = options.play_album.clone()](Index index) -> cx::Element {
                    auto item =
                        grid
                            ? album_card(albums, index, open, background, subtitle_mode, play_album)
                            : album_row(
                                  albums, index, count, open, actions, empty_tracks, joins_toolbar);
                    return focus ? focus->attach(MediaKind::Album,
                                                 (*albums.get())[usize(index)].id.as_str(),
                                                 0,
                                                 rstd::move(item),
                                                 grid)
                                 : rstd::move(item);
                });
        };
        auto add_footer = [&](cx::LazyListScope& items) {
            if (count && options.footer == AlbumLibraryFooter::None) return;
            items.item({ .key          = Some(cx::Key { Serial(0) }),
                         .content_type = Some(cx::Key { "library-footer"_str }),
                         .span         = 0 },
                       [footer        = options.footer,
                        empty_library = ! count,
                        retry         = options.retry]() -> cx::Element {
                           if (empty_library && (footer == AlbumLibraryFooter::None ||
                                                 footer == AlbumLibraryFooter::End))
                               return status_text(l10n::browse::no_albums().as_str(),
                                                  mat::current_theme());
                           return cx::Stack {
                               library_footer(footer, retry)
                                   .style(NodeStyleBuilder {}.vertical(Alignment::Center).build())
                           }
                               .style(NodeStyleBuilder {}
                                          .height(112)
                                          .horizontal(Alignment::Stretch)
                                          .hit_self(false)
                                          .build());
                       });
        };
        if (options.detail_header) {
            list.range(cx::Key { "library-detail-pane"_str },
                       Some(cx::LazyRangeDecoration(options.detail_header->pane)),
                       [&](cx::LazyListScope& pane) {
                           pane.item({ .key          = Some(cx::Key { Serial(2) }),
                                       .content_type = Some(cx::Key { "library-controls"_str }),
                                       .span         = 0 },
                                     options.detail_header->controls);
                           pane.range(album_library_data_range_key(), add_albums);
                       });
        } else {
            add_albums(list);
        }
        add_footer(list);
    });
    const auto   header_height = change ? rstd::cmp::min(size.height, toolbar_height) : Scalar(0);
    const auto cells         = grid ? options.grid_cells : cx::GridCells::fixed(1);
    const auto margin        = grid ? Scalar(8) : Scalar(16);
    const auto insets        = options.horizontal_insets
                                   ? *options.horizontal_insets
                                   : AlbumLibraryOptions::HorizontalInsets { margin, margin };
    const Insets padding { insets.left, options.top_padding, insets.right, options.bottom_padding };
    const cx::LazyOptions lazy_options {
        .state                   = scroll,
        .padding                 = padding,
        .spacing                 = grid ? options.grid_spacing : mat::list_item_segment_gap(),
        .cross_spacing           = grid ? options.grid_spacing : Scalar(0),
        .estimated_extent        = grid ? Scalar(200) : row_extent,
        .max_materialized        = 256,
        .retained_slots_per_type = 4,
    };
    // One viewport and the same named item keys in both modes preserve the lazy anchor.
    const auto node = cx::node();
    auto       viewport =
        cx::lazy_vertical_grid(cells, lazy_options, rstd::move(content))
            .style(
                NodeStyleBuilder {}.width(size.width).height(size.height - header_height).build())
            .reference(node);
    viewport = page_scrollbar(rstd::move(viewport), node);
    if (! change) return viewport;

    auto toolbar = cx::Stack { library_mode_switch(options.mode, *change)
                                   .style(NodeStyleBuilder {}.vertical(Alignment::Center).build()) }
                       .style(NodeStyleBuilder {}
                                  .width(rstd::cmp::max(Scalar(0), size.width - 16))
                                  .height(header_height)
                                  .horizontal(Alignment::Center)
                                  .hit_self(false)
                                  .build());
    return cx::Column { rstd::move(toolbar), rstd::move(viewport) }.style(
        NodeStyleBuilder {}.width(size.width).height(size.height).hit_self(false).build());
}

} // namespace

namespace
{
[[vui::compose]]
auto album_sort_label(AlbumTrackSort field) -> String {
    switch (field) {
    case AlbumTrackSort::TrackNumber: return l10n::browse::field_track_number();
    case AlbumTrackSort::Title: return l10n::browse::field_title();
    case AlbumTrackSort::SortTitle: return l10n::browse::field_sort_title();
    case AlbumTrackSort::PublishTime: return l10n::browse::field_publish_time();
    case AlbumTrackSort::Duration: return l10n::browse::field_duration();
    case AlbumTrackSort::Popularity: return l10n::browse::field_popularity();
    }
    rstd::unreachable();
}

struct AlbumSortSelection {
    AlbumDisplayData display;

    auto operator==(const AlbumSortSelection& other) const -> bool {
        return display.get() == other.display.get();
    }
};

auto compare_track_titles(ref<str> left, ref<str> right) -> rstd::strong_ordering {
    // QString compares UTF-16 code units: supplementary scalars sort before U+E000.
    const auto rank = [](auto ch) {
        const auto value = ch.to_u32().to_primitive();
        return value >= 0xe000 && value < 0x10000 ? value + 0x110000 : value;
    };
    auto a = left.chars(), b = right.chars();
    while (true) {
        const auto x = a.next(), y = b.next();
        if (! x || ! y) return bool(x) <=> bool(y);
        if (const auto order = rank(*x) <=> rank(*y); order != 0) return order;
    }
}

auto compare_tracks(const AlbumTrack& a, const AlbumTrack& b, AlbumTrackSort field)
    -> rstd::strong_ordering {
    const auto numeric = [](f64 left, f64 right) {
        return left < right   ? rstd::strong_ordering::less
               : right < left ? rstd::strong_ordering::greater
                              : rstd::strong_ordering::equal;
    };
    switch (field) {
    case AlbumTrackSort::TrackNumber: return a.track_number <=> b.track_number;
    case AlbumTrackSort::Title: return compare_track_titles(a.title.as_str(), b.title.as_str());
    case AlbumTrackSort::SortTitle:
        return compare_track_titles(a.sort_title.as_str(), b.sort_title.as_str());
    case AlbumTrackSort::PublishTime:
        if (a.publish_time && b.publish_time) return *a.publish_time <=> *b.publish_time;
        return bool(a.publish_time) <=> bool(b.publish_time);
    case AlbumTrackSort::Duration: return numeric(a.duration_ms, b.duration_ms);
    case AlbumTrackSort::Popularity: return numeric(a.popularity, b.popularity);
    }
    return rstd::strong_ordering::equal;
}

auto sort_album(AlbumDetailData detail, AlbumTrackOrder order, AlbumDisplayData previous = {})
    -> AlbumDisplayData {
    auto  result = make_store_rc<AlbumDisplay>(AlbumDisplay { detail, order });
    auto& view   = *result.get();
    if (previous && previous->detail.get() == detail.get()) {
        view.show_discs = previous->show_discs;
        for (const auto& group : previous->discs.as_slice())
            view.discs.push({ group.disc, group.tracks.clone() });
    } else {
        for (usize disc; disc < detail->discs.len(); ++disc) {
            const auto& source = detail->discs[disc];
            if (source.tracks.is_empty()) continue;
            view.show_discs = view.show_discs || source.number > 1;
            AlbumDiscOrder group {
                disc, StoreVector<usize>::with_capacity_in(source.tracks.len(), store_allocator())
            };
            for (usize track; track < source.tracks.len(); ++track) group.tracks.push(usize(track));
            view.discs.push(rstd::move(group));
        }
    }
    // Equal keys retain their current display order in both directions.
    rstd::slice_::sort_by(view.discs.as_mut_slice().as_mut_ref(),
                          [&](const AlbumDiscOrder& a, const AlbumDiscOrder& b) {
                              const auto left  = detail->discs[a.disc].number,
                                         right = detail->discs[b.disc].number;
                              return order.ascending ? left <=> right : right <=> left;
                          });
    for (usize i; i < view.discs.len(); ++i) {
        auto&       group  = view.discs[i];
        const auto& tracks = detail->discs[group.disc].tracks;
        rstd::slice_::sort_by(group.tracks.as_mut_slice().as_mut_ref(), [&](usize a, usize b) {
            return order.ascending ? compare_tracks(tracks[a], tracks[b], order.field)
                                   : compare_tracks(tracks[b], tracks[a], order.field);
        });
    }
    return result.to_const();
}

struct AlbumMenu {
    cx::NodeRef anchor;
};

struct AlbumMenuSelection {
    rstd::rc::Rc<const AlbumMenu> menu;

    auto operator==(const AlbumMenuSelection& other) const -> bool {
        return menu.get() == other.menu.get();
    }
};
using AlbumMenuState = cx::State<AlbumMenuSelection>;

[[vui::compose]]
auto album_menu_anchor(cx::Element trigger, AlbumMenuState state, cx::NodeRef anchor)
    -> cx::Element {
    cx::effect({}, [state, anchor](cx::CommittedContext&) {
        return cx::EffectLease([state, anchor] {
            const auto current = vui::state::read(state.value());
            if (current && current->value().menu &&
                current->value().menu->anchor.link().get() == anchor.link().get())
                (void)state.set({});
        });
    });
    return rstd::move(trigger).reference(anchor);
}

auto open_album_menu(AlbumMenuState state, cx::NodeRef anchor) -> mat::ClickAction {
    return mat::ClickAction { [state, anchor] {
        if (anchor.id().is_ok())
            (void)state.set({ make_store_rc<AlbumMenu>(AlbumMenu { anchor }).to_const() });
    } };
}

auto open_credits(BrowseRows artists, ActivateMedia open,
                  const Option<ChooseRelatedArtists>& choose) -> mat::ClickAction {
    if (artists->len() == usize(1))
        return mat::ClickAction { [artists, open] {
            open({ (*artists)[usize()].key });
        } };
    return mat::ClickAction { [artists, select = *choose] {
        select(artists, None());
    } };
}

auto album_direction(bool ascending, Scalar size, Color color) -> cx::Element {
    return mat::symbol(ascending ? icons::arrow_upward() : icons::arrow_downward(), size, color)
        .unwrap();
}

[[vui::compose]]
auto album_sort_menu(AlbumDisplayData display, cx::State<AlbumSortSelection> sort,
                     AlbumMenuState menu, rstd::rc::Rc<AlbumViewMemory> memory) -> cx::Element {
    constexpr Index  count = Index(AlbumTrackSort::Popularity) + 1;
    Vec<cx::Element> items;
    for (Index i {}; i < count; ++i) {
        const auto                 field    = static_cast<AlbumTrackSort>(i);
        const bool                 selected = field == display->order.field;
        items.push(
            mat::dropdown_menu_item(
                {
                    .label = album_sort_label(field),
                    .on_click =
                        [display, sort, menu, memory, field, selected] {
                            (void)menu.set({});
                            const bool ascending = display->order.ascending;
                            auto next = sort_album(display->detail,
                                                   { field, selected ? ! ascending : ascending },
                                                   display);
                            if (sort.set({ next }).is_ok() && memory) {
                                auto writable           = memory;
                                writable.get()->display = rstd::move(next);
                            }
                        },
                    .position = { i, count },
                    .leading =
                        [selected, ascending = display->order.ascending](
                            const mat::ButtonContentScope& scope) {
                            if (selected)
                                return album_direction(ascending, scope.icon_size, scope.color);
                            return cx::native(LayoutKind::Leaf)
                                .style(NodeStyleBuilder {}
                                           .width(scope.icon_size)
                                           .height(scope.icon_size)
                                           .build());
                        },
                })
                .key(cx::Key { Serial(i) }));
    }
    return mat::dropdown_menu_group({ .items = rstd::move(items) });
}

constexpr Scalar artist_avatar_size = 48;
constexpr Scalar artist_row_inset   = 12;
constexpr Scalar artist_row_height  = artist_avatar_size + 2 * artist_row_inset;

[[vui::compose]]
auto artist_choice_row(BrowseRows artists, Index index, Index count, ActivateMedia select)
    -> cx::Element {
    const auto& credit = (*artists)[usize(index)];
    return mat::list_item({
        .headline = browse_title(credit),
        .on_click =
            [key = credit.key, select] {
                select({ key });
            },
        .segment = mat::list_item_segment(index, count),
        .padding = Some(Insets { 16, artist_row_inset, 16, artist_row_inset }),
        .leading =
            [key = credit.key](const mat::ListItemScope& scope) {
                return cover_art(key,
                                 artist_avatar_size,
                                 mat::symbol(icons::person(), 24, scope.color).unwrap(),
                                 artist_avatar_size / 2);
            },
    });
}

[[vui::compose]]
auto artist_choice_list(BrowseRows artists, ActivateMedia select, LayoutConstraints limits)
    -> cx::Element {
    const auto count = item_count(artists->len());
    if (count == 0) return {};
    const auto gap   = mat::list_item_segment_gap();
    const auto width = limits.max_width.unwrap_or(limits.min_width);
    const auto height =
        rstd::cmp::min(rstd::cmp::min(Scalar(228), limits.max_height.unwrap_or(228)),
                       Scalar(count) * artist_row_height + Scalar(count - 1) * gap);
    if (width <= 0 || height <= 0) return {};

    const auto node = cx::node();
    auto       list =
        cx::lazy_column({ .spacing = gap, .estimated_extent = artist_row_height },
                        [&](cx::LazyListScope& list) {
                            list.items(count,
                                       {
                                           .key =
                                               [](Index index) {
                                                   return cx::Key { Serial(index) };
                                               },
                                       },
                                       [artists, count, select](Index index) {
                                           return artist_choice_row(artists, index, count, select);
                                       });
                        })
            .reference(node)
            .style(NodeStyleBuilder {}.width(width).height(height).build());
    return page_scrollbar(rstd::move(list), node);
}

[[vui::compose]]
auto album_artist_dialog(BrowseRows artists, ActivateMedia select, mat::ClickAction close)
    -> cx::Element {
    const auto initial = cx::node();
    return mat::alert_dialog({
        .on_dismiss_request =
            [close](PopupCloseReason) {
                close();
            },
        .options = { .initial_focus = Some(cx::NodeRef(initial)) },
        .title =
            [](const mat::DialogContentStyle& style) {
                return cx::text(l10n::browse::go_to_artist().as_str())
                    .format(style.text.view())
                    .color(style.color);
            },
        .content =
            [artists, select] {
                return cx::with_constraints(
                    cx::Key { "artist-choices-viewport"_str },
                    [artists, select](cx::CompositionContext&, LayoutConstraints limits) {
                        return artist_choice_list(artists, select, limits);
                    });
            },
        .confirm_button =
            [close, initial] {
                return mat::button({
                                       .label    = l10n::browse::cancel(),
                                       .on_click = close,
                                       .variant  = mat::ButtonVariant::Text,
                                   })
                    .reference(initial);
            },
    });
}

[[vui::compose]]
auto detail_tooltip(cx::Element button, const String& name) -> cx::Element {
    return mat::tooltip_box({
        .anchor = rstd::move(button),
        .content =
            [name = name.clone()] {
                return mat::plain_tooltip({ .label = name.clone() });
            },
    });
}

[[vui::compose]]
auto detail_toolbar(AlbumDisplayData display, Scalar width, const AlbumDetailActions& commands,
                    AlbumMenuState menu) -> cx::Element {
    const auto anchor = cx::node();
    auto       chip =
        mat::assist_chip(
            {
                .label    = album_sort_label(display->order.field),
                .on_click = open_album_menu(menu, anchor),
                .enabled  = ! display->discs.is_empty(),
                .trailing =
                    [ascending = display->order.ascending](const mat::ChipContentScope& scope) {
                        return album_direction(ascending, scope.icon_size, scope.color);
                    },
            })
            .style(NodeStyleBuilder {}.vertical(Alignment::Center).build());
    Vec<cx::Element> actions;
    if (commands.append) {
        const auto name = l10n::browse::add_songs_to_queue();
        actions.push(detail_tooltip(mat::icon_button({
                                        .label    = name.clone(),
                                        .on_click = *commands.append,
                                        .enabled  = commands.can_append,
                                        .content  = mat::button_icon_slot(icons::queue_music()),
                                    }),
                                    name));
    }
    if (commands.toggle_favorite) {
        const bool selected = commands.favorite && *commands.favorite;
        const auto name =
            selected ? l10n::browse::remove_from_favorites() : l10n::browse::add_to_favorites();
        actions.push(detail_tooltip(
            mat::icon_toggle_button({
                .label   = name.clone(),
                .checked = selected,
                .on_change =
                    [toggle = *commands.toggle_favorite](bool) {
                        toggle();
                    },
                .enabled = commands.favorite.is_some() && ! commands.favorite_pending,
                .content =
                    [selected,
                     pending = commands.favorite_pending](const mat::ButtonContentScope& scope) {
                        if (pending)
                            return mat::circular_progress_indicator(
                                { .extent = Some(Scalar(18)),
                                  .label  = l10n::browse::updating_favorite() });
                        return mat::symbol(icons::favorite(),
                                           scope.icon_size,
                                           scope.color,
                                           selected ? 1 : 0)
                            .unwrap();
                    },
            }),
            name));
    }
    return cx::Stack { album_menu_anchor(rstd::move(chip), menu, anchor),
                       cx::row(rstd::move(actions))
                           .style(NodeStyleBuilder {}
                                      .horizontal(Alignment::End)
                                      .vertical(Alignment::Center)
                                      .hit_self(false)
                                      .build()) }
        .style(NodeStyleBuilder {}
                   .width(width)
                   .horizontal(Alignment::Center)
                   .height(48)
                   .hit_self(false)
                   .build());
}

[[vui::compose]]
auto detail_cover(ref<str> album_id, Scalar side, const mat::Theme& theme) -> cx::Element {
    constexpr Scalar radius = 16;
    auto             placeholder =
        cx::native(LayoutKind::Leaf)
            .style(cover_style(theme).radius(radius).width(side).height(side).build());
    auto style              = mat::card_style(theme, mat::CardVariant::Elevated);
    style.shape             = mat::ShapeSpec::rounded(radius);
    style.elevation.resting = 3;
    return mat::card({
                         .variant = mat::CardVariant::Elevated,
                         .style   = Some(style),
                         .content =
                             [key = MediaKey { MediaKind::Album, album_id },
                              side,
                              placeholder = rstd::move(placeholder)] {
                                 return cover_art(key, side, placeholder, radius);
                             },
                     })
        .style(NodeStyleBuilder {}
                   .width(side)
                   .height(side)
                   .horizontal(Alignment::Center)
                   .vertical(Alignment::Start)
                   .hit_self(false)
                   .build());
}

[[vui::compose]]
auto detail_header(AlbumDisplayData display, Scalar width, bool compact,
                   const AlbumDetailActions& commands) -> cx::Element {
    const auto  theme  = mat::current_theme();
    const auto& detail = *display->detail;
    const auto& album  = detail.album;
    const bool  wide   = width >= detail_wide_width;
    const auto  inner  = rstd::cmp::max(Scalar(0), width - 32);
    const auto  side   = rstd::cmp::min(detail_cover_extent, inner);
    const auto  heading =
        wide ? mat::TypographyRole::HeadlineLarge : mat::TypographyRole::HeadlineMedium;
    const auto       alignment = wide ? Alignment::Start : Alignment::Center;
    constexpr auto   body      = mat::TypographyRole::BodyMedium;
    const auto       tracks    = l10n::album::track_count(i64(album.track_count));
    Vec<cx::Element> info;
    info.push(label(tracks.as_str(), theme, body, theme.colors.on_surface_variant)
                  .key(cx::Key { "track-count"_str }));
    if (! detail.release_date.is_empty())
        info.push(label(detail.release_date.as_str(), theme, body, theme.colors.on_surface_variant)
                      .key(cx::Key { "release-date"_str }));

    auto       words  = cx::elements({
        label(album.title.as_str(), theme, heading, theme.colors.on_surface, 2, alignment),
        cx::row(rstd::move(info)).style(NodeStyleBuilder {}.gap(12).horizontal(alignment).build()),
    });
    const auto unknown_artist = album.artist.is_empty() ? l10n::browse::unknown_artist() : String();
    const auto credit = album.artist.is_empty() ? unknown_artist.as_str() : album.artist.as_str();
    if (commands.open_artist && detail.artist_credits && ! detail.artist_credits->is_empty() &&
        (detail.artist_credits->len() == usize(1) || commands.choose_artists)) {
        const auto typography          = theme.typography.get(body);
        auto       format              = typography.format();
        format.max_lines = 1;
        format.overflow  = TextOverflow::Ellipsis;
        auto style                     = mat::button_style(theme, mat::ButtonVariant::Text);
        style.content                  = theme.colors.on_background;
        style.content_padding          = {};
        style.container_height         = typography.line_height;
        style.minimum_width            = 0;
        style.minimum_interactive_size = 0;
        words.push(mat::button({
                                   .label        = String::make(credit),
                                   .on_click     = open_credits(detail.artist_credits,
                                                                *commands.open_artist,
                                                                commands.choose_artists),
                                   .variant      = mat::ButtonVariant::Text,
                                   .style        = Some(style),
                                   .label_format = Some(TextFormatValue(format)),
                               })
                       .style(NodeStyleBuilder {}.horizontal(alignment).build()));
    } else {
        words.push(label(credit, theme, body, theme.colors.on_surface, 1, alignment));
    }
    const auto description = detail.description.as_str().trim();
    if (! description.is_empty()) {
        if (commands.open_description)
            words.push(description_preview(
                description,
                mat::ClickAction { [detail = display->detail, open = *commands.open_description] {
                    open(String::make(detail->description.as_str().trim()));
                } }));
        else
            words.push(label(description, theme, body, theme.colors.on_surface_variant, 3));
    }

    return cx::native(wide ? LayoutKind::Row : LayoutKind::Column,
                      cx::elements({ detail_cover(album.id.as_str(), side, theme),
                                     cx::column(rstd::move(words))
                                         .style(NodeStyleBuilder {}
                                                    .width(wide ? inner - side - 16 : inner)
                                                    .vertical(Alignment::Start)
                                                    .gap(12)
                                                    .hit_self(false)
                                                    .build()) }))
        .style(detail_profile_style(theme, width, compact).build());
}

[[vui::compose]]
auto track_row(AlbumDetailData detail, usize disc, usize source_index, Index index, Index count,
               bool show_duration, const Option<ActivateAlbumTrack>& activate,
               const MediaActionsHandle& actions, const Option<CurrentSong>& current_song)
    -> cx::Element {
    const auto song_id = detail->discs[disc].tracks[source_index].song_id;
    const bool current = current_song && is_current_song(cx::read(*current_song), song_id);
    return with_song_row(
        song_id,
        actions,
        [detail,
         disc,
         source_index,
         index,
         count,
         show_duration,
         activate = activate.clone(),
         actions,
         current](const SongRowModel& model) {
            const auto& track         = detail->discs[disc].tracks[source_index];
            const auto  theme         = mat::current_theme();
            auto        colors        = mat::list_item_colors(theme, true);
            colors.normal.container   = theme.colors.surface_container;
            colors.disabled.container = theme.colors.surface_container;
            set_song_row_title_color(colors, current, theme);
            mat::ListItemArgs args {
                .headline   = String::make(track.title.as_str()),
                .supporting = String::make(track.artist.as_str()),
                .trailing_text =
                    show_duration && ! actions ? String::make(track.duration.as_str()) : String(),
                .state_description  = current ? l10n::browse::current_track() : String(),
                .enabled            = track.can_play,
                .segment            = mat::list_item_segment(index, count),
                .colors             = Some(rstd::move(colors)),
                .leading            = song_row_marker(track.track_number, current, theme),
                .supporting_content = song_row_support_slot(track.artist.as_str(), model),
            };
            if (activate) {
                args.on_click = [detail, disc, source_index, activate = *activate] {
                    const auto& song = detail->discs[disc].tracks[source_index];
                    activate({ .row_key = song.row_key.clone(), .song_id = song.song_id });
                };
            }
            if (actions) {
                args.trailing = [actions, detail, disc, source_index, show_duration, model](
                                    const mat::ListItemScope& scope) {
                    const auto& song = detail->discs[disc].tracks[source_index];
                    return song_row_trailing(
                        model,
                        actions,
                        { MediaKind::Song, song.song_id },
                        scope.headline(),
                        song.duration.as_str(),
                        show_duration,
                        scope,
                        Some(MediaKey { MediaKind::Album, detail->album.id.as_str() }));
                };
            }
            return mat::list_item(rstd::move(args));
        });
}

void add_album_tracks(cx::LazyListScope& content, const AlbumDisplayData& display,
                      Scalar content_width, bool show_duration,
                      const Option<ActivateAlbumTrack>& activate, const MediaActionsHandle& actions,
                      const Option<CurrentSong>& current_song) {
    const auto disc_count = display ? display->discs.len() : usize();
    for (usize group; group < disc_count; ++group) {
        const auto& sorted = display->discs[group];
        const auto& source = display->detail->discs[sorted.disc];
        const auto  count  = item_count(sorted.tracks.len());
        if (display->show_discs) {
            content.item(
                { .key          = Some(cx::Key { Serial(source.number) + 2 }),
                  .content_type = Some(cx::Key { "disc-header"_str }) },
                [number = source.number, width = content_width] {
                    const auto theme = mat::current_theme();
                    auto       title = l10n::browse::disc_number(i64(number));
                    return cx::Stack { label(title.as_str(),
                                             theme,
                                             mat::TypographyRole::TitleMedium,
                                             theme.colors.on_surface)
                                           .style(NodeStyleBuilder {}
                                                      .width(rstd::cmp::max(Scalar(0), width - 40))
                                                      .horizontal(Alignment::Center)
                                                      .padding(4)
                                                      .hit_test_visible(false)
                                                      .build()) }
                        .style(NodeStyleBuilder {}.width(width).hit_self(false).build());
                });
        }
        content.items(
            count,
            {
                .key =
                    [display, group](Index index) {
                        const auto& order = display->discs[group];
                        return cx::Key { display->detail->discs[order.disc]
                                             .tracks[order.tracks[usize(index)]]
                                             .row_key.as_str() };
                    },
                .content_type =
                    [](Index) {
                        return cx::Key { "album-track"_str };
                    },
            },
            [display,
             group,
             count,
             width = content_width,
             show_duration,
             activate = activate.clone(),
             actions,
             current_song = current_song.clone()](Index index) -> cx::Element {
                const auto& order = display->discs[group];
                const auto  inner = rstd::cmp::max(Scalar(0), width - 32);
                return cx::Stack {
                    track_row(display->detail,
                              order.disc,
                              order.tracks[usize(index)],
                              index,
                              count,
                              show_duration,
                              activate,
                              actions,
                              current_song)
                        .style(
                            NodeStyleBuilder {}.width(inner).horizontal(Alignment::Center).build())
                }
                    .style(NodeStyleBuilder {}.width(width).hit_self(false).build());
            });
    }
}

[[vui::compose]]
auto detail_view(AlbumDisplayData display, cx::LazyState scroll,
                 const Option<ActivateAlbumTrack>& activate, bool compact, Size size,
                 const MediaActionsHandle& actions, const AlbumDetailActions& commands,
                 AlbumMenuState menu, const Option<CurrentSong>& current_song) -> cx::Element {
    const auto layout       = cx::read(page_context).value;
    auto       page_margins = layout.margins();
    const auto content_width =
        rstd::cmp::max(Scalar(0), size.width - page_margins.left - page_margins.right);
    const auto      spacing = mat::list_item_segment_gap();
    const auto      theme   = mat::current_theme();
    auto            content = cx::lazy_content([&](cx::LazyListScope& list) {
        if (display) {
            list.item({ .key          = Some(cx::Key { Serial(0) }),
                        .content_type = Some(cx::Key { "album-header"_str }) },
                      [display, content_width, compact, spacing, commands = commands.clone()] {
                          return detail_metadata(
                              detail_header(display, content_width, compact, commands),
                              content_width,
                              spacing);
                      });

            list.range(
                cx::Key { "album-detail-pane"_str },
                Some(detail_pane_decoration(theme, compact, layout.base_margins.bottom)),
                [&](cx::LazyListScope& pane) {
                    pane.item(
                        { .key          = Some(cx::Key { "album-controls"_str }),
                          .content_type = Some(cx::Key { "album-controls"_str }) },
                        [display, width = content_width, commands = commands.clone(), menu] {
                            const auto inner = rstd::cmp::max(Scalar(0), width - 32);
                            return cx::Stack { detail_toolbar(display, inner, commands, menu) }
                                .style(NodeStyleBuilder {}.width(width).hit_self(false).build());
                        });
                    add_album_tracks(
                        pane, display, content_width, ! compact, activate, actions, current_song);
                });
        }
        if (! display || display->discs.is_empty())
            list.item({ .key          = Some(cx::Key { Serial(1) }),
                        .content_type = Some(cx::Key { "empty-album"_str }) },
                      [] {
                          return status_text(l10n::browse::no_tracks().as_str(),
                                             mat::current_theme());
                      });
    });
    page_margins.bottom += 16;
    const cx::LazyOptions lazy_options {
        .state                   = scroll,
        .padding                 = page_margins,
        .spacing                 = spacing,
        .estimated_extent        = row_extent,
        .max_materialized        = 160,
        .retained_slots_per_type = 4,
    };
    const auto node = cx::node();
    auto viewport   = cx::lazy_column(lazy_options, rstd::move(content))
                          .style(NodeStyleBuilder {}.width(size.width).height(size.height).build())
                          .reference(node);
    return page_scrollbar(rstd::move(viewport), node);
}

auto viewport_size(vui::LayoutConstraints limits) -> vui::Size {
    return { limits.max_width.unwrap_or(limits.min_width),
             limits.max_height.unwrap_or(limits.min_height) };
}
} // namespace
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
auto album_library(AlbumResults albums, cx::LazyState scroll, OpenAlbum open, vui::Size viewport,
                   const AlbumLibraryOptions& options) -> cx::Element {
    return library_view(albums, scroll, open, options, {}, viewport);
}

auto album_library(AlbumResults albums, cx::LazyState scroll, OpenAlbum open,
                   const AlbumLibraryOptions&     options,
                   Option<ChangeAlbumLibraryMode> change ) -> cx::Element {
    return cx::with_constraints(
        cx::Key { "album-library-viewport"_str },
        [albums, scroll, open, options = options.clone(), change = rstd::move(change)](
            cx::CompositionContext&, vui::LayoutConstraints limits) -> cx::Element {
            return library_view(
                albums, scroll, open, options, change.clone(), viewport_size(limits));
        });
}

auto album_library(AlbumLibraryData albums, cx::LazyState scroll, OpenAlbum open,
                   const AlbumLibraryOptions&     options,
                   Option<ChangeAlbumLibraryMode> change ) -> cx::Element {
    return album_library(make_store_rc<AlbumLibraryResults>(rstd::move(albums)).to_const(),
                         scroll,
                         open,
                         options,
                         rstd::move(change));
}

auto album_detail(AlbumDetailData detail, cx::LazyState scroll, Option<ActivateAlbumTrack> activate,
                  bool compact, MediaActionsHandle actions,
                  const AlbumDetailActions& commands, Option<vui::Size> viewport,
                  rstd::rc::Rc<AlbumViewMemory> memory,
                  const Option<CurrentSong>& current_song) -> cx::Element {
    using namespace vui;
    auto       album = cx::group(cx::Key { detail ? detail->album.id.as_str() : ""_str });
    const auto sort =
        cx::state(AlbumSortSelection { memory ? memory->display : AlbumDisplayData() });
    const auto menu    = cx::state(AlbumMenuSelection {});
    auto       display = sort.get().display;
    if (detail && (! display || display->detail.get() != detail.get())) {
        const auto order = display ? display->order : AlbumTrackOrder {};
        display =
            cx::remember({ cx::Key { Serial(reinterpret_cast<rstd::uintptr_t>(detail.get())) },
                           cx::Key { Serial(order.field) },
                           cx::Key { Serial(order.ascending) } },
                         [&] {
                             return sort_album(detail, order);
                         });
    }
    if (! detail) display = {};
    auto body = viewport
                    ? detail_view(display,
                                  scroll,
                                  activate,
                                  compact,
                                  *viewport,
                                  actions,
                                  commands,
                                  menu,
                                  current_song)
                    : cx::with_constraints(cx::Key { "album-detail-viewport"_str },
                                           [display,
                                            scroll,
                                            activate = rstd::move(activate),
                                            compact,
                                            actions,
                                            commands     = commands.clone(),
                                            current_song = current_song.clone(),
                                            menu](cx::CompositionContext&,
                                                  vui::LayoutConstraints limits) -> cx::Element {
                                               return detail_view(display,
                                                                  scroll,
                                                                  activate,
                                                                  compact,
                                                                  viewport_size(limits),
                                                                  actions,
                                                                  commands,
                                                                  menu,
                                                                  current_song);
                                           });
    Vec<cx::Element> overlays;
    const auto       active = menu.get().menu;
    if (display && active && active->anchor.id().is_ok()) {
        auto dismiss = cx::Action<void(PopupCloseReason)> { [menu](PopupCloseReason) {
            (void)menu.set({});
        } };
        overlays.push(mat::dropdown_menu({
                                             .expanded           = true,
                                             .anchor             = active->anchor,
                                             .on_dismiss_request = dismiss,
                                             .content =
                                                 [display, sort, menu, memory] {
                                                     return album_sort_menu(
                                                         display, sort, menu, memory);
                                                 },
                                         })
                          .key(cx::Key { "album-sort-menu"_str }));
    }
    return cx::window_popup_host(rstd::move(body), rstd::move(overlays));
}

auto album_artist_picker(BrowseRows artists, ActivateMedia select, mat::ClickAction close)
    -> cx::Element {
    return album_artist_dialog(artists, select, close);
}
} // namespace qcm::vui_ui
