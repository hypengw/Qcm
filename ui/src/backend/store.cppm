module;
#include <rstd/enum.hpp>

export module qcm.vui_ui:backend.store;
import :memory;
import :images.disk_cache;
import :pages.artist;
import :backend.albums;
import :backend.artist;
import :backend.entities;
import :backend.home;
import :backend.library;
import :backend.lyrics;
import :backend.mix;
import :backend.mix_management;
import :backend.media_actions;
import :backend.playback;
import :backend.presentation_message;
import :backend.search;
import :backend.transport;
import :media.browse;
import :pages.comments.session;
import :pages.comments;
import :pages.home.feed_session;
import :pages.home.recommendations;
import :pages.library;
import :pages.library.page_state;
import :pages.library.preferences;
import :settings.network;
import :settings.ui_preferences;
import :playback.lyrics;
import :media.actions;
import :pages.mix;
import :pages.mix.management;
import :playback;
import :settings.preferences;
import :provider.admin_model;
import :provider.admin_session;
import :provider.status;
import :pages.search;
import :settings;
import liproto;
import qcm.protocol.wire;
import rstd;
import vui;
import vui.controls;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;
namespace wire = qcm::protocol::wire;
namespace cx   = vui::compose;

export namespace qcm::vui_ui
{
enum class BackendPhase
{
    Connecting,
    Loading,
    Welcome,
    Ready,
    Offline,
    Rejected
};
struct BackendAdvance {
    usize transport_events {};
    bool  state_changed {}, position_changed {}, playback_changed {}, provider_changed {};

    auto needs_advance() const -> bool { return state_changed || provider_changed; }
};
enum class PageRoute
{
    Root,
    Artist,
    Mix,
    Album
};
enum class DetailStatus
{
    Loading,
    Ready,
    Error
};

struct BackendMixPage {
    MixDetailsData     profile;
    MixTracks          songs;
    Rc<const SmallStr> profile_error;
    AlbumLibraryFooter append { AlbumLibraryFooter::None };
    bool               has_more {}, refreshing {};
};

struct EditableMixPage {
    BrowseRows              rows;
    Rc<const ClientMessage> error;
    bool                    loading {}, has_more {};
};

struct BackendLyrics {
    i64                   song_id {};
    LyricsData            lines;
    Rc<const LyricsError> error;
    bool                  loading {}, loaded {};
};

struct PlayingFavorite {
    bool        selected {}, enabled {}, pending {};
    friend auto operator==(const PlayingFavorite&, const PlayingFavorite&) -> bool = default;
};

struct PlayingMedia {
    i64              song_id {};
    Option<MediaKey> album;
    BrowseRows       artists;
    PlayingFavorite  favorite;
};

struct StorageSettingsView {
    StorageUsage            usage;
    Rc<const ClientMessage> error, image_error;
    bool                    loading {}, image_loading {};
};

struct BackendSnapshot {
    BackendPhase                phase { BackendPhase::Connecting };
    PageRoute                   route { PageRoute::Root };
    vui::Serial                 detail_page {};
    vui::Serial                 detail_depth {};
    DetailStatus                album_status { DetailStatus::Loading };
    LiveLibraryPage             library;
    HomeData                    home;
    AlbumDetailData             detail;
    Rc<const BackendArtistPage> artist;
    Rc<const BackendMixPage>    mix;
    Rc<const ClientMessage>     error;
    bool                        can_play_album {};
    bool                        has_library_scope {};
    Option<bool>                bulk_shuffle;
};

class BackendStore {
    using Payload     = wire::M_QcmMessage::C_o_payload;
    using MessageType = wire::E_MessageType;
    template<class T>
    using Cell = vui::state::Cell<Rc<const T>>;

    struct SearchList {
        String             query;
        BrowseRows         rows;
        Rc<const SmallStr> error;
        StoreSet<i64>      ids = StoreSet<i64>::make_in(store_allocator());
        i32                pending {}, next_page {};
        bool               has_more {}, submitted {};
    };

    struct ArtistSession {
        i64           id;
        MediaKind     kind { MediaKind::Artist };
        i32           profile_request, albums_request, favorite_request, next_page;
        StoreSet<i64> loaded = StoreSet<i64>::make_in(store_allocator());
    };

    struct LibraryList {
        LiveLibraryPage page;
        StoreSet<i64>   ids = StoreSet<i64>::make_in(store_allocator());
        i32             pending {}, next_page {};
        bool            started {};
    };

    struct MixSession {
        i64              id;
        i32              profile_request {}, songs_request {}, next_page {};
        StoreVector<i64> playable { store_allocator() };
        bool             force_refresh {};
    };

    struct SuspendedAlbum {
        i64                        id;
        DetailStatus               status;
        Option<BackendAlbumDetail> source;
        Rc<const ClientMessage>    error;
    };

    struct SuspendedPage {
        RSTD_ENUM(SuspendedPage,
                  (Album, (SuspendedAlbum album;)),
                  (Artist, (ArtistSession session; Rc<const BackendArtistPage> page;)),
                  (Mix, (MixSession session; Rc<const BackendMixPage> page;)))
    };

    struct DetailFrame {
        vui::Serial   id;
        SuspendedPage page;
    };

    struct MixChoices {
        EditableMixPage page;
        StoreSet<i64>   ids = StoreSet<i64>::make_in(store_allocator());
        i32             pending {}, next_page {};
        bool            started {};
    };

    enum class MixManagementOrigin
    {
        Library,
        TargetPicker
    };

    struct MixWrite {
        i32                              serial {};
        MessageType                      type { MessageType::v_UNKNOWN };
        i64                              target;
        bool                             dialog {};
        cx::OptionalAction<void()>       on_success;
        cx::OptionalAction<void(String)> on_error;
    };

    struct FavoriteWrite {
        i32                        serial {};
        i64                        target {};
        MediaKind                  kind { MediaKind::Song };
        cx::OptionalAction<void()> on_success;
    };

    struct MediaPlay {
        i32                        serial {};
        i64                        target {};
        MediaKind                  kind { MediaKind::Song };
        bool                       lookup {};
        u64                        queue_revision {};
        cx::OptionalAction<void()> on_success;
    };

    vui::state::Graph&                 graph_;
    cx::Action<void(String)>           notify_;
    Rc<const BackendSnapshot>          snapshot_ { make_store_rc<BackendSnapshot>().to_const() };
    Cell<BackendSnapshot>              state_;
    Cell<PlaybackState>                player_;
    vui::state::Cell<PlaybackPosition> playback_position_;
    vui::state::Cell<i64>              current_song_;
    Cell<PlayingMedia>                 playing_media_;
    vui::state::Cell<SongFavoriteActivity>             song_favorite_activity_;
    vui::state::Cell<PlaybackSettingsView>             playback_settings_;
    Cell<StorageSettingsView>                          storage_settings_;
    StorageSettingsView                                storage_;
    CoverDiskCache&                                    disk_cache_;
    Cell<LiveNetworkSnapshot>                          network_settings_view_;
    LiveNetworkSession                                 network_settings_;
    i32                                                storage_request_ {};
    vui::state::Cell<LiveUiPreferences>                ui_preferences_;
    LiveUiPreferences                                  ui_settings_;
    Option<rstd::path::PathBuf>                        ui_preferences_path_;
    bool                                               ui_settings_dirty_ {}, image_limit_dirty_ {};
    bool                                               launch_diagnostics_;
    Cell<BackendLyrics>                                lyrics_view_;
    BackendLyrics                                      lyrics_;
    i32                                                lyrics_request_ {};
    bool                                               lyrics_visible_ {};
    Cell<QueueSnapshot>                                queue_view_;
    Cell<ClientMessage>                                command_error_;
    Cell<BackendSearchSnapshot>                        search_view_;
    Cell<MixManagementSnapshot>                        mix_management_view_;
    Cell<EditableMixPage>                              editable_mixes_view_;
    Cell<CommentNavigationView>                        comments_view_;
    CommentSession                                     comments_;
    Cell<HomeRecommendations>                          home_feed_view_;
    HomeFeedSession                                    home_feed_;
    Cell<Vec<ProviderStatusRow>>                       providers_view_;
    ProviderStatusSession                              providers_;
    Cell<ProviderAdminSnapshot>                        provider_admin_view_;
    ProviderAdminSession                               provider_admin_;
    i32                                                home_mix_play_ {};
    Option<SmallStr>                                   home_mix_name_;
    Box<BackendEntities, rstd::alloc::SharedAllocator> entities_;
    Option<BackendTransport>                           transport_;
    Option<String>                                     activation_;
    Option<PlaybackStateData>                          player_state_;
    Option<PlaybackQueueData>                          player_queue_;
    Option<BackendAlbumDetail>                         album_source_;
    i64                                                album_id_;
    StoreVector<DetailFrame>                           detail_history_ { store_allocator() };
    StoreSet<i32>                    commands_      = StoreSet<i32>::make_in(store_allocator());
    StoreSet<i64>                    missing_songs_ = StoreSet<i64>::make_in(store_allocator());
    StoreVector<i64>                 requested_songs_ { store_allocator() };
    StoreVector<i64>                 album_scope_ { store_allocator() };
    i32                              next_id_ {}, detail_ {}, songs_ {};
    LibraryCategory                  library_category_ { LibraryCategory::Albums };
    LibraryList                      libraries_[4];
    vui::state::Cell<LibraryDisplay> artist_display_;
    Option<rstd::path::PathBuf>      library_preferences_;
    bool                             library_dirty_ {};
    i32                              library_playback_ {};
    vui::Serial                      cover_scope_ {};
    SmallStr                         image_cache_partition_;
    i32                              recent_ {}, last_played_ {}, home_album_ {};
    BrowseRows                       recent_rows_, last_played_rows_;
    bool                             last_played_refresh_pending_ {};
    bool                             album_scope_ready_ {};
    bool                             admitted_ {};
    SearchCategory                   search_category_ { SearchCategory::Song };
    SearchList                       searches_[3];
    ArtistAlbumOrder                 artist_order_;
    ArtistSession                    artist_;
    MixSession                       mix_;
    MixChoices                       remote_mixes_, editable_mixes_;
    MixManagementMode                mix_management_ {};
    MixManagementOrigin              mix_management_origin_ {};
    Rc<const SmallStr>               mix_management_error_;
    MixWrite                         mix_write_;
    FavoriteWrite                    media_favorite_;
    MediaPlay                        media_play_;
    i32                              media_share_ {};
    cx::OptionalAction<void(String)> share_copy_;

    template<class T>
    auto cell(Rc<const T> value = make_store_rc<T>().to_const()) -> Cell<T> {
        return graph_
            .cell(rstd::move(value),
                  [](const auto& a, const auto& b) {
                      return a.get() == b.get();
                  })
            .unwrap();
    }

    auto current_player() const -> const PlaybackStateData* {
        return player_state_ ? &*player_state_ : nullptr;
    }

    auto playing_song_id() const -> i64 { return playback_song_id(current_player()); }

    auto current_queue() const -> const PlaybackQueueData* {
        return player_queue_ ? &*player_queue_ : nullptr;
    }

    static auto same_playing_artists(const BrowseRows& a, const BrowseRows& b) -> bool {
        if (a.get() == b.get()) return true;
        if (! a || ! b || a->len() != b->len()) return false;
        for (usize i; i < a->len(); ++i) {
            const auto& left  = (*a)[i];
            const auto& right = (*b)[i];
            if (left.key != right.key || left.title.as_str() != right.title.as_str() ||
                left.subtitle.as_str() != right.subtitle.as_str() || left.counts != right.counts ||
                left.unknown_artist != right.unknown_artist)
                return false;
        }
        return true;
    }

    void stage_playing_media(vui::state::GraphUpdate& update, i64 id, bool ready,
                             const FavoriteWrite& write, bool refresh_entities = false);

    void publish(BackendSnapshot snapshot);

    auto library_list(LibraryCategory category) -> LibraryList& {
        return libraries_[library_index(category)];
    }

    static void reset_library(LibraryList& list, LibraryCategory category, LibraryOrder order,
                              LibraryRules filter, LibraryDisplay display) {
        list = { .page = { .category = category,
                           .order    = order,
                           .filter   = rstd::move(filter),
                           .display  = display } };
    }

    void reset_libraries() {
        for (auto category : library_categories) {
            auto& list = library_list(category);
            reset_library(list, category, list.page.order, list.page.filter, list.page.display);
        }
    }

    void restore_library_preferences(const LibraryPreferences& preferences);

    auto search_list(SearchCategory category) -> SearchList& {
        return searches_[search_index(category).to_primitive()];
    }

    auto search_snapshot() const -> Rc<const BackendSearchSnapshot> {
        const auto& list = searches_[search_index(search_category_).to_primitive()];
        return make_store_rc<BackendSearchSnapshot>(BackendSearchSnapshot { search_category_,
                                                                            list.rows,
                                                                            list.error,
                                                                            list.pending != i32(),
                                                                            list.has_more,
                                                                            list.submitted })
            .to_const();
    }

    void reset_search() {
        for (auto& list : searches_) list = {};
        search_view_.set(search_snapshot()).unwrap();
    }

    void request_search_page(SearchCategory category);

    void apply_search_page(SearchCategory category, Result<BackendSearchPage, String> result);

    void request_artist_profile(BackendArtistPage& page);

    void request_artist_albums(BackendArtistPage& page);

    void apply_artist_albums(BackendArtistPage& page, Result<AlbumPage, String> result);

    void publish_artist(BackendArtistPage page) {
        auto next   = *snapshot_;
        next.artist = make_store_rc<BackendArtistPage>(rstd::move(page)).to_const();
        publish(rstd::move(next));
    }

    void clear_active_detail();

    static void clear_detail_view(BackendSnapshot& page) {
        page.route          = PageRoute::Root;
        page.detail_page    = {};
        page.detail_depth   = {};
        page.album_status   = DetailStatus::Loading;
        page.detail         = {};
        page.artist         = {};
        page.mix            = {};
        page.error          = {};
        page.can_play_album = false;
    }

    auto enter_detail(PageRoute route) -> BackendSnapshot;

    void load_album(BackendSnapshot& page);

    auto restore_artist(ArtistSession session, Rc<const BackendArtistPage> page)
        -> Rc<const BackendArtistPage>;

    auto suspended_artist_favorite(i32 serial) -> SuspendedPage* {
        if (serial == i32()) return nullptr;
        for (usize i; i < detail_history_.len(); ++i) {
            auto& frame = detail_history_[i];
            if (frame.page.is_Artist() && frame.page.as_Artist().session.favorite_request == serial)
                return &frame.page;
        }
        return nullptr;
    }

    auto suspended_mix_request(i32 serial) -> SuspendedPage* {
        if (serial == i32()) return nullptr;
        for (usize i; i < detail_history_.len(); ++i) {
            auto& page = detail_history_[i].page;
            if (! page.is_Mix()) continue;
            const auto& session = page.as_Mix().session;
            if (serial == session.profile_request || serial == session.songs_request) return &page;
        }
        return nullptr;
    }

    void accept_artist_favorite(ArtistSession& session, BackendArtistPage& page,
                                const Option<Payload>& payload, vui::state::GraphUpdate& update) {
        session.favorite_request = {};
        page.favorite_pending    = false;
        const auto rsp           = payload && payload->is_rsp() ? &*payload->as_rsp() : nullptr;
        if (! rsp || rsp->f_code != i32(int(wire::E_ErrorCode::v_ERROR_CODE_OK))) {
            auto error = rsp && ! rsp->f_message.is_empty()
                             ? ClientMessage::external(rsp->f_message.as_str())
                             : ClientMessage { ClientMessageKind::UpdateFavoriteFailed };
            update.set(command_error_, make_store_rc<ClientMessage>(rstd::move(error)).to_const())
                .unwrap();
        } else if (auto profile = artist_profile(session.id, session.kind, *entities_, update)) {
            page.profile = rstd::move(profile);
        }
    }

    void offline(ClientMessage error);

    void offline(ref<str> error);

    auto send(MessageType type, Payload payload) -> Result<i32, String> {
        wire::M_QcmMessage request;
        next_id_                   = next_id_ == i32::MAX ? i32(1) : next_id_ + i32(1);
        request.f_id               = next_id_;
        request.f_type             = i32(static_cast<int>(type));
        request.f_protocol_version = qcm::protocol::version;
        request.o_payload          = Some(rstd::move(payload));
        auto bytes =
            qcm::protocol::encode_bytes_in(request, ui_memory_allocator(UiMemoryKind::WebSocket));
        if (bytes.is_err()) return Err(String::make("Could not encode backend request"_str));
        auto sent = transport_->send(rstd::move(bytes).unwrap());
        if (sent.is_err()) return Err(rstd::move(sent).unwrap_err());
        return Ok(next_id_);
    }

    void publish_lyrics() {
        lyrics_view_.set(make_store_rc<BackendLyrics>(lyrics_).to_const()).unwrap();
    }

    void write_favorite(i64 id, MediaKind kind, bool collected,
                        cx::OptionalAction<void()> on_success = {});

    void load_lyrics(bool retry = false);

    void accept_lyrics(const wire::M_QcmMessage& message);

    void publish_mix_management() {
        const auto& page = remote_mixes_.page;
        const bool  link = mix_management_ == MixManagementMode::Link;
        mix_management_view_
            .set(make_store_rc<MixManagementSnapshot>(
                     MixManagementSnapshot {
                         .mode         = mix_management_,
                         .rows         = link ? page.rows : BrowseRows {},
                         .error        = mix_management_error_,
                         .loading      = link && page.loading,
                         .has_more     = link && page.has_more,
                         .submitting   = mix_write_.dialog && mix_write_.serial != i32(),
                         .choice_error = link ? page.error : Rc<const ClientMessage> {},
                     })
                     .to_const())
            .unwrap();
    }

    void publish_editable_mixes() {
        editable_mixes_view_.set(make_store_rc<EditableMixPage>(editable_mixes_.page).to_const())
            .unwrap();
    }

    void load_mix_choices(bool remote);

    void start_mix_management(MixManagementMode mode, MixManagementOrigin origin);

    static void apply_mix_choices(MixChoices& list, Result<BackendMixChoices, String> result) {
        list.pending      = {};
        list.page.loading = false;
        if (result.is_err() || (result->has_more && list.next_page == i32::MAX)) {
            auto error = result.is_err() ? ClientMessage::external(rstd::move(result).unwrap_err())
                                         : ClientMessage { ClientMessageKind::TooManyMixes };
            list.page.error = make_store_rc<ClientMessage>(rstd::move(error)).to_const();
            return;
        }
        if (! result->rows.is_empty()) {
            auto next = make_store_rc<BrowseRowList>(store_allocator());
            if (list.page.rows) {
                next.get()->reserve(list.page.rows->len() + result->rows.len());
                for (const auto& row : list.page.rows->as_slice()) next.get()->push(row.clone());
            }
            for (usize index {}; index < result->rows.len(); ++index) {
                auto&      row = result->rows[index];
                const auto id  = row.key.numeric_id();
                if (id && list.ids.insert(*id)) next.get()->push(rstd::move(row));
            }
            list.page.rows = next.to_const();
        }
        if (! list.page.rows)
            list.page.rows = make_store_rc<BrowseRowList>(store_allocator()).to_const();
        list.page.has_more = result->has_more;
        if (list.page.has_more) list.next_page += i32(1);
    }

    void write_mix(BackendMixRequest request, bool dialog, i64 target = {},
                   cx::OptionalAction<void()>       on_success = {},
                   cx::OptionalAction<void(String)> on_error   = {});

    void finish_mix_write(const wire::M_QcmMessage& message);

    auto comment_sender() {
        return [this](MessageType type, Payload payload) {
            return send(type, rstd::move(payload));
        };
    }

    void reset_media_requests();

    void player_error(ClientMessage error) {
        rstd::io::eprintln("Qcm player: status={} {}", unsigned(error.kind), error.detail.as_str());
        command_error_.set(make_store_rc<ClientMessage>(rstd::move(error)).to_const()).unwrap();
    }

    void player_error(ClientMessageKind kind) { player_error(ClientMessage { kind }); }
    void player_error(ref<str> error) { player_error(ClientMessage::external(error)); }

    auto send_tracked_command(MessageType type, Payload payload) -> Result<i32, ClientMessage> {
        if (! admitted_ || ! transport_)
            return Err(ClientMessage { ClientMessageKind::PlaybackDisconnected });
        if (commands_.len() >= usize(64))
            return Err(ClientMessage { ClientMessageKind::PlaybackCommandLimit });
        auto id = send(type, rstd::move(payload));
        if (id.is_err()) return Err(ClientMessage::external(rstd::move(id).unwrap_err()));
        (void)commands_.insert(*id);
        command_error_.set({}).unwrap();
        return Ok(id.unwrap());
    }

    void send_command(MessageType type, Payload payload) {
        if (! admitted_ || ! transport_) return;
        if (auto id = send_tracked_command(type, rstd::move(payload)); id.is_err())
            player_error(rstd::move(id).unwrap_err());
    }

    static auto queue_payload(wire::M_PlayerQueueReq request) -> Payload {
        return Payload::make_player_queue_req(
            make_wire_box<wire::M_PlayerQueueReq>(rstd::move(request)));
    }

    void submit(Option<wire::M_PlayerControlReq> request) {
        if (request)
            send_command(MessageType::v_PLAYER_CONTROL_REQ,
                         Payload::make_player_control_req(make_wire_box<wire::M_PlayerControlReq>(
                             rstd::move(request).unwrap())));
    }

    void submit(Option<wire::M_PlayerQueueReq> request) {
        if (request)
            send_command(MessageType::v_PLAYER_QUEUE_REQ,
                         queue_payload(rstd::move(request).unwrap()));
    }

    void finish_media_play(bool success) {
        auto play = rstd::exchange(media_play_, MediaPlay {});
        publish(*snapshot_);
        if (success && play.on_success) (*play.on_success)();
    }

    void accept_media_album_songs(const wire::M_QcmMessage& message);

    void load_missing_queue_songs();

    auto update_album_scope(Option<BackendPhase> entry = {}) -> bool;

    void accept_provider_status(const wire::M_ProviderStatusMsg& status);

    void accept_provider_sync_status(const wire::M_ProviderSyncStatusMsg& sync);

    void request_home_shelf(bool last_played);

    void apply_home_shelf(BackendSnapshot& next, bool last_played,
                          Result<AlbumPage, String> result);

    void load_library_page(LibraryCategory category);

    void apply_library_page(LibraryCategory category, Result<BackendLibraryPage, String> result);

    auto mix_id() const -> WireBox<wire::p_id::M_MixId> {
        auto item     = make_wire_box<wire::p_id::M_MixId>();
        item->f_value = mix_.id;
        return item;
    }

    void request_mix_profile(BackendMixPage& page);

    static constexpr i32 mix_page_size { 48 };

    static auto mix_request_page(const MixSession& session) -> i32 {
        return session.force_refresh ? i32() : session.next_page;
    }

    void request_mix_songs(BackendMixPage& page);

    static void apply_mix_songs(MixSession& session, BackendMixPage& page,
                                Result<MixTracksPage, String> result) {
        session.songs_request = {};
        page.refreshing       = false;
        const auto requested  = mix_request_page(session);
        if (result.is_err() || (result->has_more && (result->tracks.is_empty() ||
                                                     requested >= i32::MAX / mix_page_size))) {
            if (result.is_err())
                rstd::io::eprintln("Qcm mix songs: {}", result.unwrap_err().as_str());
            else
                rstd::io::eprintln("Qcm mix songs page did not advance");
            page.append = AlbumLibraryFooter::Error;
            return;
        }
        StoreVector<AlbumTrack> tracks { store_allocator() };
        if (! session.force_refresh && page.songs.tracks) {
            tracks.reserve(page.songs.tracks->len() + result->tracks.len());
            for (const auto& track : page.songs.tracks->as_slice())
                tracks.push({ track.row_key.clone(),
                              track.song_id,
                              track.title.clone(),
                              track.artist.clone(),
                              track.duration.clone(),
                              track.track_number,
                              track.can_play });
            tracks.append(result->tracks);
        } else {
            tracks = rstd::move(result->tracks);
        }
        if (session.force_refresh || session.playable.is_empty())
            session.playable = rstd::move(result->song_ids);
        else
            session.playable.append(result->song_ids);
        page.songs.tracks = make_store_rc<StoreVector<AlbumTrack>>(rstd::move(tracks)).to_const();
        page.has_more     = result->has_more;
        page.append       = AlbumLibraryFooter::None;
        session.force_refresh = false;
        session.next_page     = requested + i32(page.has_more ? 1 : 0);
    }

    void accept_mix_reply(MixSession& session, Rc<const BackendMixPage>& page,
                          const wire::M_QcmMessage& message, vui::state::GraphUpdate& update);

    void publish_mix(BackendMixPage page) {
        auto next = *snapshot_;
        next.mix  = make_store_rc<BackendMixPage>(rstd::move(page)).to_const();
        publish(rstd::move(next));
    }

    void receive(const rstd::bytes::Bytes& bytes);

    void publish_comments() {
        comments_view_
            .set(make_store_rc<CommentNavigationView>(comments_.navigation_snapshot()).to_const())
            .unwrap();
    }

    void publish_home_feed() {
        home_feed_view_.set(make_store_rc<HomeRecommendations>(home_feed_.snapshot()).to_const())
            .unwrap();
    }

    void publish_providers() { providers_view_.set(providers_.snapshot()).unwrap(); }

    void publish_provider_admin() {
        provider_admin_view_
            .set(make_store_rc<ProviderAdminSnapshot>(provider_admin_.snapshot()).to_const())
            .unwrap();
    }

    void refresh_provider_entry(bool changed = false) {
        if (! admitted_) return;
        const bool entry_changed = phase() == BackendPhase::Welcome
                                       ? provider_admin_.begin_welcome(comment_sender())
                                       : provider_admin_.end_welcome(comment_sender());
        if (entry_changed || changed) publish_provider_admin();
    }

    void publish_network_settings() {
        network_settings_view_.set(network_settings_.snapshot()).unwrap();
    }

    void publish_storage() {
        storage_settings_.set(make_store_rc<StorageSettingsView>(storage_).to_const()).unwrap();
    }
    void request_storage(PreferencesCommand command);
    void advance_image_cache();

    void publish_ui_preferences() {
        auto effective                = ui_settings_;
        effective.diagnostics_enabled = diagnostics_enabled();
        ui_preferences_.set(effective).unwrap();
    }

public:
    BackendStore(vui::state::Graph& graph, cx::Action<void(String)> notify, bool launch_diagnostics,
                 CoverDiskCache& disk_cache, LiveUiPreferences settings,
                 Option<rstd::path::PathBuf> settings_path);

    auto value() const { return state_.value(); }
    auto phase() const -> BackendPhase { return snapshot_->phase; }
    auto cover_scope() const -> vui::Serial { return cover_scope_; }
    auto image_cache_partition() const -> ref<str> { return image_cache_partition_.as_str(); }
    auto can_connect() const -> bool { return ! transport_; }
    auto player_value() const { return player_.value(); }
    auto playback_position_value() const { return playback_position_.value(); }
    auto current_song_value() const { return current_song_.value(); }
    auto artist_display_value() const { return artist_display_.value(); }
    auto playing_media_value() const -> vui::state::Value<Rc<const PlayingMedia>> {
        return playing_media_.value();
    }
    auto song_row_access() -> SongRowHandle;
    auto retains_detail(vui::Serial id) const -> bool {
        if (! id) return false;
        if (snapshot_->detail_page == id) return true;
        for (const auto& page : detail_history_.as_slice())
            if (page.id == id) return true;
        return false;
    }
    auto playback_settings_value() const { return playback_settings_.value(); }
    auto storage_settings_value() const { return storage_settings_.value(); }
    auto network_settings_value() const { return network_settings_view_.value(); }
    auto ui_preferences_value() const { return ui_preferences_.value(); }
    auto ui_preferences() const -> const LiveUiPreferences& { return ui_settings_; }
    auto diagnostics_enabled() const -> bool {
        return launch_diagnostics_ || ui_settings_.diagnostics_enabled;
    }

    void open_network_settings() {
        if (! admitted_) return;
        network_settings_.open(comment_sender());
        publish_network_settings();
    }

    void close_network_settings() {
        network_settings_.dismiss();
        publish_network_settings();
    }

    void network_settings_command(LiveNetworkCommand command) {
        if (admitted_ && network_settings_.dispatch(
                             rstd::move(command), providers_.snapshot(), comment_sender()))
            publish_network_settings();
    }

    auto back_network_settings(LiveNetworkRoute target, u64 visit) -> bool {
        if (! admitted_ || ! network_settings_.can_back_to(target, visit) ||
            ! network_settings_.dispatch(
                { LiveNetworkAction::Back }, providers_.snapshot(), comment_sender()))
            return false;
        publish_network_settings();
        return true;
    }

    void load_storage_settings();

    void apply_settings(SettingsRoute route, PreferencesCommand command);

    void flush_ui_preferences() {
        if (! ui_settings_dirty_ || ! ui_preferences_path_) return;
        if (auto result = ui_settings_.save(ui_preferences_path_->as_path()); result.is_err())
            rstd::io::eprintln("Qcm settings: {}", result.unwrap_err().as_str());
        else
            ui_settings_dirty_ = image_limit_dirty_ = false;
    }
    auto current_song_id() const -> i64 { return playing_song_id(); }
    auto lyrics_value() const { return lyrics_view_.value(); }
    void set_lyrics_visible(bool visible) {
        lyrics_visible_ = visible;
        if (visible) load_lyrics();
    }
    void retry_lyrics() { load_lyrics(true); }

    auto playing_favorite(i64 id) const -> PlayingFavorite {
        if (id <= i64() || id != playing_song_id() || phase() != BackendPhase::Ready) return {};
        const auto media = vui::state::read(playing_media_value());
        if (! media || media->value()->song_id != id) return {};
        return media->value()->favorite;
    }

    void toggle_playing_favorite(i64 id) {
        const auto favorite = playing_favorite(id);
        if (favorite.enabled && ! favorite.pending)
            write_favorite(id, MediaKind::Song, ! favorite.selected);
    }
    auto queue_value() const { return queue_view_.value(); }
    auto command_error() const { return command_error_.value(); }
    auto search_value() const { return search_view_.value(); }
    auto mix_management_value() const { return mix_management_view_.value(); }
    auto editable_mixes_value() const { return editable_mixes_view_.value(); }
    auto comments_value() const { return comments_view_.value(); }
    auto home_feed_value() const { return home_feed_view_.value(); }
    auto providers_value() const { return providers_view_.value(); }
    auto provider_admin_value() const { return provider_admin_view_.value(); }
    auto provider_auth_deadline() const { return provider_admin_.deadline(); }

    auto open_provider_admin() -> Option<vui::PageId> {
        if (! admitted_ || phase() != BackendPhase::Ready) return None();
        const auto root = provider_admin_.open();
        if (root) publish_provider_admin();
        return root;
    }

    auto select_provider_settings(ProviderAdminRoute route, vui::PageId root) -> bool {
        if (! admitted_ || phase() != BackendPhase::Ready ||
            ! provider_admin_.select_settings_route(route, root, comment_sender()))
            return false;
        publish_provider_admin();
        return true;
    }

    void dismiss_provider_admin() {
        if (admitted_ && phase() == BackendPhase::Ready &&
            provider_admin_.dismiss(comment_sender()))
            publish_provider_admin();
    }

    void provider_admin_command(ProviderAdminCommand command) {
        if (admitted_ && provider_admin_.dispatch(command, providers_.snapshot(), comment_sender()))
            refresh_provider_entry(true);
    }

    auto back_provider_settings(ProviderAdminRoute target, u64 visit) -> bool {
        if (! admitted_ || ! provider_admin_.can_back_to(target, visit) ||
            ! provider_admin_.dispatch(
                { ProviderAdminAction::Back }, providers_.snapshot(), comment_sender()))
            return false;
        refresh_provider_entry(true);
        return true;
    }

    void sync_provider(i64 id) {
        if (admitted_ && providers_.request_sync(id, comment_sender())) publish_providers();
    }

    void toggle_library(i64 id, bool active) {
        if (! admitted_ || ! providers_.toggle_library(id, active)) return;
        publish_providers();
        library_dirty_ = true;
        (void)update_album_scope();
    }

    auto take_activation() -> Option<String> { return activation_.take(); }

    template<class F>
    void connect(rstd::async::RuntimeHandle runtime, u16 port, F wake) {
        if (transport_) return;
        auto opened =
            BackendTransport::open(rstd::move(runtime), port, String {}, rstd::move(wake));
        if (opened.is_err())
            offline(rstd::move(opened).unwrap_err());
        else
            adopt(rstd::move(opened).unwrap());
    }

    void adopt(BackendTransport transport);

    auto advance(bool observe_writes = false) -> BackendAdvance;

    void open_album(ref<str> album_id);

    void select_library(LibraryCategory category);

    auto set_library_order(LibraryOrder order) -> bool;

    auto set_library_filter(LibraryRules filter) -> bool;

    void set_library_display(LibraryDisplay display);

    void set_artist_display(LibraryDisplay display);

    void flush_library_preferences();

    void play_library(bool shuffle);

    void request_next_library_page(bool retry = false) {
        if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Root) return;
        const auto& page = snapshot_->library;
        if (retry ? page.append == AlbumLibraryFooter::Error
                  : page.has_more && page.append == AlbumLibraryFooter::None)
            load_library_page(library_category_);
    }

    void open_mix_management(MixManagementMode mode) {
        if (snapshot_->route == PageRoute::Root && library_category_ == LibraryCategory::Mixes)
            start_mix_management(mode, MixManagementOrigin::Library);
    }

    void open_target_mix_management(const MediaKey& subject, MixManagementMode mode) {
        const auto actions = media_actions(subject);
        if (actions && actions->add_to_playlist.visible && actions->add_to_playlist.enabled)
            start_mix_management(mode, MixManagementOrigin::TargetPicker);
    }

    void close_mix_management() {
        if (mix_write_.dialog && mix_write_.serial != i32()) return;
        mix_management_        = MixManagementMode::Closed;
        mix_management_origin_ = {};
        mix_management_error_  = {};
        remote_mixes_          = {};
        publish_mix_management();
    }

    void load_more_remote_mixes() {
        if (phase() == BackendPhase::Ready && mix_management_ == MixManagementMode::Link)
            load_mix_choices(true);
    }

    void load_editable_mixes() {
        if (phase() == BackendPhase::Ready) load_mix_choices(false);
    }

    void create_mix(String name) {
        const auto text = name.as_str().trim();
        if (phase() != BackendPhase::Ready || mix_management_ != MixManagementMode::Create ||
            text.is_empty())
            return;
        write_mix(create_mix_request(String::make(text)), true);
    }

    void link_mix(const MediaKey& key) {
        if (phase() != BackendPhase::Ready || mix_management_ != MixManagementMode::Link ||
            key.kind != MediaKind::Playlist)
            return;
        const auto id = key.numeric_id();
        if (! id || ! remote_mixes_.ids.contains(*id)) return;
        write_mix(link_mix_request(*id), true, *id);
    }

    auto media_actions(const MediaKey& key) const -> Option<MediaActionsSnapshot>;

    auto open_comments(MediaKey key, String title) -> bool {
        if (phase() != BackendPhase::Ready || ! commentable_media(key)) return false;
        comments_.open(rstd::move(key), title.as_str());
        load_comments(false);
        return true;
    }

    void close_comments() {
        if (! comments_.opened()) return;
        comments_.close();
        publish_comments();
    }

    void load_comments(bool more) {
        if (comments_.load(more, comment_sender())) publish_comments();
    }

    auto project_comment_page(vui::PageId id, vui::Serial revision) const
        -> Option<CommentDialogView> {
        return comments_.project_page(id, revision);
    }

    auto commit_comment_back(vui::PageId from, vui::PageId to) -> bool {
        if (! comments_.back(from, to)) return false;
        publish_comments();
        return true;
    }

    auto open_comment_replies(vui::PageId from, String parent) -> bool {
        if (! comments_.replies(from, parent.as_str())) return false;
        load_comments(false);
        return true;
    }

    void sort_comments(CommentOrder order) {
        if (comments_.sort(order)) load_comments(false);
    }

    void toggle_comment_like(String id) {
        if (comments_.toggle_like(id.as_str(), comment_sender(), notify_)) publish_comments();
    }

    void dispatch_media_action(MediaActionCommand command, cx::Action<void(String)> copy);

    void show_root() {
        clear_active_detail();
        detail_history_.clear();
        auto next = *snapshot_;
        clear_detail_view(next);
        publish(rstd::move(next));
    }

    void go_back();

    auto open_artist(const MediaKey& key) -> bool;

    auto open_mix(const MediaKey& key) -> bool;

    void retry_mix_profile() {
        if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Mix ||
            ! snapshot_->mix || ! snapshot_->mix->profile_error)
            return;
        auto page = *snapshot_->mix;
        request_mix_profile(page);
        publish_mix(rstd::move(page));
    }

    void request_next_mix_page(bool retry = false);

    void refresh_mix();

    void append_mix();

    void play_mix(vui::Serial page);

    void retry_artist() {
        if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Artist ||
            ! snapshot_->artist || ! snapshot_->artist->error || artist_.profile_request != i32())
            return;
        auto artist = *snapshot_->artist;
        request_artist_profile(artist);
        publish_artist(rstd::move(artist));
    }

    void request_next_artist_page(bool retry = false);

    auto sort_artist_albums(ArtistAlbumOrder order) -> bool;

    void toggle_artist_favorite();

    void reload_home() {
        if (! admitted_ || ! album_scope_ready_) return;
        request_home_shelf(false);
        request_home_shelf(true);
        reload_home_feed();
    }

    void reload_home_feed() {
        if (admitted_) home_feed_.reload(comment_sender());
        publish_home_feed();
    }

    auto active_home_radio_id() const -> i64 {
        const auto* queue = current_queue();
        return queue ? queue->radio_id : i64();
    }

    void play_home_radio(i64 id, HomeRadioReason reason = HomeRadioReason::Initial,
                         ref<str> key = ""_str, ref<str> value = ""_str);

    void open_media(const MediaKey& key) {
        switch (key.kind) {
        case MediaKind::Album: (void)open_album(key.id.as_str()); break;
        case MediaKind::Playlist: (void)open_mix(key); break;
        case MediaKind::Artist:
        case MediaKind::AlbumArtist: (void)open_artist(key); break;
        case MediaKind::Song: break;
        }
    }

    void play_home_media(const MediaKey& key);

    auto submit_search(SearchCategory category, ref<str> query) -> bool;

    void request_next_search_page(bool retry = false) {
        if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Root) return;
        const auto& list = search_list(search_category_);
        if (list.pending != i32() || (retry ? ! list.error : bool(list.error) || ! list.has_more))
            return;
        request_search_page(search_category_);
        search_view_.set(search_snapshot()).unwrap();
    }

    void play_song(i64 id) {
        if (id > i64() && phase() == BackendPhase::Ready) submit(song_play_request(id));
    }

    void play_home_album(ref<str> album_id) {
        if (phase() != BackendPhase::Ready) return;
        auto id = rstd::from_str<i64>(album_id);
        if (id.is_err()) return;
        auto serial = request_album(*id);
        if (serial.is_err())
            player_error(rstd::move(serial).unwrap_err());
        else
            home_album_ = *serial;
    }

    void control(PlaybackControl choice) {
        if (choice == PlaybackControl::RestartRadio) {
            play_home_radio(active_home_radio_id(), HomeRadioReason::Restart);
            return;
        }
        auto queue_request = queue_control(choice, current_queue());
        if (queue_request)
            submit(rstd::move(queue_request));
        else
            submit(player_control(choice, current_player(), current_queue()));
    }

    void seek(SeekRequest request) {
        submit(player_seek(request, current_player(), current_queue()));
    }

    void set_volume(VolumeLevel volume) {
        submit(player_volume(volume, current_player(), current_queue()));
    }

    void select_entry(QueueEntryId id) { submit(queue_select(id, current_queue())); }
    void remove_entry(QueueEntryId id) { submit(queue_remove(id, current_queue())); }
    void move_entry(MoveQueueEntry move) { submit(queue_move(move, current_queue())); }

    void play_album(ref<str> album_id) {
        if (active_album(album_id) && snapshot_->can_play_album)
            replace_album_queue(*album_source_, i32());
    }

    auto can_append_album(ref<str> id) const -> bool {
        return active_album(id) && snapshot_->can_play_album && current_queue();
    }

    void append_album(ref<str> id) {
        if (! can_append_album(id)) return;
        auto request     = make_wire_message<wire::M_PlayerQueueReq>();
        request.f_action = i32(int(wire::E_PlayerQueueAction::v_PLAYER_QUEUE_ACTION_APPEND));
        request.f_expected_revision = current_queue()->revision;
        request.f_song_ids          = wire_values(album_source_->song_ids.as_slice());
        submit(Some(rstd::move(request)));
    }

    auto album_favorite(ref<str> id) const -> PlayingFavorite {
        if (! active_album(id)) return {};
        const auto parsed = rstd::from_str<i64>(id);
        if (parsed.is_err()) return {};
        const auto album = entities_->read().album(*parsed);
        if (! album || ! album->favorite.value) return {};
        return { .selected = *album->favorite.value,
                 .enabled  = true,
                 .pending  = media_favorite_.serial != i32() };
    }

    void toggle_album_favorite(ref<str> id) {
        const auto favorite = album_favorite(id);
        if (favorite.enabled && ! favorite.pending)
            write_favorite(rstd::from_str<i64>(id).unwrap(), MediaKind::Album, ! favorite.selected);
    }

    void close(rstd::async::Runtime& runtime) {
        disk_cache_.finish(runtime);
        advance_image_cache();
        flush_library_preferences();
        flush_ui_preferences();
        if (transport_)
            runtime.block_on_with([&] {
                return transport_->close();
            });
    }

private:
    auto song_play_request(i64 id) const -> Option<wire::M_PlayerQueueReq> {
        const auto* queue = current_queue();
        const auto  song  = entities_->read().song(id);
        if (! queue || ! song || (song->can_play.value && ! *song->can_play.value)) return None();
        using Action                = wire::E_PlayerQueueAction;
        auto request                = make_wire_message<wire::M_PlayerQueueReq>();
        request.f_expected_revision = queue->revision;
        request.f_play              = true;
        if (! queue->is_radio()) {
            for (usize i; i < queue->entries.len(); ++i) {
                if (queue->entries[i].song_id != id) continue;
                request.f_action = i32(static_cast<int>(Action::v_PLAYER_QUEUE_ACTION_SELECT));
                request.f_index  = i32(static_cast<int>(i.to_primitive()));
                return Some(rstd::move(request));
            }
        }
        request.f_action = i32(static_cast<int>(Action::v_PLAYER_QUEUE_ACTION_APPEND));
        request.f_song_ids.push(i64(id));
        return Some(rstd::move(request));
    }

    void start_media_play(i64 id, MediaKind kind, cx::OptionalAction<void()> on_success) {
        if (media_play_.serial != i32()) return;
        const auto* queue = current_queue();
        if (! queue) {
            player_error(ClientMessageKind::QueueNotReady);
            return;
        }
        const bool lookup = kind == MediaKind::Album;
        auto       serial = [&]() -> Result<i32, ClientMessage> {
            if (lookup) {
                auto result = send(MessageType::v_GET_SONG_IDS_REQ, menu_album_songs_request(id));
                if (result.is_err())
                    return Err(ClientMessage::external(rstd::move(result).unwrap_err()));
                return Ok(result.unwrap());
            }
            if (kind == MediaKind::Song)
                if (auto request = song_play_request(id))
                    return send_tracked_command(MessageType::v_PLAYER_QUEUE_REQ,
                                                queue_payload(rstd::move(request).unwrap()));
            return Err(ClientMessage { ClientMessageKind::ItemNotPlayable });
        }();
        if (serial.is_err()) {
            player_error(rstd::move(serial).unwrap_err());
            return;
        }
        command_error_.set({}).unwrap();
        media_play_ = { .serial         = *serial,
                        .target         = id,
                        .kind           = kind,
                        .lookup         = lookup,
                        .queue_revision = queue->revision,
                        .on_success     = rstd::move(on_success) };
        publish(*snapshot_);
    }

    auto request_album(i64 id) -> Result<i32, String> {
        auto request   = make_wire_box<wire::M_GetAlbumReq>();
        auto album     = make_wire_box<wire::p_id::M_AlbumId>();
        album->f_value = id;
        request->f_id  = Some(rstd::move(album));
        return send(MessageType::v_GET_ALBUM_REQ, Payload::make_get_album_req(rstd::move(request)));
    }

    auto active_album(ref<str> id) const -> bool {
        return phase() == BackendPhase::Ready && album_source_ &&
               snapshot_->route == PageRoute::Album &&
               snapshot_->album_status == DetailStatus::Ready &&
               snapshot_->detail->album.id.as_str() == id;
    }

    void replace_album_queue(const BackendAlbumDetail& album, i32 position) {
        replace_song_queue(album.song_ids.as_slice(), album.detail->album.title.as_str(), position);
    }

    static auto replace_queue_request(slice<i64> songs, ref<str> name, i32 position, u64 revision)
        -> wire::M_PlayerQueueReq {
        auto request = make_wire_message<wire::M_PlayerQueueReq>();
        request.f_action =
            i32(static_cast<int>(wire::E_PlayerQueueAction::v_PLAYER_QUEUE_ACTION_REPLACE));
        request.f_expected_revision = revision;
        request.f_song_ids          = wire_values(songs);
        request.f_index             = position;
        request.f_name              = wire_text(name);
        request.f_play              = true;
        return request;
    }

    void replace_song_queue(slice<i64> songs, ref<str> name, i32 position) {
        const auto* queue = current_queue();
        if (! queue) {
            player_error(ClientMessageKind::QueueNotReady);
            return;
        }
        submit(Some(replace_queue_request(songs, name, position, queue->revision)));
    }
};
} // namespace qcm::vui_ui
