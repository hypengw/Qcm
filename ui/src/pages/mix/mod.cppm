export module qcm.vui_ui:pages.mix;
import :components.page_context;
import :l10n.browse;
import :media.browse;
import :images.covers;
import :media.description;
import :media.detail_play;
import :icons;
import :pages.library;
import :media.actions;
import :components.page_scrollbar;
import :media.song_row;
import :memory;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
struct MixDetails {
    MediaKey   key;
    SmallStr   name, description;
    SmallStr   updated;
    vui::Index track_count {};
    bool       can_refresh {};
};

using MixDetailsData = rstd::rc::Rc<const MixDetails>;

struct MixTracks {
    rstd::rc::Rc<const StoreVector<AlbumTrack>> tracks;
};

auto mix_track_range_key() -> cx::Key { return cx::Key { "mix-track-data"_str }; }
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

constexpr Scalar cover_extent    = 240;
constexpr Scalar cover_radius    = 16;
constexpr Scalar wide_width      = 608;
constexpr Scalar profile_padding = 16;
constexpr Scalar track_margin    = 16;

auto mix_text(ref<str> text, mat::TypographyRole role, Color color, const mat::Theme& theme,
              Index lines = 1, bool centered = false) -> cx::Element {
    auto format      = theme.typography.get(role).format();
    format.max_lines = lines;
    format.overflow  = TextOverflow::Ellipsis;
    if (centered) format.alignment = TextAlignment::Center;
    return cx::text(text).format(format).color(color).style(
        NodeStyleBuilder {}.horizontal(Alignment::Stretch).hit_test_visible(false).build());
}

struct MixInfoLayout {
    auto operator==(const MixInfoLayout&) const -> bool = default;

    static constexpr Scalar inline_gap  = 12;
    static constexpr Scalar stacked_gap = 4;
    bool                    centered;

    struct Placement {
        Rect count, date;
    };

    auto place(Size count, Size date, Scalar width) const -> Placement {
        const auto total = count.width + inline_gap + date.width;
        if (total > width) {
            return { { centered ? (width - count.width) / 2 : 0, 0, count.width, count.height },
                     { centered ? (width - date.width) / 2 : 0,
                       count.height + stacked_gap,
                       date.width,
                       date.height } };
        }
        const auto x = centered ? (width - total) / 2 : 0;
        const auto h = rstd::cmp::max(count.height, date.height);
        return { { x, (h - count.height) / 2, count.width, count.height },
                 { x + count.width + inline_gap, (h - date.height) / 2, date.width, date.height } };
    }

    auto measure(LayoutMeasureContext& context, LayoutConstraints limits) -> Result<Size, UiError> {
        const LayoutConstraints child_limits { limits.max_width, limits.max_height };
        auto                    count = context.measure_child(usize(0), child_limits);
        if (count.is_err()) return Err(count.unwrap_err());
        auto date = context.measure_child(usize(1), child_limits);
        if (date.is_err()) return Err(date.unwrap_err());
        const auto width = limits.max_width.unwrap_or(count->width + inline_gap + date->width);
        const auto slots = place(*count, *date, width);
        return Ok(Size {
            width, rstd::cmp::max(slots.count.y + count->height, slots.date.y + date->height) });
    }

    auto arrange(LayoutArrangeContext& context, Size size) -> Result<empty, UiError> {
        auto count = context.desired_child(usize(0));
        if (count.is_err()) return Err(count.unwrap_err());
        auto date = context.desired_child(usize(1));
        if (date.is_err()) return Err(date.unwrap_err());
        const auto slots  = place(*count, *date, size.width);
        auto       placed = context.arrange_child(usize(0), slots.count);
        if (placed.is_err()) return Err(placed.unwrap_err());
        return context.arrange_child(usize(1), slots.date);
    }

    auto prepare(cx::PrepareContext& context, Option<UiId> previous, NodeStyle style)
        -> cx::ComposeResult<UiNodeRef> {
        return Ok(context.layout_adapter(previous, style, *this));
    }
};

[[vui::compose]]
auto mix_info(const MixDetailsData& profile, bool centered, const mat::Theme& theme)
    -> cx::Element {
    constexpr auto role  = mat::TypographyRole::BodyMedium;
    const auto     color = theme.colors.on_surface_variant;
    const auto     count = l10n::browse::song_count(i64(profile->track_count));
    if (profile->updated.is_empty())
        return mix_text(count.as_str(), role, color, theme, 1, centered);

    const auto date = l10n::browse::mix_updated_on(profile->updated.as_str());
    return cx::element(MixInfoLayout { centered },
                       cx::elements({ mix_text(count.as_str(), role, color, theme),
                                      mix_text(date.as_str(), role, color, theme, 2) }))
        .style(NodeStyleBuilder {}.horizontal(Alignment::Stretch).hit_self(false).build());
}

[[vui::compose]]
auto mix_cover(const MediaKey& key, Scalar side, const mat::Theme& theme) -> cx::Element {
    if (side <= 0) return cx::native(LayoutKind::Leaf);
    auto mark = mat::symbol(icons::queue_music(), side / 4, theme.colors.on_surface_variant)
                    .unwrap()
                    .style(NodeStyleBuilder {}
                               .horizontal(Alignment::Center)
                               .vertical(Alignment::Center)
                               .build());
    auto placeholder = cx::Stack { rstd::move(mark) }.style(
        NodeStyleBuilder {}.width(side).height(side).hit_test_visible(false).build());
    auto style              = mat::card_style(theme, mat::CardVariant::Elevated);
    style.shape             = mat::ShapeSpec::rounded(cover_radius);
    style.colors.container  = theme.colors.surface_container_highest;
    style.elevation.resting = 3;
    return mat::card({
                         .variant = mat::CardVariant::Elevated,
                         .style   = Some(style),
                         .content =
                             [key, side, placeholder = rstd::move(placeholder)] {
                                 return cover_art(key, side, placeholder, cover_radius);
                             },
                     })
        .style(NodeStyleBuilder {}
                   .width(side)
                   .height(side)
                   .horizontal(Alignment::Center)
                   .vertical(Alignment::Start)
                   .build());
}

[[vui::compose]]
auto mix_profile(MixDetailsData profile, Scalar width, bool wide, bool compact,
                 OpenDescription description) -> cx::Element {
    const auto theme          = mat::current_theme();
    const auto inner          = rstd::cmp::max(Scalar(0), width - 2 * profile_padding);
    const auto cover          = rstd::cmp::min(inner, cover_extent);
    const auto metadata_width = rstd::cmp::max(Scalar(0), inner - (wide ? cover + 16 : 0));
    auto       words          = cx::elements(
        { mix_text(profile->name.as_str(),
                   wide ? mat::TypographyRole::HeadlineLarge : mat::TypographyRole::HeadlineMedium,
                   theme.colors.on_surface,
                   theme,
                   2,
                   ! wide),
          mix_info(profile, ! wide, theme) });

    if (const auto text = profile->description.as_str().trim(); ! text.is_empty()) {
        words.push(description_preview(text, mat::ClickAction { [profile, description] {
                                           description(
                                               String::make(profile->description.as_str().trim()));
                                       } }));
    }
    auto metadata = cx::column(rstd::move(words))
                        .style(NodeStyleBuilder {}
                                   .width(metadata_width)
                                   .vertical(Alignment::Start)
                                   .gap(12)
                                   .hit_self(false)
                                   .build());
    return cx::native(wide ? LayoutKind::Row : LayoutKind::Column,
                      cx::elements({ mix_cover(profile->key, cover, theme), rstd::move(metadata) }))
        .style(detail_profile_style(theme, width, compact).build());
}

auto mix_notice(ref<str> label, Color color, const mat::Theme& theme) -> cx::Element {
    return cx::Stack { mix_text(label, mat::TypographyRole::BodyMedium, color, theme, 2, true) }
        .style(
            NodeStyleBuilder {}.horizontal(Alignment::Stretch).padding(16).hit_self(false).build());
}

[[vui::compose]]
auto mix_controls(MixDetailsData profile, Scalar width, bool playable, bool songs_loading,
                  bool refreshing, cx::Action<void()> append, cx::Action<void()> refresh,
                  const Option<OpenMediaComments>& comments) -> cx::Element {
    auto controls = cx::elements({ mat::icon_button({
        .label    = l10n::browse::add_songs_to_queue(),
        .on_click = append,
        .enabled  = playable,
        .content  = mat::button_icon_slot(icons::queue_music()),
    }) });
    if (profile->can_refresh) {
        auto icon = mat::ButtonSlot { [refreshing](const mat::ButtonContentScope& scope) {
            if (refreshing)
                return mat::circular_progress_indicator(
                    { .extent    = Some(Scalar(18)),
                      .thickness = Some(Scalar(2)),
                      .label     = l10n::browse::refreshing_mix() });
            return mat::symbol(icons::refresh(), scope.icon_size, scope.color).unwrap();
        } };
        controls.push(mat::icon_button({
            .label    = l10n::browse::refresh(),
            .on_click = refresh,
            .enabled  = ! songs_loading,
            .content  = rstd::move(icon),
        }));
    }
    if (comments)
        controls.push(media_comments_button(*comments, profile->key, profile->name.as_str()));
    return cx::Stack { cx::row(rstd::move(controls))
                           .style(
                               NodeStyleBuilder {}.horizontal(Alignment::Center).gap(4).build()) }
        .style(NodeStyleBuilder {}.width(width).hit_self(false).build());
}

[[vui::compose]]
auto mix_track(MixTracks rows, Index index, Index count, bool show_duration,
               ActivateAlbumTrack play_track, const MediaActionsHandle& actions,
               const MixDetailsData& profile, const Option<CurrentSong>& current_song)
    -> cx::Element {
    const auto song_id = (*rows.tracks)[usize(index)].song_id;
    const bool current = current_song && is_current_song(cx::read(*current_song), song_id);
    const auto  model         = song_row_model(song_id, actions);
    const auto& track         = (*rows.tracks)[usize(index)];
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
        .state_description = current ? l10n::browse::current_track() : String(),
        .on_click =
            [rows, index, play_track] {
                const auto& song = (*rows.tracks)[usize(index)];
                play_track({ .row_key = song.row_key.clone(), .song_id = song.song_id });
            },
        .enabled            = track.can_play,
        .segment            = mat::list_item_segment(index, count),
        .colors             = Some(rstd::move(colors)),
        .leading            = song_row_marker(index + 1, current, theme),
        .supporting_content = song_row_support_slot(track.artist.as_str(), model),
    };
    if (actions) {
        args.trailing =
            [actions, rows, index, show_duration, profile, model](const mat::ListItemScope& scope) {
                const auto& song = (*rows.tracks)[usize(index)];
                return song_row_trailing(model,
                                         actions,
                                         { MediaKind::Song, song.song_id },
                                         scope.headline(),
                                         song.duration.as_str(),
                                         show_duration,
                                         scope,
                                         profile ? Some(MediaKey(profile->key)) : None<MediaKey>());
            };
    }
    return mat::list_item(rstd::move(args));
}

[[vui::compose]]
auto mix_footer(AlbumLibraryFooter status, RetryAlbumAppend retry) -> cx::Element {
    if (status == AlbumLibraryFooter::Loading)
        return cx::Stack { mat::circular_progress_indicator(
                               { .extent = Some(Scalar(24)),
                                 .label  = l10n::browse::loading_songs() })
                               .style(NodeStyleBuilder {}.horizontal(Alignment::Center).build()) }
            .style(NodeStyleBuilder {}
                       .horizontal(Alignment::Stretch)
                       .padding(16)
                       .hit_self(false)
                       .build());
    const auto theme = mat::current_theme();
    auto       message =
        mix_notice(l10n::browse::could_not_load_songs().as_str(), theme.colors.error, theme);
    if (! retry) return message;
    auto button = mat::button({
                                  .label = l10n::browse::retry(),
                                  .on_click =
                                      [retry] {
                                          (*retry.get())();
                                      },
                                  .variant = mat::ButtonVariant::FilledTonal,
                              })
                      .style(NodeStyleBuilder {}.horizontal(Alignment::Center).build());
    return cx::Column { rstd::move(message), rstd::move(button) }.style(
        NodeStyleBuilder {}.horizontal(Alignment::Stretch).hit_self(false).build());
}

struct MixTrackState {
    Index count;
    bool  playable;
    bool  loading;
    bool  failed;
    bool  empty;
};

[[vui::compose]]
auto mix_track_state(const MixTracks& rows, AlbumLibraryFooter footer, bool refreshing)
    -> MixTrackState {
    const auto length = rows.tracks ? rows.tracks->len() : usize {};
    cx::require(length <= usize(~Index {} - 3), "Too many mix tracks"_str);
    const auto playable = cx::remember({ cx::by_identity(rows.tracks) }, [&] {
        if (rows.tracks)
            for (const auto& track : rows.tracks->as_slice())
                if (track.can_play) return true;
        return false;
    });
    const bool loading  = refreshing || footer == AlbumLibraryFooter::Loading;
    const bool failed   = footer == AlbumLibraryFooter::Error;
    return { Index(length.to_primitive()),
             playable,
             loading,
             failed,
             length == usize() && ! loading && ! failed };
}

} // namespace

export struct [[pmacro::derive("rstd::Clone")]] MixDetailArgs {
    MixDetailsData             profile;
    MixTracks                  rows;
    cx::LazyState              scroll;
    ActivateAlbumTrack         play_track;
    cx::Action<void()>         append;
    cx::Action<void()>         refresh;
    AlbumLibraryFooter         footer;
    RetryAlbumAppend           retry;
    vui::Size                  size;
    bool                       compact;
    OpenDescription            description;
    MediaActionsHandle         actions {};
    Option<OpenMediaComments>  comments {};
    Option<CurrentSong>        current_song {};
    Option<cx::Action<void()>> play_playlist {};
    bool                       refreshing {};
};

export [[vui::compose]]
auto mix_detail(MixDetailArgs args) -> cx::Element {
    using namespace vui;
    const auto& profile = args.profile;
    const auto& rows    = args.rows;
    const auto  size    = args.size;
    const auto  compact = args.compact;
    const auto [count, playable, songs_loading, failed, empty_mix] =
        mix_track_state(rows, args.footer, args.refreshing);
    const auto layout        = cx::read(page_context).value;
    const auto page_margins = layout.margins();
    const auto spacing       = mat::list_item_segment_gap();
    const auto content_width =
        rstd::cmp::max(Scalar(0), size.width - page_margins.left - page_margins.right);

    const auto theme             = mat::current_theme();
    auto       content           = cx::lazy_content([&](cx::LazyListScope& list) {
        if (profile)
            list.item({ .key          = Some(cx::Key { Serial(0) }),
                        .content_type = Some(cx::Key { "mix-header"_str }) },
                      [profile,
                       content_width,
                       wide = size.width >= wide_width,
                       compact,
                       spacing,
                       description = args.description] {
                          return detail_metadata(
                              mix_profile(profile, content_width, wide, compact, description),
                              content_width,
                              spacing);
                      });
        auto add_tracks = [&](cx::LazyListScope& items) {
            items.items(
                count,
                {
                    .key =
                        [rows](Index i) {
                            return cx::Key { (*rows.tracks)[usize(i)].row_key.as_str() };
                        },
                    .content_type =
                        [](Index) {
                            return cx::Key { "mix-track"_str };
                        },
                },
                [rows,
                 count,
                 content_width,
                 show_duration = ! compact,
                 play_track    = args.play_track,
                 actions       = args.actions,
                 profile,
                 current_song = rstd::move(args.current_song)](Index i) {
                    const auto width = rstd::cmp::max(Scalar(0), content_width - 2 * track_margin);
                    return cx::Stack { mix_track(rows,
                                                 i,
                                                 count,
                                                 show_duration,
                                                 play_track,
                                                 actions,
                                                 profile,
                                                 current_song)
                                           .style(NodeStyleBuilder {}
                                                      .width(width)
                                                      .horizontal(Alignment::Center)
                                                      .build()) }
                        .style(NodeStyleBuilder {}.width(content_width).hit_self(false).build());
                });
        };

        list.range(cx::Key { "mix-detail-pane"_str },
                   Some(detail_pane_decoration(theme, compact, layout.base_margins.bottom)),
                   [&](cx::LazyListScope& pane) {
                       if (profile) {
                           pane.item({ .key          = Some(cx::Key { Serial(2) }),
                                       .content_type = Some(cx::Key { "mix-controls"_str }) },
                                     [profile,
                                      content_width,
                                      playable,
                                      songs_loading,
                                      refreshing = args.refreshing,
                                      append     = args.append,
                                      refresh    = args.refresh,
                                      comments   = rstd::move(args.comments)] {
                                         return mix_controls(profile,
                                                             content_width,
                                                             playable,
                                                             songs_loading,
                                                             refreshing,
                                                             append,
                                                             refresh,
                                                             comments);
                                     });
                       }
                       pane.range(mix_track_range_key(), add_tracks);
                   });
        if (failed || (songs_loading && ! args.refreshing))
            list.item({ .key          = Some(cx::Key { Serial(1) }),
                        .content_type = Some(cx::Key { "mix-footer"_str }) },
                      [footer = args.footer, retry = args.retry] {
                          return mix_footer(footer, retry);
                      });
        else if (empty_mix)
            list.item({ .key          = Some(cx::Key { Serial(1) }),
                        .content_type = Some(cx::Key { "mix-footer"_str }) },
                      [] {
                          const auto theme = mat::current_theme();
                          return mix_notice(l10n::browse::no_songs().as_str(),
                                            theme.colors.on_surface_variant,
                                            theme);
                      });
    });
    const auto can_play_playlist = playable && args.play_playlist.is_some();
    auto       padding           = page_margins;
    padding.bottom += 16;
    const auto viewport = cx::node();
    auto       page = cx::lazy_column({ .state                   = args.scroll,
                                        .padding                 = padding,
                                        .spacing                 = spacing,
                                        .estimated_extent        = 72,
                                        .max_materialized        = 160,
                                        .retained_slots_per_type = 4 },
                                      rstd::move(content))
                          .key(cx::Key { "mix-tracks"_str })
                          .reference(viewport)
                          .style(NodeStyleBuilder {}.width(size.width).height(size.height).build());
    auto       layers = cx::elements({ page_scrollbar(rstd::move(page), viewport) });
    if (can_play_playlist) {
        layers.push(detail_play_button(l10n::browse::play_playlist().as_str(),
                                       rstd::move(args.play_playlist).unwrap(),
                                       args.scroll));
    }
    return cx::stack(rstd::move(layers))
        .style(NodeStyleBuilder {}.width(size.width).height(size.height).build());
}

} // namespace qcm::vui_ui
