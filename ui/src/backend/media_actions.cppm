export module qcm.vui_ui:backend.media_actions;
import :backend.entities;
import :media.browse;
import :media.actions;
import :memory;
import qcm.protocol.wire;
import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;
namespace wire = qcm::protocol::wire;

export namespace qcm::vui_ui
{
struct MediaActionRequest {
    wire::E_MessageType             type;
    wire::M_QcmMessage::C_o_payload payload;
};

struct SongRelations {
    Option<MediaKey> album;
    BrowseRows       artists;
    bool             has_named_artist {};
};

struct ShareLinkError {
    enum class Kind
    {
        LoadFailed,
        Unavailable
    };

    Kind   kind { Kind::LoadFailed };
    String detail;
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using ItemType = wire::p_model::E_ItemType;
using MixType  = wire::p_model::E_MixType;
using Payload  = wire::M_QcmMessage::C_o_payload;

} // namespace

export auto media_item_type(MediaKind kind) -> ItemType {
    switch (kind) {
    case MediaKind::Album: return ItemType::v_ITEM_TYPE_ALBUM;
    case MediaKind::Playlist: return ItemType::v_ITEM_TYPE_MIX;
    case MediaKind::AlbumArtist: return ItemType::v_ITEM_TYPE_ALBUMARTIST;
    case MediaKind::Artist: return ItemType::v_ITEM_TYPE_ARTIST;
    case MediaKind::Song: return ItemType::v_ITEM_TYPE_SONG;
    }
    return ItemType::v_ITEM_TYPE_UNSPECIFIED;
}

namespace
{
struct MediaActionItem {
    Option<SmallStr>           name;
    Rc<const StoreVector<i64>> artists;
    Option<bool>               favorite, can_play;
    Option<i32>                mix_type;
    Option<i64>                album;
};

auto read_item(const BackendEntities::Read& entities, i64 id, MediaKind kind)
    -> Option<MediaActionItem> {
    switch (kind) {
    case MediaKind::Album:
        if (const auto album = entities.album(id))
            return Some(MediaActionItem { .name     = album->name.value.clone(),
                                          .artists  = album->artists.value,
                                          .favorite = album->favorite.value });
        break;
    case MediaKind::AlbumArtist:
    case MediaKind::Artist:
        if (const auto artist = entities.artist(id))
            return Some(MediaActionItem { .name     = artist->name.value.clone(),
                                          .favorite = artist->favorite.value });
        break;
    case MediaKind::Playlist:
        if (const auto mix = entities.mix(id))
            return Some(MediaActionItem { .name     = mix->name.value.clone(),
                                          .mix_type = mix->mix_type.value });
        break;
    case MediaKind::Song:
        if (const auto song = entities.song(id))
            return Some(MediaActionItem { .name     = song->name.value.clone(),
                                          .artists  = song->artists.value,
                                          .can_play = song->can_play.value,
                                          .album    = song->album.value });
        break;
    }
    return None();
}

auto artist_name(const BackendEntities::Read& entities, i64 id) -> Option<SmallStr> {
    const auto artist = entities.artist(id);
    if (! artist || ! artist->name.value || artist->name.value->as_str().trim().is_empty())
        return {};
    return artist->name.value.clone();
}

auto song_album_name(const MediaActionItem& item, const BackendEntities::Read& entities)
    -> Option<SmallStr> {
    if (item.album) {
        const auto album = entities.album(*item.album);
        if (album && album->name.value && ! album->name.value->as_str().trim().is_empty())
            return album->name.value.clone();
    }
    return {};
}

auto copy_artist_names(const MediaActionItem& item, const BackendEntities::Read& entities)
    -> String {
    String names;
    if (item.artists)
        for (auto id : item.artists->as_slice()) {
            const auto name = artist_name(entities, id);
            if (! name) continue;
            if (! names.is_empty()) names.push_str(" / "_str);
            names.push_str(name->as_str());
        }
    return names;
}

auto copy_text(const MediaActionItem& item, MediaActionKind kind,
               const BackendEntities::Read& entities) -> Option<String> {
    if (kind == MediaActionKind::CopyArtists) {
        auto names = copy_artist_names(item, entities);
        if (! names.is_empty()) return Some(rstd::move(names));
    } else if (kind == MediaActionKind::CopyAlbum) {
        if (auto album = song_album_name(item, entities))
            return Some(String::make(album->as_str()));
    } else if ((kind == MediaActionKind::CopyTitle ||
                kind == MediaActionKind::CopySongInformation) &&
               item.name && ! item.name->as_str().trim().is_empty()) {
        auto text = String::make(item.name->as_str());
        if (kind == MediaActionKind::CopySongInformation) {
            if (auto names = copy_artist_names(item, entities); ! names.is_empty()) {
                text.push_str(" - "_str);
                text.push_str(names.as_str());
            }
            if (auto album = song_album_name(item, entities)) {
                text.push_str("\nAlbum: "_str);
                text.push_str(album->as_str());
            }
        }
        return Some(rstd::move(text));
    }
    return None();
}

using DisabledReason = MediaActionDisabledReason;

auto action_option(bool enabled = true, DisabledReason reason = {}) -> MediaActionOption {
    return { .visible         = true,
             .enabled         = enabled,
             .disabled_reason = enabled ? DisabledReason::None : reason };
}

auto mutation_option(bool pending, bool enabled = true, DisabledReason reason = {})
    -> MediaActionOption {
    return pending ? action_option(false, DisabledReason::ChangePending)
                   : action_option(enabled, reason);
}

auto song_relations(const MediaActionItem& item, const BackendEntities::Read& entities)
    -> SongRelations {
    SongRelations result;
    if (item.album) result.album = Some(MediaKey { MediaKind::Album, *item.album });
    if (! item.artists || item.artists->is_empty()) return result;

    auto rows = make_store_rc<BrowseRowList>(store_allocator());
    rows.get()->reserve(item.artists->len());
    for (auto id : item.artists->as_slice()) {
        auto       name  = artist_name(entities, id);
        const bool named = bool(name);
        result.has_named_artist |= named;
        rows.get()->push({ .key            = { MediaKind::Artist, id },
                           .title          = name.unwrap_or(SmallStr {}),
                           .unknown_artist = ! named });
    }
    result.artists = rows.to_const();
    return result;
}
} // namespace

export auto project_song_relations(i64 id, const BackendEntities::Read& entities) -> SongRelations {
    const auto song = read_item(entities, id, MediaKind::Song);
    return song ? song_relations(*song, entities) : SongRelations {};
}

export auto commentable_media(const MediaKey& key) -> bool {
    return (key.kind == MediaKind::Song || key.kind == MediaKind::Album ||
            key.kind == MediaKind::Playlist) &&
           key.numeric_id().is_some();
}

export auto menu_album_songs_request(i64 id) -> Payload {
    using SongFilter = wire::p_filter::M_SongFilter;
    using FilterType = wire::p_filter::E_FilterType;
    using SongSort   = wire::p_model::E_SongSort;

    auto album_id         = make_wire_box<wire::p_id::M_AlbumId>();
    album_id->f_value     = id;
    auto album_filter     = make_wire_box<wire::p_filter::M_AlbumIdFilter>();
    album_filter->f_value = Some(rstd::move(album_id));
    auto filter           = make_wire_box<SongFilter>();
    filter->f_type        = i32(int(FilterType::v_FILTER_TYPE_ALBUM_ID));
    filter->o_payload =
        Some(SongFilter::C_o_payload::make_album_id_filter(rstd::move(album_filter)));

    auto request    = make_wire_box<wire::M_GetSongIdsReq>();
    request->f_sort = i32(int(SongSort::v_SONG_SORT_TRACK_NUMBER));
    request->f_asc  = true;
    request->f_filters.push(rstd::move(filter));
    return Payload::make_get_song_ids_req(rstd::move(request));
}

export auto favorite_request(i64 id, MediaKind kind, bool collected) -> Option<MediaActionRequest> {
    const auto type = media_item_type(kind);
    if (id <= i64() || type == ItemType::v_ITEM_TYPE_UNSPECIFIED || kind == MediaKind::Playlist)
        return None();
    auto request         = make_wire_box<wire::M_SetFavoriteReq>();
    request->f_id        = id;
    request->f_item_type = i32(int(type));
    request->f_value     = collected;
    return Some(MediaActionRequest { wire::E_MessageType::v_SET_FAVORITE_REQ,
                                     Payload::make_set_favorite_req(rstd::move(request)) });
}

export auto favorite_request(const MediaKey& key, bool collected) -> Option<MediaActionRequest> {
    const auto id = key.numeric_id();
    return id ? favorite_request(*id, key.kind, collected) : None<MediaActionRequest>();
}

export auto share_link_request(i64 id, MediaKind kind) -> Option<MediaActionRequest> {
    const auto type = media_item_type(kind);
    if (id <= i64() || type == ItemType::v_ITEM_TYPE_UNSPECIFIED) return None();
    auto request         = make_wire_box<wire::M_GetShareLinkReq>();
    request->f_id        = id;
    request->f_item_type = i32(int(type));
    return Some(MediaActionRequest { wire::E_MessageType::v_GET_SHARE_LINK_REQ,
                                     Payload::make_get_share_link_req(rstd::move(request)) });
}

export auto project_share_link(const wire::M_QcmMessage& message)
    -> Result<String, ShareLinkError> {
    const auto& payload = message.o_payload;
    if (payload && payload->is_get_share_link_rsp()) {
        const auto& url = payload->as_get_share_link_rsp()->f_url;
        if (url && ! url->as_str().trim().is_empty()) return Ok(String::make(url->as_str()));
        return Err(ShareLinkError { ShareLinkError::Kind::Unavailable });
    }
    if (payload && payload->is_rsp()) {
        const auto& status = *payload->as_rsp();
        return Err(ShareLinkError { .detail = String::make(status.f_message.as_str()) });
    }
    return Err(ShareLinkError {});
}

export auto project_media_actions(const MediaKey& key, const BackendEntities& owner, bool pending)
    -> Option<MediaActionsSnapshot> {
    const auto id = key.numeric_id();
    if (! id) return None();
    const auto entities = owner.read();
    const auto item     = read_item(entities, *id, key.kind);
    if (! item) return None();

    auto                 title = copy_text(*item, MediaActionKind::CopyTitle, entities);
    MediaActionsSnapshot snapshot { .subject = key, .copy_link = action_option() };
    if (commentable_media(key)) snapshot.comments = action_option();
    if (title) {
        snapshot.label      = rstd::move(title).unwrap();
        snapshot.copy_title = action_option();
    }
    if (key.kind != MediaKind::Song && copy_text(*item, MediaActionKind::CopyArtists, entities))
        snapshot.copy_artists = action_option();

    switch (key.kind) {
    case MediaKind::Album:
        snapshot.play            = action_option();
        snapshot.add_to_playlist = mutation_option(pending);
        [[fallthrough]];
    case MediaKind::AlbumArtist:
    case MediaKind::Artist:
        snapshot.collected  = item->favorite && *item->favorite;
        snapshot.collection = mutation_option(
            pending, item->favorite.is_some(), DisabledReason::FavoriteStatusUnavailable);
        break;
    case MediaKind::Playlist: {
        const auto  normal = i32(int(MixType::v_MIX_TYPE_NORMAL));
        const auto  linked = i32(int(MixType::v_MIX_TYPE_LINK));
        const auto& type   = item->mix_type;
        snapshot.remove    = mutation_option(pending,
                                             type && (*type == normal || *type == linked),
                                             DisabledReason::PlaylistCannotBeDeleted);
        if (type && *type == normal) snapshot.copy_link = {};
        break;
    }
    case MediaKind::Song: {
        snapshot.play =
            action_option(! item->can_play || *item->can_play, DisabledReason::SongNotPlayable);
        snapshot.play_next       = snapshot.play.clone();
        snapshot.add_to_playlist = mutation_option(pending);
        auto relations           = song_relations(*item, entities);
        snapshot.related_album   = rstd::move(relations.album);
        snapshot.related_artists = rstd::move(relations.artists);
        if (relations.has_named_artist) snapshot.copy_artists = action_option();
        if (song_album_name(*item, entities)) snapshot.copy_album = action_option();
        if (snapshot.copy_title.visible) snapshot.copy_song_information = action_option();
        break;
    }
    }
    return Some(rstd::move(snapshot));
}

export auto media_copy_text(const MediaKey& key, MediaActionKind kind, const BackendEntities& owner)
    -> Option<String> {
    if (key.kind != MediaKind::Song &&
        (kind == MediaActionKind::CopyAlbum || kind == MediaActionKind::CopySongInformation))
        return None();
    const auto id = key.numeric_id();
    if (! id) return None();
    const auto entities = owner.read();
    const auto item     = read_item(entities, *id, key.kind);
    return item ? copy_text(*item, kind, entities) : None<String>();
}
} // namespace qcm::vui_ui
