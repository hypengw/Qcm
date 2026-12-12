module qcm.vui_ui;
import :window.view;
import :window.about;
import :pages.artist;
import :backend.search;
import :backend.store;
import :backend.presentation_message;
import :backend.transport;
import :debug.memory;
import :debug.server;
import :icons.brand;
import :l10n.window;
import :media.browse;
import :pages.comments;
import :images.covers;
import :window.daemon_bus;
import :media.description;
import :media.detail_play;
import :pages.home;
import :pages.home.radio_menu;
import :pages.home.recommendations;
import :pages.home.radio;
import :icons;
import :pages.library;
import :pages.library.filter_dialog;
import :pages.library.page;
import :pages.library.page_state;
import :settings.network;
import :settings.language;
import :settings.system_appearance;
import :settings.ui_preferences;
import :window.chrome_layout;
import :window.collect_stats;
import :media.actions;
import :pages.mix;
import :pages.mix.management;
import :components.page_context;
import :components.page_popup;
import :components.nav_edge_back;
import :playback;
import :playback.presence;
import :playback.transition;
import :settings.preferences;
import :provider.admin_model;
import :provider.admin_view;
import :provider.status;
import :provider.sync;
import :pages.search;
import :settings;
import :settings.panel;
import :media.song_row;
import :window.startup;
import :window.shortcuts;
import :window.size;
import :window.title_bar;
import rstd;
import vectext;
import vui.host;
import :memory;
import vui.host.chrome;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::time::Instant;
namespace cx          = vui::compose;
namespace mat         = vui::material3;
namespace window_text = qcm::vui_ui::l10n::window;

namespace qcm::vui_ui
{
namespace
{
using Connect                              = cx::Action<void()>;
constexpr vui::Index  album_prefetch_lines = 2;
constexpr vui::Scalar compact_width        = 600;
constexpr vui::Scalar embedded_rail_width  = 1200;
constexpr vui::Scalar collapsed_rail_width = 96;
constexpr vui::Scalar expanded_rail_width  = 220;
constexpr vui::Scalar play_bar_margin      = 12;
using Notify                               = cx::Action<void(String)>;

constexpr vui::Index detail_prefetch_items = 2;

struct HomeRadioMenuOrigin {
    i64                id;
    cx::NodeRef        anchor;
    cx::FocusRequester focus;
};

struct HomeRadioMenuSlot {
    Rc<const HomeRadioMenuOrigin> origin;
    friend auto operator==(const HomeRadioMenuSlot& a, const HomeRadioMenuSlot& b) -> bool {
        return a.origin.get() == b.origin.get();
    }
};

struct DescriptionRequest {
    Rc<const String> text;

    auto operator==(const DescriptionRequest& other) const -> bool {
        return text.get() == other.text.get();
    }
};

struct AlbumArtistChoices {
    BrowseRows                 rows;
    Option<cx::FocusRequester> focus;

    auto operator==(const AlbumArtistChoices& other) const -> bool {
        return rows.get() == other.rows.get() && focus == other.focus;
    }
};

struct MediaRelationActions {
    ActivateMedia        open_album, open_artist;
    ChooseRelatedArtists choose_artists;
};

struct PlayingPageState {
    cx::State<bool> open, lyrics_only;
};

auto home_radio(const HomeRecommendations& feed, i64 id) -> const HomeRadioState* {
    if (! feed.radios || id <= i64()) return nullptr;
    for (const auto& radio : feed.radios->as_slice())
        if (radio.definition->id == id) return &radio;
    return nullptr;
}

[[vui::compose]]
auto present_optional_message(const Rc<const ClientMessage>& message) -> Rc<const String> {
    return message ? make_rc<String>(present_message(*message)).to_const() : Rc<const String> {};
}

struct ClipboardBridge {
    vui::host::Window&                      window;
    mat::SnackbarHostState                  notices;
    vui::Serial                             activation {};
    rstd::collections::HashSet<vui::Serial> pending;

    void report(bool ok) const {
        (void)notices.show({ .message_content = [ok](const cx::LocaleContext& locale) {
            const auto messages = window_text::messages(locale.message_locale.as_str());
            return ok ? messages.copied_to_clipboard() : messages.clipboard_unavailable();
        } });
    }

    void observe(slice<vui::InputEvent> events) {
        for (const auto& event : events) {
            using Type = vui::EventType;
            if (event.type == Type::WindowFocusLost || event.type == Type::InputReset)
                activation = {};
            else if (event.activation)
                activation = event.activation;
            if (event.type == Type::ClipboardWriteResult && pending.remove(event.clipboard_request))
                report(! event.clipboard_error);
        }
    }

    void write(vui::Serial token, ref<str> text) {
        auto result = window.write_clipboard(text);
        if (result.is_ok()) {
            report(true);
            return;
        }
        if (result.unwrap_err() == vui::ClipboardError::Unsupported && token) {
            const auto id = vui::new_session();
            if (window.request_clipboard_write(id, token, text).is_ok()) {
                (void)pending.insert(id);
                return;
            }
        }
        report(false);
    }
};

struct WindowHomeViewport : HomeViewport {
    WindowCollectStats* collect {};
};

struct SearchViewport {
    vui::TextEdit edit { vui::TextEdit::create(""_str).unwrap() };
    cx::LazyState pages[3];

    auto scroll(SearchCategory category) -> cx::LazyState& {
        return pages[search_index(category).to_primitive()];
    }
};

struct LibraryViewport {
    cx::LazyState pages[4];
    bool          visible {};

    auto scroll(LibraryCategory category) -> cx::LazyState& {
        return pages[library_index(category)];
    }
};

enum class MainTab
{
    Home,
    Library,
    Search
};

struct DetailReturnFocus {
    vui::Serial      page;
    MainTab          tab;
    MediaFocusTarget target;
    vui::Serial      focus_revision {};
    bool             queued {};
};

struct DetailViewport {
    vui::Serial           id;
    cx::LazyState         scroll;
    Rc<AlbumViewMemory>   album;
    Rc<DetailReturnFocus> origin {};
};

struct DetailViewports {
    vui::EventRouter&       input;
    Vec<Rc<DetailViewport>> pages;
    Rc<DetailReturnFocus>   returning;

    explicit DetailViewports(vui::EventRouter& input): input(input) {}

    auto find(vui::Serial id) const -> Rc<DetailViewport> {
        for (const auto& page : pages.as_slice())
            if (page->id == id) return page;
        return {};
    }

    auto for_page(vui::Serial id, PageRoute route) -> Rc<DetailViewport> {
        if (! id) return {};
        if (auto page = find(id)) return page;
        auto page = make_rc<DetailViewport>(
            DetailViewport { .id    = id,
                             .album = route == PageRoute::Album ? make_store_rc<AlbumViewMemory>()
                                                                : Rc<AlbumViewMemory>() });
        pages.push(page.clone());
        return page;
    }

    void retain(const BackendStore& store) {
        pages.retain([&](const auto& page) {
            return store.retains_detail(page->id);
        });
    }

    void open(BackendStore& store, MainTab tab, MediaActivation item) {
        const auto before = vui::state::read(store.value());
        if (! before) return;
        const auto parent = before->value()->detail_page;
        store.open_media(item.key);
        const auto after = vui::state::read(store.value());
        if (! after || ! after->value()->detail_page || after->value()->detail_page == parent)
            return;
        returning   = {};
        auto page   = for_page(after->value()->detail_page, after->value()->route);
        auto target = make_rc<MediaFocus>(MediaFocus { rstd::move(item), cx::FocusRequester {} });
        page.get()->origin =
            make_rc<DetailReturnFocus>(DetailReturnFocus { parent, tab, target.to_const() });
    }

    void back(BackendStore& store) {
        const auto before = vui::state::read(store.value());
        if (! before || ! before->value()->detail_page) return;
        const auto current  = find(before->value()->detail_page);
        const auto revision = input.focus_revision();
        store.go_back();
        const auto after = vui::state::read(store.value());
        returning        = {};
        if (current && current->origin && after &&
            current->origin->page == after->value()->detail_page) {
            returning                       = current->origin.clone();
            returning.get()->focus_revision = revision;
            returning.get()->queued         = false;
        }
    }

    auto restoring(vui::Serial page, MainTab tab) const -> Rc<DetailReturnFocus> {
        return returning && returning->page == page && returning->tab == tab
                   ? returning.clone()
                   : Rc<DetailReturnFocus>();
    }

    void restore_focus(cx::CommittedContext& context, const BackendStore& store,
                       Rc<DetailReturnFocus> origin) {
        if (returning.get() != origin.get() || origin->queued) return;
        origin.get()->queued = true;
        origin->target->restore_after_layout(
            context.session(), origin->focus_revision, cx::Action<bool()> { [this, &store, origin] {
                const auto page = vui::state::read(store.value());
                return returning.get() == origin.get() && page &&
                       page->value()->phase == BackendPhase::Ready &&
                       page->value()->detail_page == origin->page;
            } });
    }
};

using SelectMainTab = cx::Action<void(MainTab)>;

[[vui::compose]]
auto main_tab_title(MainTab tab) -> String {
    switch (tab) {
    case MainTab::Home: return window_text::home();
    case MainTab::Library: return window_text::library();
    case MainTab::Search: return window_text::search();
    }
    return {};
}

auto main_icon(PlaybackIcon icon, vui::Scalar fill = 0) -> mat::ButtonSlot {
    return mat::button_icon_slot(icon(), { .fill = fill });
}

void request_library_page(BackendStore& store, LibraryViewport& viewport) {
    if (! viewport.visible) return;
    const auto read = vui::state::read(store.value());
    if (read.is_err()) return;
    const auto& snapshot = read->value();
    const auto& page     = snapshot->library;
    if (snapshot->phase != BackendPhase::Ready || snapshot->route != PageRoute::Root ||
        ! page.has_more || page.append != AlbumLibraryFooter::None)
        return;

    const auto layout = viewport.scroll(page.category).current_layout_info();
    const auto count  = page.category == LibraryCategory::Albums ? page.albums->len()
                        : page.rows                              ? page.rows->len()
                                                                 : usize();
    if (layout && usize(layout->item_count) == count && layout->near_end(album_prefetch_lines))
        store.request_next_library_page();
}

void request_artist_page(BackendStore& store, const cx::LazyState& scroll) {
    const auto read = vui::state::read(store.value());
    if (read.is_err()) return;
    const auto& snapshot = read->value();
    if (snapshot->phase != BackendPhase::Ready || snapshot->route != PageRoute::Artist ||
        ! snapshot->artist || ! snapshot->artist->has_more ||
        snapshot->artist->append != AlbumLibraryFooter::None)
        return;
    const auto  layout = scroll.current_layout_info();
    const auto* data   = layout ? layout->range(album_library_data_range_key()) : nullptr;
    if (data && usize(data->item_count) == snapshot->artist->albums->len() &&
        data->near_end(detail_prefetch_items))
        store.request_next_artist_page();
}

void request_mix_page(BackendStore& store, const cx::LazyState& scroll) {
    const auto read = vui::state::read(store.value());
    if (read.is_err()) return;
    const auto& snapshot = read->value();
    if (snapshot->phase != BackendPhase::Ready || snapshot->route != PageRoute::Mix ||
        ! snapshot->mix || ! snapshot->mix->profile || ! snapshot->mix->has_more ||
        snapshot->mix->append != AlbumLibraryFooter::None)
        return;
    const auto& tracks = snapshot->mix->songs.tracks;
    const auto  count  = tracks ? tracks->len() : usize();
    const auto  layout = scroll.current_layout_info();
    const auto* data   = layout ? layout->range(mix_track_range_key()) : nullptr;
    if (data && usize(data->item_count) == count && data->near_end(detail_prefetch_items))
        store.request_next_mix_page();
}

void request_search_page(BackendStore& store, SearchViewport& viewport) {
    const auto read = vui::state::read(store.search_value());
    if (read.is_err()) return;
    const auto& page = read->value();
    if (! page->has_more || page->loading || page->error) return;
    const auto layout = viewport.scroll(page->category).current_layout_info();
    const auto count  = page->rows ? page->rows->len() : usize();
    if (layout && usize(layout->item_count) == count && layout->near_end(album_prefetch_lines))
        store.request_next_search_page();
}

enum class PlayerPopup
{
    Closed,
    Queue
};

constexpr PlaybackIcons playback_icons {
    .play         = icons::play_arrow,
    .pause        = icons::pause,
    .previous     = icons::skip_previous,
    .next         = icons::skip_next,
    .queue        = icons::playlist_play,
    .collapse     = icons::arrow_back,
    .track        = icons::music_note,
    .current      = icons::equalizer,
    .remove       = icons::remove,
    .clear        = icons::icon_delete,
    .restart      = icons::refresh,
    .mute         = icons::volume_off,
    .volume_down  = icons::volume_down,
    .volume_up    = icons::volume_up,
    .sequential   = icons::arrow_forward,
    .repeat_queue = icons::repeat,
    .repeat_track = icons::repeat_one,
    .shuffle      = icons::shuffle,
    .drag_handle  = icons::drag_indicator,
};

auto playback_actions(BackendStore* store, cx::State<PlayerPopup> popup,
                      cx::State<bool> playing_page, cx::State<bool> lyrics_only)
    -> PlaybackActions {
    PlaybackActions actions;
    actions.control      = Some(cx::Action<void(PlaybackControl)> {
        [store, popup, playing_page, lyrics_only](PlaybackControl command) {
            switch (command) {
            case PlaybackControl::OpenQueue: (void)popup.set(PlayerPopup::Queue); break;
            case PlaybackControl::Expand:
                store->set_lyrics_visible(true);
                (void)playing_page.set(true);
                break;
            case PlaybackControl::Collapse:
                (void)lyrics_only.set(false);
                (void)playing_page.set(false);
                store->set_lyrics_visible(false);
                break;
            case PlaybackControl::ShowLyrics: (void)lyrics_only.set(true); break;
            case PlaybackControl::HideLyrics: (void)lyrics_only.set(false); break;
            default: store->control(command); break;
            }
        } });
    actions.seek         = Some(cx::Action<void(SeekRequest)> { [store](SeekRequest request) {
        store->seek(request);
    } });
    actions.set_volume   = Some(cx::Action<void(VolumeLevel)> { [store](VolumeLevel volume) {
        store->set_volume(volume);
    } });
    actions.select_entry = Some(cx::Action<void(QueueEntryId)> { [store](QueueEntryId id) {
        store->select_entry(id);
    } });
    actions.remove_entry = Some(cx::Action<void(QueueEntryId)> { [store](QueueEntryId id) {
        store->remove_entry(id);
    } });
    actions.move_entry   = Some(cx::Action<void(MoveQueueEntry)> { [store](MoveQueueEntry move) {
        store->move_entry(move);
    } });
    return actions;
}

[[vui::compose]]
auto playing_favorite_button(BackendStore* store, i64 id, PlayingFavorite favorite) -> cx::Element {
    auto label =
        favorite.selected ? window_text::remove_from_favorites() : window_text::add_to_favorites();
    return mat::tooltip_box({
        .anchor = mat::icon_toggle_button({
            .label   = label.clone(),
            .checked = favorite.selected,
            .on_change =
                [store, id](bool) {
                    store->toggle_playing_favorite(id);
                },
            .enabled = favorite.enabled && ! favorite.pending,
            .content =
                [favorite](const mat::ButtonContentScope& scope) {
                    if (favorite.pending)
                        return mat::circular_progress_indicator(
                            { .extent = Some(vui::Scalar(18)),
                              .label  = window_text::updating_favorite() });
                    return mat::symbol(icons::favorite(),
                                       scope.icon_size,
                                       scope.color,
                                       favorite.selected ? 1 : 0)
                        .unwrap();
                },
        }),
        .content =
            [label = rstd::move(label)](const mat::TooltipScope&) {
                return mat::plain_tooltip({ .label = label.clone() });
            },
    });
}

auto playing_favorite_slot(BackendStore* store, const PlayingMedia& media)
    -> Rc<const cx::Content> {
    if (media.song_id <= i64()) return {};
    return make_rc<cx::Content>(
               [store, id = media.song_id, favorite = media.favorite] [[vui::compose]] {
                   return playing_favorite_button(store, id, favorite);
               })
        .to_const();
}

[[vui::compose]]
auto centered_status(ref<str> text, bool busy, Option<Connect> retry = {}) -> cx::Element {
    using namespace vui;
    const auto       theme    = mat::current_theme();
    const auto       centered = NodeStyleBuilder {}.horizontal(Alignment::Center).build();
    Vec<cx::Element> children;
    children.push(cx::text(text)
                      .format(theme.typography.get(mat::TypographyRole::TitleMedium).format())
                      .color(theme.colors.on_surface)
                      .style(centered));
    if (busy) {
        children.push(cx::Stack { mat::circular_progress_indicator(
                                      { .extent = Some(Scalar(32)), .label = String::make(text) }) }
                          .style(centered));
    }
    if (retry)
        children.push(
            mat::button({ .label = window_text::retry(), .on_click = *retry }).style(centered));
    return cx::Stack { cx::column(rstd::move(children))
                           .style(NodeStyleBuilder {}
                                      .padding(16)
                                      .gap(12)
                                      .horizontal(Alignment::Center)
                                      .vertical(Alignment::Center)
                                      .build()) };
}

[[vui::compose]]
auto page_body(BackendStore* store, const BackendSnapshot& snapshot, Connect connect,
               Connect open_settings, WindowHomeViewport* home, LibraryViewport* library,
               SearchViewport* search, DetailViewports* details, Rc<DetailViewport> detail_viewport,
               MediaFocusTarget focus, MainTab tab, bool compact, Connect open_filter,
               vui::Size size, MediaActionsHandle media, OpenMediaComments comments,
               OpenHomeRadioMenu radio_menu, OpenDescription description,
               MediaRelationActions relations) -> cx::Element {
    switch (snapshot.phase) {
    case BackendPhase::Connecting:
    case BackendPhase::Loading: return startup_loading(size);
    case BackendPhase::Welcome:
        return provider_welcome_page(
            cx::read(store->provider_admin_value()),
            size,
            cx::Action<void(ProviderAdminCommand)> { [store](ProviderAdminCommand command) {
                store->provider_admin_command(command);
            } },
            open_settings);
    case BackendPhase::Rejected:
        return centered_status(window_text::already_open().as_str(), false);
    case BackendPhase::Offline: {
        const auto message =
            snapshot.error ? present_message(*snapshot.error) : window_text::disconnected();
        return startup_retry(size,
                             message.as_str(),
                             store->can_connect() ? Some(Connect(connect)) : None(),
                             open_settings);
    }
    case BackendPhase::Ready: break;
    }
    auto       route        = cx::group(cx::Key { snapshot.detail_page });
    const auto current_song = Some(CurrentSong(store->current_song_value()));
    const auto open_media   = ActivateMedia { [store, details, tab](MediaActivation item) {
        details->open(*store, tab, rstd::move(item));
    } };
    if (snapshot.route == PageRoute::Album) {
        if (snapshot.album_status == DetailStatus::Loading)
            return centered_status(window_text::loading_album().as_str(), true);
        if (snapshot.album_status == DetailStatus::Error) {
            const auto message = snapshot.error ? present_message(*snapshot.error)
                                                : window_text::album_unavailable();
            return centered_status(message.as_str(), false);
        }
        using namespace vui;
        const auto detail        = snapshot.detail;
        const auto detail_scroll = detail_viewport->scroll;
        const auto favorite      = store->album_favorite(detail->album.id.as_str());
        const auto queue         = cx::read(store->queue_value());
        auto       page          = album_detail(
            detail,
            detail_scroll,
            Some(ActivateAlbumTrack { [store](AlbumTrackSelection track) {
                store->play_song(track.song_id);
            } }),
            compact,
            media,
            { .append     = Some(Connect { [store, detail] {
                  store->append_album(detail->album.id.as_str());
              } }),
              .can_append = queue->connected && store->can_append_album(detail->album.id.as_str()),
              .favorite   = favorite.enabled ? Some(bool(favorite.selected)) : None(),
              .favorite_pending = favorite.pending,
              .toggle_favorite  = Some(Connect { [store, detail] {
                  store->toggle_album_favorite(detail->album.id.as_str());
              } }),
              .open_artist      = Some(ActivateMedia(relations.open_artist)),
              .open_description = Some(OpenDescription(description)),
              .choose_artists   = Some(ChooseRelatedArtists(relations.choose_artists)) },
            Some(vui::Size(size)),
            detail_viewport->album,
            current_song);
        auto layers = cx::elements({ rstd::move(page).key(cx::Key { "album-tracks"_str }) });
        if (snapshot.can_play_album)
            layers.push(detail_play_button(window_text::play_album().as_str(),
                                           Connect { [store, detail] {
                                               store->play_album(detail->album.id.as_str());
                                           } },
                                           detail_scroll));
        return cx::stack(rstd::move(layers))
            .style(NodeStyleBuilder {}.width(size.width).height(size.height).build());
    }
    if (snapshot.route == PageRoute::Artist) {
        const auto  artist_scroll = detail_viewport->scroll;
        const auto& artist        = snapshot.artist;
        if (! artist || ! artist->profile) {
            if (artist && artist->error)
                return centered_status(artist->error->as_str(), false, Some(Connect { [store] {
                                           store->retry_artist();
                                       } }));
            return centered_status(window_text::loading_artist().as_str(), true);
        }
        const auto       display = cx::read(store->artist_display_value());
        RetryAlbumAppend retry;
        if (artist->append == AlbumLibraryFooter::Error)
            retry = rstd::rc::make_rc<Connect>([store] {
                        store->request_next_artist_page(true);
                    }).to_const();
        return artist_detail(
            artist->profile,
            artist->albums,
            artist_scroll,
            OpenAlbum { [open_media](String id) {
                open_media({ .key = { MediaKind::Album, id.as_str() } });
            } },
            artist->order,
            cx::Action<void(ArtistAlbumOrder)> { [store, artist_scroll](ArtistAlbumOrder order) {
                if (store->sort_artist_albums(order)) {
                    auto scroll = artist_scroll;
                    (void)scroll.request_scroll_to_item(0);
                }
            } },
            display,
            cx::Action<void(LibraryDisplay)> { [store](LibraryDisplay change) {
                store->set_artist_display(change);
            } },
            Connect { [store] {
                store->toggle_artist_favorite();
            } },
            artist->favorite_pending,
            artist->append,
            rstd::move(retry),
            size,
            compact,
            description,
            focus);
    }
    if (snapshot.route == PageRoute::Mix) {
        const auto  mix_scroll = detail_viewport->scroll;
        const auto& mix        = snapshot.mix;
        if (! mix || ! mix->profile) {
            if (mix && mix->profile_error)
                return centered_status(mix->profile_error->as_str(), false, Some(Connect { [store] {
                                           store->retry_mix_profile();
                                       } }));
            return centered_status(window_text::loading_playlist().as_str(), true);
        }
        RetryAlbumAppend retry;
        if (mix->append == AlbumLibraryFooter::Error)
            retry = make_rc<Connect>([store] {
                        store->request_next_mix_page(true);
                    }).to_const();
        return mix_detail(mix->profile,
                          mix->songs,
                          mix_scroll,
                          ActivateAlbumTrack { [store](AlbumTrackSelection track) {
                              store->play_song(track.song_id);
                          } },
                          Connect { [store] {
                              store->append_mix();
                          } },
                          Connect { [store] {
                              store->refresh_mix();
                          } },
                          mix->append,
                          rstd::move(retry),
                          size,
                          compact,
                          description,
                          media,
                          Some(rstd::move(comments)),
                          current_song.clone(),
                          Some(Connect { [store, page = snapshot.detail_page] {
                              store->play_mix(page);
                          } }),
                          mix->refreshing);
    }
    {
        if (tab == MainTab::Home) {
            if (auto* collect = home->collect)
                cx::effect({}, [collect](cx::CommittedContext&) {
                    collect->reset_home();
                    return cx::EffectLease {};
                });
            const auto feed = cx::read(store->home_feed_value());
            return live_home_page(
                snapshot.home,
                *feed,
                open_media,
                ActivateMedia { [store](MediaActivation item) {
                    store->play_home_media(item.key);
                } },
                ActivateHomeCard { [store](HomeCardActivation choice) {
                    if (choice.action == HomeCardAction::Radio)
                        store->play_home_radio(choice.radio_id);
                    else if (choice.target && choice.action == HomeCardAction::Open)
                        store->open_media(*choice.target);
                    else if (choice.target && choice.action == HomeCardAction::Play)
                        store->play_home_media(*choice.target);
                } },
                radio_menu,
                size,
                home,
                focus);
        }
        if (tab == MainTab::Search) {
            const auto page = cx::read(store->search_value());
            return live_search_page(
                { .rows      = page->rows,
                  .loading   = page->loading,
                  .has_more  = page->has_more,
                  .submitted = page->submitted,
                  .error     = page->error },
                search->edit,
                page->category,
                SubmitSearch { [store, search](SearchCategory category) {
                    if (auto draft = search->edit.state();
                        draft && store->submit_search(category, draft->text.text()->trim_ascii()))
                        (void)search->scroll(category).request_scroll_to_item(0);
                } },
                ActivateMedia { [store, open_media](MediaActivation item) {
                    if (item.key.kind == MediaKind::Song) {
                        if (const auto id = item.key.numeric_id()) store->play_song(*id);
                    } else {
                        open_media(rstd::move(item));
                    }
                } },
                search->scroll(page->category),
                size,
                compact,
                Connect { [store] {
                    store->request_next_search_page(true);
                } },
                current_song.clone(),
                media,
                focus);
        }
        const auto&      page   = snapshot.library;
        auto             scroll = library->scroll(page.category);
        RetryAlbumAppend retry;
        if (page.append == AlbumLibraryFooter::Error)
            retry = rstd::rc::make_rc<Connect>([store] {
                        store->request_next_library_page(true);
                    }).to_const();
        return live_library_page(
            page,
            scroll,
            open_media,
            cx::Action<void(LibraryCategory)> { [store](LibraryCategory category) {
                store->select_library(category);
            } },
            cx::Action<void(LibraryOrder)> { [store, scroll](LibraryOrder order) {
                if (store->set_library_order(order)) {
                    auto target = scroll;
                    (void)target.request_scroll_to_item(0);
                }
            } },
            open_filter,
            cx::Action<void(LibraryDisplay)> { [store](LibraryDisplay display) {
                store->set_library_display(display);
            } },
            cx::Action<void(bool)> { [store](bool shuffle) {
                store->play_library(shuffle);
            } },
            snapshot.has_library_scope,
            snapshot.bulk_shuffle,
            rstd::move(retry),
            size,
            compact,
            media,
            Some(OpenAlbum { [store](String id) {
                store->play_home_album(id.as_str());
            } }),
            Some(Connect { [store] {
                store->open_mix_management(MixManagementMode::Create);
            } }),
            Some(Connect { [store] {
                store->open_mix_management(MixManagementMode::Link);
            } }),
            focus);
    }
}

[[vui::compose]]
auto content(BackendStore* store, Connect connect, Connect open_settings, vui::Size size,
             WindowHomeViewport* home, LibraryViewport* library, SearchViewport* search,
             DetailViewports* details, MainTab tab, bool compact, Connect open_drawer,
             Connect open_filter, vui::Scalar surface_radius, MediaActionsHandle media,
             OpenMediaComments comments, OpenHomeRadioMenu radio_menu, OpenDescription description,
             MediaRelationActions relations) -> cx::Element {
    using namespace vui;
    const auto snapshot        = cx::read(store->value());
    const auto theme           = mat::current_theme();
    const auto detail_viewport = details->for_page(snapshot->detail_page, snapshot->route);
    const auto returned        = details->restoring(snapshot->detail_page, tab);
    if (returned)
        cx::on_commit(
            [details, store, returned](cx::CommittedContext& context) -> cx::ComposeResult<empty> {
                details->restore_focus(context, *store, returned);
                return Ok(empty {});
            });
    Vec<cx::Element> children;
    const bool       ready        = snapshot->phase == BackendPhase::Ready;
    const bool       detail       = ready && snapshot->route != PageRoute::Root;
    const bool       library_page = ready && ! detail && tab == MainTab::Library;
    const bool       artist       = snapshot->route == PageRoute::Artist;
    const bool       mix          = snapshot->route == PageRoute::Mix;
    const auto header_height = compact && ready ? mat::top_app_bar_collapsed_height() : Scalar(0);
    bool       scrolled      = false;
    if (header_height && detail && detail_viewport) {
        const auto availability =
            cx::require(detail_viewport->scroll.scroll_availability_value(), cx::state_error);
        scrolled = cx::read(availability).can_scroll_backward;
    }
    if (header_height) {
        children.push(
            mat::top_app_bar(
                {
                    .title   = detail ? (artist ? window_text::artist()
                                         : mix  ? window_text::mix()
                                                : window_text::album())
                                      : main_tab_title(tab),
                    .options = { .alignment        = detail ? mat::TopAppBarAlignment::Start
                                                            : mat::TopAppBarAlignment::Center,
                                 .collapsed_height = Some(Scalar(header_height)),
                                 .overlap_fraction = scrolled ? Scalar(1) : Scalar(0),
                                 .container_color  = Some(Color(theme.colors.surface)),
                                 .scrolled_container_color =
                                     Some(Color(theme.colors.surface_container)) },
                    .navigation =
                        [store, details, open_drawer, detail](const mat::ButtonContentScope&) {
                            return mat::icon_button({
                                .label = detail ? window_text::back() : window_text::menu(),
                                .on_click =
                                    [store, details, open_drawer, detail] {
                                        if (detail)
                                            details->back(*store);
                                        else
                                            open_drawer();
                                    },
                                .content = main_icon(detail ? icons::arrow_back : icons::menu),
                            });
                        },
                })
                .key(cx::Key { "page-top-bar"_str }));
    }
    const Size body_size { size.width, rstd::cmp::max(Scalar(0), size.height - header_height) };
    children.push(
        cx::Stack { page_body(store,
                              *snapshot,
                              connect,
                              open_settings,
                              home,
                              library,
                              search,
                              details,
                              detail_viewport,
                              returned ? returned->target.clone() : MediaFocusTarget {},
                              tab,
                              compact,
                              open_filter,
                              body_size,
                              media,
                              comments,
                              radio_menu,
                              description,
                              relations) }
            .style(NodeStyleBuilder {}.width(body_size.width).height(body_size.height).build())
            .key(cx::Key { "page-body"_str }));
    auto style = NodeStyleBuilder {}.width(size.width).height(size.height);
    if (detail || library_page) {
        style.clip({ true, Shape::rectangle({ 0, 0, size.width, size.height }) });
    } else if (! ready || (compact && tab == MainTab::Search)) {
        style.background(theme.colors.surface).radius(surface_radius);
        if (surface_radius > 0)
            style.clip({ true, { 0, 0, size.width, size.height }, surface_radius });
    }
    return cx::column(rstd::move(children)).style(style.build());
}

[[vui::compose]]
auto player_bar(BackendStore* store, const PlaybackActions& actions, vui::Scalar width,
                bool compact, Rc<const PlaybackVolumePopup> volume, MediaActionsHandle media,
                const MediaRelationActions& relations) -> cx::Element {
    const auto player = cx::read(store->player_value());
    const auto track  = player->track;
    const auto info   = cx::read(store->playing_media_value());

    PlaybackViewOptions options { .width                  = width,
                                  .icons                  = playback_icons,
                                  .volume_popup           = rstd::move(volume),
                                  .transparent_background = true,
                                  .compact_play_button    = compact };
    PlaybackBarActions  links;
    if (track && info->song_id > i64()) {
        const auto id = info->song_id;
        if (info->album)
            links.open_album =
                Some(Connect { [store, id, album = *info->album, open = relations.open_album] {
                    if (store->current_song_id() == id) open({ album });
                } });
        if (info->artists && ! info->artists->is_empty())
            links.open_artists = Some(
                Connect { [store, id, artists = info->artists, choose = relations.choose_artists] {
                    if (store->current_song_id() == id) choose(artists, None());
                } });
        if (width >= 820) options.favorite = playing_favorite_slot(store, *info);
    }
    if (play_bar_is_wide(width) && media && track && track->song_id > i64())
        links.more = make_rc<cx::Content>([media, track] [[vui::compose]] {
                         return media_actions_button(*media,
                                                     { MediaKind::Song, track->song_id },
                                                     track->title.as_str(),
                                                     {},
                                                     MediaMenuPlacement::Above);
                     }).to_const();
    return mini_play_bar(*player,
                         { .live = store->playback_position_value() },
                         actions,
                         rstd::move(options),
                         rstd::move(links));
}

[[vui::compose]]
auto queue_popup(BackendStore* store, const PlaybackActions& actions, vui::Size size,
                 mat::ClickAction close) -> cx::Element {
    const auto queue  = cx::read(store->queue_value());
    const auto feed   = cx::read(store->home_feed_value());
    const auto radio  = home_radio(*feed, store->active_home_radio_id());
    const auto radius = page_popup_corner_radius(size);
    auto       scroll = cx::remember_lazy_state();
    const auto layout_snapshot =
        cx::snapshot(cx::require(scroll.layout_info_value(), cx::state_error));
    const auto& layout     = layout_snapshot.value();
    const bool  scrolled   = layout.can_scroll_backward;
    const bool  has_fields = radio && home_radio_has_options(*radio);
    cx::on_change({ has_fields }, [scroll, has_fields, scrolled]() mutable {
        if (has_fields && ! scrolled) (void)scroll.request_scroll_to_item(0);
    });
    auto pane = page_popup_size(size, 400, size.height);
    if (radius > 0) {
        auto header = has_fields ? None<vui::Scalar>() : Some(vui::Scalar(0));
        if (has_fields && layout.viewport_size.width == pane.width)
            header = queue_radio_header_height(layout);
        if (header)
            pane.height = rstd::cmp::min(pane.height,
                                         mat::top_app_bar_collapsed_height() +
                                             queue_content_height(*queue) + *header + radius);
    }
    const auto       inner = page_popup_content(pane);
    QueueViewOptions options { inner.width, inner.height, scroll, playback_icons, radius };
    if (has_fields) {
        auto content =
            cx::RemountContent { [store, feed, radio, width = inner.width] [[vui::compose]] () {
                (void)feed;
                auto group =
                    cx::group(cx::Key { vui::Serial(radio->definition->id.to_primitive()) });
                return home_radio_chips(
                    *radio, width, ConfigureHomeRadio { [store](i64 id, String key, String value) {
                        store->play_home_radio(
                            id, HomeRadioReason::Reconfigure, key.as_str(), value.as_str());
                    } });
            } };
        options.radio_header =
            rstd::rc::make_rc<cx::RemountContent>(rstd::move(content)).to_const();
    }
    const bool restart_available = radio && radio->definition->can_restart;
    const bool restart_busy      = radio && radio->busy;
    auto       restart_label = restart_available
                                   ? Some(String::make(radio->definition->restart_label.as_str()))
                                   : None<String>();
    auto       title =
        queue->title.is_empty() ? window_text::queue() : String::make(queue->title.as_str());
    return page_popup(
        size,
        pane,
        rstd::move(title),
        window_text::back_from_queue(),
        close,
        close,
        play_queue(*queue, actions, rstd::move(options)),
        Some(mat::ButtonSlot { [queue,
                                actions,
                                label = rstd::move(restart_label),
                                restart_busy] [[vui::compose]] (const mat::ButtonContentScope&) {
            return play_queue_actions(*queue, actions, playback_icons, label.clone(), restart_busy);
        } }),
        scrolled);
}

struct SettingsCategoryVisit {
    SettingsRoute route { SettingsRoute::Main };
    vui::PageId   id, parent;
    auto          operator==(const SettingsCategoryVisit&) const -> bool = default;
};

[[vui::compose]]
auto settings_category_page(BackendStore* store, SettingsRoute route) -> SettingsPanelPage {
    return { settings_title(route),
             cx::ContentFor<SettingsPanelViewport> { [store, route] [[vui::compose]] (
                                                         SettingsPanelViewport viewport) {
                 const auto player      = cx::read(store->playback_settings_value());
                 const auto storage     = cx::read(store->storage_settings_value());
                 auto       preferences = cx::read(store->ui_preferences_value()).ui_projection();
                 preferences.fade_ms    = player.fade_ms;
                 preferences.random_playback = player.random;
                 const auto send = PreferencesActions { [store, route](PreferencesCommand command) {
                     store->apply_settings(route, command);
                 } };
                 return preferences_view(
                            route,
                            preferences,
                            send,
                            viewport.size,
                            storage->usage,
                            { .live            = true,
                              .fade_enabled    = player.fade_enabled,
                              .random_enabled  = player.random_enabled,
                              .fit_height      = viewport.fit_height,
                              .storage_loading = storage->loading,
                              .storage_error   = present_optional_message(storage->error) })
                     .reference(viewport.scroll);
             } } };
}

[[vui::compose]]
auto volume_popup(BackendStore* store, cx::NodeRef anchor, Connect close) -> cx::Element {
    using namespace vui;
    using rstd::cmp::max;
    using rstd::cmp::min;
    constexpr Scalar height  = 120;
    constexpr auto   variant = mat::SliderVariant::Legacy;
    const auto       theme   = mat::current_theme();
    const auto       player  = cx::read(store->player_value());
    const bool       enabled = player->connected && player->can_set_volume;
    const auto       focus   = cx::node();
    auto             style   = mat::slider_style(theme, variant);
    const auto       width   = style.thumb_height.unwrap_or(style.thumb_size) * 1.5;
    // The vertical slider measures the track and thumb together along its axis.
    style.length = height - style.thumb_size;
    auto slider =
        mat::slider(
            {
                .label = window_text::volume(),
                .value = player->volume.ratio,
                .on_change =
                    [store](Scalar value) {
                        store->set_volume({ value });
                    },
                .input = { .keyboard_step = .01, .axis = SliderAxis::Vertical, .reversed = true },
                .style = Some(style),
                .reference        = Some(cx::NodeRef(focus)),
                .variant          = variant,
                .label_visibility = mat::SliderLabelVisibility::Never,
                .enabled          = enabled,
            })
            .style(NodeStyleBuilder {}
                       .width(width - 2)
                       .height(height)
                       .horizontal(Alignment::Center)
                       .vertical(Alignment::Center)
                       .enabled(enabled)
                       .build());
    cx::PopupOptions popup;
    popup.backdrop = Color { 0, 0, 0, 0 };
    if (enabled) popup.initial_focus = Some(cx::NodeRef(focus));
    popup.placement = Some(cx::PopupPlacement {
        anchor, cx::Action<Point(Rect, Rect, Size)> { [](Rect button, Rect window, Size pane) {
            const auto start = button.x;
            const auto end   = start + button.width - pane.width;
            const auto fits  = [&](Scalar x) {
                return x >= window.x && x + pane.width <= window.x + window.width;
            };
            const auto button_bottom = button.y + button.height;
            const auto above         = max(Scalar(0), min(window.height, button.y - window.y));
            const auto below =
                max(Scalar(0), min(window.height, window.y + window.height - button_bottom));
            return Point { ! fits(start) && fits(end) ? end : start,
                           above < pane.height && below > above ? button_bottom
                                                                : button.y - pane.height };
        } } });
    return cx::popup(
        cx::Stack { rstd::move(slider) }.style(NodeStyleBuilder {}
                                                   .width(width)
                                                   .height(height)
                                                   .radius(12)
                                                   .background(theme.colors.surface_container)
                                                   .build()),
        [close](PopupCloseReason) {
            close();
        },
        rstd::move(popup));
}

[[vui::compose]]
auto rail_header(bool expanded, bool back, Connect command) -> cx::Element {
    using namespace vui;
    const auto       theme  = mat::current_theme();
    auto             button = mat::icon_button({
        .label    = back ? window_text::back() : window_text::menu(),
        .on_click = command,
        .content  = main_icon(back       ? icons::arrow_back
                              : expanded ? icons::menu_open
                                         : icons::menu),
    });
    Vec<cx::Element> brand;
    if (auto logo = qcm_logo(32))
        brand.push(rstd::move(*logo));
    else
        brand.push(mat::symbol(icons::library_music(), 32, theme.colors.on_surface).unwrap());
    if (expanded)
        brand.push(cx::text("Qcm"_str)
                       .format(theme.typography.get(mat::TypographyRole::TitleLarge).format())
                       .color(theme.colors.on_surface)
                       .style(NodeStyleBuilder {}.vertical(Alignment::Center).build()));
    const auto alignment = expanded ? Alignment::Start : Alignment::Center;
    return cx::Column { cx::Stack { rstd::move(button) }.style(
                            NodeStyleBuilder {}
                                .transform({ .tx = expanded ? Scalar(24) : 0, .ty = 4 })
                                .horizontal(alignment)
                                .build()),
                        cx::row(rstd::move(brand))
                            .style(NodeStyleBuilder {}
                                       .transform({ .tx = expanded ? Scalar(32) : 0 })
                                       .gap(12)
                                       .horizontal(alignment)
                                       .build()) }
        .style(NodeStyleBuilder {}
                   .width(expanded ? expanded_rail_width : collapsed_rail_width)
                   .gap(16)
                   .build());
}

enum class RailPresentation
{
    Collapsed,
    Embedded,
    Modal
};

struct MainNavigationState {
    cx::State<MainTab>             tab;
    cx::State<bool>                drawer, providers_popup;
    cx::State<Option<vui::PageId>> entry_settings;
    cx::State<bool>                about, filter_open;
    cx::State<HomeRadioMenuSlot>   radio_menu;
    cx::State<DescriptionRequest>  description_text;
};

struct MainNavigation : MainNavigationState {
    SelectMainTab select;
    Connect       open_providers, open_settings, open_about, dismiss_drawer;
};

[[vui::compose]]
auto remember_main_navigation(BackendStore* store, DetailViewports* details,
                              LibraryViewport* library, bool entry_page) -> MainNavigation {
    const MainNavigationState state {
        .tab              = cx::state(MainTab::Home),
        .drawer           = cx::state(false),
        .providers_popup  = cx::state(false),
        .entry_settings   = cx::state(Option<vui::PageId> {}),
        .about            = cx::state(false),
        .filter_open      = cx::state(false),
        .radio_menu       = cx::state(HomeRadioMenuSlot {}),
        .description_text = cx::state(DescriptionRequest {}),
    };
    const auto& [tab, drawer, providers, entry_settings, about, filter, radio, description] = state;
    return { state,
             SelectMainTab {
                 [store, details, tab, drawer, filter, radio, description, library](MainTab next) {
                     details->returning = {};
                     store->show_root();
                     library->visible = next == MainTab::Library;
                     (void)tab.set(next);
                     (void)drawer.set(false);
                     (void)filter.set(false);
                     (void)radio.set({});
                     (void)description.set({});
                     store->close_mix_management();
                     if (next == MainTab::Home) store->reload_home();
                 } },
             Connect { [drawer, providers] {
                 (void)drawer.set(false);
                 (void)providers.set(true);
             } },
             Connect { [store, drawer, providers, entry_settings, entry_page] {
                 (void)drawer.set(false);
                 (void)providers.set(false);
                 if (entry_page)
                     (void)entry_settings.update([](const Option<vui::PageId>& current) {
                         return current ? current : Some(vui::new_page_id());
                     });
                 else
                     store->open_provider_admin();
             } },
             Connect { [drawer, about] {
                 (void)drawer.set(false);
                 (void)about.set(true);
             } },
             Connect { [drawer] {
                 (void)drawer.set(false);
             } } };
}

[[vui::compose]]
auto main_rail(MainTab current, RailPresentation presentation, bool expanded, bool back,
               vui::Scalar height, vui::Scalar play_inset, const MainNavigation& nav, Connect menu,
               bool has_caption) -> cx::Element {
    using namespace vui;
    const auto theme    = mat::current_theme();
    const auto width    = expanded ? expanded_rail_width : collapsed_rail_width;
    const bool modal    = presentation == RailPresentation::Modal;
    const bool embedded = presentation == RailPresentation::Embedded;
    const auto position =
        expanded ? mat::NavigationItemIconPosition::Start : mat::NavigationItemIconPosition::Top;
    Vec<cx::Element> items;
    for (auto tab : { MainTab::Home, MainTab::Library, MainTab::Search }) {
        const auto key   = cx::Key { Serial(tab) };
        auto       scope = cx::group(key);
        const auto icon  = tab == MainTab::Home      ? icons::home
                           : tab == MainTab::Library ? icons::library_music
                                                     : icons::search;
        items.push(mat::wide_navigation_rail_item({
                                                      .label    = main_tab_title(tab),
                                                      .selected = current == tab,
                                                      .on_click =
                                                          [select = nav.select, tab] {
                                                              select(tab);
                                                          },
                                                      .options = { .icon_position = position },
                                                      .icon    = main_icon(icon),
                                                  })
                       .key(key));
    }
    Vec<cx::Element> footer;
    if (! has_caption && expanded) {
        footer.push(mat::wide_navigation_rail_item({
            .label    = window_text::provider(),
            .on_click = nav.open_providers,
            .options  = { .icon_position = position },
            .icon     = main_icon(icons::hard_drive),
        }));
        footer.push(mat::wide_navigation_rail_item({
            .label    = settings_title(SettingsRoute::Main),
            .on_click = nav.open_settings,
            .options  = { .icon_position = position },
            .icon     = main_icon(icons::settings),
        }));
    } else if (! has_caption) {
        footer.push(mat::icon_button({ .label    = window_text::provider(),
                                       .on_click = nav.open_providers,
                                       .content  = main_icon(icons::hard_drive) }));
        footer.push(mat::icon_button({ .label    = settings_title(SettingsRoute::Main),
                                       .on_click = nav.open_settings,
                                       .content  = main_icon(icons::settings) }));
    }
    if (expanded)
        footer.push(mat::wide_navigation_rail_item({
            .label    = window_text::about(),
            .on_click = nav.open_about,
            .options  = { .icon_position = position },
            .icon     = main_icon(icons::info),
        }));
    Option<cx::Element> footer_content;
    if (! footer.is_empty())
        footer_content =
            Some(cx::column(rstd::move(footer))
                     .style(NodeStyleBuilder {}
                                .width(width)
                                .horizontal(expanded ? Alignment::Stretch : Alignment::Center)
                                .gap(expanded ? 0 : 12)
                                .build()));
    auto rail_style = NodeStyleBuilder {}.min_height(height);
    if (! embedded) rail_style.width(width);
    auto rail     = mat::wide_navigation_rail(
                        { .items    = rstd::move(items),
                          .expanded = expanded,
                          .options  = { .insets          = { 0, 0, 0, play_inset + 12 },
                                        .header          = Some(rail_header(expanded, back, menu)),
                                        .container_color = Some(Color(theme.colors.surface_container)),
                                        .expanded_width  = Some(Scalar(expanded_rail_width)),
                                        .top_padding     = 12,
                                        .modal           = modal,
                                        .arrangement = presentation == RailPresentation::Collapsed
                                                           ? mat::WideNavigationRailArrangement::Center
                                                           : mat::WideNavigationRailArrangement::Top,
                                        .footer      = rstd::move(footer_content),
                                        .collapsed_arrangement =
                                            embedded ? Some(mat::WideNavigationRailArrangement::Center)
                                                     : None<mat::WideNavigationRailArrangement>() } })
                        .style(rail_style.build());
    auto viewport = NodeStyleBuilder {}
                        .max_width(expanded_rail_width)
                        .height(height)
                        .background(theme.colors.surface_container);
    if (! embedded) viewport.width(width);
    if (modal)
        viewport.clip(
            { true,
              theme.shapes.get(mat::ShapeRole::CornerLarge).resolve({ 0, 0, width, height }) });
    return cx::scroll_view(rstd::move(rail), { .viewport_layout = { .fit_width = true } })
        .style(viewport.build());
}

[[vui::compose]]
auto main_bottom_bar(MainTab current, SelectMainTab select) -> cx::Element {
    using namespace vui;
    const auto       theme = mat::current_theme();
    Vec<cx::Element> items;
    for (auto tab : { MainTab::Home, MainTab::Library, MainTab::Search }) {
        const auto key      = cx::Key { Serial(tab) };
        auto       group    = cx::group(key);
        auto       title    = main_tab_title(tab);
        auto       display  = title.clone();
        const bool selected = current == tab;
        const auto icon     = tab == MainTab::Home      ? icons::home
                              : tab == MainTab::Library ? icons::library_music
                                                        : icons::search;
        items.push(mat::navigation_bar_item(
                       {
                           .label    = rstd::move(title),
                           .selected = selected,
                           .on_click =
                               [select, tab] {
                                   select(tab);
                               },
                           .options = { .label_content =
                                            [display = rstd::move(display),
                                             selected](const mat::ButtonContentScope& scope) {
                                                auto format = scope.text_style.view();
                                                format.bold = selected;
                                                return cx::text(display.as_str())
                                                    .format(format)
                                                    .color(scope.color);
                                            },
                                        .indicator_width = Some(Scalar(64)) },
                           .icon    = main_icon(icon, selected ? 1 : 0),
                       })
                       .key(key));
    }
    return mat::navigation_bar(
        { .items   = rstd::move(items),
          .options = { .container_color = Some(vui::Color(theme.colors.surface_container)) } });
}

[[vui::compose]]
auto window_navigation_effect(BackendStore* store, DetailViewports* details,
                              cx::State<bool> playing_page, Connect back_from_player, Connect quit)
    -> void {
    using namespace vui;
    cx::effect(
        {}, [store, details, playing_page, back_from_player, quit](cx::CommittedContext& context) {
            auto& input = context.session().input();
            input.set_navigation([store, details, playing_page, back_from_player, quit](
                                     EventRouter& router, const InputEvent& event) {
                if (quits_window(event)) {
                    quit();
                    return;
                }
                if (event.type == EventType::KeyDown &&
                    (event.key == vui::Key::Escape || event.key == vui::Key::Cancel) &&
                    ! event.repeat && store->phase() == BackendPhase::Ready) {
                    const auto open = state::read(playing_page.value());
                    if (open && open->value())
                        back_from_player();
                    else
                        details->back(*store);
                    return;
                }
                TabNavigation {}(router, event);
            });
            return cx::EffectLease([&input] {
                input.set_navigation(TabNavigation {});
            });
        });
}

[[vui::compose]]
auto backend_phase_effect(BackendStore* store, DetailViewports* details, BackendPhase phase,
                          const MainNavigation& nav, PlayingPageState playing,
                          cx::State<PlayerPopup>           popup,
                          cx::State<SettingsCategoryVisit> settings_visit) -> void {
    const auto ready = phase == BackendPhase::Ready;
    cx::on_change({ phase }, [store, details, ready, nav, popup, playing, settings_visit] {
        const auto visit = vui::state::read(settings_visit.value());
        if (visit && visit->value().route == SettingsRoute::Network)
            store->close_network_settings();
        (void)settings_visit.set({});
        (void)nav.entry_settings.set(None());
        if (! ready) {
            details->returning = {};
            (void)nav.drawer.set(false);
            (void)popup.set(PlayerPopup::Closed);
            (void)playing.open.set(false);
            (void)playing.lyrics_only.set(false);
            store->set_lyrics_visible(false);
            (void)nav.providers_popup.set(false);
            (void)nav.about.set(false);
            (void)nav.description_text.set({});
        }
    });
}

[[vui::compose]]
auto expanded_player(BackendStore* store, vui::Size size, Rc<const PlaybackState> player,
                     bool lyrics_page, const PlaybackActions& actions, MediaActionsHandle media,
                     OpenMediaComments open_comments) -> cx::Element {
    using namespace vui;
    const auto id         = store->current_song_id();
    const auto lyrics     = cx::read(store->lyrics_value());
    const auto info       = cx::read(store->playing_media_value());
    auto       page_icons = playback_icons;
    page_icons.collapse   = icons::expand_more;
    PlaybackViewOptions options { .width       = size.width,
                                  .icons       = page_icons,
                                  .height      = size.height,
                                  .lyrics_icon = icons::lyrics,
                                  .lyrics_only = lyrics_page };
    options.transparent_background = true;
    if (lyrics->song_id == id) {
        options.lyrics          = lyrics->lines;
        options.lyrics_feedback = { .loading = lyrics->loading, .error = lyrics->error };
        if (lyrics->error)
            options.lyrics_feedback.retry = rstd::rc::make_rc<Connect>([store] {
                                                store->retry_lyrics();
                                            }).to_const();
    }
    if (info->song_id == id) options.favorite = playing_favorite_slot(store, *info);
    if (player->track->song_id > i64()) {
        options.detail_actions =
            rstd::rc::make_rc<cx::Content>([track = player->track,
                                            media,
                                            open_comments] [[vui::compose]] {
                const MediaKey key { MediaKind::Song, track->song_id };
                auto comment = media_comments_button(open_comments, key, track->title.as_str());
                return cx::Row {
                    rstd::move(comment),
                    media_actions_button(
                        *media, key, track->title.as_str(), {}, MediaMenuPlacement::Above)
                }
                    .style(NodeStyleBuilder {}.horizontal(Alignment::Center).build());
            }).to_const();
    }
    const PlaybackPositionSource position { .live = store->playback_position_value() };
    return playing_background(
        { MediaKind::Song, player->track->song_id },
        size,
        cx::Content { [player, position, actions, options = rstd::move(options)] [[vui::compose]] {
            return now_playing_page(*player, position, actions, options);
        } });
}

[[vui::compose]]
auto comments_dialog(BackendStore* store, Rc<const CommentNavigationView> comments,
                     Connect close_comments, vui::Size size, bool compact) -> cx::Element {
    using namespace vui;
    const auto theme      = mat::current_theme();
    const auto pane       = page_popup_size(size, 600, 640);
    const auto edge       = cx::remember([] {
        return NavEdgeBack {};
    });
    auto       decorators = rstd::rc::make_rc<Vec<cx::PageDecorator>>();
    decorators.get()->push(nav_edge_back_decorator(edge));
    const auto body = comments_navigation(
        comments,
        { .dismiss     = close_comments,
          .refresh     = Connect { [store] {
              store->load_comments(false);
          } },
          .more        = Connect { [store] {
              store->load_comments(true);
          } },
          .order       = cx::Action<void(CommentOrder)> { [store](CommentOrder order) {
              store->sort_comments(order);
          } },
          .replies     = cx::Action<bool(PageId, String)> { [store](PageId from, String parent) {
              return store->open_comment_replies(from, rstd::move(parent));
          } },
          .toggle_like = cx::Action<void(String)> { [store](String id) {
              store->toggle_comment_like(rstd::move(id));
          } } },
        CommentPageProjector { [store](PageId id, Serial revision) {
            return store->project_comment_page(id, revision);
        } },
        cx::PopAction { [store](const cx::PopRequest& request) {
            return store->commit_comment_back(request.from, request.to) ? cx::PopDecision::Accepted
                                                                        : cx::PopDecision::Rejected;
        } },
        size,
        pane,
        { .transitions = page_stack_motion(theme.motion.default_spatial, compact),
          .decorators  = decorators.to_const() });
    return page_stack_dialog(
        size,
        pane,
        window_text::comments(),
        nav_edge_back(edge, compact ? pane.width : 0, false, body),
        cx::Action<void(PopupCloseReason)> { [edge, close_comments](PopupCloseReason reason) {
            if (reason == PopupCloseReason::Escape) {
                const auto handled = edge.request_back(cx::BackSource::Keyboard);
                if (! handled || *handled) return;
            }
            close_comments();
        } });
}

[[vui::compose]]
auto window_settings(BackendStore* store, Rc<const ProviderAdminSnapshot> admin,
                     cx::State<Option<vui::PageId>>   entry_settings,
                     cx::State<SettingsCategoryVisit> settings_visit, vui::PageId root,
                     bool entry_popup, bool welcome, vui::Size size, bool compact) -> cx::Element {
    using namespace vui;
    const auto theme     = mat::current_theme();
    const auto owns_root = [store, entry_settings, entry_popup, root](bool at_root) {
        if (entry_popup) {
            const auto opened = vui::state::read(entry_settings.value());
            return opened && opened->value() == Some(PageId(root));
        }
        const auto live = vui::state::read(store->provider_admin_value());
        if (! live) return false;
        const auto& state = *live->value();
        return ! state.onboarding && state.can_navigate && state.path && ! state.path->is_empty() &&
               (*state.path)[usize()].id == root && (! at_root || state.path->len() == usize(1));
    };
    const auto leave_category = [store, settings_visit](const SettingsCategoryVisit& visit) {
        if (settings_visit.set({}).is_err()) return false;
        if (visit.route == SettingsRoute::Network) store->close_network_settings();
        store->flush_ui_preferences();
        return true;
    };
    const auto dismiss =
        Connect { [store, settings_visit, entry_settings, entry_popup, owns_root, leave_category] {
            const auto visit = vui::state::read(settings_visit.value());
            if (! visit || ! owns_root(false)) return;
            if (visit->value().route == SettingsRoute::Network) {
                const auto network = vui::state::read(store->network_settings_value());
                if (! network || network->value()->saving) return;
            }
            if (! leave_category(visit->value())) return;
            if (entry_popup)
                (void)entry_settings.set(None());
            else
                store->dismiss_provider_admin();
        } };
    const auto open_category = cx::Action<void(SettingsRoute)> {
        [store, settings_visit, owns_root, root](SettingsRoute route) {
            const auto current = vui::state::read(settings_visit.value());
            if (! current || current->value().id.value || ! owns_root(true) ||
                ! is_settings_category(route))
                return;
            if (route == SettingsRoute::Network) {
                store->open_network_settings();
                const auto network = vui::state::read(store->network_settings_value());
                if (! network || ! network->value()->list_id.value) return;
            } else if (route == SettingsRoute::Storage) {
                store->load_storage_settings();
            }
            (void)settings_visit.set({ route, new_page_id(), root });
        }
    };

    const auto providers = cx::read(store->providers_value());
    const auto pane      = page_popup_size(size, settings_panel_width, size.height);
    auto       pages     = make_rc<Vec<cx::PageEntry>>();
    const auto add_page  = [&](PageId id, SettingsPanelPage page) {
        pages.get()->push(
            settings_panel_entry(id, size, pane, rstd::move(page), ! pages->is_empty(), dismiss));
    };
    if (entry_popup) {
        Option<Connect> manage;
        if (welcome)
            manage = Some(Connect { [store, dismiss, owns_root] {
                if (! owns_root(true)) return;
                store->provider_admin_command({ ProviderAdminAction::Back });
                dismiss();
            } });
        add_page(root, startup_settings_page(open_category, manage, welcome));
    } else {
        const auto dispatch =
            cx::Action<void(ProviderAdminCommand)> { [store](ProviderAdminCommand command) {
                store->provider_admin_command(command);
            } };
        auto path = admin->path->as_slice();
        for (usize i {}; i < path.len(); ++i) {
            const auto visit = path[i];
            auto       scope = cx::group(cx::Key { visit.id.value });
            add_page(
                visit.id,
                provider_admin_page(i + usize(1) == path.len() ? admin : admin->ancestor(visit),
                                    providers,
                                    dispatch,
                                    open_category));
        }
    }

    const auto                    category = settings_visit.get();
    Rc<const LiveNetworkSnapshot> network;
    const bool                    category_open =
        pages->len() == usize(1) && category.parent == root && category.id.value;
    if (category_open && category.route == SettingsRoute::Network) {
        network = cx::read(store->network_settings_value());
        if (network->list_id.value) {
            const auto dispatch =
                cx::Action<void(LiveNetworkCommand)> { [store](LiveNetworkCommand command) {
                    store->network_settings_command(rstd::move(command));
                } };
            if (network->editor_id.value) {
                add_page(
                    network->list_id,
                    live_network_page(network->list_page(), providers, admin->kinds, dispatch));
                add_page(network->editor_id,
                         live_network_page(network, providers, admin->kinds, dispatch));
            } else {
                add_page(network->list_id,
                         live_network_page(network, providers, admin->kinds, dispatch));
            }
        }
    } else if (category_open) {
        add_page(category.id, settings_category_page(store, category.route));
    }

    const auto count  = pages->len();
    const auto from   = (*pages)[count - usize(1)].id;
    const auto to     = count > usize(1) ? (*pages)[count - usize(2)].id : PageId {};
    const bool locked = (! entry_popup && ! admin->can_navigate) || (network && network->saving);
    const auto policy = locked     ? cx::BackDisposition::Block
                        : to.value ? cx::BackDisposition::Pop
                                   : cx::BackDisposition::Bubble;
    const auto on_pop = cx::PopAction { [store,
                                         from,
                                         to,
                                         policy,
                                         admin,
                                         network,
                                         category,
                                         category_open,
                                         settings_visit,
                                         owns_root,
                                         leave_category](const cx::PopRequest& request) {
        using enum cx::PopDecision;
        if (policy != cx::BackDisposition::Pop || request.from != from || request.to != to ||
            ! owns_root(false))
            return Rejected;
        const auto live = vui::state::read(settings_visit.value());
        if (! live || live->value() != category) return Rejected;
        if (category_open) {
            if (network) {
                if (network->editor_id.value)
                    return store->back_network_settings(LiveNetworkRoute::Network,
                                                        network->route_visit)
                               ? Accepted
                               : Rejected;
                const auto current = vui::state::read(store->network_settings_value());
                if (! current || current->value()->route != LiveNetworkRoute::Network ||
                    current->value()->list_id != from)
                    return Rejected;
            }
            return leave_category(category) ? Accepted : Rejected;
        }
        const auto target = (*admin->path)[admin->path->len() - usize(2)].route;
        return store->back_provider_settings(target, admin->route_visit) ? Accepted : Rejected;
    } };
    return settings_panel(size,
                          pane,
                          { pages.to_const(), Some(cx::BackDisposition(policy)) },
                          on_pop,
                          dismiss,
                          theme.motion.default_spatial,
                          compact);
}

[[vui::compose]]
auto window_dialogs(BackendStore* store, const Rc<const BackendSnapshot>& snapshot,
                    const MainNavigation& nav, LibraryViewport* library, vui::Size size,
                    vui::state::Value<String>        daemon_version,
                    cx::State<SettingsCategoryVisit> settings_visit, cx::State<PlayerPopup> popup,
                    const PlaybackActions& actions, Connect close_comments) -> Vec<cx::Element> {
    using namespace vui;
    const bool       ready            = snapshot->phase == BackendPhase::Ready;
    const bool       welcome          = snapshot->phase == BackendPhase::Welcome;
    const bool       entry_page       = welcome || snapshot->phase == BackendPhase::Offline;
    const bool       back             = ready && snapshot->route != PageRoute::Root;
    const bool       compact          = size.width < compact_width;
    const auto       entry_settings   = nav.entry_settings;
    const auto       about            = nav.about;
    const auto       description_text = nav.description_text;
    const auto       description      = description_text.get().text;
    const auto       filter_open      = nav.filter_open;
    Vec<cx::Element> overlays;
    const auto       admin = cx::read(store->provider_admin_value());
    if (ready && nav.providers_popup.get()) {
        const auto close_providers = Connect { [open = nav.providers_popup] {
            (void)open.set(false);
        } };
        const auto providers = cx::read(store->providers_value());
        overlays.push(
            provider_sync_popup(providers,
                                admin->kinds,
                                size,
                                close_providers,
                                cx::Action<void(i64)> { [store](i64 id) {
                                    store->sync_provider(id);
                                } },
                                cx::Action<void(i64, bool)> { [store](i64 id, bool active) {
                                    store->toggle_library(id, active);
                                } })
                .key(cx::Key { "provider-sync"_str }));
    }
    if (back && description) {
        overlays.push(description_popup(description->as_str(), size, Connect { [description_text] {
                                            (void)description_text.set({});
                                        } })
                          .key(cx::Key { "description"_str }));
    }
    if (ready && about.get()) {
        const auto version = cx::read(daemon_version);
        overlays.push(about_popup(size,
                                  Connect { [about] {
                                      (void)about.set(false);
                                  } },
                                  version.as_str())
                          .key(cx::Key { "about"_str }));
    }
    const auto entry_id    = entry_settings.get();
    const bool entry_popup = entry_page && entry_id.is_some();
    if (entry_popup || (ready && ! admin->onboarding && admin->path && ! admin->path->is_empty())) {
        const auto root = entry_popup ? *entry_id : (*admin->path)[usize()].id;
        overlays.push(window_settings(store,
                                      admin,
                                      entry_settings,
                                      settings_visit,
                                      root,
                                      entry_popup,
                                      welcome,
                                      size,
                                      compact)
                          .key(cx::Key { "settings-panel"_str }));
    }
    if (ready && popup.get() == PlayerPopup::Queue) {
        mat::ClickAction close { [popup] {
            (void)popup.set(PlayerPopup::Closed);
        } };
        overlays.push(queue_popup(store, actions, size, close).key(cx::Key { "queue"_str }));
    }
    if (ready && ! back && nav.tab.get() == MainTab::Library && filter_open.get()) {
        const auto& page   = snapshot->library;
        auto        scroll = library->scroll(page.category);
        overlays.push(
            library_filter_dialog(
                page.category,
                page.filter,
                cx::Action<void(LibraryRules)> { [store, filter_open, scroll](LibraryRules rules) {
                    (void)filter_open.set(false);
                    if (store->set_library_filter(rstd::move(rules))) {
                        auto target = scroll;
                        (void)target.request_scroll_to_item(0);
                    }
                } },
                cx::Action<void(PopupCloseReason)> { [filter_open](PopupCloseReason) {
                    (void)filter_open.set(false);
                } },
                size)
                .key(cx::Key { "library-filter"_str }));
    }
    const auto comments = cx::read(store->comments_value());
    if (ready && comments && comments->current && comments->pages &&
        ! comments->pages->is_empty()) {
        overlays.push(comments_dialog(store, comments, close_comments, size, compact)
                          .key(cx::Key { "comments"_str }));
    }
    return overlays;
}

struct CommentActions {
    OpenMediaComments open;
    Connect           close;
};

[[vui::compose]]
auto remember_comment_actions(BackendStore* store) -> CommentActions {
    const auto focus = cx::remember([] {
        return rstd::rc::make_rc<cx::FocusRequester>();
    });
    const auto open_comments =
        OpenMediaComments { [store, focus](MediaKey key, String title, cx::FocusRequester trigger) {
            if (store->open_comments(rstd::move(key), rstd::move(title))) {
                auto pending   = focus;
                *pending.get() = rstd::move(trigger);
            }
        } };
    const auto close_comments = Connect { [store, focus] {
        store->close_comments();
        (void)focus->request_focus_when_ready();
        auto pending   = focus;
        *pending.get() = {};
    } };
    return { open_comments, close_comments };
}

struct WindowContent {
    BackendStore*                store;
    ClipboardBridge*             clipboard;
    mat::SnackbarHostState       notices;
    Connect                      connect, quit;
    vui::host::WindowCaption*    title_bar;
    vui::state::Value<vui::Size> viewport;
    vui::state::Value<String>    daemon_version;
    WindowHomeViewport*          home;
    LibraryViewport*             library;
    SearchViewport*              search;
    DetailViewports*             details;
};

[[vui::compose]]
auto window_chrome(const WindowContent& window, const MainNavigation& nav,
                   const Rc<const BackendSnapshot>& snapshot, MediaActionsHandle media,
                   OpenMediaComments open_comments, MediaRelationActions relations, vui::Size size,
                   vui::Scalar play_inset, vui::Scalar navigation_height, bool now_playing)
    -> cx::Element {
    using namespace vui;
    const auto store            = window.store;
    const auto details          = window.details;
    const auto ready            = snapshot->phase == BackendPhase::Ready;
    const auto back             = ready && snapshot->route != PageRoute::Root;
    const auto compact          = size.width < compact_width;
    const auto has_caption      = cx::read(window.title_bar->value()).visible;
    const auto current          = nav.tab.get();
    const auto drawer           = nav.drawer;
    const auto filter_open      = nav.filter_open;
    const auto rail_toggled     = cx::state(false);
    const auto description_text = nav.description_text;
    const auto radio_menu       = nav.radio_menu;
    const auto open_radio_menu =
        OpenHomeRadioMenu { [radio_menu](i64 id, cx::NodeRef anchor, cx::FocusRequester focus) {
            if (anchor.id().is_err()) return;
            (void)focus.request_focus();
            (void)radio_menu.set(
                { make_store_rc<HomeRadioMenuOrigin>(HomeRadioMenuOrigin { id, anchor, focus })
                      .to_const() });
        } };
    const bool embed       = size.width >= embedded_rail_width;
    const bool expanded    = embed && ! rail_toggled.get();
    const bool has_rail    = ready && ! compact;
    const auto select      = nav.select;
    const auto open_drawer = Connect { [drawer] {
        (void)drawer.set(true);
    } };
    cx::on_change({ embed }, [embed, drawer, rail_toggled] {
        if (embed) {
            (void)drawer.set(false);
            (void)rail_toggled.set(false);
        }
    });
    const auto rail_menu =
        Connect { [store, details, back, embed, expanded, rail_toggled, open_drawer] {
            if (back)
                details->back(*store);
            else if (embed)
                (void)rail_toggled.set(expanded);
            else
                open_drawer();
        } };

    Vec<cx::Element> layers;
    const Scalar     radius = has_rail ? 16 : 0;
    const auto       page   = [store,
                               window,
                               open_settings = nav.open_settings,
                               details,
                               current,
                               compact,
                               open_drawer,
                               filter_open,
                               radius,
                               media,
                               open_comments,
                               open_radio_menu,
                               description_text,
                               relations] [[vui::compose]] (Size panel_size) -> cx::Element {
        return content(store,
                       window.connect,
                       open_settings,
                       panel_size,
                       window.home,
                       window.library,
                       window.search,
                       details,
                       current,
                       compact,
                       open_drawer,
                       Connect { [filter_open] {
                           (void)filter_open.set(true);
                       } },
                       radius,
                       media,
                       open_comments,
                       open_radio_menu,
                       OpenDescription { [description_text](String text) {
                           if (! text.is_empty())
                               (void)description_text.set(
                                   { make_rc<String>(rstd::move(text)).to_const() });
                       } },
                       relations);
    };
    auto pane = ready ? cx::with_constraints(
                            cx::Key { "main-content"_str },
                            [page](cx::CompositionContext&, LayoutConstraints available) {
                                return page(Size { available.min_width, available.min_height });
                            })
                      : page(size);
    if (ready) {
        const auto source = back ? cx::Key { snapshot->detail_page }
                                 : cx::Key { current == MainTab::Home      ? "main-home"_str
                                             : current == MainTab::Library ? "main-library"_str
                                                                           : "main-search"_str };
        pane              = cx::animated_content(source,
                                                 cx::Content { [content = rstd::move(pane)] {
                                        return content;
                                                 } },
                                                 { .transition = Some(page_replacement_motion()) })
                                .key(cx::Key { "main-content-motion"_str });
    }
    pane = cx::provide(
        { page_context.provides(cx::StableValue { main_page_context(compact, play_inset) }) },
        rstd::move(pane));
    Option<cx::Element> rail;
    if (has_rail)
        rail = Some(main_rail(current,
                              embed ? RailPresentation::Embedded : RailPresentation::Collapsed,
                              expanded,
                              back,
                              size.height,
                              play_inset,
                              nav,
                              rail_menu,
                              has_caption)
                        .key(cx::Key { "main-rail"_str }));
    layers.push(main_chrome_layout(size, rstd::move(rail), rstd::move(pane), navigation_height)
                    .key(cx::Key { "main-pane-layout"_str }));
    if (navigation_height)
        layers.push(cx::Stack { main_bottom_bar(current, select)
                                    .style(NodeStyleBuilder {}
                                               .height(navigation_height)
                                               .width(size.width)
                                               .vertical(Alignment::End)
                                               .build()) }
                        .key(cx::Key { "main-navigation"_str })
                        .style(NodeStyleBuilder {}
                                   .width(size.width)
                                   .height(size.height)
                                   .hit_self(false)
                                   .build()));
    auto chrome = cx::stack(rstd::move(layers))
                      .key(cx::Key { "main-chrome"_str })
                      .style(NodeStyleBuilder {}
                                 .width(size.width)
                                 .height(size.height)
                                 .enabled(! now_playing)
                                 .hit_test_visible(! now_playing)
                                 .build());
    return cx::with_semantics(rstd::move(chrome), { .exclude_subtree = now_playing });
}

[[vui::compose]]
auto main_page(const WindowContent& window, const MainNavigation& nav, PlayingPageState playing,
               MediaActionsHandle media, CommentActions comments, MediaRelationActions relations)
    -> cx::Element {
    using namespace vui;
    using rstd::cmp::max;
    const auto store          = window.store;
    const auto details        = window.details;
    const auto window_size    = window.viewport;
    const auto title_bar      = window.title_bar;
    const auto open_comments  = comments.open;
    const auto size           = cx::read(window_size);
    const auto has_caption    = cx::read(title_bar->value()).visible;
    const auto theme          = mat::current_theme();
    const auto popup          = cx::state(PlayerPopup::Closed);
    const auto settings_visit = cx::state(SettingsCategoryVisit {});
    const auto ui_settings    = cx::read(store->ui_preferences_value());
    const auto playing_page   = playing.open;
    const auto lyrics_only    = playing.lyrics_only;
    const auto radio_menu     = nav.radio_menu;
    const auto radio_popup    = radio_menu.get().origin;
    const auto actions        = playback_actions(store, popup, playing_page, lyrics_only);
    const auto error          = cx::read(store->command_error());
    const bool has_error =
        error && (error->kind != ClientMessageKind::External || ! error->detail.is_empty());
    const auto snapshot   = cx::read(store->value());
    const auto player     = cx::read(store->player_value());
    const bool ready      = snapshot->phase == BackendPhase::Ready;
    const bool welcome    = snapshot->phase == BackendPhase::Welcome;
    const bool entry_page = welcome || snapshot->phase == BackendPhase::Offline;
    auto       presence   = ready ? player->bar_mode : PlaybackBarMode::Hidden;
    if (presence == PlaybackBarMode::Hidden && ready) {
        const auto radio_id = store->active_home_radio_id();
        if (radio_id > i64()) {
            const auto feed  = cx::read(store->home_feed_value());
            const auto radio = home_radio(*feed, radio_id);
            if (radio && radio->busy) presence = PlaybackBarMode::Waiting;
        }
    }
    const auto presentation = playback_presence_progress(presence);
    const bool player_live  = ready && player->bar_mode != PlaybackBarMode::Hidden && player->track;
    const bool player_open  = playing_page.get();
    const bool now_playing  = player_live && player_open;
    const bool narrow_lyrics = size.width < lyrics_split_width;
    const bool lyrics_page   = now_playing && narrow_lyrics && lyrics_only.get();
    cx::on_change({ presence }, [presence, playing_page, actions] {
        const auto open = state::read(playing_page.value());
        if (presence == PlaybackBarMode::Hidden && open && open->value() && actions.control)
            (*actions.control)(PlaybackControl::Collapse);
    });
    const auto back_from_player = cx::remember_action([actions, lyrics_only, window_size] {
        const auto lyrics = state::read(lyrics_only.value());
        const auto bounds = state::read(window_size);
        if (actions.control)
            (*actions.control)(bounds && bounds->value().width < lyrics_split_width && lyrics &&
                                       lyrics->value()
                                   ? PlaybackControl::HideLyrics
                                   : PlaybackControl::Collapse);
    });
    window_navigation_effect(store, details, playing_page, back_from_player, window.quit);
    const bool back    = ready && snapshot->route != PageRoute::Root;
    const bool compact = size.width < compact_width;
    const auto navigation_height =
        ready && compact && ! back ? mat::navigation_bar_height() : Scalar(0);
    const auto play_width  = max(Scalar(0), size.width - 2 * play_bar_margin);
    const auto play_height = play_bar_height(play_width);
    const auto page_bottom = max(Scalar(0), size.height - navigation_height);
    const Rect closed_bar { play_bar_margin,
                            max(Scalar(0), page_bottom - play_bar_margin - play_height),
                            play_width,
                            play_height };
    const auto play_inset = ready ? (page_bottom - closed_bar.y) * presentation : Scalar(0);
    backend_phase_effect(store, details, snapshot->phase, nav, playing, popup, settings_visit);
    Vec<cx::Element>              layers, content_overlays;
    Rc<const PlaybackVolumePopup> volume;
    if (player_live && ! now_playing && play_bar_is_wide(play_width)) {
        auto       volume_scope = cx::group(cx::Key { "main-volume"_str });
        const auto anchor       = cx::node();
        const auto open         = cx::state(false);
        volume = make_rc<PlaybackVolumePopup>(PlaybackVolumePopup { anchor, Connect { [open] {
                                                                        (void)open.set(true);
                                                                    } } })
                     .to_const();
        if (open.get())
            content_overlays.push(volume_popup(store, anchor, Connect { [open] {
                                                   (void)open.set(false);
                                               } })
                                      .key(cx::Key { "volume"_str }));
    }
    layers.push(window_chrome(window,
                              nav,
                              snapshot,
                              media,
                              open_comments,
                              relations,
                              size,
                              play_inset,
                              navigation_height,
                              now_playing));
    if (ready) {
        Option<cx::Element> live;
        if (player_live)
            live = Some(playback_transition(
                size,
                closed_bar,
                now_playing,
                lyrics_page,
                cx::Content { [store,
                               actions,
                               compact,
                               play_width,
                               play_height,
                               volume,
                               player,
                               media,
                               relations,
                               album_art =
                                   ui_settings.playbar_background == PlaybarBackground::AlbumArt] {
                    return playback_bar_surface(
                        { MediaKind::Song, player->track->song_id },
                        album_art,
                        { play_width, play_height },
                        cx::Content {
                            [store, actions, compact, play_width, volume, media, relations] {
                                return player_bar(
                                    store, actions, play_width, compact, volume, media, relations);
                            } });
                } },
                [store, size, player, lyrics_page, actions, media, open_comments] {
                    return expanded_player(
                        store, size, player, lyrics_page, actions, media, open_comments);
                },
                cx::Action<void(bool)> { [actions](bool open) {
                    if (actions.control)
                        (*actions.control)(open ? PlaybackControl::Expand
                                                : PlaybackControl::Collapse);
                } },
                back_from_player));
        layers.push(playback_presence_surface(size,
                                              size.height - closed_bar.y + play_bar_margin,
                                              presence,
                                              presentation,
                                              rstd::move(live))
                        .key(cx::Key { "main-playback"_str }));
    }
    if (ready && has_error) {
        auto format      = theme.typography.get(mat::TypographyRole::BodySmall).format();
        format.max_lines = 1;
        format.overflow  = TextOverflow::Ellipsis;
        layers.push(cx::Stack { cx::text(present_message(*error).as_str())
                                    .format(format)
                                    .color(theme.colors.on_error_container) }
                        .key(cx::Key { "main-error"_str })
                        .style(NodeStyleBuilder {}
                                   .width(size.width)
                                   .height(32)
                                   .padding(8)
                                   .background(theme.colors.error_container)
                                   .build()));
    }

    if (ready && radio_popup) {
        const auto feed = cx::read(store->home_feed_value());
        if (const auto* radio = home_radio(*feed, radio_popup->id)) {
            auto dismiss = Connect { [radio_menu, radio_popup] {
                (void)radio_menu.set({});
                (void)radio_popup->focus.request_focus_when_ready();
            } };
            content_overlays.push(
                home_radio_menu(*radio,
                                radio_popup->anchor,
                                dismiss,
                                ConfigureHomeRadio { [store](i64 id, String key, String value) {
                                    store->play_home_radio(id,
                                                           HomeRadioReason::Reconfigure,
                                                           key.as_str(),
                                                           value.as_str());
                                } },
                                RestartHomeRadio { [store](i64 id) {
                                    store->play_home_radio(id, HomeRadioReason::Restart);
                                } })
                    .key(cx::Key { "radio-options"_str }));
        }
    }
    auto       overlays = window_dialogs(store,
                                         snapshot,
                                         nav,
                                         window.library,
                                         size,
                                         window.daemon_version,
                                         settings_visit,
                                         popup,
                                         actions,
                                         comments.close);
    const auto phase    = snapshot->phase;
    const auto scene    = phase == BackendPhase::Connecting ? BackendPhase::Loading : phase;
    const auto style =
        NodeStyleBuilder {}
            .width(size.width)
            .height(size.height)
            .background(compact ? theme.colors.surface : theme.colors.surface_container)
            .build();
    auto body =
        cx::animated_content(cx::Key { Serial(scene) },
                             cx::Content { [content = cx::stack(rstd::move(layers)).style(style)] {
                                 return content;
                             } },
                             { .transition = phase == BackendPhase::Rejected
                                                 ? None<cx::TimedTransition>()
                                                 : Some(page_replacement_motion()) })
            .style(style);
    Vec<mat::WindowTitleBarAction> actions_in_caption;
    if (has_caption && ready)
        actions_in_caption.push(
            { window_text::provider(), icons::hard_drive(), nav.open_providers });
    if (has_caption && (ready || entry_page))
        actions_in_caption.push(
            { settings_title(SettingsRoute::Main), icons::settings(), nav.open_settings });
    auto frame = window_frame(title_bar,
                              size,
                              cx::window_popup_host(rstd::move(body), rstd::move(content_overlays)),
                              rstd::move(actions_in_caption));
    return cx::window_popup_host(rstd::move(frame), rstd::move(overlays));
}

[[vui::compose]]
auto window_drawer(MainNavigation nav, bool has_caption, vui::Scalar height, cx::NodeRef viewport)
    -> cx::Element {
    return mat::modal_wide_navigation_rail({
        .expanded           = nav.drawer.get(),
        .viewport           = viewport,
        .on_dismiss_request = nav.dismiss_drawer,
        .sheet =
            [nav, has_caption, height] {
                return main_rail(nav.tab.get(),
                                 RailPresentation::Modal,
                                 true,
                                 false,
                                 height,
                                 0,
                                 nav,
                                 nav.dismiss_drawer,
                                 has_caption);
            },
    });
}

[[vui::compose]]
auto window_notices(const mat::SnackbarHostState& notices, vui::Scalar width, vui::Scalar top_inset)
    -> cx::Element {
    using namespace vui;
    const auto extent = rstd::cmp::min(Scalar(480), rstd::cmp::max(Scalar(0), width - 32));
    return cx::Stack {
        cx::Column {
            cx::native(LayoutKind::Leaf).style(NodeStyleBuilder {}.height(32 + top_inset).build()),
            mat::snackbar_host({ .state = notices }) }
            .style(NodeStyleBuilder {}
                       .width(extent)
                       .horizontal(Alignment::Center)
                       .vertical(Alignment::Start)
                       .build())
    }
        .style(NodeStyleBuilder {}.hit_test_visible(false).build());
}

auto media_relations(BackendStore* store, PlayingPageState playing,
                     cx::State<AlbumArtistChoices> chooser) -> MediaRelationActions {
    const auto show_details = Connect { [store, playing] {
        (void)playing.lyrics_only.set(false);
        (void)playing.open.set(false);
        store->set_lyrics_visible(false);
    } };
    const auto open_artist = ActivateMedia { [store, show_details](MediaActivation item) {
        if (store->open_artist(item.key)) show_details();
    } };
    const auto open_album = ActivateMedia { [store, show_details](MediaActivation item) {
        store->open_album(item.key.id.as_str());
        show_details();
    } };
    const auto choose_artists =
        ChooseRelatedArtists { [chooser,
                                open_artist](BrowseRows rows, Option<cx::FocusRequester> focus) {
            if (! rows || rows->is_empty()) return;
            if (rows->len() == usize(1))
                open_artist({ (*rows)[usize()].key });
            else
                (void)chooser.set({ rstd::move(rows), rstd::move(focus) });
        } };
    return { open_album, open_artist, choose_artists };
}

[[vui::compose]]
auto window_content(const WindowContent& window) -> cx::Element {
    const auto store       = window.store;
    const auto clipboard   = window.clipboard;
    const auto snapshot    = cx::read(store->value());
    const auto size        = cx::read(window.viewport);
    const auto has_caption = cx::read(window.title_bar->value()).visible;
    const auto top_inset   = has_caption ? mat::window_title_bar_height : 0;
    const bool ready       = snapshot->phase == BackendPhase::Ready;
    const bool entry =
        snapshot->phase == BackendPhase::Welcome || snapshot->phase == BackendPhase::Offline;
    const auto nav = remember_main_navigation(store, window.details, window.library, entry);
    (void)cx::read(store->current_song_value());
    const auto chooser = cx::state(cx::Key { snapshot->detail_page }, AlbumArtistChoices {});
    const PlayingPageState playing { cx::state(false), cx::state(false) };
    const auto             relations = media_relations(store, playing, chooser);
    const auto             mixes     = cx::read(store->editable_mixes_value());
    const auto             comments  = remember_comment_actions(store);
    const auto             song_rows = cx::remember([store] {
        return store->song_row_access();
    });
    auto                   page      = media_actions_host(
        ReadMediaActions { [store](const MediaKey& key) {
            return store->media_actions(key);
        } },
        DispatchMediaAction { [store, clipboard](MediaActionCommand command) {
            store->dispatch_media_action(
                rstd::move(command),
                cx::Action<void(String)> { [clipboard, token = clipboard->activation](String text) {
                    clipboard->write(token, text.as_str());
                } });
        } },
        Some(OpenMediaComments(comments.open)),
        mixes->rows,
        [window, comments, relations, nav, playing](MediaActionsHandle media) {
            return main_page(window, nav, playing, rstd::move(media), comments, relations);
        },
        Some(MediaPlaylistSource {
            .error      = mixes->error,
            .loading    = mixes->loading,
            .has_more   = mixes->has_more,
            .load       = Connect { [store] {
                store->load_editable_mixes();
            } },
            .management = Some(MediaPlaylistManagement {
                cx::Action<void(const MediaKey&)> { [store](const MediaKey& subject) {
                    store->open_target_mix_management(subject, MixManagementMode::Create);
                } },
                cx::Action<void(const MediaKey&)> { [store](const MediaKey& subject) {
                    store->open_target_mix_management(subject, MixManagementMode::Link);
                } } }) }),
        Some(RelatedMediaNavigation { relations.open_album, relations.choose_artists }),
        song_rows);
    Vec<cx::Element> overlays;
    const auto       choice_state = cx::snapshot(chooser.value());
    const auto&      choices      = choice_state.value();
    if (ready && choices.rows) {
        auto select =
            ActivateMedia { [chooser, open_artist = relations.open_artist](MediaActivation item) {
                if (chooser.set({}).is_ok()) open_artist(rstd::move(item));
            } };
        auto cancel = Connect { [chooser] {
            const auto current = vui::state::read(chooser.value());
            if (current && current->value().rows && chooser.set({}).is_ok()) {
                if (const auto& focus = current->value().focus)
                    (void)focus->request_focus_when_ready();
            }
        } };
        overlays.push(album_artist_picker(choices.rows, select, cancel)
                          .key(cx::Key { "artist-choices"_str }));
    }
    if (ready) {
        const auto management = cx::read(store->mix_management_value());
        if (management->mode != MixManagementMode::Closed)
            overlays.push(mix_management_dialog(*management,
                                                cx::Action<void(String)> { [store](String name) {
                                                    store->create_mix(rstd::move(name));
                                                } },
                                                ActivateMedia { [store](MediaActivation item) {
                                                    store->link_mix(item.key);
                                                } },
                                                Connect { [store] {
                                                    store->load_more_remote_mixes();
                                                } },
                                                cx::Action<void(vui::PopupCloseReason)> {
                                                    [store](vui::PopupCloseReason) {
                                                        store->close_mix_management();
                                                    } },
                                                size)
                              .key(cx::Key { "mix-management"_str }));
    }
    overlays.push(window_notices(window.notices, size.width, top_inset)
                      .key(cx::Key { "notice-overlay"_str }));
    const auto surface = cx::node();
    if (ready && size.width < embedded_rail_width) {
        overlays.push(window_drawer(nav, has_caption, size.height + top_inset, surface)
                          .key(cx::Key { "main-drawer"_str }));
    }
    return cx::provide(
        { page_popup_top_inset.provides(top_inset) },
        cx::window_popup_host(rstd::move(page).reference(surface), rstd::move(overlays)));
}

[[vui::compose]]
auto backend_screen(BackendStore* store, CoverStore* covers, ClipboardBridge* clipboard,
                    mat::SnackbarHostState notices, Connect connect, Connect quit,
                    vui::host::WindowCaption* title_bar, vui::state::Value<vui::Size> viewport,
                    vui::state::Value<SystemAppearance> system_appearance,
                    vui::state::Value<String> daemon_version, WindowHomeViewport* home,
                    LibraryViewport* library, SearchViewport* search, DetailViewports* details)
    -> cx::Element {
    const auto          preferences = cx::read(store->ui_preferences_value());
    const auto          theme       = preferences.theme_projection(cx::read(system_appearance));
    const auto          locales     = cx::remember([] {
        return make_rc<Vec<String>>(vui::host::preferred_locales()).to_const();
    });
    const WindowContent window { store,    clipboard,      notices, connect, quit,   title_bar,
                                 viewport, daemon_version, home,    library, search, details };
    return cx::provide({ current_covers.provides(covers) },
                       cx::with_locale(ui_locale(preferences.language, locales->as_slice()),
                                       mat::with_theme({ .theme = theme, .content = [window] {
                                                            return window_content(window);
                                                        } })));
}

auto wake_provider_auth(Instant deadline, vui::FrameWaker wake) -> coro<void> {
    const auto now = Instant::now();
    if (deadline > now) co_await rstd::async::sleep(deadline - now);
    (void)wake.request();
}

using VersionMailbox = rstd::sync::Arc<rstd::sync::Mutex<Option<String>>>;

void request_window_activation(vui::host::Window& window, ref<str> token) {
    auto result = window.request_activation(token);
    if (result.is_err() && result.unwrap_err() == vui::host::WindowActionError::Failed)
        rstd::io::eprintln("Qcm window activation request failed");
}

auto publish_daemon_version(u16 port, VersionMailbox mailbox, vui::FrameWaker wake) -> coro<void> {
    auto version              = co_await read_daemon_version(port);
    *mailbox->lock().unwrap() = Some(rstd::move(version));
    (void)wake.request();
}
} // namespace
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
auto run_backend_ui(Option<u16> requested_port, Option<String> cache_root, String activation_token,
                    bool diagnostics, Option<u16> debug_port) -> int {
    using namespace vui;
    auto heap = vui::try_memory_heap();
    if (heap.is_err()) {
        rstd::io::eprintln("Could not create the Qcm UI memory heap");
        return 1;
    }
    const auto page_size = heap->page_size();
    rstd::async::FrameAllocatorOptions frame_options;
    frame_options.pool.slab_bytes              = (usize(96 * 1024) / page_size).max(usize(1)) * page_size;
    frame_options.pool.min_slab_bytes          = page_size;
    frame_options.pool.retained_bytes          = usize();
    frame_options.pool.target_blocks_per_slab  = usize(16);
    frame_options.pool.initial_blocks_per_slab = usize(2);
    auto frames = rstd::async::FrameAllocator::try_make_in(*heap, frame_options);
    if (frames.is_err()) {
        rstd::io::eprintln("Could not create the Qcm async frame allocator");
        return 1;
    }
    auto shared_frames = rstd::alloc::SharedAllocator::try_make(frames->clone());
    if (shared_frames.is_err()) {
        rstd::io::eprintln("Could not share the Qcm async frame allocator");
        return 1;
    }
    auto runtime = rstd::async::RuntimeBuilder::multi_thread()
                       .worker_threads(usize(1))
                       .frame_allocator(rstd::move(shared_frames).unwrap())
                       .enable_all()
                       .build();
    if (runtime.is_err()) {
        rstd::io::eprintln("Could not start the Qcm connection runtime");
        return 1;
    }
    Option<debug::DebugServer> debug_server;
    if (debug_port) {
        auto source = debug::MemorySource::make(
            [frames = frames->clone(), heap = heap->clone()](debug::MemoryOperation operation) {
                if (operation == debug::MemoryOperation::Purge) return debug::memory_purge(heap);
                return debug::memory_pools(frames, operation == debug::MemoryOperation::PoolDetails);
            });
        auto started = debug::start_debug_server(runtime->handle(), *debug_port, rstd::move(source));
        if (started.is_err()) {
            rstd::io::eprintln("Could not start the Qcm Vui debug server: {}",
                               started.unwrap_err());
            return 1;
        }
        rstd::io::eprintln("Qcm Vui debug listening on 127.0.0.1:{}", started->port());
        debug_server = Some(rstd::move(started).unwrap());
    }

    if (! requested_port) {
        auto port = runtime->block_on_with(discover_daemon_port);
        if (port.is_err()) {
            rstd::io::eprintln("{}", port.unwrap_err().as_str());
            return 2;
        }
        requested_port = Some(port.unwrap());
    }
    const auto port = *requested_port;
    auto connection = BackendTransport::open(runtime->handle(), port, activation_token.clone());
    if (connection.is_err()) {
        rstd::io::eprintln("Backend UI admission failed: {}", connection.unwrap_err().as_str());
        return 1;
    }

    auto cover_cache_task = rstd::async::AbortOnDropHandle(
        runtime->spawn_with([handle = runtime->handle(), cache_root = rstd::move(cache_root)]() mutable {
            return open_cover_cache(rstd::move(handle), rstd::move(cache_root));
        }));
    auto       transport    = rstd::move(connection).unwrap();
    const auto stop_startup = [&](int status) {
        runtime->block_on_with([&] { return transport.close(); });
        return status;
    };
    auto waited = runtime->block_on_with([&] {
        return rstd::async::timeout(rstd::async::into_future(transport.wait_admission()),
                                    BackendTransport::admission_timeout);
    });
    if (waited.is_err()) {
        rstd::io::eprintln("Backend UI admission timed out");
        return stop_startup(1);
    }
    auto admission = rstd::move(waited).unwrap();
    if (admission.is_err()) {
        rstd::io::eprintln("Backend UI admission failed: {}", admission.unwrap_err().as_str());
        return stop_startup(1);
    }
    if (! admission.unwrap()) return stop_startup(0);
    auto cover_cache = runtime->block_on(rstd::move(cover_cache_task)).unwrap_or(None());

    auto restored_window = WindowSizeSettings::restore();
    if (restored_window.is_err())
        rstd::io::eprintln("Qcm window: {}", restored_window.as_ref().unwrap_err().as_str());
    auto       window_size  = rstd::move(restored_window).unwrap_or(WindowSizeSettings {});
    const auto initial_size = window_size.size();

    host::Application        app;
    host::ApplicationOptions options;
    options.title      = "Qcm";
    options.width      = initial_size.width;
    options.height     = initial_size.height;
    options.validation = false;
    options.decoration = host::WindowDecoration::Client;
    options.app_id     = "io.github.hypengw.Qcm";
    options.client_corner_radius = mat::window_corner_radius;
    host::configure_damage_from_env(options.draw);
    auto opened        = app.open(options);
    if (opened.is_err()) {
        const auto error = opened.unwrap_err();
        rstd::io::eprintln(
            "Qcm window open failed: stage={} vk={}", unsigned(error.stage), int(error.result));
        return stop_startup(1);
    }
    if (app.window()
            .set_minimum_size(WindowSize::minimum_width, WindowSize::minimum_height)
            .is_err())
        return stop_startup(1);
    if (! activation_token.is_empty())
        request_window_activation(app.window(), activation_token.as_str());
    const auto waker = app.window().event_waker();
    if (! waker) return stop_startup(1);

    auto& session = app.session();
    auto& ui      = session.document();
    auto  service = Box<vectext::SystemTextService>::make(vui::memory_allocator(vui::MemoryKind::Text));
    ui.set_text_service(
          Box<TextService>::from_raw(rstd::move(service).into_raw().template cast<TextService>()))
        .unwrap();
    auto root = ui.create<vui::Stack>().unwrap();
    ui.mount(root).unwrap();
    state::Graph graph;
    host::WindowCaption title_bar(app, graph, options.decoration);
    auto viewport =
        graph.cell(qcm_content_size(title_bar, { Scalar(initial_size.width), Scalar(initial_size.height) }))
            .unwrap();
    auto         system_appearance = graph.cell(SystemAppearance {}).unwrap();
    auto         daemon_version    = graph.cell(String()).unwrap();
    auto         version_mailbox   = Some(VersionMailbox::make(None()));
    auto         version_task      = rstd::async::AbortOnDropHandle(
        runtime->spawn_with([port, mailbox = version_mailbox->clone(), wake = *waker]() mutable {
            return publish_daemon_version(port, rstd::move(mailbox), wake);
        }));
    const mat::SnackbarHostState notices;
    const Notify                 notify { [notices](String message) {
        if (! message.is_empty()) (void)notices.show({ .message = rstd::move(message) });
    } };
    auto store_owner = Box<BackendStore, rstd::alloc::SharedAllocator>::make_in(
        store_allocator(), graph, notify, diagnostics);
    auto& store = *store_owner;
    auto ram_source = host::DiagnosticRamSource::make([frames = rstd::move(frames).unwrap()] {
        const auto frame_memory = frames.snapshot();
        const auto ui_stats     = ui_memory_stats();
        auto       areas        = Vec<host::DiagnosticRamArea>::with_capacity(usize(3));
        if (frame_memory.shared_upstream) {
            areas.push(host::DiagnosticRamArea::from_shared_heap("Async"_Str, frame_memory.pool));
        } else {
            const auto mapped = frame_memory.upstream.mapped_bytes + frame_memory.control_bytes;
            areas.push(host::DiagnosticRamArea::independent(
                "Async"_Str, Serial(frame_memory.pool.live_bytes.to_primitive()),
                Serial(mapped.to_primitive())));
        }
        if (ui_stats.store)
            areas.push(host::DiagnosticRamArea::from_shared_heap("Store"_Str, *ui_stats.store));
        if (ui_stats.websocket)
            areas.push(host::DiagnosticRamArea::from_shared_heap("WebSocket"_Str, *ui_stats.websocket));
        return areas;
    });
    if (app.set_diagnostic_ram_source(Some(rstd::move(ram_source))).is_err())
        rstd::io::eprintln("Qcm window: could not configure RAM diagnostics");
    app.set_diagnostics_enabled(store.diagnostics_enabled());
    transport.set_wake(BackendTransport::make_wake([wake = *waker] {
        (void)wake.request();
    }));
    store.adopt(rstd::move(transport));
    auto             system = SystemAppearanceWatcher::start(runtime->handle(), [wake = *waker] {
        (void)wake.request();
    });
    ClipboardBridge  clipboard { app.window(), notices };
    auto             device = app.device_session();
    CoverStore       covers(runtime->handle(), graph, port,
                            device.is_ok() ? Some(device.unwrap()) : None(), [wake = *waker] {
        (void)wake.request();
    }, rstd::move(cover_cache));
    constexpr Serial mib = 1024 * 1024;
    covers.set_retained_limit(Serial(store.ui_preferences().decode_cache_mib) * mib);
    auto gpu_cache_mib = store.ui_preferences().gpu_cache_mib;
    if (app.set_image_retention_bytes(Serial(gpu_cache_mib) * mib).is_err())
        rstd::io::eprintln("Qcm settings: could not configure the GPU image cache");
    // The composition below is destroyed before the store and application it borrows.
    Connect connect { [backend = &store, runtime = runtime->handle(), port, wake = *waker] {
        backend->connect(runtime.clone(), port, [wake] {
            (void)wake.request();
        });
    } };
    auto               collect = WindowCollectStats::from_env(session, options.draw.measure_damage);
    WindowHomeViewport home { .collect = collect ? &*collect : nullptr };
    LibraryViewport    library;
    SearchViewport     search;
    DetailViewports    details(session.input());
    auto            composition = cx::Composition::create(session, root).unwrap();
    WindowCompositionStats composition_stats(composition);
    if (collect) collect->configure_recompose(composition);
    composition
        .set_content(backend_screen(&store,
                                    &covers,
                                    &clipboard,
                                    notices,
                                    connect,
                                    Connect { [application = &app] {
                                        application->request_close();
                                    } },
                                    &title_bar,
                                    viewport.value(),
                                    system_appearance.value(),
                                    daemon_version.value(),
                                    &home,
                                    &library,
                                    &search,
                                    &details))
        .unwrap();
    install_window_shortcuts(session.input());
    Option<Instant>                       auth_deadline;
    Option<rstd::async::JoinHandle<void>> auth_wake;
    Serial                                surface_generation {};
    auto on_wake = [&](const host::HostEvents& events) -> Result<bool, UiError> {
        if (system.advance()) system_appearance.set(system.current()).unwrap();
        if (version_mailbox) {
            auto version = (*version_mailbox)->lock().unwrap()->take();
            if (version) {
                version_mailbox = {};
                daemon_version.set(rstd::move(version).unwrap()).unwrap();
            }
        }
        clipboard.observe(events.input.as_slice());
        const auto store_advanced = store.advance(collect && collect->observes_backend_wakes());
        if (auto token = store.take_activation())
            request_window_activation(app.window(), token->as_str());
        const auto phase = store.phase();
        covers.advance(phase == BackendPhase::Ready || phase == BackendPhase::Welcome,
                       store.cover_scope(), store.image_cache_partition());
        if (store.phase() == BackendPhase::Rejected) app.request_close();
        const auto  size   = events.surface.logical_size;
        const auto& window = app.window();
        if (size.width > 0 && size.height > 0 && window.configured() &&
            ! window.maximized().unwrap_or(false) && ! window.minimized().unwrap_or(false) &&
            ! window.suspended().unwrap_or(false) &&
            window.mode() != Some(host::WindowMode::Fullscreen))
            window_size.observe(size);
        const bool auth_changed = store.provider_auth_deadline() != auth_deadline;
        if (collect)
            collect->backend_wake(events,
                                  store_advanced.transport_events,
                                  store_advanced.state_changed,
                                  store_advanced.position_changed,
                                  store_advanced.playback_changed,
                                  store_advanced.provider_changed,
                                  auth_changed);
        return Ok(store_advanced.needs_advance() || auth_changed);
    };
    auto hooks = host::callback_hooks(
        [&](const host::HostEvents& events) -> Result<empty, UiError> {
            surface_generation = events.surface.generation;
            const auto size    = events.surface.logical_size;
            if (size.width <= 0 || size.height <= 0) return Ok(empty {});
            auto scaled = covers.set_scale(events.surface.scale);
            if (scaled.is_err()) return scaled;
            if (viewport.set(qcm_content_size(title_bar, size)).is_err())
                return Err(UiError::InvalidValue);
            return ui.set_layout(
                root, LayoutStyleBuilder {}.width(size.width).height(size.height).build());
        },
        [&](const AdvanceResult& result) -> Result<empty, UiError> {
            composition_stats.observe();
            if (collect) collect->observe(result, home.page.current_layout_info(), composition);
            if (result.paint_only) return Ok(empty {});
            store.flush_library_preferences();
            const auto& settings = store.ui_preferences();
            app.set_diagnostics_enabled(store.diagnostics_enabled());
            covers.set_retained_limit(Serial(settings.decode_cache_mib) * mib);
            if (gpu_cache_mib != settings.gpu_cache_mib) {
                gpu_cache_mib = settings.gpu_cache_mib;
                if (app.set_image_retention_bytes(Serial(gpu_cache_mib) * mib).is_err())
                    rstd::io::eprintln("Qcm settings: could not configure the GPU image cache");
            }
            const auto deadline = store.provider_auth_deadline();
            if (deadline != auth_deadline) {
                if (auth_wake) auth_wake->abort();
                auth_wake     = None();
                auth_deadline = deadline;
                if (deadline)
                    auth_wake = Some(runtime->spawn_with([deadline = *deadline, wake = *waker] {
                        return wake_provider_auth(deadline, wake);
                    }));
            }
            auto status = composition.last_result();
            if (status && status->is_err()) {
                auto       error = status->unwrap_err();
                const auto source =
                    rstd::ffi::CStr::from_ptr(error.source.file_name()).to_str().unwrap_or(""_str);
                rstd::io::eprintln("Qcm composition failed: stage={} op={} path={} source={}:{}",
                                   unsigned(error.stage),
                                   error.operation.as_str(),
                                   error.path.as_str(),
                                   source,
                                   error.source.line());
                return Err(error.ui.unwrap_or(UiError::InvalidValue));
            }
            (void)title_bar.publish(surface_generation);
            request_library_page(store, library);
            request_search_page(store, search);
            if (const auto snapshot = state::read(store.value())) {
                if (const auto detail = details.find(snapshot->value()->detail_page)) {
                    request_artist_page(store, detail->scroll);
                    request_mix_page(store, detail->scroll);
                }
            }
            details.retain(store);
            return Ok(empty {});
        },
        [&](const host::FrameEvent& event) -> Result<empty, UiError> {
            if (event.frame && event.frame->surface_generation == surface_generation &&
                ! event.resident_images.is_empty())
                covers.observe_resident(event.resident_images.as_slice());
            if (collect) {
                collect->frame_event(event);
                if (collect->wants_render_sample(event)) collect->render_sample(event, app.snapshot());
            }
            return Ok(empty {});
        },
        [] {
            return true;
        });
    auto run = app.run(hooks, on_wake);
    if (debug_server)
        runtime->block_on_with([&] {
            return debug_server->stop();
        });
    composition_stats.finish();
    if (collect) {
        if (run)
            rstd::io::eprintln("Qcm Vui host run pumps={} application_wakes={} advances={} frame_requests={} "
                               "visual_advances={} paint_only_advances={}",
                               run->pumps, run->application_wakes, run->advances, run->frame_requests,
                               run->visual_advances, run->paint_only_advances);
        collect->finish();
    }
    if (auth_wake) auth_wake->abort();
    store.close(*runtime);
    if (run.is_err()) {
        const auto error = run.unwrap_err();
        rstd::io::eprintln("Qcm window run failed: stage={}", unsigned(error.stage));
        if (error.session)
            rstd::io::eprintln("Qcm UI session: stage={} ui={} input={} publish={} apply={}",
                               unsigned(error.session->stage),
                               error.session->ui ? int(*error.session->ui) : -1,
                               error.session->input ? int(*error.session->input) : -1,
                               error.session->publish ? int(*error.session->publish) : -1,
                               error.session->apply ? int(*error.session->apply) : -1);
        return 1;
    }
    if (auto saved = window_size.save(); saved.is_err())
        rstd::io::eprintln("Qcm window: {}", saved.unwrap_err().as_str());
    return 0;
}
} // namespace qcm::vui_ui
