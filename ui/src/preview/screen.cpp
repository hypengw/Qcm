module qcm.vui_ui;
import :preview.screen;
import :media.browse;
import :preview.collection;
import :preview.connection;
import :preview.engagement;
import :preview.engagement_preview;
import :pages.home;
import :icons;
import :pages.library;
import :preview.library_preview;
import :preview.library_tools;
import :playback.lyrics;
import :media.actions;
import :preview.network_settings;
import :components.page_context;
import :components.page_popup;
import :playback;
import :settings.preferences;
import :settings.language;
import :preview;
import :pages.home.radio;
import :pages.search;
import :settings;
import :l10n.playback;
import :l10n.settings;
import :l10n.window;
import :preview.settings_preview;
import :window.title_bar;
import rstd;
import vui.host.chrome;
import vui.material3;
import vui.material3.adaptive;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
enum class Page
{
    Home,
    Library,
    Search
};

struct DetailRoute {
    MediaActivation origin;
    cx::LazyState   scroll;
};

struct Route {
    Page                                 page { Page::Library };
    rstd::rc::Rc<const Vec<DetailRoute>> details;
    rstd::rc::Rc<const MediaActivation>  returned;

    auto active() const -> const DetailRoute* {
        if (! details || details->is_empty()) return nullptr;
        return &(*details.get())[details->len() - usize(1)];
    }

    void open(MediaActivation origin) {
        auto next = rstd::rc::make_rc<Vec<DetailRoute>>();
        if (details) {
            for (const auto& route : *details.get()) next.get()->push(DetailRoute(route));
        }
        next.get()->push({ rstd::move(origin), {} });
        details  = next.to_const();
        returned = {};
    }

    void back() {
        const auto* route = active();
        if (! route) return;
        returned  = rstd::rc::make_rc<MediaActivation>(route->origin).to_const();
        auto next = rstd::rc::make_rc<Vec<DetailRoute>>();
        for (usize i; i + usize(1) < details->len(); ++i)
            next.get()->push(DetailRoute((*details.get())[i]));
        details = next.to_const();
    }

    friend auto operator==(const Route& a, const Route& b) -> bool {
        return a.page == b.page && a.details.get() == b.details.get() &&
               a.returned.get() == b.returned.get();
    }
};

struct ScreenPosition {
    Route route;
    bool  expanded {};

    friend auto operator==(const ScreenPosition&, const ScreenPosition&) -> bool = default;
};

struct ScreenFocus {
    cx::FocusRequester     back, player, media, comments;
    Option<ScreenPosition> committed;
};

enum class UtilityPage
{
    Closed,
    Settings,
    Sync
};

struct SettingsPane {
    SettingsRoute            route {};
    preview::SettingsPreview preview;
    preview::NetworkPreview  network;
    friend auto              operator==(const SettingsPane&, const SettingsPane&) -> bool = default;
};

auto dismiss_settings(SettingsPane state) -> SettingsPane {
    state.route = SettingsRoute::Main;
    state.preview.discard();
    state.network.discard();
    return state;
}

struct UtilityPages {
    cx::State<UtilityPage>    page;
    cx::State<SettingsPane>   settings;
    preview::EngagementHandle engagement;
    cx::State<Preferences>    preferences;
};

using OpenUtility = cx::Action<void(UtilityPage)>;

enum class LibraryCategory : unsigned
{
    Albums,
    Playlists,
    AlbumArtists,
    Artists
};

struct LibraryTab {
    LibraryCriteria criteria;
    cx::LazyState   scroll;
    vui::Serial     revision {};
};

struct LibraryFilters {
    LibraryTab values[4];

    friend auto operator==(const LibraryFilters& a, const LibraryFilters& b) -> bool {
        for (unsigned i = 0; i < 4; ++i) {
            if (a.values[i].criteria != b.values[i].criteria) return false;
        }
        return true;
    }
};

struct LibraryPageState {
    cx::State<LibraryCategory>  category;
    cx::State<AlbumLibraryMode> mode;
    cx::State<LibraryFilters>   filters;
    AlbumAppendControls         append;
};

struct SearchRequest {
    SearchCategory category { SearchCategory::Album };
    String         text;

    SearchRequest() = default;
    SearchRequest(SearchCategory category, String text)
        : category(category), text(rstd::move(text)) {}
    SearchRequest(const SearchRequest& other): SearchRequest(other.category, other.text.clone()) {}
    SearchRequest(SearchRequest&&) = default;
    auto operator=(SearchRequest other) -> SearchRequest& {
        category = other.category;
        text     = rstd::move(other.text);
        return *this;
    }
    friend auto operator==(const SearchRequest&, const SearchRequest&) -> bool = default;
};

struct SearchViewport {
    vui::TextEdit            edit;
    cx::State<SearchRequest> submitted;
    cx::LazyState            results;

    SearchViewport(vui::TextEdit edit, cx::State<SearchRequest> submitted, cx::LazyState results)
        : edit(rstd::move(edit)), submitted(submitted), results(rstd::move(results)) {}
    SearchViewport(const SearchViewport& other)
        : edit(other.edit.clone()), submitted(other.submitted), results(other.results) {}
    SearchViewport(SearchViewport&&)                    = default;
    auto operator=(SearchViewport&&) -> SearchViewport& = default;
};

auto content_width(vui::Scalar width) -> vui::Scalar {
    return rstd::cmp::max(vui::Scalar(), width - (width < 680 ? 0 : mat::navigation_rail_width()));
}

auto go_back(cx::State<Route> navigation, cx::State<preview::Playback> player, vui::Scalar width)
    -> bool {
    auto playback = vui::state::read(player.value());
    if (playback.is_err()) return false;
    if (playback->value().queue_open || playback->value().expanded) {
        (void)player.update([width](preview::Playback value) {
            if (value.queue_open)
                value.queue_open = false;
            else if (value.lyrics_open && width < lyrics_split_width)
                value.lyrics_open = false;
            else {
                value.expanded    = false;
                value.lyrics_open = false;
            }
            return value;
        });
        return true;
    }
    auto route = vui::state::read(navigation.value());
    if (! route || ! route->value().active()) return false;
    auto current = route->value();
    current.back();
    (void)navigation.set(current);
    return true;
}

void restore_focus(cx::CommittedContext& context, rstd::rc::Rc<ScreenFocus> focus,
                   ScreenPosition position) {
    auto previous = rstd::exchange(focus.get()->committed, Some(ScreenPosition(position)));
    if (! previous || *previous == position) return;

    const cx::FocusRequester* target {};
    if (position.expanded != previous->expanded)
        target = position.expanded ? &focus->back : &focus->player;
    else if (! position.expanded && position.route.details.get() != previous->route.details.get()) {
        if (position.route.page == previous->route.page && position.route.returned)
            target = &focus->media;
        else if (position.route.active())
            target = &focus->back;
    }
    if (! target) return;
    auto& session = context.session();
    auto& input   = session.input();
    (void)session.defer_idle(
        [focus, position, requester = *target, &input, revision = input.focus_revision()] {
            if (focus->committed != Some(ScreenPosition(position))) return false;
            if (input.focused() && input.focus_revision() != revision) return false;
            return requester.request_focus().is_ok();
        });
}

[[vui::compose]]
auto preview_focus_effect(rstd::rc::Rc<ScreenFocus> focus, ScreenPosition position) -> void {
    cx::on_commit([focus, position](cx::CommittedContext& context) {
        restore_focus(context, focus, position);
    });
}

struct Destination {
    Page page;
    mat::VectorIcon (*icon)();
};

constexpr Destination destinations[] {
    { Page::Home, icons::home },
    { Page::Library, icons::album },
    { Page::Search, icons::search },
};

auto icon_slot(mat::VectorIcon icon) -> mat::ButtonSlot {
    return mat::ButtonSlot { [icon](const mat::ButtonContentScope& scope) {
        return mat::symbol(icon, scope.icon_size, scope.color).unwrap();
    } };
}

[[vui::compose]]
auto page_label(Page page) -> String {
    switch (page) {
    case Page::Home: return l10n::window::home();
    case Page::Library: return l10n::window::library();
    case Page::Search: return l10n::window::search();
    }
    return "Qcm"_Str;
}

[[vui::compose]]
auto utility_buttons(OpenUtility open, bool column) -> cx::Element {
    auto buttons = cx::elements({
        mat::icon_button({
            .label = l10n::window::provider_sync(),
            .on_click =
                [open] {
                    open(UtilityPage::Sync);
                },
            .content = icon_slot(icons::sync()),
        }),
        mat::icon_button({
            .label = l10n::settings::settings(),
            .on_click =
                [open] {
                    open(UtilityPage::Settings);
                },
            .content = icon_slot(icons::settings()),
        }),
    });
    return column ? cx::column(rstd::move(buttons)) : cx::row(rstd::move(buttons));
}

[[vui::compose]]
auto navigation(Page page, cx::State<Route> route, bool compact, vui::Scalar height,
                OpenUtility open) -> cx::Element {
    Vec<cx::Element> items;
    for (const auto& destination : destinations) {
        const auto target   = destination.page;
        auto       key      = cx::Key { vui::Serial(target) };
        auto       group    = cx::group(key);
        auto       activate = mat::ClickAction { [route, target] {
            (void)route.set({ .page = target });
        } };
        auto       label    = page_label(target);
        auto icon  = icon_slot(destination.icon());
        if (compact) {
            items.push(mat::navigation_bar_item({
                                                    .label    = rstd::move(label),
                                                    .selected = target == page,
                                                    .on_click = rstd::move(activate),
                                                    .icon     = rstd::move(icon),
                                                })
                           .key(key));
        } else {
            items.push(mat::navigation_rail_item({
                                                     .label    = rstd::move(label),
                                                     .selected = target == page,
                                                     .on_click = rstd::move(activate),
                                                     .icon     = rstd::move(icon),
                                                 })
                           .key(key));
        }
    }
    if (compact) return mat::navigation_bar({ .items = rstd::move(items) });
    const auto width = mat::navigation_rail_width();
    return cx::Stack {
        mat::navigation_rail({ .items = rstd::move(items) }),
        utility_buttons(open, true)
            .align_x(vui::Alignment::Center)
            .align_y(vui::Alignment::End)
            .padding(8),
    }
        .width(width)
        .height(height);
}

auto theme_for(const Preferences& prefs) -> mat::Theme {
    const auto dark  = prefs.theme_mode == ThemeMode::Dark;
    auto       theme = dark ? mat::dark_theme() : mat::light_theme();
    const auto seed  = prefs.accent_mode == AccentMode::Custom
                           ? prefs.accent_color
                           : vui::Color { 0.11f, 0.49f, 0.61f, 1 };
    auto scheme = mat::color_scheme_from_seed(seed, { .variant = prefs.palette, .dark = dark });
    if (scheme.is_ok()) theme.colors = rstd::move(scheme).unwrap();
    return theme;
}

[[vui::compose]]
auto album_pane(preview::LibraryData library, const MediaKey& album, cx::LazyState scroll,
                cx::State<preview::Playback> player, MediaActionsHandle media, bool compact)
    -> cx::Element {
    auto data =
        cx::remember({ cx::by_identity(library), cx::Key { album.id.as_str() } }, [library, album] {
            return preview::detail(*library->album(album.id.as_str()));
        });
    const auto activate =
        cx::remember({ cx::by_identity(data), cx::StableValue { player.value().id() } },
                     [data, player]() -> ActivateAlbumTrack {
                         return [data, player](AlbumTrackSelection track) {
                             (void)player.update([&](preview::Playback value) {
                                 preview::select(value, data, track);
                                 return value;
                             });
                         };
                     });
    auto page = album_detail({
        .detail   = data,
        .scroll   = scroll,
        .activate = activate,
        .compact  = compact,
        .actions  = rstd::move(media),
    });
    return cx::provide(
        { page_context.provides(cx::StableValue { PageContext { .margins = { 4, 0, 12, 0 } } }) },
        rstd::move(page));
}

auto playback_actions(cx::State<preview::Playback> state, preview::LibraryData library)
    -> PlaybackActions {
    return {
        .control =
            [state, library](PlaybackControl command) {
                (void)state.update([command, &library](preview::Playback value) {
                    switch (command) {
                    case PlaybackControl::Expand:
                        value.expanded    = true;
                        value.lyrics_open = false;
                        break;
                    case PlaybackControl::Collapse:
                        value.expanded    = false;
                        value.lyrics_open = false;
                        break;
                    case PlaybackControl::ShowLyrics: value.lyrics_open = value.expanded; break;
                    case PlaybackControl::HideLyrics: value.lyrics_open = false; break;
                    case PlaybackControl::OpenQueue: value.queue_open = true; break;
                    case PlaybackControl::Play:
                        value.current.playing = bool(value.current.track);
                        break;
                    case PlaybackControl::Pause: value.current.playing = false; break;
                    case PlaybackControl::Previous: value.step(false); break;
                    case PlaybackControl::Next: value.step(true); break;
                    case PlaybackControl::ToggleShuffle:
                        value.current.shuffle = ! value.current.shuffle;
                        break;
                    case PlaybackControl::CycleMode:
                        value.current.mode = next_playback_mode(value.current.mode);
                        break;
                    case PlaybackControl::ClearQueue: value.clear(); break;
                    case PlaybackControl::RestartRadio:
                        preview::restart_radio(value, *library.get());
                        break;
                    }
                    return value;
                });
            },
        .seek =
            [state](SeekRequest seek) {
                (void)state.update([seek](preview::Playback value) {
                    if (value.queue.current_entry_id == Some(seek.entry_id))
                        value.current.position = seek.position;
                    return value;
                });
            },
        .set_volume =
            [state](VolumeLevel volume) {
                (void)state.update([volume](preview::Playback value) {
                    value.current.volume = volume;
                    return value;
                });
            },
        .select_entry =
            [state](QueueEntryId id) {
                (void)state.update([id](preview::Playback value) {
                    value.select(id, true);
                    return value;
                });
            },
        .remove_entry =
            [state](QueueEntryId id) {
                (void)state.update([id](preview::Playback value) {
                    value.remove(id);
                    return value;
                });
            },
        .move_entry =
            [state](MoveQueueEntry move) {
                (void)state.update([move](preview::Playback value) {
                    value.move(move.entry_id, move.before);
                    return value;
                });
            },
    };
}

auto media_write_error(preview::MediaWriteError error, l10n::playback::Messages messages)
    -> String {
    return error == preview::MediaWriteError::AlreadyInPlaylist ? messages.already_in_playlist()
                                                                : messages.could_not_save_change();
}

auto media_snapshot(const preview::Library& library, const preview::Playback& playback,
                    const preview::MediaWrites& writes, const MediaKey& key, const MediaKey* source,
                    l10n::playback::Messages messages) -> Option<MediaActionsSnapshot> {
    String label;
    if (key.kind == MediaKind::Album) {
        const auto* album = library.album(key.id.as_str());
        if (! album) return None();
        label = String::make(album->title.as_str());
    } else if (key.kind == MediaKind::Song) {
        const auto tracks = writes.edits.tracks(library, key, source);
        if (! tracks) return None();
        label = String::make((*tracks.get())[usize()].title.as_str());
    } else if (key.kind == MediaKind::Playlist) {
        const auto playlist = writes.edits.collection(library, key);
        if (! playlist) return None();
        label = String::make(playlist->heading.title.as_str());
    } else {
        return None();
    }

    MediaActionsSnapshot snapshot { .subject = key, .label = rstd::move(label) };
    snapshot.comments = { .visible = true, .enabled = true };
    if (key.kind == MediaKind::Playlist) return Some(rstd::move(snapshot));
    if (key.kind == MediaKind::Song) {
        auto& play_next   = snapshot.play_next;
        play_next.visible = true;
        if (! playback.queue.connected)
            play_next.disabled_reason = MediaActionDisabledReason::PlayerUnavailable;
        else if (playback.queue.radio)
            play_next.disabled_reason = MediaActionDisabledReason::UnavailableInRadio;
        else if (playback.current.track && key.numeric_id() == Some(playback.current.track->song_id))
            play_next.disabled_reason = MediaActionDisabledReason::AlreadyPlaying;
        else
            play_next.enabled = true;
    }
    snapshot.collected               = writes.edits.favorite(key);
    snapshot.add_to_playlist.visible = true;
    snapshot.collection.visible      = true;
    const bool pending               = writes.status == preview::MediaWriteStatus::Pending;
    snapshot.add_to_playlist.enabled = ! pending && ! library.playlists->is_empty();
    snapshot.collection.enabled      = ! pending;
    if (pending) {
        snapshot.add_to_playlist.disabled_reason = MediaActionDisabledReason::AnotherChangePending;
        snapshot.collection.disabled_reason      = MediaActionDisabledReason::AnotherChangePending;
    } else if (! snapshot.add_to_playlist.enabled) {
        snapshot.add_to_playlist.disabled_reason = MediaActionDisabledReason::NoEditablePlaylists;
    }
    if (! writes.request || writes.request->subject != key) return Some(rstd::move(snapshot));
    const auto& request = *writes.request.get();
    auto&       option  = request.playlist ? snapshot.add_to_playlist : snapshot.collection;
    switch (writes.status) {
    case preview::MediaWriteStatus::Idle: break;
    case preview::MediaWriteStatus::Pending:
        option.state   = MediaActionState::Pending;
        option.message_kind = MediaActionMessage::Saving;
        break;
    case preview::MediaWriteStatus::Succeeded:
        option.state   = MediaActionState::Succeeded;
        option.message_kind = request.playlist   ? MediaActionMessage::AddedToPlaylist
                              : request.favorite ? MediaActionMessage::AddedToFavorites
                                                 : MediaActionMessage::RemovedFromFavorites;
        break;
    case preview::MediaWriteStatus::Failed:
        option.state   = MediaActionState::Failed;
        option.message = media_write_error(writes.error, messages);
        break;
    }
    return Some(rstd::move(snapshot));
}

auto dispatch_media(preview::LibraryData library, cx::State<preview::Playback> player,
                    preview::MediaWriterHandle writer, l10n::playback::Messages messages)
    -> DispatchMediaAction {
    return [library, player, writer, messages](MediaActionCommand command) mutable {
        const auto writes = vui::state::read(writer->value());
        if (! writes) return;
        const auto* source = command.source ? &*command.source : nullptr;
        auto        tracks = writes->value().edits.tracks(*library.get(), command.subject, source);
        switch (command.kind) {
        case MediaActionKind::PlayNext:
            if (command.subject.kind != MediaKind::Song || ! tracks) return;
            (void)player.update([&](preview::Playback value) {
                value.play_next((*tracks.get())[usize()]);
                return value;
            });
            break;
        case MediaActionKind::AddToPlaylist:
            if (! command.playlist) return;
            writer.get()->submit(
                { rstd::move(command.subject), rstd::move(command.playlist), rstd::move(tracks) },
                [success = rstd::move(command.on_success),
                 failure = rstd::move(command.on_error),
                 messages](preview::MediaWriteError error) {
                    if (error == preview::MediaWriteError::None) {
                        if (success) (*success)();
                    } else if (failure) {
                        (*failure)(media_write_error(error, messages));
                    }
                });
            break;
        case MediaActionKind::SetCollected:
            writer.get()->submit(
                { rstd::move(command.subject), {}, rstd::move(tracks), command.collected });
            break;
        case MediaActionKind::Play:
        case MediaActionKind::Delete:
        case MediaActionKind::CopyTitle:
        case MediaActionKind::CopyArtists:
        case MediaActionKind::CopyAlbum:
        case MediaActionKind::CopySongInformation:
        case MediaActionKind::CopyLink: break;
        }
    };
}

constexpr PlaybackIcons playback_icons {
    .play         = icons::play_arrow,
    .pause        = icons::pause,
    .previous     = icons::skip_previous,
    .next         = icons::skip_next,
    .queue        = icons::queue_music,
    .collapse     = icons::expand_more,
    .track        = icons::music_note,
    .current      = icons::equalizer,
    .remove       = icons::remove,
    .clear        = icons::clear_all,
    .restart      = icons::refresh,
    .mute         = icons::volume_off,
    .volume_down  = icons::volume_down,
    .volume_up    = icons::volume_up,
    .sequential   = icons::trending_flat,
    .repeat_queue = icons::repeat,
    .repeat_track = icons::repeat_one,
    .shuffle      = icons::shuffle,
    .drag_handle  = icons::drag_handle,
};

struct LibraryRows {
    AlbumLibraryData albums;
    BrowseRows       collections;
};

auto library_rows(const preview::Library& data, LibraryCategory current,
                  const LibraryCriteria& criteria) -> LibraryRows {
    switch (current) {
    case LibraryCategory::Albums: return { .albums = preview::library_rows(data.albums, criteria) };
    case LibraryCategory::Playlists:
        return { .collections = preview::library_rows(data.playlists, criteria) };
    case LibraryCategory::AlbumArtists:
        return { .collections = preview::library_rows(data.album_artists, criteria) };
    case LibraryCategory::Artists:
        return { .collections = preview::library_rows(data.artists, criteria) };
    }
    return {};
}

[[vui::compose]]
auto library_tabs(cx::State<LibraryCategory> category, LibraryCategory current, vui::Scalar width)
    -> cx::Element {
    String            labels[] { l10n::window::albums(),
                                 l10n::window::playlists(),
                                 l10n::window::album_artists(),
                                 l10n::window::artists() };
    Vec<mat::TabItem> tabs;
    for (vui::Index i = 0; i < 4; ++i) {
        const auto next = LibraryCategory(i);
        tabs.push({ .key       = cx::Key { vui::Serial(i) },
                    .label     = rstd::move(labels[i]),
                    .activated = [category, next] {
                        (void)category.set(next);
                    } });
    }
    return width < 480 ? mat::secondary_scrollable_tab_row({
                             .selected_index = vui::Index(current),
                             .items          = rstd::move(tabs),
                             .options        = { .edge_padding = 8, .min_tab_width = 80 },
                         })
                       : mat::secondary_tab_row({
                             .selected_index = vui::Index(current),
                             .items          = rstd::move(tabs),
                         });
}

[[vui::compose]]
auto remember_library_rows(preview::LibraryData data, LibraryCategory current,
                           const LibraryCriteria& criteria) -> LibraryRows {
    return cx::remember({ cx::by_identity(data),
                          current,
                          criteria.sort,
                          criteria.ascending,
                          cx::Key { criteria.filter.as_str() } },
                        [data, current, criteria] {
                            return library_rows(*data.get(), current, criteria);
                        });
}

struct PreviewLibrarySelection {
    LibraryCategory category;
    LibraryTab      tab;
    LibraryRows     rows;
};

[[vui::compose]]
auto preview_library_content(const PreviewLibrarySelection& selection,
                             const LibraryPageState& state, ActivateMedia activate,
                             MediaFocusTarget focus, vui::Size size) -> cx::Element {
    const auto& [category, tab, rows] = selection;
    if (category != LibraryCategory::Albums)
        return collection_list(rows.collections, activate, size, tab.scroll, focus);
    AlbumLibraryOptions options;
    options.mode  = state.mode.get();
    options.focus = focus;
    options.footer =
        tab.criteria.filter.is_empty() ? cx::read(state.append.status) : AlbumLibraryFooter::None;
    options.retry = state.append.retry;
    const auto open =
        cx::remember({ activate }, [activate]() -> OpenAlbum {
            return [activate](String id) {
                activate({ { MediaKind::Album, id.as_str() } });
            };
        });
    return album_library(
        rows.albums, tab.scroll, open, options, [mode = state.mode](AlbumLibraryMode next) {
            (void)mode.set(next);
        });
}

auto change_library_criteria(cx::State<LibraryFilters> filters, unsigned slot)
    -> ChangeLibraryCriteria {
    return
        [filters, slot](LibraryCriteria next) {
            (void)filters.update([&](LibraryFilters values) {
                auto& tab = values.values[slot];
                if (tab.criteria != next) tab = { rstd::move(next), {}, tab.revision + 1 };
                return values;
            });
        };
}

[[vui::compose]]
auto library_pane(preview::LibraryData data, vui::Size viewport, LibraryPageState state,
                  ActivateMedia activate, MediaFocusTarget focus) -> cx::Element {
    const auto            current        = state.category.get();
    constexpr vui::Scalar tab_height     = 48;
    constexpr vui::Scalar toolbar_height = 48;
    auto                  strip          = library_tabs(state.category, current, viewport.width);
    const auto            height =
        rstd::cmp::max(vui::Scalar(0), viewport.height - tab_height - toolbar_height);
    const auto  slot     = unsigned(current);
    const auto  settings = cx::snapshot(state.filters);
    const auto& tab      = settings.value().values[slot];
    const auto& criteria = tab.criteria;
    const auto  rows     = remember_library_rows(data, current, criteria);
    auto        content  = preview_library_content(
        { current, tab, rows }, state, activate, focus, { viewport.width, height });
    content = rstd::move(content).key(
        cx::Key { rstd::format("library-{}-{}", slot, tab.revision).as_str() });
    return library_tools(
        criteria,
        change_library_criteria(state.filters, slot),
        viewport.width,
        [strip = rstd::move(strip), content = rstd::move(content), viewport, height](
            cx::Element toolbar) {
            return cx::Column {
                cx::Element(strip).style(
                    vui::NodeStyleBuilder {}.width(viewport.width).height(tab_height).build()),
                rstd::move(toolbar).style(
                    vui::NodeStyleBuilder {}.width(viewport.width).height(toolbar_height).build()),
                cx::Element(content).style(
                    vui::NodeStyleBuilder {}.width(viewport.width).height(height).build())
            };
        });
}

[[vui::compose]]
auto preview_settings_popup(vui::Size size, const UtilityPages& utilities, mat::ClickAction close)
    -> PagePopupArgs {
    const auto settings = utilities.settings.get();
    auto       send     = SettingsActions { [state = utilities.settings](SettingsCommand command) {
        (void)state.update([command](SettingsPane value) {
            if (auto next = value.preview.dispatch(value.route, command)) value.route = *next;
            return value;
        });
    } };
    const auto    pane = page_popup_size(size, settings_panel_width, 580);
    const auto    area = page_popup_content(pane);
    PagePopupArgs popup {
        .window     = size,
        .pane       = pane,
        .back_label = l10n::settings::back_from_settings(),
        .back       = settings_back_action(settings.route, send, close),
        .dismiss    = close,
    };
    if (settings.route == SettingsRoute::Network) {
        auto network = NetworkActions { [state = utilities.settings](NetworkCommand command) {
            (void)state.update([command](SettingsPane value) {
                if (value.route == SettingsRoute::Network)
                    value.network.dispatch(command, value.preview.snapshot());
                return value;
            });
        } };
        popup.title  = network_settings_title(settings.network);
        popup.back   = network_settings_back_action(settings.network, network, popup.back);
        popup.content =
            network_settings_view(settings.network, settings.preview.snapshot(), network, area);
        popup.actions = [preview = settings.network, network](const mat::ButtonContentScope&) {
            return network_settings_actions(preview, network);
        };
        return popup;
    }
    popup.title = settings_title(settings.route);
    if (is_settings_category(settings.route)) {
        const auto prefs = utilities.preferences.get();
        auto       apply = PreferencesActions { [utilities](PreferencesCommand command) {
            const auto page  = vui::state::read(utilities.page.value());
            const auto route = vui::state::read(utilities.settings.value());
            if (! page || page->value() != UtilityPage::Settings || ! route) return;
            (void)utilities.preferences.update([&](Preferences value) {
                (void)apply_preferences(value, route->value().route, command);
                return value;
            });
        } };
        popup.content    = preferences_view({
            .route    = settings.route,
            .model    = prefs,
            .send     = apply,
            .viewport = area,
        });
    } else {
        popup.content = settings_view(
            settings.route, settings.preview.snapshot(), settings.preview.draft(), send, area);
        popup.actions = [route = settings.route, send](const mat::ButtonContentScope&) {
            return settings_actions(route, send);
        };
    }
    return popup;
}

[[vui::compose]]
auto utility_popup(vui::Size size, UtilityPages utilities) -> cx::Element {
    const auto engagement = cx::read(utilities.engagement->value());
    if (engagement.comments) {
        auto close = mat::ClickAction { [state = utilities.engagement]() mutable {
            state.get()->close();
        } };
        const auto pane = page_popup_size(size, 600, 500);
        return page_popup({
                              .window     = size,
                              .pane       = pane,
                              .title      = l10n::window::comments(),
                              .back_label = l10n::window::back_from_comments(),
                              .back       = close,
                              .dismiss    = close,
                              .content    = comments_content(
                                  preview::comments_snapshot(*engagement.comments.get()),
                                  [state = utilities.engagement]() mutable {
                                      state.get()->retry();
                                  },
                                  page_popup_content(pane)),
                          })
            .key(cx::Key { "comments-popup"_str });
    }
    const auto page = utilities.page.get();
    if (page == UtilityPage::Closed) return {};
    auto close = mat::ClickAction { [utilities] {
        (void)utilities.settings.update(dismiss_settings);
        (void)utilities.page.set(UtilityPage::Closed);
    } };
    if (page == UtilityPage::Sync) {
        const auto snapshot = utilities.settings.get().preview.snapshot();
        const auto pane     = page_popup_size(size, 400, 460);
        return page_popup({
                              .window     = size,
                              .pane       = pane,
                              .title      = l10n::window::provider(),
                              .back_label = l10n::window::back_from_provider_sync(),
                              .back       = close,
                              .dismiss    = close,
                              .content    = sync_content(
                                  preview::sync_snapshot(*snapshot.get(), engagement.sync),
                                  [state = utilities.engagement](ProviderSyncId id) mutable {
                                      state.get()->sync(id.value);
                                  },
                                  page_popup_content(pane)),
                          })
            .key(cx::Key { "sync-popup"_str });
    }
    return page_popup(preview_settings_popup(size, utilities, close))
        .key(cx::Key { "settings-popup"_str });
}

struct PreviewState {
    cx::State<Route>             route;
    cx::State<preview::Playback> player;
    preview::LibraryData         library;
    LibraryPageState             library_page;
    cx::LazyState                home_scroll;
    SearchViewport               search;
    rstd::rc::Rc<ScreenFocus>    focus;
    UtilityPages                 utilities;
};

[[vui::compose]]
auto remember_preview_state(AlbumAppendControls append, preview::LibraryData library,
                            preview::EngagementHandle engagement) -> PreviewState {
    auto       preferences  = cx::state(Preferences {});
    auto       route        = cx::state(Route {});
    auto       player       = cx::state(preview::playback());
    auto       utility_page = cx::state(UtilityPage::Closed);
    auto       settings     = cx::state(SettingsPane {});
    auto       category     = cx::state(LibraryCategory::Albums);
    auto       library_mode = cx::state(AlbumLibraryMode::Grid);
    auto       filters      = cx::state(LibraryFilters {});
    auto       submitted    = cx::state(SearchRequest {});
    auto       query        = cx::remember([] {
        return vui::TextEdit::create(""_str).unwrap();
    });
    const auto criteria     = submitted.get();
    auto results     = cx::remember({ criteria.category, cx::Key { criteria.text.as_str() } }, [] {
        return cx::LazyState {};
    });
    auto home_scroll = cx::remember_lazy_state();
    auto focus       = cx::remember([] {
        return rstd::rc::make_rc<ScreenFocus>();
    });
    return {
        .route        = route,
        .player       = player,
        .library      = rstd::move(library),
        .library_page = { category, library_mode, filters, rstd::move(append) },
        .home_scroll  = rstd::move(home_scroll),
        .search       = { rstd::move(query), submitted, results },
        .focus        = rstd::move(focus),
        .utilities    = { utility_page, settings, rstd::move(engagement), preferences },
    };
}

[[vui::compose]]
auto preview_connection_effect(ConnectionPhase phase, cx::State<preview::Playback> player,
                               UtilityPages utilities) -> void {
    cx::on_change({ phase }, [phase, player, utilities]() mutable {
        if (phase == ConnectionPhase::Ready) return;
        (void)utilities.page.set(UtilityPage::Closed);
        (void)utilities.settings.update(dismiss_settings);
        (void)player.update([](preview::Playback playback) {
            playback.queue_open = false;
            return playback;
        });
        utilities.engagement.get()->close();
    });
}

[[vui::compose]]
auto preview_navigation_effect(cx::State<Route> route, cx::State<preview::Playback> player,
                               vui::state::Value<vui::Size> viewport,
                               preview::ConnectionHandle    connection) -> void {
    auto navigate =
        cx::remember_action([route, player, viewport, connection](vui::EventRouter&      router,
                                                                  const vui::InputEvent& event) {
            if (event.type == vui::EventType::KeyDown && event.key == vui::Key::Escape &&
                ! event.repeat) {
                const auto phase = vui::state::read(connection->value());
                if (auto size = vui::state::read(viewport);
                    size && phase && phase->value() == ConnectionPhase::Ready &&
                    go_back(route, player, content_width(size->value().width)))
                    return;
            }
            vui::TabNavigation {}(router, event);
        });
    cx::effect({}, [navigate](cx::CommittedContext& committed) {
        auto& input = committed.session().input();
        input.set_navigation(navigate);
        return cx::EffectLease([&input] {
            input.set_navigation(vui::TabNavigation {});
        });
    });
}

struct PreviewSnapshot {
    Preferences         prefs;
    Route               route;
    preview::Playback   playback;
    preview::MediaEdits edits;
};

struct PreviewLayout {
    vui::Size   viewport;
    vui::Scalar player_height;
    bool        compact, show_bar, lyrics_only;
};

auto preview_layout(vui::Size size, const PreviewSnapshot& snapshot) -> PreviewLayout {
    const auto        compact       = size.width < 680;
    const auto        width         = content_width(size.width);
    const auto&       playback      = snapshot.playback;
    const auto        show_bar      = compact && ! snapshot.route.active() && ! playback.expanded;
    const auto        nav_height    = show_bar ? mat::navigation_bar_height() : 0;
    const vui::Scalar player_height = playback.expanded ? 0 : (width >= 650 ? 104 : 72);
    const auto        height = rstd::cmp::max(vui::Scalar(0),
                                              size.height - mat::top_app_bar_collapsed_height() -
                                                  nav_height - player_height);
    return {
        .viewport      = { width, height },
        .player_height = player_height,
        .compact       = compact,
        .show_bar      = show_bar,
        .lyrics_only   = playback.expanded && playback.lyrics_open && width < lyrics_split_width,
    };
}

[[vui::compose]]
auto preview_app_bar(const PreviewState& state, const PreviewSnapshot& snapshot, PreviewLayout area,
                     CollectionData collection, MediaActionsHandle media, OpenUtility open_utility)
    -> cx::Element {
    const auto*        active   = snapshot.route.active();
    const auto&        playback = snapshot.playback;
    mat::TopAppBarArgs bar;
    bar.title = page_label(snapshot.route.page);
    if (active || playback.expanded) {
        if (playback.expanded)
            bar.title = area.lyrics_only ? l10n::window::lyrics() : l10n::window::now_playing();
        else if (collection)
            bar.title = String::make(collection->heading.title.as_str());
        else if (auto* album = state.library->album(active->origin.key.id.as_str()))
            bar.title = String::make(album->title.as_str());
        bar.navigation = [navigation_state = state.route,
                          player           = state.player,
                          width            = area.viewport.width,
                          back             = state.focus->back] {
            return cx::focus_requester(mat::icon_button({
                                           .label = l10n::window::back(),
                                           .on_click =
                                               [navigation_state, player, width] {
                                                   (void)go_back(navigation_state, player, width);
                                               },
                                           .content = icon_slot(icons::arrow_back()),
                                       }),
                                       back);
        };
    }
    auto album_actions = ! playback.expanded && active &&
                                 (active->origin.key.kind == MediaKind::Album ||
                                  active->origin.key.kind == MediaKind::Playlist)
                             ? Some(MediaKey(active->origin.key))
                             : None<MediaKey>();
    bar.actions        = [dark          = snapshot.prefs.theme_mode == ThemeMode::Dark,
                          preferences   = state.utilities.preferences,
                          album_actions = rstd::move(album_actions),
                          media,
                          compact = area.compact,
                          open_utility,
                          title = bar.title.clone()] {
        Vec<cx::Element> actions;
        if (compact && ! album_actions) actions.push(utility_buttons(open_utility, false));
        if (album_actions)
            actions.push(media_actions_button(*media.get(), *album_actions, title.as_str()));
        actions.push(mat::icon_button({
            .label = dark ? l10n::window::light_theme() : l10n::window::dark_theme(),
            .on_click =
                [dark, preferences] {
                    (void)preferences.update([dark](Preferences value) {
                        value.theme_mode = dark ? ThemeMode::Light : ThemeMode::Dark;
                        return value;
                    });
                },
            .content = icon_slot(dark ? icons::light_mode() : icons::dark_mode()),
        }));
        return cx::row(rstd::move(actions));
    };
    return mat::top_app_bar(rstd::move(bar));
}

[[vui::compose]]
auto preview_playback_options(PreviewLayout area, const preview::Playback& playback,
                              MediaActionsHandle media, OpenMediaComments open_comments,
                              cx::FocusRequester restore) -> PlaybackViewOptions {
    PlaybackViewOptions play_options;
    play_options.width       = area.viewport.width;
    play_options.height      = area.viewport.height;
    play_options.icons       = playback_icons;
    play_options.lyrics_icon = icons::lyrics;
    play_options.lyrics_only = area.lyrics_only;
    const auto song          = playback.current.track ? playback.current.track->song_id : i64();
    if (playback.expanded)
        play_options.lyrics = cx::remember({ song }, [song] {
            return preview::lyrics(song);
        });
    if (playback.expanded && song > i64()) {
        play_options.detail_actions =
            [track = playback.current.track, media, open_comments, restore] {
                const MediaKey key { MediaKind::Song, track->song_id };
                auto           comment = mat::icon_button({
                    .label = l10n::window::comments(),
                    .on_click =
                        [key, track, open_comments, restore] {
                            (void)restore.request_focus();
                            open_comments(key, String::make(track->title.as_str()), restore);
                        },
                    .content = icon_slot(icons::comment()),
                });
                return cx::Row { cx::focus_requester(rstd::move(comment), restore),
                                 media_actions_button(*media.get(), key, track->title.as_str()) }
                    .align_x(vui::Alignment::Center);
            };
    }
    return play_options;
}

struct BrowseActions {
    ActivateMedia play, activate;
};

[[vui::compose]]
auto remember_browse_actions(const PreviewState& state, const PreviewSnapshot& snapshot)
    -> BrowseActions {
    const auto& library = state.library;
    const auto& player  = state.player;
    const auto& route   = snapshot.route;
    const auto& edits   = snapshot.edits;
    return cx::remember(
        { cx::by_identity(library),
          cx::StableValue { route },
          cx::by_identity(edits.playlists),
          cx::by_identity(edits.favorites),
          cx::StableValue { player.value().id() },
          cx::StableValue { state.route.value().id() } },
        [&] {
            const ActivateMedia play = [library, player, route, edits](MediaActivation item) {
                const auto* context = route.active();
                (void)player.update([&](preview::Playback value) {
                    preview::play(value,
                                  *library.get(),
                                  item.key,
                                  context ? &context->origin.key : nullptr,
                                  &edits);
                    return value;
                });
            };
            const ActivateMedia activate =
                [library, navigation_state = state.route, play](MediaActivation item) {
                    const auto kind = item.key.kind;
                    if (kind == MediaKind::Song) {
                        play(rstd::move(item));
                        return;
                    }
                    if (kind == MediaKind::Album ? ! library->album(item.key.id.as_str())
                                                 : ! library->collection(item.key))
                        return;
                    (void)navigation_state.update([&](Route value) {
                        value.open(rstd::move(item));
                        return value;
                    });
                };
            return BrowseActions { play, activate };
        });
}

[[vui::compose]]
auto browse_page(const PreviewState& state, const PreviewSnapshot& snapshot, vui::Size viewport,
                 CollectionData collection, MediaActionsHandle media) -> cx::Element {
    const auto& route           = snapshot.route;
    const auto* active          = route.active();
    const auto& playback        = snapshot.playback;
    const auto& library         = state.library;
    const auto& player          = state.player;
    const auto [play, activate] = remember_browse_actions(state, snapshot);
    const auto media_focus      = cx::remember({ cx::by_identity(route.returned) }, [&] {
        if (! route.returned) return MediaFocusTarget {};
        return rstd::rc::make_rc<MediaFocus>(MediaFocus { *route.returned, state.focus->media })
            .to_const();
    });
    if (collection)
        return collection_detail(
            collection, activate, viewport, active->scroll, media_focus, media);
    if (active) {
        const bool compact = mat::adaptive::window_width_size_class(viewport.width) ==
                             mat::adaptive::WindowWidthSizeClass::Compact;
        return album_pane(library, active->origin.key, active->scroll, player, media, compact);
    }
    if (route.page == Page::Library)
        return library_pane(library, viewport, state.library_page, activate, media_focus);
    if (route.page == Page::Search) {
        const auto& search    = state.search;
        const auto  submitted = search.submitted.get();
        return search_page({
            .data      = { library->albums, library->songs, library->artists },
            .edit      = search.edit.clone(),
            .submitted = submitted.text.clone(),
            .category  = submitted.category,
            .submit =
                [edit = search.edit.clone(), state = search.submitted](SearchCategory category) {
                    if (auto current = edit.state())
                        (void)state.set(
                            { category, String::make(current->text.text()->trim_ascii()) });
                },
            .activate = activate,
            .viewport = viewport,
            .scroll   = search.results,
            .focus    = media_focus,
        });
    }
    return home_page({
        .home     = library->home,
        .open     = activate,
        .play     = play,
        .viewport = viewport,
        .scroll   = state.home_scroll,
        .focus    = media_focus,
        .radio    = { playback.radio ? Some(RadioKind(playback.radio->kind)) : None<RadioKind>(),
                      playback.current.track && playback.current.track->song_id > i64() },
        .activate_radio = cx::remember_action([player, library](RadioKind kind) {
            (void)player.update([&](preview::Playback value) {
                preview::start_radio(value, *library.get(), kind);
                return value;
            });
        }),
    });
}

[[vui::compose]]
auto preview_queue(vui::Size size, const QueueSnapshot& queue, cx::State<preview::Playback> player,
                   PlaybackActions actions, cx::LazyState queue_scroll) -> cx::Element {
    const auto pane  = page_popup_size(size, 400, 480);
    const auto inner = page_popup_content(pane);
    auto       close = mat::ClickAction { [player] {
        (void)player.update([](preview::Playback value) {
            value.queue_open = false;
            return value;
        });
    } };
    auto title =
        queue.title.is_empty() ? l10n::window::queue() : String::make(queue.title.as_str());
    return page_popup({
                          .window     = size,
                          .pane       = pane,
                          .title      = rstd::move(title),
                          .back_label = l10n::window::back_from_queue(),
                          .back       = close,
                          .dismiss    = close,
                          .content = play_queue(queue,
                                                actions,
                                                { inner.width,
                                                  rstd::cmp::max(vui::Scalar(0), inner.height - 16),
                                                  queue_scroll,
                                                  playback_icons }),
                          .actions =
                              [snapshot = queue, actions](const mat::ButtonContentScope&) {
                                  return play_queue_actions(snapshot, actions, playback_icons);
                              },
                      })
        .key(cx::Key { "queue-popup"_str });
}

[[vui::compose]]
auto shell(vui::Size size, const PreviewState& state, const PreviewSnapshot& snapshot,
           MediaActionsHandle media, OpenMediaComments open_comments) -> cx::Element {
    const auto     theme    = mat::current_theme();
    const auto     area     = preview_layout(size, snapshot);
    const auto     width    = area.viewport.width;
    const auto&    playback = snapshot.playback;
    const auto*    active   = snapshot.route.active();
    CollectionData collection;
    if (active && active->origin.key.kind != MediaKind::Album)
        collection = snapshot.edits.collection(*state.library.get(), active->origin.key);
    auto open_utility = OpenUtility { [page = state.utilities.page](UtilityPage next) {
        (void)page.set(next);
    } };
    const auto actions      = cx::remember(
        { cx::by_identity(state.library), cx::StableValue { state.player.value().id() } }, [&] {
            return playback_actions(state.player, state.library);
        });
    const auto play_options =
        preview_playback_options(area, playback, media, open_comments, state.focus->comments);
    auto playing            = playback.snapshot();
    playing.random_playback = snapshot.prefs.random_playback;
    auto content            = playback.expanded
                                  ? now_playing_page(playing, actions, play_options)
                                  : browse_page(state, snapshot, area.viewport, collection, media);
    content                 = rstd::move(content).style(
        vui::NodeStyleBuilder {}.width(width).height(area.viewport.height).build());
    Vec<cx::Element> body;
    body.push(preview_app_bar(state, snapshot, area, collection, media, open_utility));
    body.push(rstd::move(content));
    if (! playback.expanded) {
        auto mini =
            mini_play_bar(playing, actions, play_options)
                .style(vui::NodeStyleBuilder {}.width(width).height(area.player_height).build());
        body.push(cx::focus_requester(cx::focus_group(rstd::move(mini)), state.focus->player));
    }
    auto nav =
        navigation(snapshot.route.page, state.route, area.compact, size.height, open_utility);
    if (area.show_bar) body.push(rstd::move(nav));
    auto             pane = cx::column(rstd::move(body)).width(width).height(size.height);
    Vec<cx::Element> window_row;
    if (! area.compact) window_row.push(rstd::move(nav).key(cx::Key { "navigation-rail"_str }));
    window_row.push(rstd::move(pane).key(cx::Key { "main-pane"_str }));
    auto             layout       = cx::row(rstd::move(window_row));
    auto             queue_scroll = cx::remember_lazy_state();
    Vec<cx::Element> overlays;
    overlays.push(utility_popup(size, state.utilities));
    if (playback.queue_open)
        overlays.push(preview_queue(size, playback.queue, state.player, actions, queue_scroll));
    preview_focus_effect(state.focus, { snapshot.route, playback.expanded });
    return cx::window_popup_host(
        rstd::move(layout).width(size.width).height(size.height).background(theme.colors.surface),
        rstd::move(overlays));
}

[[vui::compose]]
auto preview_body(vui::Size size, const PreviewState& state, const Preferences& prefs,
                  ConnectionPhase phase, preview::ConnectionHandle connection,
                  preview::MediaWriterHandle writer) -> cx::Element {
    const auto& utilities = state.utilities;
    const auto& library   = state.library;
    const auto& player    = state.player;
    if (phase != ConnectionPhase::Ready) {
        auto offline = connection_page(
                           phase,
                           size,
                           [connection]() mutable {
                               connection.get()->retry();
                           },
                           [page = utilities.page] {
                               (void)page.set(UtilityPage::Settings);
                           })
                           .width(size.width)
                           .height(size.height)
                           .background(mat::current_theme().colors.surface);
        return cx::window_popup_host(rstd::move(offline), { utility_popup(size, utilities) });
    }
    const auto writes   = cx::read(writer->value());
    const auto playback = player.get();
    const auto page     = state.route.get();
    auto       open_comments =
        OpenMediaComments { [engagement = utilities.engagement](
                                MediaKey key, String title, cx::FocusRequester focus) mutable {
            engagement.get()->open(rstd::move(key), rstd::move(title), rstd::move(focus));
        } };
    const auto messages = l10n::playback::messages();
    return media_actions_host({
        .read =
            [library, writes, playback, page, messages](const MediaKey& key) {
                const auto* active = page.active();
                return media_snapshot(*library.get(),
                                      playback,
                                      writes,
                                      key,
                                      active ? &active->origin.key : nullptr,
                                      messages);
            },
        .dispatch  = dispatch_media(library, player, writer, messages),
        .comments  = open_comments,
        .playlists = library->playlists,
        .body =
            [size,
             state,
             open_comments,
             snapshot = PreviewSnapshot { prefs, page, playback, writes.edits }](
                MediaActionsHandle media) {
                return shell(size, state, snapshot, rstd::move(media), open_comments);
            },
    });
}
} // namespace

auto screen(PreviewScreenArgs args) -> cx::Element {
    const auto size  = cx::read(args.viewport);
    const auto state = remember_preview_state(
        rstd::move(args.append), rstd::move(args.library), rstd::move(args.engagement));
    const auto prefs = state.utilities.preferences.get();
    const auto phase = cx::read(args.connection->value());
    preview_connection_effect(phase, state.player, state.utilities);
    preview_navigation_effect(state.route, state.player, args.viewport, args.connection);
    auto content = mat::with_theme({
        .theme = theme_for(prefs),
        .content =
            [title_bar = args.title_bar,
             size,
             state,
             prefs,
             phase,
             connection = args.connection,
             writer     = args.writer] {
                return window_frame(title_bar,
                                    size,
                                    preview_body(size, state, prefs, phase, connection, writer)
                                        .key(cx::Key { "preview-body"_str }));
            },
    });
    return cx::with_locale(ui_locale(prefs.language), rstd::move(content));
}
} // namespace qcm::vui_ui
