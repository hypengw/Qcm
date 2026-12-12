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
import :window.layout_diagnostics;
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
            context.session(), origin->focus_revision, [this, &store, origin] {
                const auto page = vui::state::read(store.value());
                return returning.get() == origin.get() && page &&
                       page->value()->phase == BackendPhase::Ready &&
                       page->value()->detail_page == origin->page;
            });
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

struct CommentActions {
    OpenMediaComments open;
    Connect           close;
};

struct WindowMedia {
    MediaActionsHandle   actions;
    CommentActions       comments;
    MediaRelationActions relations;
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
    return {
        .control =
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
            },
        .seek =
            [store](SeekRequest request) {
                store->seek(request);
            },
        .set_volume =
            [store](VolumeLevel volume) {
                store->set_volume(volume);
            },
        .select_entry =
            [store](QueueEntryId id) {
                store->select_entry(id);
            },
        .remove_entry =
            [store](QueueEntryId id) {
                store->remove_entry(id);
            },
        .move_entry =
            [store](MoveQueueEntry move) {
                store->move_entry(move);
            },
    };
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

auto playing_favorite_slot(BackendStore* store, const PlayingMedia& media) -> cx::OptionalContent {
    if (media.song_id <= i64()) return {};
    return [store, id = media.song_id, favorite = media.favorite] {
        return playing_favorite_button(store, id, favorite);
    };
}

[[vui::compose]]
auto centered_status(ref<str> text, bool busy, cx::OptionalAction<void()> retry = {})
    -> cx::Element {
    using namespace vui;
    const auto       theme    = mat::current_theme();
    Vec<cx::Element> children;
    children.push(cx::text(text)
                      .format(theme.typography.get(mat::TypographyRole::TitleMedium).format())
                      .color(theme.colors.on_surface)
                      .align_x(Alignment::Center));
    if (busy) {
        children.push(cx::Stack { mat::circular_progress_indicator(
                                      { .extent = Some(Scalar(32)), .label = String::make(text) }) }
                          .align_x(Alignment::Center));
    }
    if (retry)
        children.push(mat::button({ .label = window_text::retry(), .on_click = *retry })
                          .align_x(Alignment::Center));
    return cx::Stack { cx::column(rstd::move(children))
                           .padding(16)
                           .gap(12)
                           .align_x(Alignment::Center)
                           .align_y(Alignment::Center) };
}

struct PageTarget {
    BackendStore*             store;
    Rc<const BackendSnapshot> snapshot;
    cx::State<MainTab>        selected;
    MainTab                   tab;
    bool                      compact;
    vui::Size                 size;
    Rc<DetailViewport>        detail;
    MediaFocusTarget          focus;

    auto current() const -> bool {
        const auto page   = vui::state::read(store->value());
        const auto active = vui::state::read(selected.value());
        return page && page->value().get() == snapshot.get() && active && active->value() == tab;
    }
};

struct PageActions {
    ActivateMedia     open;
    OpenDescription   describe;
    OpenHomeRadioMenu radio_menu;
    Connect           filter;
};

auto page_actions(const WindowContent& window, const MainNavigation& nav, MainTab tab)
    -> PageActions {
    return {
        .open =
            [store = window.store, details = window.details, tab](MediaActivation item) {
                details->open(*store, tab, rstd::move(item));
            },
        .describe =
            [description = nav.description_text](String text) {
                if (! text.is_empty())
                    (void)description.set({ make_rc<String>(rstd::move(text)).to_const() });
            },
        .radio_menu =
            [menu = nav.radio_menu](i64 id, cx::NodeRef anchor, cx::FocusRequester focus) {
                if (anchor.id().is_err()) return;
                (void)focus.request_focus();
                (void)menu.set(
                    { make_store_rc<HomeRadioMenuOrigin>(HomeRadioMenuOrigin { id, anchor, focus })
                          .to_const() });
            },
        .filter =
            [open = nav.filter_open] {
                (void)open.set(true);
            },
    };
}

struct PageEnd {
    usize count;
    using RangeKey = auto (*)() -> cx::Key;
    RangeKey range {};

    auto reached(const cx::LazyLayoutInfo& layout) const -> bool {
        if (! range)
            return usize(layout.item_count) == count && layout.near_end(album_prefetch_lines);
        const auto* data = layout.range(range());
        return data && usize(data->item_count) == count && data->near_end(detail_prefetch_items);
    }
};

[[vui::compose]]
void observe_page_end(const PageTarget& page, cx::LazyState scroll, PageEnd end, Connect load) {
    const auto layout = cx::snapshot(cx::require(scroll.layout_info_value(), cx::state_error));
    if (! end.reached(layout.value())) return;
    cx::on_commit([page, scroll, end, load] {
        if (! page.current()) return;
        const auto live = scroll.current_layout_info();
        if (live && end.reached(*live)) load();
    });
}

[[vui::compose]]
void restore_detail_focus(BackendStore* store, DetailViewports* details,
                          Rc<DetailReturnFocus> origin) {
    cx::on_commit([store, details, origin](cx::CommittedContext& context) {
        details->restore_focus(context, *store, origin);
    });
}

[[vui::compose]]
auto album_commands(BackendStore* store, const AlbumDetailData& detail,
                    const MediaRelationActions& relations, OpenDescription describe)
    -> AlbumDetailActions {
    auto commands = cx::remember(
        { cx::by_identity(detail), relations.open_artist, describe, relations.choose_artists },
        [&] {
            return AlbumDetailActions {
                .append =
                    [store, detail] {
                        store->append_album(detail->album.id.as_str());
                    },
                .toggle_favorite =
                    [store, detail] {
                        store->toggle_album_favorite(detail->album.id.as_str());
                    },
                .open_artist      = relations.open_artist,
                .open_description = describe,
                .choose_artists   = relations.choose_artists,
            };
        });
    const auto favorite = store->album_favorite(detail->album.id.as_str());
    const auto queue    = cx::read(store->queue_value());
    commands.can_append = queue->connected && store->can_append_album(detail->album.id.as_str());
    commands.favorite   = favorite.enabled ? Some(bool(favorite.selected)) : None();
    commands.favorite_pending = favorite.pending;
    return commands;
}

[[vui::compose]]
auto album_page(const PageTarget& page, const WindowMedia& media, OpenDescription describe)
    -> cx::Element {
    const auto& snapshot = *page.snapshot;
    if (snapshot.album_status == DetailStatus::Loading)
        return centered_status(window_text::loading_album().as_str(), true);
    if (snapshot.album_status == DetailStatus::Error) {
        const auto message =
            snapshot.error ? present_message(*snapshot.error) : window_text::album_unavailable();
        return centered_status(message.as_str(), false);
    }
    const auto store  = page.store;
    const auto detail = snapshot.detail;
    auto       tracks = album_detail({
        .detail       = detail,
        .scroll       = page.detail->scroll,
        .activate     = cx::remember_action([store](AlbumTrackSelection track) {
            store->play_song(track.song_id);
        }),
        .compact      = page.compact,
        .actions      = media.actions,
        .commands     = album_commands(store, detail, media.relations, describe),
        .viewport     = Some(vui::Size(page.size)),
        .memory       = page.detail->album,
        .current_song = Some(store->current_song_value()),
    });
    auto       layers = cx::elements({ rstd::move(tracks).key(cx::Key { "album-tracks"_str }) });
    if (snapshot.can_play_album)
        layers.push(detail_play_button(
            window_text::play_album().as_str(),
            [store, detail] {
                store->play_album(detail->album.id.as_str());
            },
            page.detail->scroll));
    return cx::stack(rstd::move(layers)).width(page.size.width).height(page.size.height);
}

[[vui::compose]]
auto artist_page(const PageTarget& page, const PageActions& actions) -> cx::Element {
    const auto  store  = page.store;
    const auto& artist = page.snapshot->artist;
    if (! artist || ! artist->profile) {
        if (artist && artist->error)
            return centered_status(artist->error->as_str(), false, [store] {
                store->retry_artist();
            });
        return centered_status(window_text::loading_artist().as_str(), true);
    }
    const auto scroll = page.detail->scroll;
    if (artist->has_more && artist->append == AlbumLibraryFooter::None)
        observe_page_end(
            page, scroll, { artist->albums->len(), album_library_data_range_key }, [store] {
                store->request_next_artist_page();
            });
    RetryAlbumAppend retry;
    if (artist->append == AlbumLibraryFooter::Error)
        retry = cx::remember_action([store] {
            store->request_next_artist_page(true);
        });
    return artist_detail({
        .artist           = artist->profile,
        .albums           = artist->albums,
        .scroll           = scroll,
        .open             = cx::remember_action([open = actions.open](String id) {
            open({ .key = { MediaKind::Album, id.as_str() } });
        }),
        .order            = artist->order,
        .sort             = cx::remember_action([store, scroll](ArtistAlbumOrder order) {
            if (store->sort_artist_albums(order)) {
                auto target = scroll;
                (void)target.request_scroll_to_item(0);
            }
        }),
        .display          = cx::read(store->artist_display_value()),
        .change_display   = cx::remember_action([store](LibraryDisplay change) {
            store->set_artist_display(change);
        }),
        .toggle_favorite  = cx::remember_action([store] {
            store->toggle_artist_favorite();
        }),
        .favorite_pending = artist->favorite_pending,
        .footer           = artist->append,
        .retry            = rstd::move(retry),
        .size             = page.size,
        .compact          = page.compact,
        .description      = actions.describe,
        .focus            = page.focus,
    });
}

[[vui::compose]]
auto mix_page(const PageTarget& page, const WindowMedia& media, OpenDescription describe)
    -> cx::Element {
    const auto  store = page.store;
    const auto& mix   = page.snapshot->mix;
    if (! mix || ! mix->profile) {
        if (mix && mix->profile_error)
            return centered_status(mix->profile_error->as_str(), false, [store] {
                store->retry_mix_profile();
            });
        return centered_status(window_text::loading_playlist().as_str(), true);
    }
    if (mix->has_more && mix->append == AlbumLibraryFooter::None) {
        const auto count = mix->songs.tracks ? mix->songs.tracks->len() : usize();
        observe_page_end(page, page.detail->scroll, { count, mix_track_range_key }, [store] {
            store->request_next_mix_page();
        });
    }
    RetryAlbumAppend retry;
    if (mix->append == AlbumLibraryFooter::Error)
        retry = cx::remember_action([store] {
            store->request_next_mix_page(true);
        });
    return mix_detail({
        .profile      = mix->profile,
        .rows         = mix->songs,
        .scroll       = page.detail->scroll,
        .play_track   = cx::remember_action([store](AlbumTrackSelection track) {
            store->play_song(track.song_id);
        }),
        .append       = cx::remember_action([store] {
            store->append_mix();
        }),
        .refresh      = cx::remember_action([store] {
            store->refresh_mix();
        }),
        .footer       = mix->append,
        .retry        = rstd::move(retry),
        .size         = page.size,
        .compact      = page.compact,
        .description  = describe,
        .actions      = media.actions,
        .comments     = media.comments.open,
        .current_song = Some(store->current_song_value()),
        .play_playlist =
            [store, id = page.snapshot->detail_page] {
                store->play_mix(id);
            },
        .refreshing = mix->refreshing,
    });
}

[[vui::compose]]
auto home_tab(const PageTarget& page, WindowHomeViewport* home, const PageActions& actions)
    -> cx::Element {
    if (auto* collect = home->collect)
        cx::on_change({}, [collect] {
            collect->reset_home();
        });
    const auto store = page.store;
    const auto feed  = cx::read(store->home_feed_value());
    return live_home_page({
        .home       = page.snapshot->home,
        .feed       = feed,
        .open       = actions.open,
        .play       = cx::remember_action([store](MediaActivation item) {
            store->play_home_media(item.key);
        }),
        .activate   = cx::remember_action([store](HomeCardActivation choice) {
            if (choice.action == HomeCardAction::Radio)
                store->play_home_radio(choice.radio_id);
            else if (choice.target && choice.action == HomeCardAction::Open)
                store->open_media(*choice.target);
            else if (choice.target && choice.action == HomeCardAction::Play)
                store->play_home_media(*choice.target);
        }),
        .radio_menu = actions.radio_menu,
        .viewport   = page.size,
        .scrolling  = home,
        .focus      = page.focus,
    });
}

[[vui::compose]]
auto search_tab(const PageTarget& page, SearchViewport* search, ActivateMedia open,
                MediaActionsHandle media) -> cx::Element {
    const auto store   = page.store;
    const auto results = cx::read(store->search_value());
    const auto scroll  = search->scroll(results->category);
    if (results->has_more && ! results->loading && ! results->error) {
        const auto count = results->rows ? results->rows->len() : usize();
        observe_page_end(page, scroll, { count }, [store, results] {
            const auto current = vui::state::read(store->search_value());
            if (current && current->value().get() == results.get())
                store->request_next_search_page();
        });
    }
    return live_search_page({
        .page     = { .rows      = results->rows,
                      .loading   = results->loading,
                      .has_more  = results->has_more,
                      .submitted = results->submitted,
                      .error     = results->error },
        .edit     = search->edit.clone(),
        .category = results->category,
        .submit =
            [store, search](SearchCategory category) {
                if (auto draft = search->edit.state();
                    draft && store->submit_search(category, draft->text.text()->trim_ascii()))
                    (void)search->scroll(category).request_scroll_to_item(0);
            },
        .open         = cx::remember_action([store, open](MediaActivation item) {
            if (item.key.kind == MediaKind::Song) {
                if (const auto id = item.key.numeric_id()) store->play_song(*id);
            } else {
                open(rstd::move(item));
            }
        }),
        .scroll       = scroll,
        .size         = page.size,
        .compact      = page.compact,
        .retry        = cx::remember_action([store] {
            store->request_next_search_page(true);
        }),
        .current_song = Some(store->current_song_value()),
        .actions      = media,
        .focus        = page.focus,
    });
}

[[vui::compose]]
auto library_tab(const PageTarget& page, LibraryViewport* library, const PageActions& actions,
                 MediaActionsHandle media) -> cx::Element {
    const auto& data   = page.snapshot->library;
    const auto  scroll = library->scroll(data.category);
    const auto  store  = page.store;
    if (data.has_more && data.append == AlbumLibraryFooter::None) {
        const auto count = data.category == LibraryCategory::Albums ? data.albums->len()
                           : data.rows                              ? data.rows->len()
                                                                    : usize();
        observe_page_end(page, scroll, { count }, [store] {
            store->request_next_library_page();
        });
    }
    RetryAlbumAppend retry;
    if (data.append == AlbumLibraryFooter::Error)
        retry = cx::remember_action([store] {
            store->request_next_library_page(true);
        });
    return live_library_page({
        .page     = data,
        .scroll   = scroll,
        .activate = actions.open,
        .select =
            [store](LibraryCategory category) {
                store->select_library(category);
            },
        .set_order =
            [store, scroll](LibraryOrder order) {
                if (store->set_library_order(order)) {
                    auto target = scroll;
                    (void)target.request_scroll_to_item(0);
                }
            },
        .open_filter = actions.filter,
        .change_display =
            [store](LibraryDisplay display) {
                store->set_library_display(display);
            },
        .play =
            [store](bool shuffle) {
                store->play_library(shuffle);
            },
        .has_scope    = page.snapshot->has_library_scope,
        .bulk_shuffle = page.snapshot->bulk_shuffle,
        .retry        = rstd::move(retry),
        .size         = page.size,
        .compact      = page.compact,
        .actions      = media,
        .play_album   = cx::remember_action([store](String id) {
            store->play_home_album(id.as_str());
        }),
        .create_mix =
            [store] {
                store->open_mix_management(MixManagementMode::Create);
            },
        .link_mix =
            [store] {
                store->open_mix_management(MixManagementMode::Link);
            },
        .focus = page.focus,
    });
}

[[vui::compose]]
auto page_body(const WindowContent& window, const MainNavigation& nav, const WindowMedia& media,
               const PageTarget& page) -> cx::Element {
    const auto& snapshot = *page.snapshot;
    const auto  store    = page.store;
    switch (snapshot.phase) {
    case BackendPhase::Connecting:
    case BackendPhase::Loading: return startup_loading(page.size);
    case BackendPhase::Welcome:
        return provider_welcome_page(
            cx::read(store->provider_admin_value()),
            page.size,
            [store](ProviderAdminCommand command) {
                store->provider_admin_command(command);
            },
            nav.open_settings);
    case BackendPhase::Rejected:
        return centered_status(window_text::already_open().as_str(), false);
    case BackendPhase::Offline: {
        const auto message =
            snapshot.error ? present_message(*snapshot.error) : window_text::disconnected();
        return startup_retry(page.size,
                             message.as_str(),
                             cx::action_if(store->can_connect(), window.connect),
                             nav.open_settings);
    }
    case BackendPhase::Ready: break;
    }
    auto       route   = cx::group(cx::Key { snapshot.detail_page });
    const auto actions = cx::remember({ page.tab }, [&] {
        return page_actions(window, nav, page.tab);
    });
    switch (snapshot.route) {
    case PageRoute::Album: return album_page(page, media, actions.describe);
    case PageRoute::Artist: return artist_page(page, actions);
    case PageRoute::Mix: return mix_page(page, media, actions.describe);
    case PageRoute::Root: break;
    }
    switch (page.tab) {
    case MainTab::Home: return home_tab(page, window.home, actions);
    case MainTab::Search: return search_tab(page, window.search, actions.open, media.actions);
    case MainTab::Library: return library_tab(page, window.library, actions, media.actions);
    }
    rstd::unreachable();
}

[[vui::compose]]
auto page_top_bar(const PageTarget& page, const WindowContent& window, const MainNavigation& nav,
                  vui::Scalar height) -> cx::Element {
    using namespace vui;
    const auto theme    = mat::current_theme();
    const auto route    = page.snapshot->route;
    const bool detail   = route != PageRoute::Root;
    bool       scrolled = false;
    if (detail && page.detail) {
        const auto availability =
            cx::require(page.detail->scroll.scroll_availability_value(), cx::state_error);
        scrolled = cx::read(availability).can_scroll_backward;
    }
    return mat::top_app_bar({
        .title   = ! detail                     ? main_tab_title(page.tab)
                   : route == PageRoute::Artist ? window_text::artist()
                   : route == PageRoute::Mix    ? window_text::mix()
                                                : window_text::album(),
        .options = { .alignment =
                         detail ? mat::TopAppBarAlignment::Start : mat::TopAppBarAlignment::Center,
                     .collapsed_height         = Some(Scalar(height)),
                     .overlap_fraction         = scrolled ? Scalar(1) : Scalar(0),
                     .container_color          = Some(Color(theme.colors.surface)),
                     .scrolled_container_color = Some(Color(theme.colors.surface_container)) },
        .navigation =
            [store = window.store, details = window.details, drawer = nav.drawer, detail](
                const mat::ButtonContentScope&) {
                return mat::icon_button({
                    .label = detail ? window_text::back() : window_text::menu(),
                    .on_click =
                        [store, details, drawer, detail] {
                            if (detail)
                                details->back(*store);
                            else
                                (void)drawer.set(true);
                        },
                    .content = main_icon(detail ? icons::arrow_back : icons::menu),
                });
            },
    });
}

struct PageLayout {
    MainTab     tab;
    bool        compact;
    vui::Scalar radius;
};

[[vui::compose]]
auto page_content(const WindowContent& window, const MainNavigation& nav, const WindowMedia& media,
                  PageLayout layout, vui::Size size) -> cx::Element {
    using namespace vui;
    const auto snapshot = cx::read(window.store->value());
    const auto ready    = snapshot->phase == BackendPhase::Ready;
    const auto detail   = ready && snapshot->route != PageRoute::Root;
    const auto returned = window.details->restoring(snapshot->detail_page, layout.tab);
    if (returned) restore_detail_focus(window.store, window.details, returned);
    const auto header = layout.compact && ready ? mat::top_app_bar_collapsed_height() : Scalar(0);
    const PageTarget page {
        .store    = window.store,
        .snapshot = snapshot,
        .selected = nav.tab,
        .tab      = layout.tab,
        .compact  = layout.compact,
        .size     = { size.width, rstd::cmp::max(Scalar(0), size.height - header) },
        .detail   = window.details->for_page(snapshot->detail_page, snapshot->route),
        .focus    = returned ? returned->target.clone() : MediaFocusTarget {},
    };
    Vec<cx::Element> children;
    if (header)
        children.push(page_top_bar(page, window, nav, header).key(cx::Key { "page-top-bar"_str }));
    children.push(cx::Stack { page_body(window, nav, media, page) }
                      .width(page.size.width)
                      .height(page.size.height)
                      .key(cx::Key { "page-body"_str }));
    auto style = NodeStyleBuilder {}.width(size.width).height(size.height);
    if (detail || (ready && layout.tab == MainTab::Library)) {
        style.clip({ true, Shape::rectangle({ 0, 0, size.width, size.height }) });
    } else if (! ready || (layout.compact && layout.tab == MainTab::Search)) {
        style.background(mat::current_theme().colors.surface).radius(layout.radius);
        if (layout.radius > 0)
            style.clip({ true, { 0, 0, size.width, size.height }, layout.radius });
    }
    return cx::column(rstd::move(children)).style(style.build());
}

struct WindowLayout {
    vui::Size   size;
    bool        compact, has_caption;
    vui::Scalar navigation_height;
    vui::Rect   closed_bar;

    auto play_inset(vui::Scalar progress) const -> vui::Scalar {
        const auto bottom = rstd::cmp::max(vui::Scalar(0), size.height - navigation_height);
        return (bottom - closed_bar.y) * progress;
    }
};

[[vui::compose]]
auto window_layout(const WindowContent& window, const BackendSnapshot& snapshot) -> WindowLayout {
    using namespace vui;
    using rstd::cmp::max;
    const auto size    = cx::read(window.viewport);
    const bool caption = cx::read(window.title_bar->value()).visible;
    const bool compact = size.width < compact_width;
    const bool root    = snapshot.phase == BackendPhase::Ready && snapshot.route == PageRoute::Root;
    const auto navigation = root && compact ? mat::navigation_bar_height() : Scalar(0);
    const auto width      = max(Scalar(0), size.width - 2 * play_bar_margin);
    const auto height     = play_bar_height(width);
    const auto top        = max(Scalar(0), size.height - navigation - play_bar_margin - height);
    return { size, compact, caption, navigation, { play_bar_margin, top, width, height } };
}

struct WindowPlayback {
    Rc<const PlaybackState> player;
    PlaybackActions         actions;
    Connect                 back;
    PlaybackBarMode         presence;
    bool                    live, expanded, lyrics_page;
};

[[vui::compose]]
auto remember_window_playback(const WindowContent& window, PlayingPageState playing,
                              cx::State<PlayerPopup> popup, bool ready, vui::Size size)
    -> WindowPlayback {
    const auto store    = window.store;
    const auto actions  = cx::remember([store, popup, playing] {
        return playback_actions(store, popup, playing.open, playing.lyrics_only);
    });
    const auto player   = cx::read(store->player_value());
    auto       presence = ready ? player->bar_mode : PlaybackBarMode::Hidden;
    if (presence == PlaybackBarMode::Hidden && ready) {
        const auto radio_id = store->active_home_radio_id();
        if (radio_id > i64()) {
            const auto feed  = cx::read(store->home_feed_value());
            const auto radio = home_radio(*feed, radio_id);
            if (radio && radio->busy) presence = PlaybackBarMode::Waiting;
        }
    }
    const bool live     = ready && player->bar_mode != PlaybackBarMode::Hidden && player->track;
    const bool expanded = live && playing.open.get();
    const bool lyrics_page =
        expanded && size.width < lyrics_split_width && playing.lyrics_only.get();
    cx::on_change({ presence }, [presence, open = playing.open, actions] {
        const auto current = vui::state::read(open.value());
        if (presence == PlaybackBarMode::Hidden && current && current->value() && actions.control)
            (*actions.control)(PlaybackControl::Collapse);
    });
    const auto back = cx::remember_action(
        [actions, lyrics_only = playing.lyrics_only, viewport = window.viewport] {
            const auto lyrics = vui::state::read(lyrics_only.value());
            const auto bounds = vui::state::read(viewport);
            if (actions.control)
                (*actions.control)(bounds && bounds->value().width < lyrics_split_width && lyrics &&
                                           lyrics->value()
                                       ? PlaybackControl::HideLyrics
                                       : PlaybackControl::Collapse);
        });
    return { player, actions, back, presence, live, expanded, lyrics_page };
}

[[vui::compose]]
auto player_bar(BackendStore* store, const WindowPlayback& playback, const WindowLayout& layout,
                Rc<const PlaybackVolumePopup> volume, const WindowMedia& links_for_media)
    -> cx::Element {
    const auto  width     = layout.closed_bar.width;
    const auto  compact   = layout.compact;
    const auto& actions   = playback.actions;
    const auto& relations = links_for_media.relations;
    const auto& media     = links_for_media.actions;
    const auto& player    = playback.player;
    const auto  track     = player->track;
    const auto  info      = cx::read(store->playing_media_value());

    PlaybackViewOptions options { .width                  = width,
                                  .icons                  = playback_icons,
                                  .volume_popup           = rstd::move(volume),
                                  .transparent_background = true,
                                  .compact_play_button    = compact };
    PlaybackBarActions  links;
    if (track && info->song_id > i64()) {
        const auto id = info->song_id;
        if (info->album)
            links.open_album = [store, id, album = *info->album, open = relations.open_album] {
                if (store->current_song_id() == id) open({ album });
            };
        if (info->artists && ! info->artists->is_empty())
            links.open_artists =
                [store, id, artists = info->artists, choose = relations.choose_artists] {
                    if (store->current_song_id() == id) choose(artists, None());
                };
        if (width >= 820) options.favorite = playing_favorite_slot(store, *info);
    }
    if (play_bar_is_wide(width) && media && track && track->song_id > i64())
        links.more = [media, track] {
            return media_actions_button(*media,
                                        { MediaKind::Song, track->song_id },
                                        track->title.as_str(),
                                        {},
                                        MediaMenuPlacement::Above);
        };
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
        options.radio_header = cx::remember(
            { cx::by_identity(feed->radios), radio->definition->id, inner.width }, [&] {
                cx::RemountContent content = [store, radio = *radio, width = inner.width] {
                    auto group =
                        cx::group(cx::Key { vui::Serial(radio.definition->id.to_primitive()) });
                    return home_radio_chips(
                        radio, width, [store](i64 id, String key, String value) {
                            store->play_home_radio(
                                id, HomeRadioReason::Reconfigure, key.as_str(), value.as_str());
                        });
                };
                return make_rc<cx::RemountContent>(rstd::move(content)).to_const();
            });
    }
    const bool restart_available = radio && radio->definition->can_restart;
    const bool restart_busy      = radio && radio->busy;
    auto       restart_label = restart_available
                                   ? Some(String::make(radio->definition->restart_label.as_str()))
                                   : None<String>();
    auto       title =
        queue->title.is_empty() ? window_text::queue() : String::make(queue->title.as_str());
    return page_popup({
        .window     = size,
        .pane       = pane,
        .title      = rstd::move(title),
        .back_label = window_text::back_from_queue(),
        .back       = close,
        .dismiss    = close,
        .content    = play_queue(*queue, actions, rstd::move(options)),
        .actions =
            [queue, actions, label = rstd::move(restart_label), restart_busy](
                const mat::ButtonContentScope&) {
                return play_queue_actions(
                    *queue, actions, playback_icons, label.clone(), restart_busy);
            },
        .scrolled = scrolled,
    });
}

struct SettingsCategoryVisit {
    SettingsRoute route { SettingsRoute::Main };
    vui::PageId   id, parent;
    auto          operator==(const SettingsCategoryVisit&) const -> bool = default;
};

[[vui::compose]]
auto category_preferences(BackendStore* store, SettingsRoute route, SettingsPanelViewport viewport)
    -> PreferencesViewArgs {
    const auto player           = cx::read(store->playback_settings_value());
    const auto storage          = cx::read(store->storage_settings_value());
    auto       preferences      = cx::read(store->ui_preferences_value()).ui_projection();
    preferences.fade_ms         = player.fade_ms;
    preferences.random_playback = player.random;
    return {
        .route = route,
        .model = rstd::move(preferences),
        .send =
            [store, route](PreferencesCommand command) {
                store->apply_settings(route, command);
            },
        .viewport     = viewport.size,
        .usage        = storage->usage,
        .presentation = { .live            = true,
                          .fade_enabled    = player.fade_enabled,
                          .random_enabled  = player.random_enabled,
                          .fit_height      = viewport.fit_height,
                          .storage_loading = storage->loading,
                          .storage_error   = present_optional_message(storage->error) },
    };
}

[[vui::compose]]
auto settings_category_page(BackendStore* store, SettingsRoute route) -> SettingsPanelPage {
    return {
        .title = settings_title(route),
        .content =
            [store, route](SettingsPanelViewport viewport) {
                return preferences_view(category_preferences(store, route, viewport))
                    .reference(viewport.scroll);
            },
    };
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
        anchor, [](Rect button, Rect window, Size pane) {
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
        } });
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
                       .align_y(Alignment::Center));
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
        .width(expanded ? expanded_rail_width : collapsed_rail_width)
        .gap(16);
}

enum class RailPresentation
{
    Collapsed,
    Embedded,
    Modal
};

[[vui::compose]]
auto remember_main_navigation(BackendStore* store, DetailViewports* details, bool entry_page)
    -> MainNavigation {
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
    return cx::remember({ entry_page }, [&] {
        return MainNavigation {
            state,
            [store, details, tab, drawer, filter, radio, description](MainTab next) {
                details->returning = {};
                store->show_root();
                (void)tab.set(next);
                (void)drawer.set(false);
                (void)filter.set(false);
                (void)radio.set({});
                (void)description.set({});
                store->close_mix_management();
                if (next == MainTab::Home) store->reload_home();
            },
            [drawer, providers] {
                (void)drawer.set(false);
                (void)providers.set(true);
            },
            [store, drawer, providers, entry_settings, entry_page] {
                (void)drawer.set(false);
                (void)providers.set(false);
                if (entry_page)
                    (void)entry_settings.update([](const Option<vui::PageId>& current) {
                        return current ? current : Some(vui::new_page_id());
                    });
                else
                    store->open_provider_admin();
            },
            [drawer, about] {
                (void)drawer.set(false);
                (void)about.set(true);
            },
            [drawer] {
                (void)drawer.set(false);
            }
        };
    });
}

struct MainRailArgs {
    MainTab          current;
    RailPresentation presentation;
    bool             expanded, back;
    vui::Scalar      height, play_inset {};
    bool             has_caption;
    Connect          menu;

    auto width() const -> vui::Scalar {
        return expanded ? expanded_rail_width : collapsed_rail_width;
    }

    auto icon_position() const -> mat::NavigationItemIconPosition {
        return expanded ? mat::NavigationItemIconPosition::Start
                        : mat::NavigationItemIconPosition::Top;
    }
};

[[vui::compose]]
auto main_rail_items(const MainRailArgs& args, SelectMainTab select) -> Vec<cx::Element> {
    using namespace vui;
    Vec<cx::Element> items;
    for (auto tab : { MainTab::Home, MainTab::Library, MainTab::Search }) {
        const auto key   = cx::Key { Serial(tab) };
        auto       scope = cx::group(key);
        const auto icon  = tab == MainTab::Home      ? icons::home
                           : tab == MainTab::Library ? icons::library_music
                                                     : icons::search;
        items.push(
            mat::wide_navigation_rail_item({
                                               .label    = main_tab_title(tab),
                                               .selected = args.current == tab,
                                               .on_click =
                                                   [select, tab] {
                                                       select(tab);
                                                   },
                                               .options = { .icon_position = args.icon_position() },
                                               .icon    = main_icon(icon),
                                           })
                .key(key));
    }
    return items;
}

[[vui::compose]]
auto main_rail_footer(const MainRailArgs& args, const MainNavigation& nav) -> Option<cx::Element> {
    using namespace vui;
    const bool       expanded = args.expanded;
    const auto       position = args.icon_position();
    Vec<cx::Element> footer;
    if (! args.has_caption && expanded) {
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
    } else if (! args.has_caption) {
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
    if (footer.is_empty()) return None();
    return Some(cx::column(rstd::move(footer))
                    .width(args.width())
                    .align_x(expanded ? Alignment::Stretch : Alignment::Center)
                    .gap(expanded ? 0 : 12));
}

[[vui::compose]]
auto main_rail(MainRailArgs args, const MainNavigation& nav) -> cx::Element {
    using namespace vui;
    const auto theme          = mat::current_theme();
    const auto width          = args.width();
    const auto height         = args.height;
    const bool modal          = args.presentation == RailPresentation::Modal;
    const bool embedded       = args.presentation == RailPresentation::Embedded;
    auto       items          = main_rail_items(args, nav.select);
    auto       footer_content = main_rail_footer(args, nav);
    auto rail_style = NodeStyleBuilder {}.min_height(height);
    if (! embedded) rail_style.width(width);
    auto rail     = mat::wide_navigation_rail(
                        { .items    = rstd::move(items),
                          .expanded = args.expanded,
                          .options = { .insets = { 0, 0, 0, args.play_inset + 12 },
                                       .header = Some(rail_header(args.expanded, args.back, args.menu)),
                                       .container_color = Some(Color(theme.colors.surface_container)),
                                       .expanded_width  = Some(Scalar(expanded_rail_width)),
                                       .top_padding     = 12,
                                       .modal           = modal,
                                       .arrangement = args.presentation == RailPresentation::Collapsed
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
auto expanded_player(BackendStore* store, vui::Size size, const WindowPlayback& playback,
                     const WindowMedia& links) -> cx::Element {
    using namespace vui;
    const auto& player        = playback.player;
    const auto& actions       = playback.actions;
    const auto  lyrics_page   = playback.lyrics_page;
    const auto& media         = links.actions;
    const auto& open_comments = links.comments.open;
    const auto  id            = store->current_song_id();
    const auto  lyrics        = cx::read(store->lyrics_value());
    const auto  info          = cx::read(store->playing_media_value());
    auto        page_icons    = playback_icons;
    page_icons.collapse       = icons::expand_more;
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
            options.lyrics_feedback.retry = [store] {
                store->retry_lyrics();
            };
    }
    if (info->song_id == id) options.favorite = playing_favorite_slot(store, *info);
    if (player->track->song_id > i64()) {
        options.detail_actions = [track = player->track, media, open_comments] {
            const MediaKey key { MediaKind::Song, track->song_id };
            return cx::Row {
                media_comments_button(open_comments, key, track->title.as_str()),
                media_actions_button(
                    *media, key, track->title.as_str(), {}, MediaMenuPlacement::Above)
            }
                .align_x(Alignment::Center);
        };
    }
    const PlaybackPositionSource position { .live = store->playback_position_value() };
    return playing_background({ MediaKind::Song, player->track->song_id },
                              size,
                              [player, position, actions, options = rstd::move(options)] {
                                  return now_playing_page(*player, position, actions, options);
                              });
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
    const auto actions = cx::remember({ close_comments }, [store, close_comments] {
        return CommentDialogActions {
            .dismiss = close_comments,
            .refresh =
                [store] {
                    store->load_comments(false);
                },
            .more =
                [store] {
                    store->load_comments(true);
                },
            .order =
                [store](CommentOrder order) {
                    store->sort_comments(order);
                },
            .replies =
                [store](PageId from, String parent) {
                    return store->open_comment_replies(from, rstd::move(parent));
                },
            .toggle_like =
                [store](String id) {
                    store->toggle_comment_like(rstd::move(id));
                },
        };
    });
    const auto body    = comments_navigation(
        { .view    = comments,
          .actions = actions,
          .project =
              [store](PageId id, Serial revision) {
                  return store->project_comment_page(id, revision);
              },
          .on_pop =
              [store](const cx::PopRequest& request) {
                  return store->commit_comment_back(request.from, request.to)
                             ? cx::PopDecision::Accepted
                             : cx::PopDecision::Rejected;
              },
          .window  = size,
          .pane    = pane,
          .options = { .transitions = page_stack_motion(theme.motion.default_spatial, compact),
                       .decorators  = decorators.to_const() } });
    return page_stack_dialog(size,
                             pane,
                             window_text::comments(),
                             nav_edge_back(edge, compact ? pane.width : 0, false, body),
                             [edge, close_comments](PopupCloseReason reason) {
                                 if (reason == PopupCloseReason::Escape) {
                                     const auto handled =
                                         edge.request_back(cx::BackSource::Keyboard);
                                     if (! handled || *handled) return;
                                 }
                                 close_comments();
                             });
}

struct SettingsNavigation {
    BackendStore*                    store;
    cx::State<Option<vui::PageId>>   entry;
    cx::State<SettingsCategoryVisit> category;
    vui::PageId                      root;
    bool                             startup;

    auto owns_root(bool at_root) const -> bool {
        if (startup) {
            const auto opened = vui::state::read(entry.value());
            return opened && opened->value() == Some(vui::PageId(root));
        }
        const auto live = vui::state::read(store->provider_admin_value());
        if (! live) return false;
        const auto& state = *live->value();
        return ! state.onboarding && state.can_navigate && state.path && ! state.path->is_empty() &&
               (*state.path)[usize()].id == root && (! at_root || state.path->len() == usize(1));
    }

    auto leave(const SettingsCategoryVisit& visit) const -> bool {
        if (category.set({}).is_err()) return false;
        if (visit.route == SettingsRoute::Network) store->close_network_settings();
        store->flush_ui_preferences();
        return true;
    }

    void dismiss() const {
        const auto visit = vui::state::read(category.value());
        if (! visit || ! owns_root(false)) return;
        if (visit->value().route == SettingsRoute::Network) {
            const auto network = vui::state::read(store->network_settings_value());
            if (! network || network->value()->saving) return;
        }
        if (! leave(visit->value())) return;
        if (startup)
            (void)entry.set(None());
        else
            store->dismiss_provider_admin();
    }

    void open(SettingsRoute route) const {
        const auto current = vui::state::read(category.value());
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
        (void)category.set({ route, vui::new_page_id(), root });
    }
};

struct SettingsBack {
    SettingsNavigation              nav;
    Rc<const ProviderAdminSnapshot> admin;
    Rc<const LiveNetworkSnapshot>   network;
    SettingsCategoryVisit           category;
    bool                            category_open;
    vui::PageId                     from, to;
    cx::BackDisposition             policy;

    auto pop(const cx::PopRequest& request) const -> cx::PopDecision {
        using enum cx::PopDecision;
        if (policy != cx::BackDisposition::Pop || request.from != from || request.to != to ||
            ! nav.owns_root(false))
            return Rejected;
        const auto live = vui::state::read(nav.category.value());
        if (! live || live->value() != category) return Rejected;
        if (! category_open) {
            const auto target = (*admin->path)[admin->path->len() - usize(2)].route;
            return nav.store->back_provider_settings(target, admin->route_visit) ? Accepted
                                                                                 : Rejected;
        }
        if (network) {
            if (network->editor_id.value)
                return nav.store->back_network_settings(LiveNetworkRoute::Network,
                                                        network->route_visit)
                           ? Accepted
                           : Rejected;
            const auto current = vui::state::read(nav.store->network_settings_value());
            if (! current || current->value()->route != LiveNetworkRoute::Network ||
                current->value()->list_id != from || current->value()->saving)
                return Rejected;
        }
        return nav.leave(category) ? Accepted : Rejected;
    }
};

struct SettingsPages {
    vui::Size              window, pane;
    Connect                dismiss;
    Rc<Vec<cx::PageEntry>> entries { make_rc<Vec<cx::PageEntry>>() };

    void add(vui::PageId id, SettingsPanelPage page) {
        entries.get()->push(settings_panel_entry(
            id, window, pane, rstd::move(page), ! entries->is_empty(), dismiss));
    }
};

[[vui::compose]]
auto settings_root_pages(const SettingsNavigation&              nav,
                         const Rc<const ProviderAdminSnapshot>& admin,
                         ProviderStatusSnapshot providers, bool welcome, vui::Size size)
    -> SettingsPages {
    using namespace vui;
    const auto    store   = nav.store;
    const auto    root    = nav.root;
    const Connect dismiss = [nav] {
        nav.dismiss();
    };
    const cx::Action<void(SettingsRoute)> open_category = [nav](SettingsRoute route) {
        nav.open(route);
    };
    SettingsPages pages { size, page_popup_size(size, settings_panel_width, size.height), dismiss };
    if (nav.startup) {
        cx::OptionalAction<void()> manage;
        if (welcome)
            manage = [store, dismiss, nav] {
                if (! nav.owns_root(true)) return;
                store->provider_admin_command({ ProviderAdminAction::Back });
                dismiss();
            };
        pages.add(root, startup_settings_page(open_category, manage, welcome));
    } else {
        const cx::Action<void(ProviderAdminCommand)> dispatch =
            [store](ProviderAdminCommand command) {
                store->provider_admin_command(command);
            };
        auto path = admin->path->as_slice();
        for (usize i {}; i < path.len(); ++i) {
            const auto visit = path[i];
            auto       scope = cx::group(cx::Key { visit.id.value });
            pages.add(
                visit.id,
                provider_admin_page(i + usize(1) == path.len() ? admin : admin->ancestor(visit),
                                    providers,
                                    dispatch,
                                    open_category));
        }
    }
    return pages;
}

[[vui::compose]]
auto network_settings_pages(SettingsPages pages, const Rc<const LiveNetworkSnapshot>& network,
                            BackendStore* store, ProviderStatusSnapshot providers,
                            ProviderKinds kinds) -> SettingsPages {
    if (! network->list_id.value) return pages;
    const cx::Action<void(LiveNetworkCommand)> dispatch = [store](LiveNetworkCommand command) {
        store->network_settings_command(rstd::move(command));
    };
    const auto list = network->editor_id.value ? network->list_page() : network;
    pages.add(network->list_id, live_network_page(list, providers, kinds, dispatch));
    if (network->editor_id.value)
        pages.add(network->editor_id, live_network_page(network, providers, kinds, dispatch));
    return pages;
}

auto settings_back(const SettingsPages& pages, const SettingsNavigation& nav,
                   const Rc<const ProviderAdminSnapshot>& admin,
                   const Rc<const LiveNetworkSnapshot>&   network,
                   const SettingsCategoryVisit& category, bool category_open) -> SettingsBack {
    using namespace vui;
    const auto count  = pages.entries->len();
    const auto from   = (*pages.entries)[count - usize(1)].id;
    const auto to     = count > usize(1) ? (*pages.entries)[count - usize(2)].id : PageId {};
    const bool locked = (! nav.startup && ! admin->can_navigate) || (network && network->saving);
    const auto policy = locked     ? cx::BackDisposition::Block
                        : to.value ? cx::BackDisposition::Pop
                                   : cx::BackDisposition::Bubble;
    return { nav, admin, network, category, category_open, from, to, policy };
}

[[vui::compose]]
auto settings_stack(const SettingsNavigation& nav, Rc<const ProviderAdminSnapshot> admin,
                    bool welcome, vui::Size size, bool compact) -> SettingsPanelArgs {
    using namespace vui;
    const auto                    store     = nav.store;
    const auto                    providers = cx::read(store->providers_value());
    auto                          pages = settings_root_pages(nav, admin, providers, welcome, size);
    const auto                    category = nav.category.get();
    Rc<const LiveNetworkSnapshot> network;
    const bool                    category_open =
        pages.entries->len() == usize(1) && category.parent == nav.root && category.id.value;
    if (category_open && category.route == SettingsRoute::Network) {
        network = cx::read(store->network_settings_value());
        pages = network_settings_pages(rstd::move(pages), network, store, providers, admin->kinds);
    } else if (category_open) {
        pages.add(category.id, settings_category_page(store, category.route));
    }
    const auto back = settings_back(pages, nav, admin, network, category, category_open);
    return {
        .window   = pages.window,
        .pane     = pages.pane,
        .snapshot = { pages.entries.to_const(), Some(cx::BackDisposition(back.policy)) },
        .on_pop =
            [back](const cx::PopRequest& request) {
                return back.pop(request);
            },
        .dismiss = pages.dismiss,
        .settle  = mat::current_theme().motion.default_spatial,
        .compact = compact,
    };
}

[[vui::compose]]
auto window_settings(const SettingsNavigation& nav, Rc<const ProviderAdminSnapshot> admin,
                     bool welcome, vui::Size size, bool compact) -> cx::Element {
    return settings_panel(settings_stack(nav, rstd::move(admin), welcome, size, compact));
}

struct WindowDialogs {
    cx::State<SettingsCategoryVisit> settings_visit;
    cx::State<PlayerPopup>           player;
    PlaybackActions                  playback;
    Connect                          close_comments;
};

[[vui::compose]]
auto window_provider_sync(BackendStore* store, const ProviderKinds& kinds, vui::Size size,
                          cx::State<bool> open) -> cx::Element {
    return provider_sync_popup({
        .providers = cx::read(store->providers_value()),
        .kinds     = kinds,
        .viewport  = size,
        .close =
            [open] {
                (void)open.set(false);
            },
        .sync           = cx::remember_action([store](i64 id) {
            store->sync_provider(id);
        }),
        .toggle_library = cx::remember_action([store](i64 id, bool active) {
            store->toggle_library(id, active);
        }),
    });
}

[[vui::compose]]
auto window_library_filter(const WindowContent& window, const LiveLibraryPage& page, vui::Size size,
                           cx::State<bool> filter_open) -> cx::Element {
    using namespace vui;
    const auto store  = window.store;
    auto       scroll = window.library->scroll(page.category);
    return library_filter_dialog(
        page.category,
        page.filter,
        [store, filter_open, scroll](LibraryRules rules) {
            (void)filter_open.set(false);
            if (store->set_library_filter(rstd::move(rules))) {
                auto target = scroll;
                (void)target.request_scroll_to_item(0);
            }
        },
        [filter_open](PopupCloseReason) {
            (void)filter_open.set(false);
        },
        size);
}

[[vui::compose]]
auto settings_navigation(BackendStore* store, BackendPhase phase,
                         const ProviderAdminSnapshot& admin, cx::State<Option<vui::PageId>> entry,
                         cx::State<SettingsCategoryVisit> category) -> Option<SettingsNavigation> {
    const auto id = entry.get();
    if ((phase == BackendPhase::Welcome || phase == BackendPhase::Offline) && id)
        return Some(SettingsNavigation { store, entry, category, *id, true });
    if (phase == BackendPhase::Ready && ! admin.onboarding && admin.path &&
        ! admin.path->is_empty())
        return Some(
            SettingsNavigation { store, entry, category, (*admin.path)[usize()].id, false });
    return None();
}

[[vui::compose]]
auto window_dialogs(const WindowContent& window, const Rc<const BackendSnapshot>& snapshot,
                    const MainNavigation& nav, const WindowLayout& layout,
                    const WindowDialogs& dialogs) -> Vec<cx::Element> {
    using namespace vui;
    const auto       store            = window.store;
    const auto       size             = layout.size;
    const auto       compact          = layout.compact;
    const bool       ready            = snapshot->phase == BackendPhase::Ready;
    const bool       welcome          = snapshot->phase == BackendPhase::Welcome;
    const bool       back             = ready && snapshot->route != PageRoute::Root;
    const auto       about            = nav.about;
    const auto       description_text = nav.description_text;
    const auto       description      = description_text.get().text;
    const auto       filter_open      = nav.filter_open;
    Vec<cx::Element> overlays;
    const auto       admin = cx::read(store->provider_admin_value());
    if (ready && nav.providers_popup.get()) {
        overlays.push(window_provider_sync(store, admin->kinds, size, nav.providers_popup)
                          .key(cx::Key { "provider-sync"_str }));
    }
    if (back && description) {
        overlays.push(description_popup(description->as_str(), size, [description_text] {
                          (void)description_text.set({});
                      }).key(cx::Key { "description"_str }));
    }
    if (ready && about.get()) {
        const auto version = cx::read(window.daemon_version);
        overlays.push(about_popup(
                          size,
                          [about] {
                              (void)about.set(false);
                          },
                          version.as_str())
                          .key(cx::Key { "about"_str }));
    }
    if (const auto settings = settings_navigation(
            store, snapshot->phase, *admin, nav.entry_settings, dialogs.settings_visit)) {
        overlays.push(window_settings(*settings, admin, welcome, size, compact)
                          .key(cx::Key { "settings-panel"_str }));
    }
    if (ready && dialogs.player.get() == PlayerPopup::Queue) {
        mat::ClickAction close = [popup = dialogs.player] {
            (void)popup.set(PlayerPopup::Closed);
        };
        overlays.push(
            queue_popup(store, dialogs.playback, size, close).key(cx::Key { "queue"_str }));
    }
    if (ready && ! back && nav.tab.get() == MainTab::Library && filter_open.get()) {
        overlays.push(window_library_filter(window, snapshot->library, size, filter_open)
                          .key(cx::Key { "library-filter"_str }));
    }
    const auto comments = cx::read(store->comments_value());
    if (ready && comments && comments->current && comments->pages &&
        ! comments->pages->is_empty()) {
        overlays.push(comments_dialog(store, comments, dialogs.close_comments, size, compact)
                          .key(cx::Key { "comments"_str }));
    }
    return overlays;
}

[[vui::compose]]
auto remember_comment_actions(BackendStore* store) -> CommentActions {
    return cx::remember([store] {
        const auto focus = make_rc<cx::FocusRequester>();
        return CommentActions {
            .open =
                [store, focus](MediaKey key, String title, cx::FocusRequester trigger) {
                    if (store->open_comments(rstd::move(key), rstd::move(title))) {
                        auto pending   = focus;
                        *pending.get() = rstd::move(trigger);
                    }
                },
            .close =
                [store, focus] {
                    store->close_comments();
                    (void)focus->request_focus_when_ready();
                    auto pending   = focus;
                    *pending.get() = {};
                },
        };
    });
}

struct PagePaneArgs {
    PageLayout  layout;
    vui::Size   size;
    vui::Scalar play_inset;
};

struct ChromeNavigation {
    PagePaneArgs         pane;
    Option<cx::Key>      destination;
    Option<MainRailArgs> rail;
};

auto page_destination(const BackendSnapshot& snapshot, MainTab current) -> Option<cx::Key> {
    if (snapshot.phase != BackendPhase::Ready) return None();
    if (snapshot.route != PageRoute::Root) return Some(cx::Key { snapshot.detail_page });
    return Some(cx::Key { current == MainTab::Home      ? "main-home"_str
                          : current == MainTab::Library ? "main-library"_str
                                                        : "main-search"_str });
}

[[vui::compose]]
auto remember_chrome_navigation(const WindowContent& window, const MainNavigation& nav,
                                const Rc<const BackendSnapshot>& snapshot,
                                const WindowLayout& bounds, vui::Scalar play_inset)
    -> ChromeNavigation {
    using namespace vui;
    const auto store        = window.store;
    const auto details      = window.details;
    const auto ready        = snapshot->phase == BackendPhase::Ready;
    const auto back         = ready && snapshot->route != PageRoute::Root;
    const auto size         = bounds.size;
    const auto compact      = bounds.compact;
    const auto current      = nav.tab.get();
    const auto drawer       = nav.drawer;
    const auto rail_toggled = cx::state(false);
    const bool embed        = size.width >= embedded_rail_width;
    const bool expanded     = embed && ! rail_toggled.get();
    const bool has_rail     = ready && ! compact;
    const auto open_drawer  = [drawer] {
        (void)drawer.set(true);
    };
    cx::on_change({ embed }, [embed, drawer, rail_toggled] {
        if (embed) {
            (void)drawer.set(false);
            (void)rail_toggled.set(false);
        }
    });
    const auto rail_menu = [store, details, back, embed, expanded, rail_toggled, open_drawer] {
        if (back)
            details->back(*store);
        else if (embed)
            (void)rail_toggled.set(expanded);
        else
            open_drawer();
    };
    ChromeNavigation result {
        .pane        = { .layout     = { current, compact, has_rail ? Scalar(16) : Scalar(0) },
                         .size       = size,
                         .play_inset = play_inset },
        .destination = page_destination(*snapshot, current),
    };
    if (has_rail) {
        result.rail = Some(MainRailArgs {
            .current      = current,
            .presentation = embed ? RailPresentation::Embedded : RailPresentation::Collapsed,
            .expanded     = expanded,
            .back         = back,
            .height       = size.height,
            .play_inset   = play_inset,
            .has_caption  = bounds.has_caption,
            .menu         = rail_menu,
        });
    }
    return result;
}

[[vui::compose]]
auto window_page_pane(const WindowContent& window, const MainNavigation& nav,
                      const WindowMedia& media, const PagePaneArgs& pane_args,
                      const Option<cx::Key>& destination) -> cx::Element {
    using namespace vui;
    const auto& [layout, size, play_inset] = pane_args;
    cx::Element pane;
    if (destination) {
        auto content = cx::with_constraints(
            cx::Key { "main-content"_str },
            [window, nav, media, layout](cx::CompositionContext&, LayoutConstraints available) {
                return page_content(
                    window, nav, media, layout, { available.min_width, available.min_height });
            });
        pane = cx::animated_content(*destination,
                                    [content = rstd::move(content)] {
                                        return content;
                                    },
                                    { .transition = Some(page_replacement_motion()) })
                   .key(cx::Key { "main-content-motion"_str });
    } else {
        pane = page_content(window, nav, media, layout, size);
    }
    return cx::provide({ page_context.provides(
                           cx::StableValue { main_page_context(layout.compact, play_inset) }) },
                       rstd::move(pane));
}

[[vui::compose]]
auto window_chrome(const WindowContent& window, const MainNavigation& nav,
                   const Rc<const BackendSnapshot>& snapshot, const WindowMedia& media,
                   const WindowLayout& bounds, vui::Scalar play_inset, bool now_playing)
    -> cx::Element {
    using namespace vui;
    const auto size              = bounds.size;
    const auto navigation_height = bounds.navigation_height;
    const auto navigation = remember_chrome_navigation(window, nav, snapshot, bounds, play_inset);
    auto       pane = window_page_pane(window, nav, media, navigation.pane, navigation.destination);
    Option<cx::Element> rail;
    if (navigation.rail)
        rail = Some(main_rail(*navigation.rail, nav).key(cx::Key { "main-rail"_str }));
    Vec<cx::Element> layers;
    layers.push(main_chrome_layout(size, rstd::move(rail), rstd::move(pane), navigation_height)
                    .key(cx::Key { "main-pane-layout"_str }));
    if (navigation_height)
        layers.push(cx::Stack { main_bottom_bar(navigation.pane.layout.tab, nav.select)
                                    .height(navigation_height)
                                    .width(size.width)
                                    .align_y(Alignment::End) }
                        .key(cx::Key { "main-navigation"_str })
                        .width(size.width)
                        .height(size.height)
                        .hit_self(false));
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

struct VolumeMenu {
    Rc<const PlaybackVolumePopup> target;
    cx::State<bool>               open;
};

[[vui::compose]]
auto remember_volume_menu(const WindowPlayback& playback, const WindowLayout& layout)
    -> Option<VolumeMenu> {
    if (! playback.live || playback.expanded || ! play_bar_is_wide(layout.closed_bar.width))
        return None();
    auto       scope  = cx::group(cx::Key { "main-volume"_str });
    const auto anchor = cx::node();
    const auto open   = cx::state(false);
    const auto target = cx::remember([anchor, open] {
        return make_rc<PlaybackVolumePopup>(PlaybackVolumePopup { anchor,
                                                                  [open] {
                                                                      (void)open.set(true);
                                                                  } })
            .to_const();
    });
    return Some(VolumeMenu { target, open });
}

[[vui::compose]]
auto content_popups(BackendStore* store, const MainNavigation& nav, bool ready,
                    const Option<VolumeMenu>& volume) -> Vec<cx::Element> {
    Vec<cx::Element> content_overlays;
    if (volume && volume->open.get()) {
        content_overlays.push(volume_popup(store, volume->target->anchor, [open = volume->open] {
                                  (void)open.set(false);
                              }).key(cx::Key { "volume"_str }));
    }
    const auto radio_menu  = nav.radio_menu;
    const auto radio_popup = radio_menu.get().origin;
    if (ready && radio_popup) {
        const auto feed = cx::read(store->home_feed_value());
        if (const auto* radio = home_radio(*feed, radio_popup->id)) {
            auto dismiss = [radio_menu, radio_popup] {
                (void)radio_menu.set({});
                (void)radio_popup->focus.request_focus_when_ready();
            };
            content_overlays.push(home_radio_menu(
                                      *radio,
                                      radio_popup->anchor,
                                      dismiss,
                                      [store](i64 id, String key, String value) {
                                          store->play_home_radio(id,
                                                                 HomeRadioReason::Reconfigure,
                                                                 key.as_str(),
                                                                 value.as_str());
                                      },
                                      [store](i64 id) {
                                          store->play_home_radio(id, HomeRadioReason::Restart);
                                      })
                                      .key(cx::Key { "radio-options"_str }));
        }
    }
    return content_overlays;
}

[[vui::compose]]
auto window_player(BackendStore* store, const WindowLayout& layout, const WindowPlayback& playback,
                   const WindowMedia& media, Rc<const PlaybackVolumePopup> volume) -> cx::Element {
    const auto background = cx::read(store->ui_preferences_value()).playbar_background;
    return playback_transition(
        layout.size,
        layout.closed_bar,
        playback.expanded,
        playback.lyrics_page,
        [store, layout, playback, media, volume, background] {
            return playback_bar_surface({ MediaKind::Song, playback.player->track->song_id },
                                        background == PlaybarBackground::AlbumArt,
                                        { layout.closed_bar.width, layout.closed_bar.height },
                                        [store, layout, playback, volume, media] {
                                            return player_bar(
                                                store, playback, layout, volume, media);
                                        });
        },
        [store, size = layout.size, playback, media] {
            return expanded_player(store, size, playback, media);
        },
        [actions = playback.actions](bool open) {
            if (actions.control)
                (*actions.control)(open ? PlaybackControl::Expand : PlaybackControl::Collapse);
        },
        playback.back);
}

[[vui::compose]]
auto window_scene(const WindowContent& window, const MainNavigation& nav,
                  const Rc<const BackendSnapshot>& snapshot, const WindowLayout& layout,
                  const WindowMedia& media, const WindowPlayback& playback,
                  Rc<const PlaybackVolumePopup> volume) -> cx::Element {
    using namespace vui;
    const auto       store    = window.store;
    const auto       size     = layout.size;
    const auto       compact  = layout.compact;
    const auto       theme    = mat::current_theme();
    const bool       ready    = snapshot->phase == BackendPhase::Ready;
    const auto       progress = playback_presence_progress(playback.presence);
    const auto       inset    = ready ? layout.play_inset(progress) : Scalar(0);
    Vec<cx::Element> layers;
    layers.push(window_chrome(window, nav, snapshot, media, layout, inset, playback.expanded));
    if (ready) {
        Option<cx::Element> live;
        if (playback.live)
            live = Some(window_player(store, layout, playback, media, rstd::move(volume)));
        layers.push(playback_presence_surface(size,
                                              size.height - layout.closed_bar.y + play_bar_margin,
                                              playback.presence,
                                              progress,
                                              rstd::move(live))
                        .key(cx::Key { "main-playback"_str }));
    }
    const auto error = cx::read(store->command_error());
    const bool has_error =
        error && (error->kind != ClientMessageKind::External || ! error->detail.is_empty());
    if (ready && has_error) {
        auto format      = theme.typography.get(mat::TypographyRole::BodySmall).format();
        format.max_lines = 1;
        format.overflow  = TextOverflow::Ellipsis;
        layers.push(cx::Stack { cx::text(present_message(*error).as_str())
                                    .format(format)
                                    .color(theme.colors.on_error_container) }
                        .key(cx::Key { "main-error"_str })
                        .width(size.width)
                        .height(32)
                        .padding(8)
                        .background(theme.colors.error_container));
    }

    const auto phase = snapshot->phase;
    const auto scene = phase == BackendPhase::Connecting ? BackendPhase::Loading : phase;
    const auto style =
        NodeStyleBuilder {}
            .width(size.width)
            .height(size.height)
            .background(compact ? theme.colors.surface : theme.colors.surface_container)
            .build();
    return cx::animated_content(cx::Key { Serial(scene) },
                                [content = cx::stack(rstd::move(layers)).style(style)] {
                                    return content;
                                },
                                { .transition = phase == BackendPhase::Rejected
                                                    ? None<cx::TimedTransition>()
                                                    : Some(page_replacement_motion()) })
        .style(style);
}

[[vui::compose]]
auto caption_actions(const MainNavigation& nav, BackendPhase phase, bool has_caption)
    -> Vec<mat::WindowTitleBarAction> {
    const bool ready      = phase == BackendPhase::Ready;
    const bool entry_page = phase == BackendPhase::Welcome || phase == BackendPhase::Offline;
    Vec<mat::WindowTitleBarAction> actions_in_caption;
    if (has_caption && ready)
        actions_in_caption.push(
            { window_text::provider(), icons::hard_drive(), nav.open_providers });
    if (has_caption && (ready || entry_page))
        actions_in_caption.push(
            { settings_title(SettingsRoute::Main), icons::settings(), nav.open_settings });
    return actions_in_caption;
}

[[vui::compose]]
auto main_page(const WindowContent& window, const MainNavigation& nav,
               const Rc<const BackendSnapshot>& snapshot, const WindowLayout& layout,
               PlayingPageState playing, const WindowMedia& media) -> cx::Element {
    const bool ready          = snapshot->phase == BackendPhase::Ready;
    const auto popup          = cx::state(PlayerPopup::Closed);
    const auto settings_visit = cx::state(SettingsCategoryVisit {});
    const auto playback = remember_window_playback(window, playing, popup, ready, layout.size);
    const auto volume   = remember_volume_menu(playback, layout);
    window_navigation_effect(
        window.store, window.details, playing.open, playback.back, window.quit);
    backend_phase_effect(
        window.store, window.details, snapshot->phase, nav, playing, popup, settings_visit);

    auto scene = window_scene(window,
                              nav,
                              snapshot,
                              layout,
                              media,
                              playback,
                              volume ? volume->target : Rc<const PlaybackVolumePopup> {});
    auto menus = content_popups(window.store, nav, ready, volume);
    auto frame = window_frame(window.title_bar,
                              layout.size,
                              cx::window_popup_host(rstd::move(scene), rstd::move(menus)),
                              caption_actions(nav, snapshot->phase, layout.has_caption));
    auto dialogs = window_dialogs(window,
                                  snapshot,
                                  nav,
                                  layout,
                                  { .settings_visit = settings_visit,
                                    .player         = popup,
                                    .playback       = playback.actions,
                                    .close_comments = media.comments.close });
    return cx::window_popup_host(rstd::move(frame), rstd::move(dialogs));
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
                return main_rail({ .current      = nav.tab.get(),
                                   .presentation = RailPresentation::Modal,
                                   .expanded     = true,
                                   .back         = false,
                                   .height       = height,
                                   .has_caption  = has_caption,
                                   .menu         = nav.dismiss_drawer },
                                 nav);
            },
    });
}

[[vui::compose]]
auto window_notices(const mat::SnackbarHostState& notices, vui::Scalar width, vui::Scalar top_inset)
    -> cx::Element {
    using namespace vui;
    const auto extent = rstd::cmp::min(Scalar(480), rstd::cmp::max(Scalar(0), width - 32));
    return cx::Stack { cx::Column { cx::native(LayoutKind::Leaf).height(32 + top_inset),
                                    mat::snackbar_host({ .state = notices }) }
                           .width(extent)
                           .align_x(Alignment::Center)
                           .align_y(Alignment::Start) }
        .hit_test_visible(false);
}

auto media_relations(BackendStore* store, PlayingPageState playing,
                     cx::State<AlbumArtistChoices> chooser) -> MediaRelationActions {
    const auto show_details = [store, playing] {
        (void)playing.lyrics_only.set(false);
        (void)playing.open.set(false);
        store->set_lyrics_visible(false);
    };
    const ActivateMedia open_artist = [store, show_details](MediaActivation item) {
        if (store->open_artist(item.key)) show_details();
    };
    return {
        .open_album =
            [store, show_details](MediaActivation item) {
                store->open_album(item.key.id.as_str());
                show_details();
            },
        .open_artist = open_artist,
        .choose_artists =
            [chooser, open_artist](BrowseRows rows, Option<cx::FocusRequester> focus) {
                if (! rows || rows->is_empty()) return;
                if (rows->len() == usize(1))
                    open_artist({ (*rows)[usize()].key });
                else
                    (void)chooser.set({ rstd::move(rows), rstd::move(focus) });
            },
    };
}

struct MediaBindings {
    ReadMediaActions        read;
    DispatchMediaAction     dispatch;
    Connect                 load;
    MediaPlaylistManagement management;
    SongRowHandle           song_rows;
};

[[vui::compose]]
auto remember_media_bindings(BackendStore* store, ClipboardBridge* clipboard) -> MediaBindings {
    return cx::remember([store, clipboard] {
        return MediaBindings {
            .read = [store](const MediaKey& key) { return store->media_actions(key); },
            .dispatch = [store, clipboard](MediaActionCommand command) {
                store->dispatch_media_action(rstd::move(command),
                    [clipboard, token = clipboard->activation](String text) {
                        clipboard->write(token, text.as_str());
                    });
            },
            .load = [store] { store->load_editable_mixes(); },
            .management = {
                .create = [store](const MediaKey& subject) {
                    store->open_target_mix_management(subject, MixManagementMode::Create);
                },
                .link = [store](const MediaKey& subject) {
                    store->open_target_mix_management(subject, MixManagementMode::Link);
                },
            },
            .song_rows = store->song_row_access(),
        };
    });
}

[[vui::compose]]
auto window_media_host(const WindowContent& window, const MainNavigation& nav,
                       const Rc<const BackendSnapshot>& snapshot, const WindowLayout& layout,
                       PlayingPageState playing, CommentActions comments,
                       MediaRelationActions relations) -> cx::Element {
    const auto store = window.store;
    (void)cx::read(store->current_song_value());
    const auto mixes     = cx::read(store->editable_mixes_value());
    auto       bindings  = remember_media_bindings(store, window.clipboard);
    return media_actions_host({
        .read      = bindings.read,
        .dispatch  = bindings.dispatch,
        .comments  = comments.open,
        .playlists = mixes->rows,
        .body =
            [window, nav, snapshot, layout, playing, comments, relations](
                MediaActionsHandle media) {
                return main_page(window,
                                 nav,
                                 snapshot,
                                 layout,
                                 playing,
                                 { rstd::move(media), comments, relations });
            },
        .source  = Some(MediaPlaylistSource {
            .error      = mixes->error,
            .loading    = mixes->loading,
            .has_more   = mixes->has_more,
            .load       = bindings.load,
            .management = Some(rstd::move(bindings.management)),
        }),
        .related = Some(RelatedMediaNavigation { relations.open_album, relations.choose_artists }),
        .song_rows = rstd::move(bindings.song_rows),
    });
}

[[vui::compose]]
auto window_artist_picker(cx::State<AlbumArtistChoices> chooser, ActivateMedia open_artist)
    -> Option<cx::Element> {
    const auto  choice_state = cx::snapshot(chooser.value());
    const auto& choices      = choice_state.value();
    if (! choices.rows) return None();
    const auto select = cx::remember({ cx::StableValue { chooser.value().id() }, open_artist },
                                     [chooser, open_artist]() -> ActivateMedia {
                                         return [chooser, open_artist](MediaActivation item) {
                                             if (chooser.set({}).is_ok())
                                                 open_artist(rstd::move(item));
                                         };
                                     });
    auto       cancel = [chooser] {
        const auto current = vui::state::read(chooser.value());
        if (current && current->value().rows && chooser.set({}).is_ok()) {
            if (const auto& focus = current->value().focus) (void)focus->request_focus_when_ready();
        }
    };
    return Some(
        album_artist_picker(choices.rows, select, cancel).key(cx::Key { "artist-choices"_str }));
}

[[vui::compose]]
auto window_mix_management(BackendStore* store, vui::Size size) -> Option<cx::Element> {
    const auto management = cx::read(store->mix_management_value());
    if (management->mode == MixManagementMode::Closed) return None();
    return Some(
        mix_management_dialog({
                                  .snapshot = *management,
                                  .create =
                                      [store](String name) {
                                          store->create_mix(rstd::move(name));
                                      },
                                  .link      = cx::remember_action([store](MediaActivation item) {
                                      store->link_mix(item.key);
                                  }),
                                  .load_more = cx::remember_action([store] {
                                      store->load_more_remote_mixes();
                                  }),
                                  .dismiss =
                                      [store](vui::PopupCloseReason) {
                                          store->close_mix_management();
                                      },
                                  .size = size,
                              })
            .key(cx::Key { "mix-management"_str }));
}

[[vui::compose]]
auto window_content(const WindowContent& window) -> cx::Element {
    const auto store       = window.store;
    const auto snapshot    = cx::read(store->value());
    const auto layout      = window_layout(window, *snapshot);
    const auto size        = layout.size;
    const auto has_caption = layout.has_caption;
    const auto top_inset   = has_caption ? mat::window_title_bar_height : 0;
    const bool ready       = snapshot->phase == BackendPhase::Ready;
    const bool entry =
        snapshot->phase == BackendPhase::Welcome || snapshot->phase == BackendPhase::Offline;
    const auto nav     = remember_main_navigation(store, window.details, entry);
    const auto chooser = cx::state(cx::Key { snapshot->detail_page }, AlbumArtistChoices {});
    const PlayingPageState playing { cx::state(false), cx::state(false) };
    const auto relations = cx::remember({ snapshot->detail_page }, [store, playing, chooser] {
        return media_relations(store, playing, chooser);
    });
    const auto             comments  = remember_comment_actions(store);
    auto page = window_media_host(window, nav, snapshot, layout, playing, comments, relations);
    Vec<cx::Element> overlays;
    if (ready) {
        if (auto picker = window_artist_picker(chooser, relations.open_artist))
            overlays.push(rstd::move(picker).unwrap());
        if (auto management = window_mix_management(store, size))
            overlays.push(rstd::move(management).unwrap());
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
auto backend_screen(WindowContent window, CoverStore* covers,
                    vui::state::Value<SystemAppearance> system_appearance) -> cx::Element {
    const auto preferences = cx::read(window.store->ui_preferences_value());
    const auto theme       = preferences.theme_projection(cx::read(system_appearance));
    const auto locales     = cx::remember([] {
        return make_rc<Vec<String>>(vui::host::preferred_locales()).to_const();
    });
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
        .set_content(backend_screen(
            {
                .store     = &store,
                .clipboard = &clipboard,
                .notices   = notices,
                .connect   = connect,
                .quit =
                    [application = &app] {
                        application->request_close();
                    },
                .title_bar      = &title_bar,
                .viewport       = viewport.value(),
                .daemon_version = daemon_version.value(),
                .home           = &home,
                .library        = &library,
                .search         = &search,
                .details        = &details,
            },
            &covers,
            system_appearance.value()))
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
    auto run = app.run(hooks, on_wake, [&](const host::RunError& error) {
        if (error.session && error.session->ui) print_layout_failures(ui, composition);
    });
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
