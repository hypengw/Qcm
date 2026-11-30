export module qcm.vui_ui:backend.albums;
import :backend.entities;
import :backend.presentation_message;
import :media.browse;
import :memory;
import :pages.library;
import qcm.protocol.wire;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::vui_ui
{
namespace wire = qcm::protocol::wire;
}

export namespace qcm::vui_ui
{
struct AlbumPageItem {
    i64          id;
    AlbumSummary summary;
};

struct AlbumPage {
    StoreVector<AlbumPageItem> items { store_allocator() };
    bool               has_more {};
};

struct BackendAlbumDetail {
    AlbumDetailData detail;
    StoreVector<i64> song_ids { store_allocator() };
};

auto project_album_page(const wire::M_QcmMessage&, const BackendEntities&,
                        vui::state::GraphUpdate* pending = nullptr) -> Result<AlbumPage, String>;
auto project_album_detail(const wire::M_QcmMessage&, const BackendEntities&,
                          vui::state::GraphUpdate* pending = nullptr)
    -> Result<BackendAlbumDetail, ClientMessage>;
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using Index = decltype(AlbumDisc::number);

auto response_error(const wire::M_QcmMessage& message, ref<str> expected) -> String {
    if (message.o_payload && message.o_payload->is_rsp()) {
        const auto& rsp = *message.o_payload->as_rsp();
        if (! rsp.f_message.is_empty()) return String::make(rsp.f_message.as_str());
        return rstd::format("Expected {}: backend response code {}", expected, rsp.f_code);
    }
    return rstd::format("Expected {} payload", expected);
}

auto positive_index(const Option<i32>& value) -> Index {
    return value && *value > i32() ? Index(value->to_primitive()) : Index();
}

auto published_time(const auto& stamp) -> Option<rstd::time::OffsetDateTime> {
    if (! stamp || stamp->nanos < i32()) return None();
    const auto time = rstd::time::OffsetDateTime::from_unix_time(stamp->seconds,
                                                                 u32(stamp->nanos.to_primitive()));
    return time.is_ok() ? Some(rstd::time::OffsetDateTime(*time)) : None();
}

auto published_date(const auto& stamp) -> Option<rstd::time::Date> {
    const auto time = published_time(stamp);
    if (! time) return {};
    const auto date = time->date();
    if (date.year() <= i32()) return {};
    return Some(rstd::time::Date(date));
}

auto album_summary(i64 id, const auto& album, const BackendEntities::Read& entities)
    -> AlbumSummary {
    const auto date = published_date(album.publish_time.value);
    return { store_format("{}", id),
             album.name.value->clone(),
             entities.artist_names(album.artists.value),
             positive_index(album.track_count.value),
             date ? Some(i32(date->year())) : None() };
}

auto artist_credits(const BackendEntities::Read&                    entities,
                    const rstd::rc::Rc<const StoreVector<i64>>& ids, MediaKind kind) -> BrowseRows {
    if (! ids || ids->is_empty()) return {};
    auto rows = make_store_rc<BrowseRowList>(store_allocator());
    for (auto id : ids->as_slice()) {
        const auto artist = entities.artist(id);
        const bool named  = artist && artist->name.value && ! artist->name.value->is_empty();
        rows.get()->push({ { kind, id },
                           named ? artist->name.value->clone() : SmallStr(),
                           {},
                           {},
                           ! named });
    }
    return rows.to_const();
}

auto finite_number(const Option<f64>& value) -> f64 {
    return value && value->is_finite() ? *value : f64();
}
} // namespace

auto project_album_page(const wire::M_QcmMessage& message, const BackendEntities& owner,
                        vui::state::GraphUpdate* pending) -> Result<AlbumPage, String> {
    if (! message.o_payload || ! message.o_payload->is_get_albums_rsp())
        return Err(response_error(message, "GetAlbumsRsp"_str));

    const auto& rsp = *message.o_payload->as_get_albums_rsp();
    if (! rsp.f_ids) return Err("GetAlbumsRsp is missing album IDs"_Str);
    const auto entities = owner.read(pending);
    AlbumPage  page { .has_more = rsp.f_has_more };
    usize      skipped;
    for (auto id : (*rsp.f_ids)->f_values.as_slice()) {
        const auto album = entities.album(id);
        if (! album || ! album->name.value) {
            ++skipped;
            continue;
        }
        page.items.push({ id, album_summary(id, *album, entities) });
    }
    if (skipped != usize())
        rstd::io::eprintln("GetAlbumsRsp: skipped {} missing or incomplete albums", skipped);
    return Ok(rstd::move(page));
}

auto project_album_detail(const wire::M_QcmMessage& message, const BackendEntities& owner,
                          vui::state::GraphUpdate* pending)
    -> Result<BackendAlbumDetail, ClientMessage> {
    constexpr auto unavailable = ClientMessageKind::AlbumUnavailable;
    if (! message.o_payload || ! message.o_payload->is_get_album_rsp()) {
        if (message.o_payload && message.o_payload->is_rsp()) {
            const auto& detail = message.o_payload->as_rsp()->f_message;
            if (! detail.is_empty()) return Err(ClientMessage::external(detail.as_str()));
        }
        return Err(ClientMessage { unavailable, response_error(message, "GetAlbumRsp"_str) });
    }

    const auto& rsp = *message.o_payload->as_get_album_rsp();
    if (! rsp.f_id || (*rsp.f_id)->f_value <= i64())
        return Err(ClientMessage { unavailable, "GetAlbumRsp is missing a valid album ID"_Str });
    if (! rsp.f_song_ids)
        return Err(ClientMessage { unavailable, "GetAlbumRsp is missing song IDs"_Str });
    const auto entities = owner.read(pending);
    const auto album_id = (*rsp.f_id)->f_value;
    const auto album    = entities.album(album_id);
    if (! album || ! album->name.value)
        return Err(ClientMessage {
            unavailable, rstd::format("GetAlbumRsp: album {} is missing or incomplete", album_id) });

    const auto  date = published_date(album->publish_time.value);
    AlbumDetail detail {
        .album = album_summary(album_id, *album, entities),
        .release_date =
            date ? store_format("{:04}.{:02}", date->year(), date->month().number()) : SmallStr(),
        .description    = {},
        .artist_credits = artist_credits(entities, album->artists.value, MediaKind::AlbumArtist)
    };
    if (album->description.value) detail.description = album->description.value->clone();

    BackendAlbumDetail  projection;
    auto occurrences = StoreMap<i64, usize>::make_in(store_allocator());
    auto discs = StoreMap<i32, usize>::make_in(store_allocator());
    usize               skipped;
    for (auto id : (*rsp.f_song_ids)->f_values.as_slice()) {
        if (id <= i64()) {
            ++skipped;
            continue;
        }
        const auto song = entities.song(id);
        if (! song || ! song->name.value) {
            ++skipped;
            continue;
        }

        const auto number = positive_index(song->disc_number.value);
        const auto key    = i32(static_cast<int>(number));
        auto       disc   = detail.discs.len();
        if (const auto found = discs.get(key)) {
            disc = **found;
        } else {
            (void)discs.insert(key, disc);
            detail.discs.push({ .number = number });
        }

        usize occurrence;
        if (auto seen = occurrences.get_mut(id))
            occurrence = ++**seen;
        else
            (void)occurrences.insert(id, occurrence);

        const bool can_play = song->can_play.value && *song->can_play.value;
        if (can_play) projection.song_ids.push(i64(id));
        detail.discs[disc].tracks.push(
            { .row_key      = store_format("{}:{}", id, occurrence),
              .song_id      = id,
              .title        = song->name.value->clone(),
              .artist       = entities.artist_names(song->artists.value),
              .duration     = song_duration_text(song->duration.value),
              .track_number = positive_index(song->track_number.value),
              .can_play     = can_play,
              .sort_title   = song->sort_name.value ? song->sort_name.value->clone() : SmallStr(),
              .publish_time = published_time(song->publish_time.value),
              .duration_ms  = finite_number(song->duration.value),
              .popularity   = finite_number(song->popularity.value) });
    }
    if (skipped != usize())
        rstd::io::eprintln(
            "GetAlbumRsp: skipped {} missing or incomplete songs for album {}", skipped, album_id);
    projection.detail = make_store_rc<AlbumDetail>(rstd::move(detail)).to_const();
    return Ok(rstd::move(projection));
}
} // namespace qcm::vui_ui
