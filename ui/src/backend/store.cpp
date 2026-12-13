module;
#include <rstd/enum.hpp>

module qcm.vui_ui;
import :backend.store;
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

namespace qcm::vui_ui
{
BackendStore::BackendStore(vui::state::Graph& graph, cx::Action<void(String)> notify,
                           bool launch_diagnostics, CoverDiskCache& disk_cache,
                           LiveUiPreferences settings, Option<rstd::path::PathBuf> settings_path)
    : graph_(graph),
      notify_(rstd::move(notify)),
      state_(cell(snapshot_)),
      player_(cell(make_store_rc<PlaybackState>(project_playback(nullptr, nullptr, false).state)
                       .to_const())),
      playback_position_(graph.cell(PlaybackPosition {}).unwrap()),
      current_song_(graph_.cell(i64()).unwrap()),
      playing_media_(cell<PlayingMedia>()),
      song_favorite_activity_(graph.cell(SongFavoriteActivity {}).unwrap()),
      playback_settings_(graph.cell(PlaybackSettingsView {}).unwrap()),
      storage_settings_(cell<StorageSettingsView>()),
      disk_cache_(disk_cache),
      network_settings_view_(cell<LiveNetworkSnapshot>()),
      ui_preferences_(graph.cell(LiveUiPreferences {}).unwrap()),
      ui_settings_(settings),
      ui_preferences_path_(rstd::move(settings_path)),
      launch_diagnostics_(launch_diagnostics),
      lyrics_view_(cell<BackendLyrics>()),
      queue_view_(cell<QueueSnapshot>()),
      command_error_(cell<ClientMessage>({})),
      search_view_(cell<BackendSearchSnapshot>()),
      mix_management_view_(cell<MixManagementSnapshot>()),
      editable_mixes_view_(cell<EditableMixPage>()),
      comments_view_(cell<CommentNavigationView>()),
      home_feed_view_(cell<HomeRecommendations>()),
      providers_view_(cell<Vec<ProviderStatusRow>>()),
      provider_admin_view_(cell<ProviderAdminSnapshot>()),
      entities_(decltype(entities_)::make_in(store_allocator(), graph)),
      artist_display_(graph.cell(LibraryDisplay {}).unwrap()),
      library_preferences_(LibraryPreferences::path()) {
    LibraryPreferences preferences;
    if (library_preferences_) {
        auto saved = LibraryPreferences::load(library_preferences_->as_path());
        if (saved.is_ok())
            preferences = rstd::move(saved).unwrap();
        else
            rstd::io::eprintln("Qcm library: {}", saved.unwrap_err().as_str());
    }
    restore_library_preferences(preferences);
    providers_.disabled_libraries(rstd::move(preferences.disabled_libraries));
    publish_ui_preferences();
}

void BackendStore::stage_playing_media(vui::state::GraphUpdate& update, i64 id, bool ready,
                                       const FavoriteWrite& write, bool refresh_entities) {
    const auto before = update.read(playing_media_).unwrap().value();
    if (id <= i64()) {
        if (before->song_id != i64())
            update.set(playing_media_, make_store_rc<PlayingMedia>().to_const()).unwrap();
        return;
    }

    const auto      entities = entities_->read(&update);
    PlayingFavorite favorite;
    if (ready) {
        const auto song    = entities.song(id);
        const bool known   = song && song->favorite.value;
        const bool writing = write.serial != i32();
        favorite.pending   = writing && write.kind == MediaKind::Song && write.target == id;
        favorite.selected  = known && *song->favorite.value;
        // Other targets still share the single in-flight favorite write.
        favorite.enabled = known && (! writing || favorite.pending);
    }

    const bool   song_changed = id != before->song_id;
    PlayingMedia next { .song_id = id, .favorite = favorite };
    if (song_changed || refresh_entities) {
        auto       relations    = project_song_relations(id, entities);
        const bool same_artists = same_playing_artists(before->artists, relations.artists);
        if (! song_changed && same_artists && relations.album == before->album &&
            favorite == before->favorite)
            return;
        next.album   = rstd::move(relations.album);
        next.artists = same_artists ? before->artists : rstd::move(relations.artists);
    } else {
        if (favorite == before->favorite) return;
        if (before->album) next.album = Some(MediaKey(*before->album));
        next.artists = before->artists;
    }
    update.set(playing_media_, make_store_rc<PlayingMedia>(rstd::move(next)).to_const()).unwrap();
}

void BackendStore::publish(BackendSnapshot snapshot) {
    if (snapshot.route != PageRoute::Root)
        snapshot.detail_depth = detail_history_.len().to_primitive() + 1;
    const bool ready             = snapshot.phase == BackendPhase::Ready;
    const bool readiness_changed = ready != (phase() == BackendPhase::Ready);
    snapshot_                    = make_store_rc<BackendSnapshot>(rstd::move(snapshot)).to_const();
    if (readiness_changed) {
        auto update = graph_.begin_update().unwrap();
        update.set(state_, snapshot_).unwrap();
        stage_playing_media(update, playing_song_id(), ready, media_favorite_);
        update.commit().unwrap();
    } else {
        state_.set(snapshot_).unwrap();
    }
}

void BackendStore::restore_library_preferences(const LibraryPreferences& preferences) {
    library_category_ = preferences.category;
    artist_display_.set(preferences.artist_display).unwrap();
    for (auto category : library_categories) {
        const auto& page = preferences.at(category);
        reset_library(library_list(category), category, page.order, page.filter, page.display);
    }
}

void BackendStore::request_search_page(SearchCategory category) {
    auto& list = search_list(category);
    if (! admitted_ || ! album_scope_ready_ || album_scope_.is_empty() ||
        list.pending != i32() || list.query.is_empty() ||
        (list.next_page != i32() && ! list.has_more))
        return;
    auto request         = make_wire_box<wire::M_SearchReq>();
    request->f_query     = wire_text(list.query.as_str());
    request->f_page      = list.next_page;
    request->f_page_size = i32(48);
    request->f_types.push(search_wire_type(category));
    auto libraries        = make_wire_box<wire::p_id::M_LibraryIds>();
    libraries->f_values   = wire_values(album_scope_.as_slice());
    request->f_library_id = Some(rstd::move(libraries));
    auto id = send(MessageType::v_SEARCH_REQ, Payload::make_search_req(rstd::move(request)));
    if (id.is_ok()) {
        list.pending = *id;
        list.error   = {};
    } else {
        list.error = share_store_text(rstd::move(id).unwrap_err().as_str());
    }
}

void BackendStore::apply_search_page(SearchCategory category, Result<BackendSearchPage, String> result) {
    auto& list   = search_list(category);
    list.pending = {};
    if (result.is_err()) {
        list.error = share_store_text(rstd::move(result).unwrap_err().as_str());
        return;
    }
    auto rows = make_store_rc<BrowseRowList>(store_allocator());
    if (list.rows) {
        rows.get()->reserve(list.rows->len() + result->items.len());
        for (const auto& row : list.rows->as_slice()) rows.get()->push(row.clone());
    }
    for (usize i; i < result->items.len(); ++i) {
        auto& item = result->items[i];
        if (list.ids.insert(item.id)) rows.get()->push(rstd::move(item.row));
    }
    list.rows     = rows.to_const();
    list.error    = {};
    list.has_more = result->has_more;
    list.next_page += i32(1);
}

void BackendStore::request_artist_profile(BackendArtistPage& page) {
    auto id       = make_wire_box<wire::p_id::M_ArtistId>();
    id->f_value   = artist_.id;
    auto request  = make_wire_box<wire::M_GetArtistReq>();
    request->f_id = Some(rstd::move(id));
    auto serial =
        send(MessageType::v_GET_ARTIST_REQ, Payload::make_get_artist_req(rstd::move(request)));
    if (serial.is_ok()) {
        artist_.profile_request = *serial;
        page.error              = {};
    } else {
        page.error = share_store_text(rstd::move(serial).unwrap_err().as_str());
    }
}

void BackendStore::request_artist_albums(BackendArtistPage& page) {
    auto request = artist_album_request(
        artist_.id, artist_.kind, page.order, artist_.next_page, album_scope_.as_slice());
    auto serial =
        send(MessageType::v_GET_ALBUMS_REQ, Payload::make_get_albums_req(rstd::move(request)));
    if (serial.is_ok()) {
        artist_.albums_request = *serial;
        page.append            = AlbumLibraryFooter::Loading;
    } else {
        page.append = AlbumLibraryFooter::Error;
        rstd::io::eprintln("Qcm artist albums: {}", serial.unwrap_err().as_str());
    }
}

void BackendStore::apply_artist_albums(BackendArtistPage& page, Result<AlbumPage, String> result) {
    if (result.is_err() || (result->has_more && artist_.next_page == i32::MAX)) {
        page.append = AlbumLibraryFooter::Error;
        if (result.is_err())
            rstd::io::eprintln("Qcm artist albums: {}", result.unwrap_err().as_str());
        return;
    }
    auto rows = make_store_rc<AlbumRowList>(store_allocator());
    for (usize i; i < result->items.len(); ++i) {
        auto& item = result->items[i];
        if (artist_.loaded.insert(item.id)) rows.get()->push(rstd::move(item.summary));
    }
    if (result->has_more && rows->is_empty()) {
        page.append = AlbumLibraryFooter::Error;
        return;
    }
    if (! rows->is_empty()) page.albums = page.albums->appended(rows.to_const());
    page.has_more = result->has_more;
    if (page.has_more) artist_.next_page += i32(1);
    page.append = AlbumLibraryFooter::None;
}

void BackendStore::clear_active_detail() {
    detail_       = {};
    album_id_     = {};
    album_source_ = None();
    artist_       = {};
    mix_          = {};
}

auto BackendStore::enter_detail(PageRoute route) -> BackendSnapshot {
    const auto id = snapshot_->detail_page;
    switch (snapshot_->route) {
    case PageRoute::Root: break;
    case PageRoute::Album:
        detail_history_.push({ id,
                               SuspendedPage::Album(SuspendedAlbum { album_id_,
                                                                     snapshot_->album_status,
                                                                     rstd::move(album_source_),
                                                                     snapshot_->error }) });
        break;
    case PageRoute::Artist:
        detail_history_.push(
            { id, SuspendedPage::Artist(rstd::move(artist_), snapshot_->artist) });
        break;
    case PageRoute::Mix:
        detail_history_.push({ id, SuspendedPage::Mix(rstd::move(mix_), snapshot_->mix) });
        break;
    }
    clear_active_detail();
    auto next = *snapshot_;
    clear_detail_view(next);
    next.route       = route;
    next.detail_page = vui::new_session();
    return next;
}

void BackendStore::load_album(BackendSnapshot& page) {
    auto serial = request_album(album_id_);
    if (serial.is_ok()) {
        detail_           = *serial;
        page.album_status = DetailStatus::Loading;
    } else {
        page.album_status = DetailStatus::Error;
        rstd::io::eprintln("Qcm album: {}", serial.unwrap_err().as_str());
        page.error =
            make_store_rc<ClientMessage>(ClientMessage { ClientMessageKind::AlbumUnavailable })
                .to_const();
    }
}

auto BackendStore::restore_artist(ArtistSession session, Rc<const BackendArtistPage> page)
    -> Rc<const BackendArtistPage> {
    artist_                 = rstd::move(session);
    const bool profile      = artist_.profile_request != i32();
    const bool albums       = artist_.albums_request != i32();
    artist_.profile_request = artist_.albums_request = {};
    if (! profile && ! albums) return page;
    auto next = *page;
    if (profile) request_artist_profile(next);
    if (albums) request_artist_albums(next);
    return make_store_rc<BackendArtistPage>(rstd::move(next)).to_const();
}

void BackendStore::offline(ClientMessage error) {
    rstd::io::eprintln(
        "Qcm backend: status={} {}", unsigned(error.kind), error.detail.as_str());
    transport_  = None();
    activation_ = None();
    admitted_   = false;
    auto update = graph_.begin_update().unwrap();
    auto next   = *snapshot_;
    clear_active_detail();
    detail_history_.clear();
    clear_detail_view(next);
    next.phase     = BackendPhase::Offline;
    next.error     = make_store_rc<ClientMessage>(rstd::move(error)).to_const();
    auto published = make_store_rc<BackendSnapshot>(rstd::move(next)).to_const();
    update.set(state_, published).unwrap();
    update
        .set(player_,
             make_store_rc<PlaybackState>(project_playback(nullptr, nullptr, false).state).to_const())
        .unwrap();
    update.set(playback_position_, {}).unwrap();
    update.set(current_song_, {}).unwrap();
    stage_playing_media(update, i64(), false, {});
    update
        .set(queue_view_, make_store_rc<QueueSnapshot>().to_const())
        .unwrap();
    update.set(playback_settings_, PlaybackSettingsView {}).unwrap();
    storage_.usage.media_bytes       = None();
    storage_.usage.database_bytes    = None();
    storage_.usage.media_limit_bytes = {};
    storage_.loading                 = false;
    storage_.error                   = published->error;
    update.set(storage_settings_, make_store_rc<StorageSettingsView>(storage_).to_const()).unwrap();
    network_settings_.disconnected();
    update.set(network_settings_view_, network_settings_.snapshot()).unwrap();
    storage_request_ = {};
    providers_.reset();
    update.set(providers_view_, providers_.snapshot()).unwrap();
    provider_admin_.disconnected();
    update.set(provider_admin_view_, make_store_rc<ProviderAdminSnapshot>().to_const()).unwrap();
    update.commit().unwrap();
    snapshot_ = rstd::move(published);
    reset_media_requests();
}

void BackendStore::offline(ref<str> error) { offline({ ClientMessageKind::Disconnected, error }); }

void BackendStore::write_favorite(i64 id, MediaKind kind, bool collected,
                                  cx::OptionalAction<void()> on_success) {
    if (media_favorite_.serial != i32()) return;
    auto request = favorite_request(id, kind, collected);
    if (! request) return;
    auto serial = send(request->type, rstd::move(request->payload));
    if (serial.is_ok()) {
        media_favorite_ = { .serial     = *serial,
                            .target     = id,
                            .kind       = kind,
                            .on_success = rstd::move(on_success) };
        auto update     = graph_.begin_update().unwrap();
        update.set(command_error_, {}).unwrap();
        update
            .set(song_favorite_activity_,
                 SongFavoriteActivity { kind == MediaKind::Song ? id : i64(), true })
            .unwrap();
        stage_playing_media(update, playing_song_id(), true, media_favorite_);
        update.commit().unwrap();
        publish(*snapshot_);
    } else {
        player_error(rstd::move(serial).unwrap_err());
    }
}

void BackendStore::load_lyrics(bool retry) {
    const auto id      = playing_song_id();
    const bool changed = id != lyrics_.song_id;
    if (changed) {
        lyrics_request_ = {};
        lyrics_         = { .song_id = id };
    }
    if (! lyrics_visible_ || ! admitted_ || id <= i64() || lyrics_.loading || lyrics_.loaded ||
        (lyrics_.error && ! retry)) {
        if (changed) publish_lyrics();
        return;
    }
    lyrics_.error = {};
    auto serial   = send(MessageType::v_GET_SUBTITLE_REQ, subtitle_request(id));
    if (serial.is_ok()) {
        lyrics_request_ = *serial;
        lyrics_.loading = true;
    } else {
        rstd::io::eprintln("Qcm lyrics: {}", serial.unwrap_err().as_str());
        lyrics_.error = make_store_rc<LyricsError>().to_const();
    }
    publish_lyrics();
}

void BackendStore::accept_lyrics(const wire::M_QcmMessage& message) {
    lyrics_request_ = {};
    lyrics_.loading = false;
    auto result     = project_subtitle(message);
    if (result.is_ok()) {
        lyrics_.lines  = rstd::move(result).unwrap();
        lyrics_.loaded = true;
    } else {
        lyrics_.error = make_store_rc<LyricsError>(rstd::move(result).unwrap_err()).to_const();
    }
    publish_lyrics();
}

void BackendStore::load_mix_choices(bool remote) {
    auto& list = remote ? remote_mixes_ : editable_mixes_;
    if (list.pending != i32() || (list.started && ! list.page.has_more && ! list.page.error))
        return;
    auto request = remote ? mix_candidates_request(list.next_page)
                          : editable_mixes_request(list.next_page);
    auto serial  = send(request.type, rstd::move(request.payload));
    list.started = true;
    if (serial.is_ok()) {
        list.pending      = *serial;
        list.page.loading = true;
        list.page.error   = {};
    } else {
        list.page.error =
            make_store_rc<ClientMessage>(ClientMessage::external(rstd::move(serial).unwrap_err()))
                .to_const();
    }
    if (remote)
        publish_mix_management();
    else
        publish_editable_mixes();
}

void BackendStore::start_mix_management(MixManagementMode mode, MixManagementOrigin origin) {
    if (phase() != BackendPhase::Ready || mode == MixManagementMode::Closed ||
        mix_management_ != MixManagementMode::Closed || mix_write_.serial != i32())
        return;
    mix_management_        = mode;
    mix_management_origin_ = origin;
    mix_management_error_  = {};
    remote_mixes_          = {};
    if (mode == MixManagementMode::Link)
        load_mix_choices(true);
    else
        publish_mix_management();
}

void BackendStore::write_mix(BackendMixRequest request, bool dialog, i64 target,
                             cx::OptionalAction<void()>       on_success,
                             cx::OptionalAction<void(String)> on_error) {
    if (mix_write_.serial != i32()) return;
    auto serial = send(request.type, rstd::move(request.payload));
    if (serial.is_ok()) {
        mix_write_ = {
            *serial, request.type, target, dialog, rstd::move(on_success), rstd::move(on_error)
        };
        mix_management_error_ = {};
        command_error_.set({}).unwrap();
        if (! dialog) publish(*snapshot_);
    } else if (dialog) {
        mix_management_error_ = share_store_text(rstd::move(serial).unwrap_err().as_str());
    } else {
        auto error = rstd::move(serial).unwrap_err();
        player_error(error.as_str());
        publish_mix_management();
        if (on_error) (*on_error)(rstd::move(error));
        return;
    }
    publish_mix_management();
}

void BackendStore::finish_mix_write(const wire::M_QcmMessage& message) {
    const auto write  = rstd::exchange(mix_write_, MixWrite {});
    auto       result = project_mix_write(message, write.type);
    if (result.is_err()) {
        if (write.dialog) {
            mix_management_error_ = share_store_text(rstd::move(result).unwrap_err().as_str());
            publish_mix_management();
        } else {
            auto error = rstd::move(result).unwrap_err();
            player_error(error.as_str());
            publish(*snapshot_);
            if (write.on_error) (*write.on_error)(rstd::move(error));
        }
        return;
    }
    const bool refresh_picker =
        write.dialog && mix_management_origin_ == MixManagementOrigin::TargetPicker;
    if (write.dialog) close_mix_management();
    if (write.on_success) (*write.on_success)();
    editable_mixes_ = {};
    if (refresh_picker)
        load_mix_choices(false);
    else
        publish_editable_mixes();
    if (snapshot_->route == PageRoute::Mix && write.target == mix_.id &&
        write.type == MessageType::v_DELETE_MIX_REQ)
        show_root();
    auto& list = library_list(LibraryCategory::Mixes);
    reset_library(
        list, LibraryCategory::Mixes, list.page.order, list.page.filter, list.page.display);
    if (library_category_ == LibraryCategory::Mixes)
        load_library_page(LibraryCategory::Mixes);
    else if (! write.dialog)
        publish(*snapshot_);
}

void BackendStore::reset_media_requests() {
    close_comments();
    home_feed_     = {};
    home_mix_play_ = {};
    home_mix_name_ = {};
    publish_home_feed();
    lyrics_         = {};
    lyrics_request_ = {};
    publish_lyrics();
    mix_management_        = MixManagementMode::Closed;
    mix_management_origin_ = {};
    mix_management_error_  = {};
    remote_mixes_          = {};
    editable_mixes_        = {};
    mix_write_             = {};
    media_favorite_        = {};
    media_play_            = {};
    song_favorite_activity_.set({}).unwrap();
    media_share_           = {};
    share_copy_            = {};
    publish_mix_management();
    publish_editable_mixes();
}

void BackendStore::accept_media_album_songs(const wire::M_QcmMessage& message) {
    auto ids = project_library_song_ids(message);
    if (ids.is_err() || ids->is_empty()) {
        player_error(ids.is_err() ? ClientMessage::external(rstd::move(ids).unwrap_err())
                                  : ClientMessage { ClientMessageKind::NoPlayableTracks });
        finish_media_play(false);
        return;
    }
    const auto* queue = current_queue();
    if (! queue || queue->revision != media_play_.queue_revision) {
        player_error(ClientMessageKind::QueueChanged);
        finish_media_play(false);
        return;
    }
    const auto album = entities_->read().album(media_play_.target);
    const auto name = album && album->name.value ? album->name.value->as_str() : ""_str;
    auto request =
        replace_queue_request(rstd::move(ids).unwrap(), name, i32(), media_play_.queue_revision);
    auto serial = send_tracked_command(MessageType::v_PLAYER_QUEUE_REQ,
                                       queue_payload(rstd::move(request)));
    if (serial.is_err()) {
        player_error(rstd::move(serial).unwrap_err());
        finish_media_play(false);
        return;
    }
    media_play_.serial = *serial;
    media_play_.lookup = false;
}

void BackendStore::load_missing_queue_songs() {
    const auto* queue = current_queue();
    if (! queue || songs_ != i32() || ! admitted_) return;
    auto         ids    = make_wire_box<wire::p_id::M_SongIds>();
    const auto   cached = entities_->read();
    auto seen = StoreSet<i64>::make_in(store_allocator());
    for (const auto& entry : queue->entries.as_slice()) {
        const auto id = entry.song_id;
        if (missing_songs_.contains(id) || ! seen.insert(id)) continue;
        if (auto song = cached.song(id); song && song->name.value) continue;
        ids->f_values.push(i64(id));
        if (ids->f_values.len() == usize(512)) break;
    }
    if (ids->f_values.is_empty()) return;
    auto requested = ids->f_values.clone_in(store_allocator());
    auto request   = make_wire_box<wire::M_GetSongsByIdReq>();
    request->f_ids = Some(rstd::move(ids));
    auto id        = send(MessageType::v_GET_SONGS_BY_ID_REQ,
                          Payload::make_get_songs_by_id_req(rstd::move(request)));
    if (id.is_err())
        rstd::io::eprintln("Qcm queue metadata: {}", id.unwrap_err().as_str());
    else {
        songs_           = *id;
        requested_songs_ = rstd::move(requested);
    }
}

auto BackendStore::update_album_scope(Option<BackendPhase> entry) -> bool {
    if (! providers_.ready()) return false;
    auto scope = providers_.library_scope();
    if (! entry && album_scope_ready_ && album_scope_ == scope) return false;
    album_scope_ready_ = true;
    ++cover_scope_;
    reset_search();
    album_scope_ = rstd::move(scope);
    recent_ = last_played_ = home_album_ = i32();
    if (media_play_.lookup) media_play_ = {};
    recent_rows_ = last_played_rows_ = {};
    last_played_refresh_pending_     = false;
    reset_libraries();
    library_playback_ = {};
    clear_active_detail();
    detail_history_.clear();
    publish({ .phase             = entry.unwrap_or(phase()),
              .library           = library_list(library_category_).page,
              .has_library_scope = ! album_scope_.is_empty() });
    if (phase() == BackendPhase::Welcome) return true;
    load_library_page(library_category_);
    request_home_shelf(false);
    request_home_shelf(true);
    return true;
}

void BackendStore::accept_provider_status(const wire::M_ProviderStatusMsg& status) {
    if (status.f_full) {
        const auto partition = status.f_image_cache_partition.as_str();
        if (image_cache_partition_.as_str() != partition)
            image_cache_partition_ = store_text(partition);
    } else if (! status.f_statuses.is_empty()) {
        image_cache_partition_ = {};
    }
    if (comments_.update_providers(status)) publish_comments();
    const auto refresh_feed = home_feed_.update_providers(status);
    const bool initial      = status.f_full && ! providers_.ready();
    providers_.update(status);
    const auto providers = providers_.snapshot();
    providers_view_.set(providers).unwrap();
    Option<BackendPhase> entry;
    if (status.f_full) {
        if (providers->is_empty() && phase() != BackendPhase::Welcome)
            entry = Some(BackendPhase::Welcome);
        else if (! providers->is_empty() && phase() == BackendPhase::Welcome)
            entry = Some(BackendPhase::Loading);
    }
    if (entry || phase() != BackendPhase::Welcome) {
        const auto scope_changed = update_album_scope(entry);
        if (phase() != BackendPhase::Welcome && (scope_changed || refresh_feed))
            reload_home_feed();
    }
    if (status.f_full) refresh_provider_entry();
    if (initial)
        rstd::io::println(
            "Qcm backend provider status received: {} providers, {} active libraries",
            providers->len(),
            album_scope_.len());
}

void BackendStore::accept_provider_sync_status(const wire::M_ProviderSyncStatusMsg& sync) {
    if (! sync.f_statuses.is_empty()) image_cache_partition_ = {};
    providers_.update(sync);
    publish_providers();
    if (phase() == BackendPhase::Welcome) return;
    const auto scope_changed = update_album_scope();
    using Sync               = wire::p_model::E_SyncState;
    if (! sync.f_status || (*sync.f_status)->f_state != i32(int(Sync::v_SYNC_STATE_FINISHED)))
        return;
    if (! scope_changed && album_scope_ready_) {
        reset_libraries();
        load_library_page(library_category_);
        recent_ = last_played_ = i32();
    }
    reload_home();
}

void BackendStore::request_home_shelf(bool last_played) {
    auto& pending = last_played ? last_played_ : recent_;
    if (pending != i32() || album_scope_.is_empty()) return;
    auto request          = make_wire_box<wire::M_GetAlbumsReq>();
    auto libraries        = make_wire_box<wire::p_id::M_LibraryIds>();
    libraries->f_values   = wire_values(album_scope_.as_slice());
    request->f_library_id = Some(rstd::move(libraries));
    request->f_page_size  = i32(20);
    using Sort            = wire::p_model::E_AlbumSort;
    request->f_sort       = i32(static_cast<int>(last_played ? Sort::v_ALBUM_SORT_LAST_PLAYED_AT
                                                             : Sort::v_ALBUM_SORT_ADDED_TIME));
    if (last_played) {
        namespace filter = wire::p_filter;
        auto date        = make_wire_box<filter::M_LastPlayedAtFilter>();
        date->f_condition =
            i32(static_cast<int>(filter::E_DateCondition::v_DATE_CONDITION_NOT_NULL));
        auto predicate = make_wire_box<filter::M_AlbumFilter>();
        predicate->f_type =
            i32(static_cast<int>(filter::E_FilterType::v_FILTER_TYPE_LAST_PLAYED_AT));
        predicate->o_payload = Some(
            filter::M_AlbumFilter::C_o_payload::make_last_played_at_filter(rstd::move(date)));
        request->f_filters.push(rstd::move(predicate));
    }
    auto id =
        send(MessageType::v_GET_ALBUMS_REQ, Payload::make_get_albums_req(rstd::move(request)));
    if (id.is_ok()) {
        pending = *id;
        if (last_played) last_played_refresh_pending_ = false;
    }
}

void BackendStore::apply_home_shelf(BackendSnapshot& next, bool last_played,
                                    Result<AlbumPage, String> result) {
    (last_played ? last_played_ : recent_) = {};
    if (result.is_err()) {
        rstd::io::eprintln("Qcm home: {}", result.unwrap_err().as_str());
        return;
    }
    auto rows = make_store_rc<BrowseRowList>(store_allocator());
    for (usize i; i < result->items.len(); ++i) {
        auto&        album = result->items[i].summary;
        BrowseCounts counts;
        if (album.artist.is_empty()) counts.tracks = Some(i64(album.track_count));
        rows.get()->push({ { MediaKind::Album, album.id.as_str() },
                           rstd::move(album.title),
                           rstd::move(album.artist),
                           counts });
    }
    (last_played ? last_played_rows_ : recent_rows_) = rows.to_const();
    auto home                                        = make_store_rc<HomeShelfList>(store_allocator());
    if (recent_rows_ && ! recent_rows_->is_empty())
        home.get()->push({ 1, {}, recent_rows_, Some(HomeShelfTitle::RecentlyAdded) });
    if (last_played_rows_)
        home.get()->push({ 2, {}, last_played_rows_, Some(HomeShelfTitle::LastPlayed) });
    next.home = home.to_const();
}

void BackendStore::load_library_page(LibraryCategory category) {
    auto& list = library_list(category);
    if (! admitted_ || ! album_scope_ready_ || phase() == BackendPhase::Welcome ||
        list.pending != i32())
        return;
    if (album_scope_.is_empty() && category != LibraryCategory::Mixes) {
        list.started = true;
        auto next    = *snapshot_;
        next.phase   = BackendPhase::Ready;
        next.library = list.page;
        publish(rstd::move(next));
        return;
    }
    auto request = library_request(
        category, list.page.order, list.page.filter, list.next_page, album_scope_.as_slice());
    auto id      = send(request.type, rstd::move(request.payload));
    auto next    = *snapshot_;
    list.started = true;
    if (id.is_err()) {
        rstd::io::eprintln("Qcm library page: {}", id.unwrap_err().as_str());
        next.phase       = BackendPhase::Ready;
        list.page.append = AlbumLibraryFooter::Error;
    } else {
        list.pending     = *id;
        list.page.append = AlbumLibraryFooter::Loading;
    }
    next.library = list.page;
    publish(rstd::move(next));
}

void BackendStore::apply_library_page(LibraryCategory category, Result<BackendLibraryPage, String> result) {
    auto& list   = library_list(category);
    auto& page   = list.page;
    list.pending = {};
    if (result.is_err() || (result->has_more && list.next_page == i32::MAX)) {
        page.append = AlbumLibraryFooter::Error;
        if (result.is_err())
            rstd::io::eprintln("Qcm library page: {}", result.unwrap_err().as_str());
        else
            rstd::io::eprintln("Qcm library page limit reached");
        return;
    }

    usize added;
    if (category == LibraryCategory::Albums) {
        auto rows = make_store_rc<AlbumRowList>(store_allocator());
        rows.get()->reserve(result->albums.len());
        for (usize i; i < result->albums.len(); ++i) {
            auto& item = result->albums[i];
            if (list.ids.insert(item.id)) rows.get()->push(rstd::move(item.summary));
        }
        added = rows->len();
        if (added != usize()) page.albums = page.albums->appended(rows.to_const());
        rstd::io::println("Qcm backend album page {} received: {} new, {} loaded",
                          list.next_page,
                          added,
                          page.albums->len());
    } else {
        auto rows = make_store_rc<BrowseRowList>(store_allocator());
        if (page.rows) {
            rows.get()->reserve(page.rows->len() + result->rows.len());
            for (const auto& row : page.rows->as_slice()) rows.get()->push(row.clone());
        }
        for (usize i; i < result->rows.len(); ++i) {
            auto& item = result->rows[i];
            if (! list.ids.insert(item.id)) continue;
            rows.get()->push(rstd::move(item.row));
            added += usize(1);
        }
        if (added != usize()) page.rows = rows.to_const();
    }
    if (result->has_more && added == usize()) {
        page.append = AlbumLibraryFooter::Error;
        rstd::io::eprintln("Qcm library page {} did not advance", list.next_page);
        return;
    }
    page.has_more = result->has_more;
    if (page.has_more) list.next_page += i32(1);
    page.append = AlbumLibraryFooter::None;
}

void BackendStore::request_mix_profile(BackendMixPage& page) {
    if (mix_.profile_request != i32()) return;
    auto request  = make_wire_box<wire::M_GetMixReq>();
    request->f_id = Some(mix_id());
    auto serial =
        send(MessageType::v_GET_MIX_REQ, Payload::make_get_mix_req(rstd::move(request)));
    if (serial.is_ok()) {
        mix_.profile_request = *serial;
        page.profile_error   = {};
    } else if (! page.profile) {
        page.profile_error = share_store_text(rstd::move(serial).unwrap_err().as_str());
    }
}

void BackendStore::request_mix_songs(BackendMixPage& page) {
    if (mix_.songs_request != i32()) return;
    auto request             = make_wire_box<wire::M_GetMixSongsReq>();
    request->f_id            = Some(mix_id());
    request->f_page          = mix_request_page(mix_);
    request->f_page_size     = mix_page_size;
    request->f_sort          = i32(int(wire::p_model::E_SongSort::v_SONG_SORT_TRACK_NUMBER));
    request->f_sort_asc      = true;
    request->f_force_refresh = mix_.force_refresh;
    auto serial              = send(MessageType::v_GET_MIX_SONGS_REQ,
                                    Payload::make_get_mix_songs_req(rstd::move(request)));
    if (serial.is_ok()) {
        mix_.songs_request = *serial;
        page.append        = AlbumLibraryFooter::Loading;
        page.refreshing    = mix_.force_refresh;
    } else {
        rstd::io::eprintln("Qcm mix songs: {}", serial.unwrap_err().as_str());
        page.append = AlbumLibraryFooter::Error;
    }
}

void BackendStore::accept_mix_reply(MixSession& session, Rc<const BackendMixPage>& page,
                                    const wire::M_QcmMessage& message, vui::state::GraphUpdate& update) {
    auto next = *page;
    if (message.f_id == session.profile_request) {
        session.profile_request = {};
        auto profile = project_mix_profile(message, session.id, *entities_, update);
        if (profile.is_ok()) {
            next.profile       = rstd::move(profile).unwrap();
            next.profile_error = {};
        } else if (! next.profile) {
            next.profile_error = share_store_text(rstd::move(profile).unwrap_err().as_str());
        }
    } else {
        apply_mix_songs(session,
                        next,
                        project_mix_tracks(message, session.id, *entities_, update,
                                           mix_request_page(session) * mix_page_size));
        if (next.append == AlbumLibraryFooter::None) {
            auto profile = mix_profile(session.id, *entities_, update);
            if (profile.is_ok()) {
                next.profile       = rstd::move(profile).unwrap();
                next.profile_error = {};
            }
        }
    }
    page = make_store_rc<BackendMixPage>(rstd::move(next)).to_const();
}

void BackendStore::receive(const rstd::bytes::Bytes& bytes) {
    auto decoded = liproto::decode_in<wire::M_QcmMessage>(
        bytes.as_slice(), ui_memory_allocator(UiMemoryKind::WebSocket));
    if (decoded.is_err() || decoded->f_protocol_version != qcm::protocol::version) {
        offline({ ClientMessageKind::IncompatibleBackend });
        return;
    }
    auto&      message = *decoded;
    auto&      payload = message.o_payload;
    const auto serial  = message.f_id;
    const bool push    = serial == i32();
    if (push && payload && payload->is_player_ui_msg()) {
        auto& request = *payload->as_player_ui_msg();
        if (request.f_raise && (! activation_ || ! request.f_activation_token.is_empty()))
            activation_ = Some(String::make(request.f_activation_token.as_str()));
        return;
    }
    if (! push && network_settings_.receive(message, comment_sender())) {
        publish_network_settings();
        return;
    }
    if (! push && serial == storage_request_) {
        storage_request_ = {};
        storage_.loading = false;
        if (payload && payload->is_get_storage_info_rsp()) {
            const auto& usage = *payload->as_get_storage_info_rsp();
            if (usage.f_media_size >= i64() && usage.f_database_size >= i64()) {
                storage_.usage.media_bytes       = Some(u64(usage.f_media_size.to_primitive()));
                storage_.usage.media_limit_bytes = usage.f_media_limit_bytes;
                storage_.usage.database_bytes    = Some(u64(usage.f_database_size.to_primitive()));
                publish_storage();
                return;
            }
        }
        auto error     = payload && payload->is_rsp() && ! payload->as_rsp()->f_message.is_empty()
                             ? ClientMessage::external(payload->as_rsp()->f_message.as_str())
                             : ClientMessage { ClientMessageKind::StorageUsageFailed };
        storage_.error = make_store_rc<ClientMessage>(rstd::move(error)).to_const();
        publish_storage();
        return;
    }
    if (push && payload && payload->is_provider_meta_status_msg()) {
        provider_admin_.metas(*payload->as_provider_meta_status_msg());
        publish_provider_admin();
    }
    if (! push && provider_admin_.receive(message, comment_sender())) {
        refresh_provider_entry(true);
        return;
    }
    if (push && payload && payload->is_playlog_msg() && album_scope_ready_) {
        last_played_refresh_pending_ = true;
        request_home_shelf(true);
    }
    if (! push && providers_.receive(message)) {
        publish_providers();
        return;
    }
    const bool detail_reply          = ! push && serial == detail_;
    const bool songs_reply           = ! push && serial == songs_;
    const bool recent_reply          = ! push && serial == recent_;
    const bool last_played_reply     = ! push && serial == last_played_;
    const bool home_album_reply      = ! push && serial == home_album_;
    const bool home_feed_reply       = home_feed_.expects(serial);
    const bool artist_reply          = ! push && serial == artist_.profile_request;
    const bool artist_albums_reply   = ! push && serial == artist_.albums_request;
    const bool artist_favorite_reply = ! push && serial == artist_.favorite_request;
    const bool artist_changed    = artist_reply || artist_albums_reply || artist_favorite_reply;
    const bool mix_changed = ! push &&
                             (serial == mix_.profile_request || serial == mix_.songs_request);
    auto*      hidden_mix  = push || mix_changed ? nullptr : suspended_mix_request(serial);
    const bool remote_choices    = ! push && serial == remote_mixes_.pending;
    const bool editable_choices  = ! push && serial == editable_mixes_.pending;
    const bool mix_write_reply   = ! push && serial == mix_write_.serial;
    const bool media_favorite_reply = ! push && serial == media_favorite_.serial;
    auto*      hidden_favorite      = push ? nullptr : suspended_artist_favorite(serial);
    const bool media_reply          = remote_choices || editable_choices || mix_write_reply ||
                                      media_favorite_reply || hidden_favorite;
    Option<LibraryCategory> page_reply;
    if (! push)
        for (auto category : library_categories)
            if (serial == library_list(category).pending)
                page_reply = Some(LibraryCategory(category));
    const bool             library_changed = page_reply && *page_reply == library_category_;
    Option<SearchCategory> search_reply;
    if (! push)
        for (auto category :
             { SearchCategory::Song, SearchCategory::Album, SearchCategory::Artist })
            if (serial == search_list(category).pending)
                search_reply = Some(SearchCategory(category));
    if (! push && serial == lyrics_request_) {
        accept_lyrics(message);
        return;
    }
    if (! push && serial == home_mix_play_) {
        home_mix_play_ = {};
        auto name      = rstd::exchange(home_mix_name_, Option<SmallStr>());
        auto ids       = project_library_song_ids(message);
        if (ids.is_err())
            player_error(rstd::move(ids).unwrap_err());
        else if (ids->is_empty())
            player_error(ClientMessageKind::PlaylistNoPlayableSongs);
        else
            replace_song_queue(
                rstd::move(ids).unwrap(), name ? name->as_str() : ""_str, i32());
        return;
    }
    if (! push && comments_.receive(message, comment_sender(), notify_)) {
        publish_comments();
        return;
    }
    if (! push && media_play_.lookup && serial == media_play_.serial) {
        accept_media_album_songs(message);
        return;
    }
    if (! push && commands_.remove(serial)) {
        bool success = false;
        if (! payload || ! payload->is_rsp())
            player_error(ClientMessageKind::InvalidPlaybackResponse);
        else if (const auto& rsp = *payload->as_rsp();
                 rsp.f_code != i32(static_cast<int>(wire::E_ErrorCode::v_ERROR_CODE_OK)))
            player_error(rsp.f_message.is_empty()
                             ? ClientMessage { ClientMessageKind::PlaybackRejected }
                             : ClientMessage::external(rsp.f_message.as_str()));
        else
            success = true;
        if (serial == media_play_.serial) finish_media_play(success);
        return;
    }
    if (! push && serial == library_playback_) {
        library_playback_ = {};
        auto next         = *snapshot_;
        next.bulk_shuffle = None();
        publish(rstd::move(next));
        auto ids = project_library_song_ids(message);
        if (ids.is_err())
            player_error(rstd::move(ids).unwrap_err());
        else if (ids->is_empty())
            player_error(ClientMessageKind::LibraryNoPlayableSongs);
        else
            replace_song_queue(rstd::move(ids).unwrap(), {}, i32());
        return;
    }
    if (! push && serial == media_share_) {
        media_share_ = {};
        auto copy    = rstd::exchange(share_copy_, decltype(share_copy_) {});
        auto url     = project_share_link(message);
        if (url.is_err()) {
            auto error = rstd::move(url).unwrap_err();
            if (! error.detail.is_empty())
                player_error(rstd::move(error.detail));
            else
                player_error(error.kind == ShareLinkError::Kind::Unavailable
                                 ? ClientMessageKind::ShareLinkUnavailable
                                 : ClientMessageKind::ShareLinkLoadFailed);
        } else if (copy)
            (*copy)(rstd::move(url).unwrap());
        return;
    }
    if (! push && ! page_reply && ! detail_reply && ! songs_reply && ! recent_reply &&
        ! last_played_reply && ! home_album_reply && ! search_reply && ! artist_changed &&
        ! mix_changed && ! hidden_mix && ! media_reply && ! home_feed_reply)
        return;

    const auto* previous_player = current_player();
    const auto* previous_queue  = current_queue();
    const auto* incoming_player = push && payload && payload->is_player_state_msg()
                                      ? &*payload->as_player_state_msg()
                                      : nullptr;
    const auto* incoming_queue  = push && payload && payload->is_player_queue_msg()
                                      ? &*payload->as_player_queue_msg()
                                      : nullptr;
    const bool  player_changed =
        incoming_player &&
        (! previous_player || incoming_player->f_revision > previous_player->revision);
    const bool queue_changed =
        incoming_queue &&
        (! previous_queue || incoming_queue->f_revision > previous_queue->revision);
    const bool  provider_status = push && payload && payload->is_provider_status_msg();
    const bool  provider_sync   = push && payload && payload->is_provider_sync_status_msg();
    if (! message.f_entities && ! player_changed && ! queue_changed && ! page_reply &&
        ! detail_reply && ! songs_reply && ! recent_reply && ! last_played_reply &&
        ! home_album_reply && ! search_reply && ! artist_changed && ! mix_changed &&
        ! hidden_mix && ! media_reply && ! home_feed_reply) {
        if (provider_status) accept_provider_status(*payload->as_provider_status_msg());
        if (provider_sync) accept_provider_sync_status(*payload->as_provider_sync_status_msg());
        return;
    }

    Option<PlaybackStateData> next_player;
    if (player_changed)
        next_player = Some(accept_playback_state(*incoming_player, previous_player));
    Option<PlaybackQueueData> next_queue;
    if (queue_changed) {
        auto accepted = accept_playback_queue(*incoming_queue);
        if (accepted.is_err()) {
            offline(rstd::move(accepted).unwrap_err());
            return;
        }
        next_queue = Some(rstd::move(accepted).unwrap());
    }
    const auto* player          = next_player ? &*next_player : previous_player;
    const auto* queue           = next_queue ? &*next_queue : previous_queue;
    const auto  song_id         = playback_song_id(player);
    const bool  song_changed    = player_changed && song_id != playback_song_id(previous_player);
    const bool  refresh_entities = bool(message.f_entities);
    const bool  credit_changed =
        player_changed && ! same_playback_credit(previous_player, *player);
    Option<BackendAlbumDetail> home_album;
    Option<ClientMessage>      home_album_error;
    auto                       apply = [&]() -> Result<empty, String> {
        auto update = graph_.begin_update().unwrap();
        if (refresh_entities) {
            auto staged = entities_->stage(update, **message.f_entities);
            if (staged.is_err()) return Err(rstd::move(staged).unwrap_err());
        }
        if (media_favorite_reply) update.set(song_favorite_activity_, {}).unwrap();
        auto next = *snapshot_;
        if (home_feed_reply) {
            home_feed_.accept(message, *entities_, update);
        } else if (remote_choices || editable_choices) {
            apply_mix_choices(remote_choices ? remote_mixes_ : editable_mixes_,
                              project_mix_choices(message, remote_choices, *entities_, update));
        } else if (page_reply) {
            apply_library_page(*page_reply,
                               project_library_page(message, *page_reply, *entities_, update));
            if (library_changed) {
                next.phase   = BackendPhase::Ready;
                next.library = library_list(*page_reply).page;
            }
        } else if (recent_reply || last_played_reply) {
            apply_home_shelf(
                next, last_played_reply, project_album_page(message, *entities_, &update));
        } else if (home_album_reply) {
            home_album_ = {};
            auto album  = project_album_detail(message, *entities_, &update);
            if (album.is_ok())
                home_album = Some(rstd::move(album).unwrap());
            else
                home_album_error = Some(rstd::move(album).unwrap_err());
        } else if (search_reply) {
            apply_search_page(*search_reply,
                              project_search_page(message, *search_reply, *entities_, update));
            if (*search_reply == search_category_)
                update.set(search_view_, search_snapshot()).unwrap();
        } else if (mix_changed && next.mix) {
            accept_mix_reply(mix_, next.mix, message, update);
        } else if (hidden_mix) {
            auto& hidden = hidden_mix->as_Mix();
            accept_mix_reply(hidden.session, hidden.page, message, update);
        } else if (artist_changed && next.artist) {
            auto artist = *next.artist;
            if (artist_reply) {
                artist_.profile_request = {};
                auto profile =
                    project_artist_reply(message, artist_.id, artist_.kind, *entities_, update);
                if (profile.is_ok())
                    artist.profile = rstd::move(profile).unwrap();
                else
                    artist.error = share_store_text(rstd::move(profile).unwrap_err().as_str());
            } else if (artist_albums_reply) {
                artist_.albums_request = {};
                apply_artist_albums(artist, project_album_page(message, *entities_, &update));
            } else {
                accept_artist_favorite(artist_, artist, payload, update);
            }
            next.artist = make_store_rc<BackendArtistPage>(rstd::move(artist)).to_const();
        } else if (detail_reply) {
            detail_     = {};
            auto detail = project_album_detail(message, *entities_, &update);
            if (detail.is_err()) {
                next.album_status = DetailStatus::Error;
                auto error = rstd::move(detail).unwrap_err();
                if (error.kind != ClientMessageKind::External)
                    rstd::io::eprintln("Qcm album: {}", error.detail.as_str());
                next.error = make_store_rc<ClientMessage>(rstd::move(error)).to_const();
            } else {
                next.album_status   = DetailStatus::Ready;
                next.detail         = detail->detail;
                next.can_play_album = ! detail->song_ids.is_empty();
                album_source_       = Some(rstd::move(detail).unwrap());
            }
        }

        if (hidden_favorite) {
            auto& hidden = hidden_favorite->as_Artist();
            auto  page   = *hidden.page;
            accept_artist_favorite(hidden.session, page, payload, update);
            hidden.page = make_store_rc<BackendArtistPage>(rstd::move(page)).to_const();
        }

        if (player_changed || queue_changed) {
            const auto stable   = update.read(player_).unwrap().value();
            const auto position = update.read(playback_position_).unwrap().value();
            auto       playback =
                project_playback(player,
                                 queue,
                                 true,
                                 credit_changed ? Rc<const PlaybackTrack>() : stable->track);
            if (song_changed)
                update.set(current_song_, playback.state.track ? playback.state.track->song_id : i64())
                    .unwrap();
            if (playback.state.bar_mode == PlaybackBarMode::Waiting) {
                // The queue can select another song before its player state arrives.
                if (stable->bar_mode != PlaybackBarMode::Hidden && stable->track) {
                    playback.state          = *stable;
                    playback.state.bar_mode = PlaybackBarMode::Waiting;
                    playback.position       = position;
                } else {
                    playback.state.track = {};
                }
            }
            if (*stable != playback.state)
                update
                    .set(player_, make_store_rc<PlaybackState>(rstd::move(playback.state)).to_const())
                    .unwrap();
            if (position != playback.position)
                update.set(playback_position_, playback.position).unwrap();
            auto settings = project_playback_settings(player, queue);
            if (update.read(playback_settings_).unwrap().value() != settings)
                update.set(playback_settings_, settings).unwrap();
        }
        const bool ready = next.phase == BackendPhase::Ready;
        if (song_changed || refresh_entities || media_favorite_reply ||
            ready != (phase() == BackendPhase::Ready)) {
            const FavoriteWrite idle;
            stage_playing_media(update,
                                song_id,
                                ready,
                                media_favorite_reply ? idle : media_favorite_,
                                refresh_entities);
        }
        if (queue && (queue_changed || refresh_entities || credit_changed)) {
            auto projected = project_queue(player, *queue, true, *entities_, &update);
            update
                .set(queue_view_, make_store_rc<QueueSnapshot>(rstd::move(projected)).to_const())
                .unwrap();
        }
        auto published = snapshot_;
        if (library_changed || detail_reply || recent_reply || last_played_reply ||
            artist_changed || mix_changed) {
            published = make_store_rc<BackendSnapshot>(rstd::move(next)).to_const();
            update.set(state_, published).unwrap();
        }
        update.commit().unwrap();
        snapshot_ = rstd::move(published);
        return Ok(empty {});
    };
    if (auto applied = apply(); applied.is_err()) {
        offline(rstd::move(applied).unwrap_err());
        return;
    }
    if (last_played_reply && last_played_refresh_pending_) request_home_shelf(true);
    if (remote_choices) publish_mix_management();
    if (editable_choices) publish_editable_mixes();
    if (mix_write_reply) finish_mix_write(message);
    if (media_favorite_reply) {
        auto write     = rstd::exchange(media_favorite_, FavoriteWrite {});
        const auto rsp  = payload && payload->is_rsp() ? &*payload->as_rsp() : nullptr;
        const bool success = rsp && rsp->f_code == i32(int(wire::E_ErrorCode::v_ERROR_CODE_OK));
        if (! success)
            player_error(rsp && ! rsp->f_message.is_empty()
                             ? ClientMessage::external(rsp->f_message.as_str())
                             : ClientMessage { ClientMessageKind::UpdateFavoriteFailed });
        publish(*snapshot_);
        if (success && write.on_success) (*write.on_success)();
    }
    if (player_changed) {
        if (! previous_player) rstd::io::println("Qcm backend player state push received");
        player_state_ = rstd::move(next_player);
        load_lyrics();
    }
    if (queue_changed) {
        if (! previous_queue) rstd::io::println("Qcm backend queue snapshot received");
        if (previous_queue && ! previous_queue->same_songs(*queue)) {
            auto retained = StoreSet<i64>::make_in(store_allocator());
            for (const auto& entry : queue->entries.as_slice())
                if (missing_songs_.contains(entry.song_id)) (void)retained.insert(entry.song_id);
            missing_songs_ = rstd::move(retained);
        }
        player_queue_ = rstd::move(next_queue);
    }
    if (queue_changed || home_feed_reply) {
        home_feed_.update_queue(current_queue());
        if (home_feed_reply) home_feed_.request_previews(comment_sender());
        publish_home_feed();
    }
    if (songs_reply) {
        songs_            = {};
        const auto cached = entities_->read();
        for (auto id : requested_songs_.as_slice()) {
            if (auto song = cached.song(id); ! song || ! song->name.value)
                (void)missing_songs_.insert(id);
        }
        requested_songs_.clear();
    }
    if (provider_status) accept_provider_status(*payload->as_provider_status_msg());
    if (provider_sync) accept_provider_sync_status(*payload->as_provider_sync_status_msg());
    if (queue_changed || refresh_entities || songs_reply) load_missing_queue_songs();
    if (home_album && ! home_album->song_ids.is_empty())
        replace_album_queue(*home_album, i32());
    else if (home_album_reply)
        player_error(rstd::move(home_album_error).unwrap_or(
            ClientMessage { ClientMessageKind::NoPlayableTracks }));
}

auto BackendStore::song_row_access() -> SongRowHandle {
    return make_store_rc<SongRowAccess>(
               SongRowAccess { .read = cx::Action<SongRowFacts(i64)> { [this](i64 id) {
                                   return entities_->song_row_facts(id);
                               } },
                               .watch =
                                   cx::Action<Option<BackendEntities::SongObservation>(i64)> {
                                       [this](i64 id) {
                                           return entities_->observe_song(id);
                                       } },
                               .activity = song_favorite_activity_.value(),
                               .set_favorite =
                                   cx::Action<void(i64, bool)> { [this](i64 id, bool selected) {
                                       if (phase() != BackendPhase::Ready || id <= i64())
                                           return;
                                       const auto facts = entities_->song_row_facts(id);
                                       if (facts.favorite && *facts.favorite != selected)
                                           write_favorite(id, MediaKind::Song, selected);
                                   } } })
        .to_const();
}

void BackendStore::load_storage_settings() {
    request_storage({ PreferencesAction::ReloadStorage });
}

void BackendStore::request_storage(PreferencesCommand command) {
    using enum PreferencesAction;
    const auto action = command.action;
    const bool query  = action == ReloadStorage;
    if (action == SetImageCacheLimit && ! valid_image_disk_cache_mib(command.value)) return;
    if (action == SetMediaCacheLimit && ! valid_media_disk_cache_mib(command.value)) return;

    if (! storage_.image_loading &&
        (query || action == ClearImageCache || action == SetImageCacheLimit)) {
        using Action                     = CoverDiskCache::Action;
        storage_.image_error             = {};
        storage_.usage.image_bytes       = None();
        storage_.usage.image_limit_bytes = {};
        storage_.image_loading =
            disk_cache_.request(query                       ? Action::Query
                                : action == ClearImageCache ? Action::Clear
                                                            : Action::SetMaximum,
                                command.value);
        if (! storage_.image_loading)
            storage_.image_error =
                make_store_rc<ClientMessage>(ClientMessageKind::ImageUsageFailed).to_const();
    }

    if (! storage_.loading &&
        (query || action == ClearMediaCache || action == SetMediaCacheLimit)) {
        if (! query && storage_.usage.media_limit_bytes == u64()) return;
        storage_.error                   = {};
        storage_.usage.media_bytes       = None();
        storage_.usage.media_limit_bytes = {};
        storage_.usage.database_bytes    = None();
        auto serial                      = [&]() -> Result<i32, String> {
            if (! admitted_) return Err("Backend disconnected"_Str);
            if (action == ClearMediaCache)
                return send(MessageType::v_CLEAR_MEDIA_CACHE_REQ,
                            Payload::make_clear_media_cache_req(
                                make_wire_box<wire::M_ClearMediaCacheReq>()));
            if (action == SetMediaCacheLimit) {
                auto request             = make_wire_box<wire::M_SetMediaCacheLimitReq>();
                request->f_maximum_bytes = u64(command.value) * u64(1024 * 1024);
                return send(MessageType::v_SET_MEDIA_CACHE_LIMIT_REQ,
                            Payload::make_set_media_cache_limit_req(rstd::move(request)));
            }
            return send(
                MessageType::v_GET_STORAGE_INFO_REQ,
                Payload::make_get_storage_info_req(make_wire_box<wire::M_GetStorageInfoReq>()));
        }();
        if (serial.is_ok()) {
            storage_request_ = *serial;
            storage_.loading = true;
        } else {
            rstd::io::eprintln("Qcm storage: {}", serial.unwrap_err().as_str());
            storage_.error =
                make_store_rc<ClientMessage>(query ? ClientMessageKind::StorageUsageFailed
                                                   : ClientMessageKind::MediaUpdateFailed)
                    .to_const();
        }
    }
    publish_storage();
}

void BackendStore::advance_image_cache() {
    auto result = disk_cache_.take();
    if (! result) return;
    storage_.image_loading           = false;
    storage_.usage.image_bytes       = result->bytes;
    storage_.usage.image_limit_bytes = result->maximum_bytes;
    if (result->applied_mib) {
        if (ui_settings_.apply(SettingsRoute::Storage,
                               { PreferencesAction::SetImageCacheLimit, result->applied_mib })) {
            ui_settings_dirty_ = image_limit_dirty_ = true;
            publish_ui_preferences();
        }
    }
    if (image_limit_dirty_) {
        flush_ui_preferences();
        if (image_limit_dirty_)
            storage_.image_error =
                make_store_rc<ClientMessage>(ClientMessageKind::ImageLimitSaveFailed).to_const();
    }
    if (result->change_failed)
        storage_.image_error =
            make_store_rc<ClientMessage>(ClientMessageKind::ImageUpdateFailed).to_const();
    else if (! result->bytes)
        storage_.image_error =
            make_store_rc<ClientMessage>(ClientMessageKind::ImageUsageFailed).to_const();
    publish_storage();
}

void BackendStore::apply_settings(SettingsRoute route, PreferencesCommand command) {
    using enum PreferencesAction;
    switch (command.action) {
    case ReloadStorage:
    case ClearMediaCache:
    case ClearImageCache:
    case SetMediaCacheLimit:
    case SetImageCacheLimit:
        if (route == SettingsRoute::Storage) request_storage(command);
        return;
    case SetFade:
        if (route == SettingsRoute::Audio) submit(player_fade(command.value, current_player()));
        return;
    case SetRandomPlayback:
        if (route == SettingsRoute::Queue && command.value <= 1)
            submit(queue_random(command.value != 0, current_queue()));
        return;
    default: break;
    }
    const bool changed = ui_settings_.apply(route, command);
    const bool diagnostics_command =
        route == SettingsRoute::Performance && command.action == SetDiagnostics && command.value <= 1;
    if (! changed && ! (diagnostics_command && launch_diagnostics_)) return;
    if (diagnostics_command) launch_diagnostics_ = false;
    ui_settings_dirty_ |= changed;
    publish_ui_preferences();
    if (command.action == SetLanguage || diagnostics_command) flush_ui_preferences();
}

void BackendStore::adopt(BackendTransport transport) {
    if (transport_) return;
    ++cover_scope_;
    image_cache_partition_ = {};
    reset_search();
    reset_media_requests();
    clear_active_detail();
    detail_history_.clear();
    admitted_     = false;
    next_id_      = BackendTransport::admission_id;
    songs_        = i32();
    player_state_ = None();
    player_queue_ = None();
    {
        auto update = graph_.begin_update().unwrap();
        update.set(current_song_, {}).unwrap();
        stage_playing_media(update, i64(), false, {});
        update.commit().unwrap();
    }
    commands_.clear();
    missing_songs_.clear();
    requested_songs_.clear();
    album_scope_.clear();
    providers_.reset();
    publish_providers();
    provider_admin_.disconnected();
    publish_provider_admin();
    recent_ = last_played_ = home_album_ = i32();
    recent_rows_ = last_played_rows_ = {};
    last_played_refresh_pending_     = false;
    library_playback_                = {};
    reset_libraries();
    album_scope_ready_ = false;
    entities_          = decltype(entities_)::make_in(store_allocator(), graph_);
    command_error_.set({}).unwrap();
    publish({});
    transport_ = Some(rstd::move(transport));
}

auto BackendStore::advance(bool observe_writes) -> BackendAdvance {
    const auto epoch = graph_.epoch();
    advance_image_cache();
    if (! transport_) return { .state_changed = graph_.epoch() != epoch };
    auto       events           = transport_->drain();
    const bool observe          = observe_writes && ! events.is_empty();
    const auto position_version = [&] {
        return graph_.read(playback_position_.value()).unwrap().version();
    };
    const auto playback_version = [&] { return graph_.read(player_.value()).unwrap().version(); };
    const auto previous_position = observe ? position_version() : vui::state::Version {};
    const auto previous_playback = observe ? playback_version() : vui::state::Version {};
    for (usize i; i < events.len(); ++i) {
        RSTD_MATCH(events[i]) {
            RSTD_CASE(Admitted) {
                admitted_  = true;
                auto next  = *snapshot_;
                next.phase = BackendPhase::Loading;
                publish(rstd::move(next));
                rstd::io::println("Qcm backend admitted Vui client");
                break;
            }
            RSTD_CASE(Rejected) {
                auto next  = *snapshot_;
                next.phase = BackendPhase::Rejected;
                publish(rstd::move(next));
                transport_ = None();
                break;
            }
            RSTD_CASE(Binary, bytes) {
                if (admitted_) receive(bytes);
                break;
            }
            RSTD_CASE(Error, message) {
                offline(rstd::move(message));
                break;
            }
            RSTD_CASE(Closed) {
                offline({ ClientMessageKind::BackendConnectionClosed });
                break;
            }
        }
        if (! transport_) break;
    }
    const bool provider_changed = admitted_ && provider_admin_.advance(comment_sender());
    if (provider_changed) refresh_provider_entry(true);
    return { .transport_events = events.len(),
             .state_changed = graph_.epoch() != epoch,
             .position_changed = observe && position_version() != previous_position,
             .playback_changed = observe && playback_version() != previous_playback,
             .provider_changed = provider_changed };
}

void BackendStore::open_album(ref<str> album_id) {
    if (phase() != BackendPhase::Ready) return;
    auto id = rstd::from_str<i64>(album_id);
    if (! id || *id <= i64() || (snapshot_->route == PageRoute::Album && album_id_ == *id))
        return;
    auto next = enter_detail(PageRoute::Album);
    album_id_ = *id;
    load_album(next);
    publish(rstd::move(next));
}

void BackendStore::select_library(LibraryCategory category) {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Root ||
        category == library_category_)
        return;
    library_category_ = category;
    library_dirty_    = true;
    const auto& list  = library_list(category);
    if (! list.started) {
        load_library_page(category);
    } else {
        auto next    = *snapshot_;
        next.library = list.page;
        publish(rstd::move(next));
    }
}

auto BackendStore::set_library_order(LibraryOrder order) -> bool {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Root ||
        ! library_valid_order(library_category_, order.field))
        return false;
    auto& list = library_list(library_category_);
    if (list.page.order == order) return false;
    reset_library(list, library_category_, order, list.page.filter, list.page.display);
    library_dirty_ = true;
    load_library_page(library_category_);
    return true;
}

auto BackendStore::set_library_filter(LibraryRules filter) -> bool {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Root) return false;
    if (filter && ! library_valid_rules(library_category_, *filter)) return false;
    if (filter && filter->rules.is_empty()) filter = {};
    auto&       list    = library_list(library_category_);
    const auto& current = list.page.filter;
    if ((! current && ! filter) || (current && filter && *current == *filter)) return false;
    reset_library(
        list, library_category_, list.page.order, rstd::move(filter), list.page.display);
    library_dirty_ = true;
    load_library_page(library_category_);
    return true;
}

void BackendStore::set_library_display(LibraryDisplay display) {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Root ||
        display.layout > LibraryLayout::CardGrid || display.spacing > 16)
        return;
    auto& page = library_list(library_category_).page;
    if (display == page.display) return;
    page.display   = display;
    library_dirty_ = true;
    auto next      = *snapshot_;
    next.library   = page;
    publish(rstd::move(next));
}

void BackendStore::set_artist_display(LibraryDisplay display) {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Artist ||
        display.layout < LibraryLayout::List || display.layout > LibraryLayout::CardGrid ||
        display.spacing > 16 ||
        display == vui::state::read(artist_display_.value()).unwrap().value())
        return;
    artist_display_.set(display).unwrap();
    library_dirty_ = true;
}

void BackendStore::flush_library_preferences() {
    if (! library_dirty_ || ! library_preferences_) return;
    library_dirty_ = false;
    LibraryPreferences preferences;
    preferences.category           = library_category_;
    preferences.disabled_libraries = providers_.disabled_libraries().clone();
    preferences.artist_display     = vui::state::read(artist_display_.value()).unwrap().value();
    for (auto category : library_categories) {
        const auto& page         = library_list(category).page;
        preferences.at(category) = { page.order, page.filter, page.display };
    }
    if (auto result = preferences.save(library_preferences_->as_path()); result.is_err())
        rstd::io::eprintln("Qcm library: {}", result.unwrap_err().as_str());
}

void BackendStore::play_library(bool shuffle) {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Root ||
        library_category_ != LibraryCategory::Albums || library_playback_ != i32() ||
        album_scope_.is_empty())
        return;
    const auto& page = library_list(LibraryCategory::Albums).page;
    auto        request =
        library_song_ids_request(page.order, page.filter, album_scope_.as_slice(), shuffle);
    auto serial = send(request.type, rstd::move(request.payload));
    if (serial.is_err()) {
        player_error(rstd::move(serial).unwrap_err());
        return;
    }
    command_error_.set({}).unwrap();
    library_playback_ = *serial;
    auto next         = *snapshot_;
    next.bulk_shuffle = Some(bool(shuffle));
    publish(rstd::move(next));
}

auto BackendStore::media_actions(const MediaKey& key) const -> Option<MediaActionsSnapshot> {
    if (phase() != BackendPhase::Ready) return None();
    auto actions = project_media_actions(
        key, *entities_, media_favorite_.serial != i32() || mix_write_.serial != i32());
    if (! actions) return None();
    const auto id = key.numeric_id();
    if (actions->add_to_playlist.visible && mix_write_.serial != i32() &&
        mix_write_.type == MessageType::v_MIX_MANIPULATE_REQ)
        actions->add_to_playlist.state = MediaActionState::Pending;
    if (actions->collection.visible && media_favorite_.serial != i32() && id &&
        *id == media_favorite_.target && key.kind == media_favorite_.kind)
        actions->collection.state = MediaActionState::Pending;
    if (actions->play.visible && media_play_.serial != i32()) {
        if (id && *id == media_play_.target && key.kind == media_play_.kind)
            actions->play.state = MediaActionState::Pending;
        else
            actions->play.enabled = false;
    }
    if (actions->play_next.enabled && id && *id == playing_song_id()) {
        actions->play_next.enabled         = false;
        actions->play_next.disabled_reason = MediaActionDisabledReason::AlreadyPlaying;
    }
    return actions;
}

void BackendStore::dispatch_media_action(MediaActionCommand command, cx::Action<void(String)> copy) {
    if (phase() != BackendPhase::Ready) return;
    const auto& key = command.subject;
    const auto  id  = key.numeric_id();
    if (! id) return;
    switch (command.kind) {
    case MediaActionKind::Play:
        start_media_play(*id, key.kind, rstd::move(command.on_success));
        break;
    case MediaActionKind::PlayNext: {
        const auto* queue = current_queue();
        if (! queue || key.kind != MediaKind::Song || *id == playing_song_id()) return;
        auto request = make_wire_message<wire::M_PlayerQueueReq>();
        request.f_action =
            i32(int(wire::E_PlayerQueueAction::v_PLAYER_QUEUE_ACTION_INSERT_NEXT));
        request.f_expected_revision = queue->revision;
        request.f_song_ids.push(i64(*id));
        submit(Some(rstd::move(request)));
        break;
    }
    case MediaActionKind::AddToPlaylist: {
        if (! command.playlist || (key.kind != MediaKind::Album && key.kind != MediaKind::Song))
            return;
        const auto target = rstd::from_str<i64>(command.playlist->id.as_str());
        if (! target || ! editable_mixes_.ids.contains(*target)) return;
        write_mix(append_to_mix_request(*target, *id, key.kind),
                  false,
                  *target,
                  rstd::move(command.on_success),
                  rstd::move(command.on_error));
        break;
    }
    case MediaActionKind::Delete:
        if (key.kind == MediaKind::Playlist) write_mix(delete_mix_request(*id), false, *id);
        break;
    case MediaActionKind::SetCollected:
        write_favorite(*id, key.kind, command.collected, rstd::move(command.on_success));
        break;
    case MediaActionKind::CopyTitle:
    case MediaActionKind::CopyArtists:
    case MediaActionKind::CopyAlbum:
    case MediaActionKind::CopySongInformation:
        if (auto text = media_copy_text(key, command.kind, *entities_))
            copy(rstd::move(text).unwrap());
        break;
    case MediaActionKind::CopyLink: {
        if (media_share_ != i32()) return;
        auto request = share_link_request(*id, key.kind);
        if (! request) return;
        auto serial = send(request->type, rstd::move(request->payload));
        if (serial.is_ok()) {
            media_share_ = *serial;
            share_copy_  = rstd::move(copy);
        } else {
            player_error(rstd::move(serial).unwrap_err());
        }
        break;
    }
    }
}

void BackendStore::go_back() {
    if (snapshot_->route == PageRoute::Root) return;
    clear_active_detail();
    auto next = *snapshot_;
    clear_detail_view(next);
    if (auto frame = detail_history_.pop()) {
        next.detail_page = frame->id;
        RSTD_MATCH(rstd::move(frame->page)) {
            RSTD_CASE(Album, album) {
                next.route        = PageRoute::Album;
                album_id_         = album.id;
                next.album_status = album.status;
                next.error        = rstd::move(album.error);
                album_source_     = rstd::move(album.source);
                if (album_source_) {
                    next.detail         = album_source_->detail;
                    next.can_play_album = ! album_source_->song_ids.is_empty();
                } else if (next.album_status == DetailStatus::Loading) {
                    load_album(next);
                }
                break;
            }
            RSTD_CASE(Artist, session, page) {
                next.route  = PageRoute::Artist;
                next.artist = restore_artist(rstd::move(session), rstd::move(page));
                break;
            }
            RSTD_CASE(Mix, session, page) {
                next.route = PageRoute::Mix;
                mix_       = rstd::move(session);
                next.mix   = rstd::move(page);
                break;
            }
        }
    }
    publish(rstd::move(next));
}

auto BackendStore::open_artist(const MediaKey& key) -> bool {
    const auto id = key.numeric_id();
    if (phase() != BackendPhase::Ready || ! id ||
        (key.kind != MediaKind::Artist && key.kind != MediaKind::AlbumArtist) ||
        (snapshot_->route == PageRoute::Artist && artist_.id == *id &&
         artist_.kind == key.kind))
        return false;
    auto next = enter_detail(PageRoute::Artist);
    artist_   = { .id = *id, .kind = key.kind };
    BackendArtistPage artist { .order = artist_order_ };
    request_artist_profile(artist);
    request_artist_albums(artist);
    next.artist = make_store_rc<BackendArtistPage>(rstd::move(artist)).to_const();
    publish(rstd::move(next));
    return true;
}

auto BackendStore::open_mix(const MediaKey& key) -> bool {
    const auto id = key.numeric_id();
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Root ||
        key.kind != MediaKind::Playlist || ! id)
        return false;
    auto next = enter_detail(PageRoute::Mix);
    mix_      = { .id = *id };
    BackendMixPage page;
    request_mix_profile(page);
    request_mix_songs(page);
    next.mix = make_store_rc<BackendMixPage>(rstd::move(page)).to_const();
    publish(rstd::move(next));
    return true;
}

void BackendStore::request_next_mix_page(bool retry) {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Mix ||
        ! snapshot_->mix)
        return;
    auto page = *snapshot_->mix;
    if (retry ? page.append != AlbumLibraryFooter::Error
              : ! page.has_more || page.append != AlbumLibraryFooter::None)
        return;
    request_mix_songs(page);
    publish_mix(rstd::move(page));
}

void BackendStore::refresh_mix() {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Mix ||
        ! snapshot_->mix || ! snapshot_->mix->profile ||
        ! snapshot_->mix->profile->can_refresh || mix_.songs_request != i32())
        return;
    auto page          = *snapshot_->mix;
    mix_.force_refresh = true;
    request_mix_songs(page);
    publish_mix(rstd::move(page));
}

void BackendStore::append_mix() {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Mix ||
        mix_.playable.is_empty())
        return;
    const auto* queue = current_queue();
    if (! queue) {
        player_error(ClientMessageKind::QueueNotReady);
        return;
    }
    auto request = make_wire_message<wire::M_PlayerQueueReq>();
    request.f_action = i32(int(wire::E_PlayerQueueAction::v_PLAYER_QUEUE_ACTION_APPEND));
    request.f_expected_revision = queue->revision;
    request.f_song_ids          = wire_values(mix_.playable.as_slice());
    submit(Some(rstd::move(request)));
}

void BackendStore::play_mix(vui::Serial page) {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Mix ||
        snapshot_->detail_page != page || ! snapshot_->mix || ! snapshot_->mix->profile ||
        mix_.playable.is_empty())
        return;
    replace_song_queue(mix_.playable.as_slice(), {}, i32());
}

void BackendStore::request_next_artist_page(bool retry) {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Artist ||
        ! snapshot_->artist || artist_.albums_request != i32())
        return;
    auto artist = *snapshot_->artist;
    if (retry ? artist.append != AlbumLibraryFooter::Error
              : ! artist.has_more || artist.append != AlbumLibraryFooter::None)
        return;
    request_artist_albums(artist);
    publish_artist(rstd::move(artist));
}

auto BackendStore::sort_artist_albums(ArtistAlbumOrder order) -> bool {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Artist ||
        ! snapshot_->artist || order == snapshot_->artist->order)
        return false;
    artist_order_     = order;
    artist_.next_page = artist_.albums_request = {};
    artist_.loaded.clear();
    auto artist     = *snapshot_->artist;
    artist.order    = order;
    artist.albums   = make_store_rc<AlbumLibraryResults>().to_const();
    artist.has_more = false;
    request_artist_albums(artist);
    publish_artist(rstd::move(artist));
    return true;
}

void BackendStore::toggle_artist_favorite() {
    if (phase() != BackendPhase::Ready || snapshot_->route != PageRoute::Artist ||
        ! snapshot_->artist || ! snapshot_->artist->profile ||
        ! snapshot_->artist->profile->favorite || artist_.favorite_request != i32())
        return;
    using Type    = wire::p_model::E_ItemType;
    auto request  = make_wire_box<wire::M_SetFavoriteReq>();
    request->f_id = artist_.id;
    request->f_item_type =
        i32(int(artist_.kind == MediaKind::AlbumArtist ? Type::v_ITEM_TYPE_ALBUMARTIST
                                                       : Type::v_ITEM_TYPE_ARTIST));
    request->f_value = ! *snapshot_->artist->profile->favorite;
    auto serial      = send(MessageType::v_SET_FAVORITE_REQ,
                            Payload::make_set_favorite_req(rstd::move(request)));
    if (serial.is_err()) {
        player_error(rstd::move(serial).unwrap_err());
        return;
    }
    artist_.favorite_request = *serial;
    auto artist              = *snapshot_->artist;
    artist.favorite_pending  = true;
    command_error_.set({}).unwrap();
    publish_artist(rstd::move(artist));
}

void BackendStore::play_home_radio(i64 id, HomeRadioReason reason,
                                   ref<str> key, ref<str> value) {
    if (phase() != BackendPhase::Ready) return;
    home_album_ = home_mix_play_ = {};
    const auto* queue            = current_queue();
    home_feed_.play_radio(
        id, reason, key, value, queue ? queue->revision : u64(), comment_sender());
    publish_home_feed();
}

void BackendStore::play_home_media(const MediaKey& key) {
    if (phase() != BackendPhase::Ready) return;
    home_album_ = home_mix_play_ = {};
    switch (key.kind) {
    case MediaKind::Album: play_home_album(key.id.as_str()); break;
    case MediaKind::Song:
        if (const auto id = key.numeric_id()) play_song(*id);
        break;
    case MediaKind::Playlist: {
        const auto id = key.numeric_id();
        if (! id) return;
        auto serial = send(MessageType::v_GET_SONG_IDS_REQ, home_mix_songs_request(*id));
        if (serial.is_err()) {
            player_error(rstd::move(serial).unwrap_err());
            return;
        }
        const auto mix = entities_->read().mix(*id);
        home_mix_name_ = mix ? mix->name.value.clone() : Option<SmallStr>();
        home_mix_play_ = *serial;
        break;
    }
    case MediaKind::Artist:
    case MediaKind::AlbumArtist: break;
    }
}

auto BackendStore::submit_search(SearchCategory category, ref<str> query) -> bool {
    if (phase() != BackendPhase::Ready) return false;
    search_category_   = category;
    auto&      list    = search_list(category);
    const bool changed = list.query.as_str() != query;
    if (changed) {
        list           = {};
        list.query     = String::make(query);
        list.submitted = ! query.is_empty();
    }
    if (changed || list.error) request_search_page(category);
    search_view_.set(search_snapshot()).unwrap();
    return changed;
}
} // namespace qcm::vui_ui
