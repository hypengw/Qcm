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

struct Destination {
    Page     page;
    String (*label)();
    mat::VectorIcon (*icon)();
};

constexpr Destination destinations[] {
    { Page::Home, l10n::window::home, icons::home },
    { Page::Library, l10n::window::library, icons::album },
    { Page::Search, l10n::window::search, icons::search },
};

auto icon_slot(mat::VectorIcon icon) -> mat::ButtonSlot {
    return mat::ButtonSlot { [icon](const mat::ButtonContentScope& scope) {
        return mat::symbol(icon, scope.icon_size, scope.color).unwrap();
    } };
}

auto page_label(Page page) -> String {
    for (const auto& destination : destinations)
        if (destination.page == page) return destination.label();
    return "Qcm"_Str;
}

[[vui::compose]]
auto utility_buttons(OpenUtility open, bool column) -> cx::Element {
    auto buttons = cx::elements({
        mat::icon_button(
            l10n::window::provider_sync(), icon_slot(icons::sync()), mat::ClickAction { [open] {
                open(UtilityPage::Sync);
            } }),
        mat::icon_button(
            l10n::settings::settings(), icon_slot(icons::settings()), mat::ClickAction { [open] {
                open(UtilityPage::Settings);
            } }),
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
        auto       label    = destination.label();
        auto icon  = icon_slot(destination.icon());
        if (compact) {
            items.push(
                mat::navigation_bar_item(
                    rstd::move(label), rstd::move(icon), target == page, rstd::move(activate))
                    .key(key));
        } else {
            items.push(
                mat::navigation_rail_item(
                    rstd::move(label), rstd::move(icon), target == page, rstd::move(activate))
                    .key(key));
        }
    }
    if (compact) return mat::navigation_bar(rstd::move(items));
    const auto width = mat::navigation_rail_width();
    return cx::Stack {
        mat::navigation_rail(rstd::move(items)),
        utility_buttons(open, true)
            .style(vui::NodeStyleBuilder {}
                       .horizontal(vui::Alignment::Center)
                       .vertical(vui::Alignment::End)
                       .padding(8)
                       .build()),
    }
        .style(vui::NodeStyleBuilder {}.width(width).height(height).build());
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
    auto detail = cx::remember<AlbumDetailData>(
        cx::EffectKeys { cx::Key { album.id.as_str() } }, [library, album] {
            return preview::detail(*library->album(album.id.as_str()));
        });
    auto data = *cx::require(detail.get());
    auto page = album_detail(data,
                             scroll,
                             Some(ActivateAlbumTrack { [data, player](AlbumTrackSelection track) {
                                 (void)player.update([&](preview::Playback value) {
                                     preview::select(value, data, track);
                                     return value;
                                 });
                             } }),
                             compact,
                             rstd::move(media));
    return cx::provide(
        { page_context.provides(cx::StableValue { PageContext { .base_margins = { 4, 0, 12, 0 } } }) },
        rstd::move(page));
}

auto playback_actions(cx::State<preview::Playback> state, preview::LibraryData library)
    -> PlaybackActions {
    PlaybackActions actions;
    actions.control =
        Some(cx::Action<void(PlaybackControl)> { [state, library](PlaybackControl command) {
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
                case PlaybackControl::CycleOrder:
                    value.current.order = PlaybackOrder((unsigned(value.current.order) + 1) % 4);
                    break;
                case PlaybackControl::ClearQueue: value.clear(); break;
                case PlaybackControl::RestartRadio:
                    preview::restart_radio(value, *library.get());
                    break;
                }
                return value;
            });
        } });
    actions.seek         = Some(cx::Action<void(SeekRequest)> { [state](SeekRequest seek) {
        (void)state.update([seek](preview::Playback value) {
            if (value.queue.current_entry_id == Some(seek.entry_id))
                value.current.position = seek.position;
            return value;
        });
    } });
    actions.set_volume   = Some(cx::Action<void(VolumeLevel)> { [state](VolumeLevel volume) {
        (void)state.update([volume](preview::Playback value) {
            value.current.volume = volume;
            return value;
        });
    } });
    actions.select_entry = Some(cx::Action<void(QueueEntryId)> { [state](QueueEntryId id) {
        (void)state.update([id](preview::Playback value) {
            value.select(id, true);
            return value;
        });
    } });
    actions.remove_entry = Some(cx::Action<void(QueueEntryId)> { [state](QueueEntryId id) {
        (void)state.update([id](preview::Playback value) {
            value.remove(id);
            return value;
        });
    } });
    actions.move_entry   = Some(cx::Action<void(MoveQueueEntry)> { [state](MoveQueueEntry move) {
        (void)state.update([move](preview::Playback value) {
            value.move(move.entry_id, move.before);
            return value;
        });
    } });
    return actions;
}

auto media_write_error(preview::MediaWriteError error) -> String {
    return error == preview::MediaWriteError::AlreadyInPlaylist
               ? l10n::playback::already_in_playlist()
               : l10n::playback::could_not_save_change();
}

auto media_snapshot(const preview::Library& library, const preview::Playback& playback,
                    const preview::MediaWrites& writes, const MediaKey& key, const MediaKey* source)
    -> Option<MediaActionsSnapshot> {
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
        option.message = media_write_error(writes.error);
        break;
    }
    return Some(rstd::move(snapshot));
}

auto dispatch_media(preview::LibraryData library, cx::State<preview::Playback> player,
                    preview::MediaWriterHandle writer) -> DispatchMediaAction {
    return DispatchMediaAction { [library, player, writer](MediaActionCommand command) mutable {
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
                Some(cx::Action<void(preview::MediaWriteError)> {
                    [success = rstd::move(command.on_success),
                     failure = rstd::move(command.on_error)](preview::MediaWriteError error) {
                        if (error == preview::MediaWriteError::None) {
                            if (success) (*success)();
                        } else if (failure) {
                            (*failure)(media_write_error(error));
                        }
                    } }));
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
    } };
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
    .sequential   = icons::arrow_forward,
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
auto library_pane(preview::LibraryData data, vui::Size viewport, LibraryPageState state,
                  ActivateMedia activate, MediaFocusTarget focus) -> cx::Element {
    const auto         current = cx::read(state.category.value()).value();
    constexpr String (*labels[])() { l10n::window::albums,
                                     l10n::window::playlists,
                                     l10n::window::album_artists,
                                     l10n::window::artists };
    Vec<mat::TabItem> tabs;
    for (vui::Index i = 0; i < 4; ++i) {
        const auto next = LibraryCategory(i);
        tabs.push({ .key       = cx::Key { vui::Serial(i) },
                    .label     = labels[i](),
                    .activated = mat::ClickAction { [category = state.category, next] {
                        (void)category.set(next);
                    } } });
    }
    constexpr vui::Scalar tab_height     = 48;
    constexpr vui::Scalar toolbar_height = 48;
    auto strip = viewport.width < 480
                     ? mat::secondary_scrollable_tab_row(vui::Index(current),
                                                         rstd::move(tabs),
                                                         { .edge_padding = 8, .min_tab_width = 80 })
                     : mat::secondary_tab_row(vui::Index(current), rstd::move(tabs));
    const auto height =
        rstd::cmp::max(vui::Scalar(0), viewport.height - tab_height - toolbar_height);
    const auto  slot            = unsigned(current);
    const auto  settings        = cx::read(state.filters.value());
    const auto& tab             = settings.value().values[slot];
    const auto& criteria        = tab.criteria;
    auto        selected_scroll = tab.scroll;
    auto        projected =
        cx::remember<LibraryRows>(cx::EffectKeys { cx::Key { vui::Serial(current) },
                                                   cx::Key { vui::Serial(criteria.sort) },
                                                   cx::Key { vui::Serial(criteria.ascending) },
                                                   cx::Key { criteria.filter.as_str() } },
                                  [data, current, criteria] {
                                      return library_rows(*data.get(), current, criteria);
                                  });
    auto        rows = *cx::require(projected.get());
    cx::Element content;
    if (current == LibraryCategory::Albums) {
        AlbumLibraryOptions options;
        options.mode   = cx::read(state.mode.value()).value();
        options.focus  = focus;
        options.footer = criteria.filter.is_empty() ? cx::read(state.append.status).value()
                                                    : AlbumLibraryFooter::None;
        options.retry  = state.append.retry;
        content =
            album_library(rows.albums,
                          selected_scroll,
                          OpenAlbum { [activate](String id) {
                              activate({ { MediaKind::Album, id.as_str() } });
                          } },
                          options,
                          Some(ChangeAlbumLibraryMode { [mode = state.mode](AlbumLibraryMode next) {
                              (void)mode.set(next);
                          } }));
    } else {
        content = collection_list(
            rows.collections, activate, { viewport.width, height }, selected_scroll, focus);
    }
    content = rstd::move(content).key(
        cx::Key { rstd::format("library-{}-{}", slot, tab.revision).as_str() });
    return library_tools(
        criteria,
        ChangeLibraryCriteria { [filters = state.filters, slot](LibraryCriteria next) {
            (void)filters.update([&](LibraryFilters values) {
                auto& tab = values.values[slot];
                if (tab.criteria != next) tab = { rstd::move(next), {}, tab.revision + 1 };
                return values;
            });
        } },
        viewport.width,
        cx::ContentFor<cx::Element> { [strip   = rstd::move(strip),
                                       content = rstd::move(content),
                                       viewport,
                                       height] [[vui::compose]] (
                                          cx::Element toolbar) -> cx::Element {
            return cx::Column {
                cx::Element(strip).style(
                    vui::NodeStyleBuilder {}.width(viewport.width).height(tab_height).build()),
                rstd::move(toolbar).style(
                    vui::NodeStyleBuilder {}.width(viewport.width).height(toolbar_height).build()),
                cx::Element(content).style(
                    vui::NodeStyleBuilder {}.width(viewport.width).height(height).build())
            };
        } });
}

[[vui::compose]]
auto utility_popup(vui::Size size, UtilityPages utilities) -> cx::Element {
    const auto engagement = cx::read(utilities.engagement->value()).value();
    if (engagement.comments) {
        auto close = mat::ClickAction { [state = utilities.engagement]() mutable {
            state.get()->close();
        } };
        auto retry = mat::ClickAction { [state = utilities.engagement]() mutable {
            state.get()->retry();
        } };
        const auto pane = page_popup_size(size, 600, 500);
        return page_popup(size,
                          pane,
                          l10n::window::comments(),
                          l10n::window::back_from_comments(),
                          close,
                          close,
                          comments_content(preview::comments_snapshot(*engagement.comments.get()),
                                           retry,
                                           page_popup_content(pane)))
            .key(cx::Key { "comments-popup"_str });
    }
    const auto page = cx::read(utilities.page.value()).value();
    if (page == UtilityPage::Closed) return {};
    const auto settings = cx::read(utilities.settings.value()).value();
    const auto snapshot = settings.preview.snapshot();
    auto       close    = mat::ClickAction { [utilities] {
        (void)utilities.settings.update(dismiss_settings);
        (void)utilities.page.set(UtilityPage::Closed);
    } };
    if (page == UtilityPage::Sync) {
        const auto pane = page_popup_size(size, 400, 460);
        auto       request =
            RequestProviderSync { [state = utilities.engagement](ProviderSyncId id) mutable {
                state.get()->sync(id.value);
            } };
        return page_popup(size,
                          pane,
                          l10n::window::provider(),
                          l10n::window::back_from_provider_sync(),
                          close,
                          close,
                          sync_content(preview::sync_snapshot(*snapshot.get(), engagement.sync),
                                       request,
                                       page_popup_content(pane)))
            .key(cx::Key { "sync-popup"_str });
    }
    auto send = SettingsActions { [state = utilities.settings](SettingsCommand command) {
        (void)state.update([command](SettingsPane value) {
            if (command.action == SettingsAction::OpenCategory) {
                if (value.route == SettingsRoute::Main && is_settings_category(command.route))
                    value.route = command.route;
            } else if (command.action == SettingsAction::Back && is_settings_category(value.route)) {
                value.route = SettingsRoute::Main;
            } else if (auto next = value.preview.dispatch(value.route, command)) {
                value.route = *next;
            }
            return value;
        });
    } };
    const auto pane = page_popup_size(size, 420, 580);
    auto       back = settings_back_action(settings.route, send, close);
    if (settings.route == SettingsRoute::Network) {
        auto network = NetworkActions { [state = utilities.settings](NetworkCommand command) {
            (void)state.update([command](SettingsPane value) {
                if (value.route == SettingsRoute::Network)
                    value.network.dispatch(command, value.preview.snapshot());
                return value;
            });
        } };
        auto leave = network_settings_back_action(settings.network, network, back);
        return page_popup(
                   size,
                   pane,
                   network_settings_title(settings.network),
                   l10n::settings::back_from_settings(),
                   leave,
                   close,
                   network_settings_view(
                       settings.network, snapshot, network, page_popup_content(pane)),
                   Some(mat::ButtonSlot { [preview = settings.network, network] [[vui::compose]] (
                                              const mat::ButtonContentScope&) {
                       return network_settings_actions(preview, network);
                   } }))
            .key(cx::Key { "settings-popup"_str });
    }
    if (is_settings_category(settings.route)) {
        const auto prefs = cx::read(utilities.preferences.value()).value();
        auto       apply = PreferencesActions { [utilities](PreferencesCommand command) {
            const auto page  = vui::state::read(utilities.page.value());
            const auto route = vui::state::read(utilities.settings.value());
            if (! page || page->value() != UtilityPage::Settings || ! route) return;
            (void)utilities.preferences.update([&](Preferences value) {
                (void)apply_preferences(value, route->value().route, command);
                return value;
            });
        } };
        const auto area    = page_popup_content(pane);
        auto       content = preferences_view(settings.route, prefs, apply, area);
        return page_popup(size,
                          pane,
                          settings_title(settings.route),
                          l10n::settings::back_from_settings(),
                          back,
                          close,
                          rstd::move(content))
            .key(cx::Key { "settings-popup"_str });
    }
    auto content = settings_view(
        settings.route, snapshot, settings.preview.draft(), send, page_popup_content(pane));
    return page_popup(size,
                      pane,
                      settings_title(settings.route),
                      l10n::settings::back_from_settings(),
                      back,
                      close,
                      rstd::move(content),
                      Some(mat::ButtonSlot { [route = settings.route, send] [[vui::compose]] (
                                                 const mat::ButtonContentScope&) {
                          return settings_actions(route, send);
                      } }))
        .key(cx::Key { "settings-popup"_str });
}

[[vui::compose]]
auto shell(vui::Size size, const Preferences& prefs, cx::State<Route> navigation_state,
           preview::LibraryData library, cx::State<preview::Playback> player,
           LibraryPageState library_page, cx::LazyState home_scroll, const SearchViewport& search,
           rstd::rc::Rc<ScreenFocus> focus, const preview::MediaEdits& edits,
           MediaActionsHandle media, UtilityPages utilities, OpenMediaComments open_comments)
    -> cx::Element {
    const auto theme          = cx::require(mat::current_theme());
    const auto dark           = prefs.theme_mode == ThemeMode::Dark;
    const auto compact        = size.width < 680;
    const auto width          = content_width(size.width);
    const auto app_bar_height = mat::top_app_bar_collapsed_height();
    const auto route          = cx::read(navigation_state.value()).value();
    const auto page           = route.page;
    const auto playback       = cx::read(player.value()).value();
    const auto lyrics_only =
        playback.expanded && playback.lyrics_open && width < lyrics_split_width;
    const auto* active        = route.active();
    const auto  detail        = active || playback.expanded;
    const auto  show_bar      = compact && ! detail;
    const auto  nav_height    = show_bar ? mat::navigation_bar_height() : 0;
    const auto  player_height = playback.expanded ? 0 : (width >= 650 ? 104 : 72);
    const auto  content_height =
        rstd::cmp::max(vui::Scalar(0), size.height - app_bar_height - nav_height - player_height);
    auto open_utility = OpenUtility { [state = utilities.page](UtilityPage page) {
        (void)state.set(page);
    } };

    CollectionData collection;
    if (active && active->origin.key.kind != MediaKind::Album)
        collection = edits.collection(*library.get(), active->origin.key);
    mat::TopAppBarSlots bar;
    bar.title = page_label(page);
    if (detail) {
        if (playback.expanded)
            bar.title = lyrics_only ? l10n::window::lyrics() : l10n::window::now_playing();
        else if (collection)
            bar.title = String::make(collection->heading.title.as_str());
        else if (auto* album = library->album(active->origin.key.id.as_str()))
            bar.title = String::make(album->title.as_str());
        bar.navigation = Some(mat::ButtonSlot {
            [navigation_state, player, width, back = focus->back] [[vui::compose]] (
                const mat::ButtonContentScope&) {
                return cx::focus_requester(
                    mat::icon_button(l10n::window::back(),
                                     icon_slot(icons::arrow_back()),
                                     mat::ClickAction { [navigation_state, player, width] {
                                         (void)go_back(navigation_state, player, width);
                                     } }),
                    back);
            } });
    }
    auto album_actions = ! playback.expanded && active &&
                                 (active->origin.key.kind == MediaKind::Album ||
                                  active->origin.key.kind == MediaKind::Playlist)
                             ? Some(MediaKey(active->origin.key))
                             : None<MediaKey>();
    bar.actions        = Some(mat::ButtonSlot { [dark,
                                                 preferences   = utilities.preferences,
                                                 album_actions = rstd::move(album_actions),
                                                 media,
                                                 compact,
                                                 open_utility,
                                                 title = bar.title.clone()] [[vui::compose]] (
                                                    const mat::ButtonContentScope&) {
        Vec<cx::Element> actions;
        if (compact && ! album_actions) actions.push(utility_buttons(open_utility, false));
        if (album_actions)
            actions.push(media_actions_button(*media.get(), *album_actions, title.as_str()));
        actions.push(mat::icon_button(dark ? l10n::window::light_theme()
                                           : l10n::window::dark_theme(),
                                      icon_slot(dark ? icons::light_mode() : icons::dark_mode()),
                                      mat::ClickAction { [dark, preferences] {
                                          (void)preferences.update([dark](Preferences value) {
                                              value.theme_mode =
                                                  dark ? ThemeMode::Light : ThemeMode::Dark;
                                              return value;
                                          });
                                      } }));
        return cx::row(rstd::move(actions));
    } });
    PlaybackViewOptions play_options;
    play_options.width       = width;
    play_options.height      = content_height;
    play_options.icons       = playback_icons;
    play_options.lyrics_icon = icons::lyrics;
    play_options.lyrics_only = lyrics_only;
    const auto song = playback.current.track ? playback.current.track->song_id : i64();
    if (playback.expanded)
        play_options.lyrics = *cx::require(
            cx::remember<LyricsData>(cx::EffectKeys { cx::Key { vui::Serial(song.to_primitive()) } },
                                     [song] {
                                         return preview::lyrics(song);
                                     })
                .get());
    if (playback.expanded && song > i64()) {
        play_options.detail_actions =
            rstd::rc::make_rc<cx::Content>([track = playback.current.track,
                                            media,
                                            open_comments,
                                            restore = focus->comments] [[vui::compose]] ()
                                               -> cx::Element {
                const MediaKey key { MediaKind::Song, track->song_id };
                auto           comment =
                    mat::icon_button(l10n::window::comments(),
                                     icon_slot(icons::comment()),
                                     mat::ClickAction { [key, track, open_comments, restore] {
                                         (void)restore.request_focus();
                                         open_comments(key, String::make(track->title.as_str()), restore);
                                     } });
                return cx::Row { cx::focus_requester(rstd::move(comment), restore),
                                 media_actions_button(*media.get(), key, track->title.as_str()) }
                    .style(vui::NodeStyleBuilder {}.horizontal(vui::Alignment::Center).build());
            }).to_const();
    }
    auto actions = playback_actions(player, library);
    auto play    = ActivateMedia { [library, player, route, edits](MediaActivation item) {
        const auto* context = route.active();
        (void)player.update([&](preview::Playback value) {
            preview::play(
                value, *library.get(), item.key, context ? &context->origin.key : nullptr, &edits);
            return value;
        });
    } };
    auto activate = ActivateMedia { [library, navigation_state, play](MediaActivation item) {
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
    } };
    auto media_focus =
        route.returned
            ? rstd::rc::make_rc<MediaFocus>(MediaFocus { *route.returned.get(), focus->media })
                  .to_const()
            : MediaFocusTarget {};
    const vui::Size viewport { width, content_height };
    cx::Element     content;
    auto            playing = playback.snapshot();
    playing.random_playback = prefs.random_playback;
    if (playback.expanded)
        content = now_playing_page(playing, actions, play_options);
    else if (collection)
        content =
            collection_detail(collection, activate, viewport, active->scroll, media_focus, media);
    else if (active)
        content =
            album_pane(library, active->origin.key, active->scroll, player, media, width < 600);
    else if (page == Page::Library)
        content = library_pane(library, viewport, library_page, activate, media_focus);
    else if (page == Page::Search) {
        const auto submitted = cx::read(search.submitted.value()).value();
        content              = search_page(
            { library->albums, library->songs, library->artists },
            search.edit,
            submitted.text.clone(),
            submitted.category,
            SubmitSearch { [edit  = search.edit.clone(),
                            state = search.submitted](SearchCategory category) {
                if (auto current = edit.state())
                    (void)state.set({ category, String::make(current->text.text()->trim_ascii()) });
            } },
            activate,
            viewport,
            search.results,
            media_focus);
    } else
        content =
            home_page(library->home,
                      activate,
                      play,
                      viewport,
                      home_scroll,
                      media_focus,
                      { playback.radio ? Some(RadioKind(playback.radio->kind)) : None<RadioKind>(),
                        song > i64() },
                      ActivateRadio { [player, library](RadioKind kind) {
                          (void)player.update([&](preview::Playback value) {
                              preview::start_radio(value, *library.get(), kind);
                              return value;
                          });
                      } });
    content = rstd::move(content).style(
        vui::NodeStyleBuilder {}.width(width).height(content_height).build());
    Vec<cx::Element> body;
    body.push(mat::top_app_bar(rstd::move(bar)));
    body.push(rstd::move(content));
    if (! playback.expanded) {
        auto mini = mini_play_bar(playing, actions, play_options)
                        .style(vui::NodeStyleBuilder {}.width(width).height(player_height).build());
        body.push(cx::focus_requester(cx::focus_group(rstd::move(mini)), focus->player));
    }
    auto nav = navigation(page, navigation_state, compact, size.height, open_utility);
    if (show_bar) body.push(rstd::move(nav));
    auto pane = cx::column(rstd::move(body))
                    .style(vui::NodeStyleBuilder {}.width(width).height(size.height).build());
    Vec<cx::Element> window_row;
    if (! compact) window_row.push(rstd::move(nav).key(cx::Key { "navigation-rail"_str }));
    window_row.push(rstd::move(pane).key(cx::Key { "main-pane"_str }));
    auto             layout       = cx::row(rstd::move(window_row));
    auto             queue_scroll = *cx::require(cx::remember<cx::LazyState>([] {
                                         return cx::LazyState {};
                                                 }).get());
    Vec<cx::Element> overlays;
    overlays.push(utility_popup(size, utilities));
    if (playback.queue_open) {
        const auto pane  = page_popup_size(size, 400, 480);
        const auto inner = page_popup_content(pane);
        auto       close = mat::ClickAction { [player] {
            (void)player.update([](preview::Playback value) {
                value.queue_open = false;
                return value;
            });
        } };
        auto       title =
            playback.queue.title.is_empty() ? l10n::window::queue()
                                            : String::make(playback.queue.title.as_str());
        overlays.push(page_popup(size,
                                 pane,
                                 rstd::move(title),
                                 l10n::window::back_from_queue(),
                                 close,
                                 close,
                                 play_queue(playback.queue,
                                            actions,
                                            { inner.width,
                                              rstd::cmp::max(vui::Scalar(0), inner.height - 16),
                                              queue_scroll,
                                              playback_icons }),
                                 Some(mat::ButtonSlot { [snapshot = playback.queue,
                                                         actions] [[vui::compose]] (
                                                            const mat::ButtonContentScope&) {
                                     return play_queue_actions(snapshot, actions, playback_icons);
                                 } }))
                          .key(cx::Key { "queue-popup"_str }));
    }
    cx::on_commit([focus, position = ScreenPosition { route, playback.expanded }](
                      cx::CommittedContext& context) -> cx::ComposeResult<empty> {
        restore_focus(context, focus, position);
        return Ok(empty {});
    });
    return cx::window_popup_host(rstd::move(layout).style(vui::NodeStyleBuilder {}
                                                              .width(size.width)
                                                              .height(size.height)
                                                              .background(theme.colors.surface)
                                                              .build()),
                                 rstd::move(overlays));
}
} // namespace

auto screen(vui::host::WindowCaption* title_bar, vui::state::Value<vui::Size> viewport,
            AlbumAppendControls append,
            preview::LibraryData library, preview::MediaWriterHandle writer,
            preview::EngagementHandle engagement, preview::ConnectionHandle connection)
    -> cx::Element {
    const auto size         = cx::read(viewport).value();
    auto       preferences  = cx::state(Preferences {});
    const auto prefs        = cx::read(preferences.value()).value();
    auto       route        = cx::state(Route {});
    auto       player       = cx::state(preview::playback());
    auto       utility_page = cx::state(UtilityPage::Closed);
    auto       settings     = cx::state(SettingsPane {});
    const auto phase        = cx::read(connection->value()).value();
    auto       category     = cx::state(LibraryCategory::Albums);
    auto       library_mode = cx::state(AlbumLibraryMode::Grid);
    auto       filters      = cx::state(LibraryFilters {});
    auto       submitted    = cx::state(SearchRequest {});
    auto       query        = cx::require(cx::remember<vui::TextEdit>([] {
                                 return vui::TextEdit::create(""_str).unwrap();
                                          }).get())
                                  ->clone();
    const auto criteria     = cx::read(submitted.value()).value();
    auto       results      = *cx::require(
        cx::remember<cx::LazyState>(cx::EffectKeys { cx::Key { vui::Serial(criteria.category) },
                                                     cx::Key { criteria.text.as_str() } },
                                    [] {
                                        return cx::LazyState {};
                                    })
            .get());
    auto home_scroll = *cx::require(cx::remember<cx::LazyState>([] {
                                        return cx::LazyState {};
                                    }).get());
    auto focus       = *cx::require(cx::remember<rstd::rc::Rc<ScreenFocus>>([] {
                                  return rstd::rc::make_rc<ScreenFocus>();
                                    }).get());
    cx::effect(cx::EffectKeys { cx::Key { vui::Serial(phase) } },
               [phase, utility_page, settings, player, engagement](cx::CommittedContext&) mutable {
                   if (phase != ConnectionPhase::Ready) {
                       (void)utility_page.set(UtilityPage::Closed);
                       (void)settings.update(dismiss_settings);
                       (void)player.update([](preview::Playback playback) {
                           playback.queue_open = false;
                           return playback;
                       });
                       engagement.get()->close();
                   }
                   return cx::EffectLease {};
               });
    cx::effect({}, [route, player, viewport, connection](cx::CommittedContext& committed) {
        auto& input = committed.session().input();
        input.set_navigation([route, player, viewport, connection](vui::EventRouter&      router,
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
        return cx::EffectLease([&input] {
            input.set_navigation(vui::TabNavigation {});
        });
    });
    auto body = cx::Content {
        [size,
         prefs,
         route,
         library,
         writer,
         phase,
         connection,
         utilities = UtilityPages { utility_page, settings, engagement, preferences },
         player,
         library_page = LibraryPageState { category, library_mode, filters, append },
         home_scroll,
         search = SearchViewport { rstd::move(query), submitted, results },
         focus] [[vui::compose]] () -> cx::Element {
            if (phase != ConnectionPhase::Ready) {
                auto offline =
                    connection_page(phase,
                                    size,
                                    mat::ClickAction { [connection]() mutable {
                                        connection.get()->retry();
                                    } },
                                    mat::ClickAction { [page = utilities.page] {
                                        (void)page.set(UtilityPage::Settings);
                                    } })
                        .style(vui::NodeStyleBuilder {}
                                   .width(size.width)
                                   .height(size.height)
                                   .background(cx::require(mat::current_theme()).colors.surface)
                                   .build());
                return cx::window_popup_host(rstd::move(offline), { utility_popup(size, utilities) });
            }
            const auto writes        = cx::read(writer->value()).value();
            const auto playback      = cx::read(player.value()).value();
            const auto page          = cx::read(route.value()).value();
            auto       open_comments = OpenMediaComments {
                [engagement = utilities.engagement](
                    MediaKey key, String title, cx::FocusRequester focus) mutable {
                    engagement.get()->open(rstd::move(key), rstd::move(title), rstd::move(focus));
                }
            };
            return media_actions_host(
                ReadMediaActions { [library, writes, playback, page](const MediaKey& key) {
                    const auto* active = page.active();
                    return media_snapshot(*library.get(),
                                          playback,
                                          writes,
                                          key,
                                          active ? &active->origin.key : nullptr);
                } },
                dispatch_media(library, player, writer),
                open_comments,
                library->playlists,
                cx::ContentFor<MediaActionsHandle> { [size,
                                                      prefs,
                                                      route,
                                                      library,
                                                      player,
                                                      library_page,
                                                      home_scroll,
                                                      search,
                                                      focus,
                                                      utilities,
                                                      open_comments,
                                                      edits = writes.edits] [[vui::compose]] (
                                                         MediaActionsHandle media) -> cx::Element {
                    return shell(size,
                                 prefs,
                                 route,
                                 library,
                                 player,
                                 library_page,
                                 home_scroll,
                                 search,
                                 focus,
                                 edits,
                                 rstd::move(media),
                                 utilities,
                                 open_comments);
                } });
        } };
    auto content = mat::with_theme(
        theme_for(prefs),
        cx::Content { [title_bar, size, body = rstd::move(body)] [[vui::compose]] {
            return window_frame(title_bar, size, body.compose(cx::Key { "preview-body"_str }));
        } });
    return cx::with_locale(ui_locale(prefs.language), rstd::move(content));
}
} // namespace qcm::vui_ui
