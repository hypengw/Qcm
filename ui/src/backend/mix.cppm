export module qcm.vui_ui:backend.mix;
import :backend.entities;
import :memory;
import :media.browse;
import :pages.library;
import :pages.mix;
import qcm.protocol.wire;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace wire = qcm::protocol::wire;

namespace qcm::vui_ui
{
export struct MixTracksPage {
    StoreVector<AlbumTrack> tracks { store_allocator() };
    StoreVector<i64>        song_ids { store_allocator() };
    bool                    has_more {};
};

namespace
{
auto mix_response_error(const wire::M_QcmMessage& message, ref<str> expected) -> String {
    if (message.o_payload && message.o_payload->is_rsp()) {
        const auto& rsp = *message.o_payload->as_rsp();
        if (! rsp.f_message.is_empty()) return String::make(rsp.f_message.as_str());
        return rstd::format("Expected {}: backend response code {}", expected, rsp.f_code);
    }
    return rstd::format("Expected {} payload", expected);
}

auto mix_updated_date(const auto& value) -> SmallStr {
    using namespace rstd::time;
    if (! value || value->nanos < i32()) return {};
    const auto utc =
        OffsetDateTime::from_unix_time(value->seconds, u32(value->nanos.to_primitive()));
    if (utc.is_err()) return {};
    auto local = *utc;
    if (const auto offset = UtcOffset::local_offset_at(local); offset.is_ok())
        if (const auto converted = local.checked_to_offset(*offset)) local = *converted;
    const auto date = local.date();
    if (date.year() <= i32()) return {};
    return store_format("{:04}.{:02}.{:02}", date.year(), date.month().number(), date.day());
}

} // namespace

export auto mix_profile(i64 id, const BackendEntities& owner, vui::state::GraphUpdate& pending)
    -> Result<MixDetailsData, String> {
    const auto mix = owner.read(&pending).mix(id);
    if (! mix || ! mix->name.value) return Err("Mix details are unavailable"_Str);

    const auto& count = mix->track_count.value;
    const auto& type  = mix->mix_type.value;
    using MixType     = wire::p_model::E_MixType;
    auto projection   = make_store_rc<MixDetails>(MixDetails {
        .key         = { MediaKind::Playlist, id },
        .name        = mix->name.value->clone(),
        .description = mix->description.value ? mix->description.value->clone() : SmallStr(),
        .updated     = mix_updated_date(mix->update_at.value),
        .track_count = count && *count > i32() ? vui::Index(count->to_primitive()) : 0,
        .can_refresh = type && *type != i32(static_cast<int>(MixType::v_MIX_TYPE_NORMAL)) });
    return Ok(projection.to_const());
}

export auto project_mix_profile(const wire::M_QcmMessage& message, i64 id,
                                const BackendEntities& owner, vui::state::GraphUpdate& pending)
    -> Result<MixDetailsData, String> {
    if (! message.o_payload || ! message.o_payload->is_get_mix_rsp())
        return Err(mix_response_error(message, "GetMixRsp"_str));
    const auto& response = *message.o_payload->as_get_mix_rsp();
    if (id <= i64() || ! response.f_id || (*response.f_id)->f_value != id)
        return Err("Mix response does not match the request"_Str);
    return mix_profile(id, owner, pending);
}

export auto project_mix_tracks(const wire::M_QcmMessage& message, i64 id,
                               const BackendEntities& owner, vui::state::GraphUpdate& pending,
                               i32 first) -> Result<MixTracksPage, String> {
    if (! message.o_payload || ! message.o_payload->is_get_mix_songs_rsp())
        return Err(mix_response_error(message, "GetMixSongsRsp"_str));
    const auto& response = *message.o_payload->as_get_mix_songs_rsp();
    if (id <= i64() || ! response.f_mix_id || (*response.f_mix_id)->f_value != id)
        return Err("Mix songs response does not match the request"_Str);
    if (! response.f_ids) return Err("Mix songs response is missing song IDs"_Str);
    if (first < i32()) return Err("Invalid mix song offset"_Str);

    const auto entities = owner.read(&pending);
    const auto ids      = (*response.f_ids)->f_values.as_slice();
    if (ids.len() > usize((i32::MAX - first).to_primitive()))
        return Err("Mix song offset is out of range"_Str);
    MixTracksPage result { .has_more = response.f_has_more };
    result.tracks.reserve(ids.len());
    result.song_ids.reserve(ids.len());
    auto position = first;
    for (const auto song_id : ids) {
        // Advance before checking entity availability: the wire slot owns the row identity.
        const auto index = position;
        position += i32(1);
        if (song_id <= i64()) continue;
        const auto song = entities.song(song_id);
        if (! song || ! song->name.value) continue;
        const bool playable = song->can_play.value && *song->can_play.value;
        result.tracks.push({ .row_key      = store_format("mix:{}:{}:{}", id, index, song_id),
                             .song_id      = song_id,
                             .title        = song->name.value->clone(),
                             .artist       = entities.song_album_credit(*song),
                             .duration     = song_duration_text(song->duration.value),
                             .track_number = vui::Index(position.to_primitive()),
                             .can_play     = playable });
        if (playable) result.song_ids.push(i64(song_id));
    }
    return Ok(rstd::move(result));
}
} // namespace qcm::vui_ui
