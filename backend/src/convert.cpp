module qcm.backend;
import :convert;
import :model.song;
import :db.timestamp;
import qcm.protocol.wire;
using qcm::protocol::make_wire_box;
using qcm::protocol::make_wire_text;
using qcm::protocol::WireBox;
using qcm::protocol::WireVector;
using namespace rstd::prelude;

namespace qcm::backend::conversion_detail
{
using TimeValue = ::p_qcm::p_msg::p_entity::M_TimeValue;
using TextValue = ::p_qcm::p_msg::p_entity::M_TextValue;

auto timestamp_millis(Timestamp timestamp) -> WireBox<p_google::p_protobuf::M_Timestamp> {
    auto ms        = timestamp.as_millis().to_primitive();
    auto seconds   = ms / 1000;
    auto remainder = ms % 1000;
    if (remainder < 0) {
        --seconds;
        remainder += 1000;
    }
    auto stamp       = make_wire_box<p_google::p_protobuf::M_Timestamp>();
    stamp->f_seconds = i64(seconds);
    stamp->f_nanos   = i32(static_cast<int>(remainder * 1000000));
    return stamp;
}

auto optional_timestamp_millis(Option<Timestamp> millis)
    -> Option<WireBox<p_google::p_protobuf::M_Timestamp>> {
    if (millis.is_none()) return None();
    return Some(timestamp_millis(*millis));
}

auto time_value(Option<Timestamp> millis) -> WireBox<TimeValue> {
    auto value     = make_wire_box<TimeValue>();
    value->f_value = optional_timestamp_millis(millis);
    return value;
}

auto text_value(Option<String> value) -> WireBox<TextValue> {
    auto result     = make_wire_box<TextValue>();
    result->f_value = make_wire_text(value);
    return result;
}

auto song_tags(const Song& song) -> WireVector<rstd::string::SmallStr> {
    WireVector<rstd::string::SmallStr> result;
    if (auto values = song.tags.as_array(); values.is_some()) {
        for (const auto& tag : (**values).as_slice()) {
            if (auto text = tag.as_str(); text.is_some()) result.push(make_wire_text(*text));
        }
    }
    return result;
}

} // namespace qcm::backend::conversion_detail

namespace rstd
{
auto Impl<convert::From<qcm::backend::Song>, WireBox<p_qcm::p_msg::p_entity::M_SongFields>>::from(
    qcm::backend::Song song) -> WireBox<p_qcm::p_msg::p_entity::M_SongFields> {
    using namespace qcm::backend::conversion_detail;
    auto fields            = make_wire_box<::p_qcm::p_msg::p_entity::M_SongFields>();
    fields->f_name         = Some(make_wire_text(song.name));
    fields->f_sort_name    = Some(text_value(rstd::move(song.sort_name)));
    fields->f_track_number = Some(i32(song.track_number));
    fields->f_disc_number  = Some(i32(song.disc_number));
    fields->f_duration     = Some(f64(static_cast<double>(song.duration.to_primitive())));
    fields->f_can_play     = Some(bool(song.can_play));
    fields->f_publish_time = Some(time_value(song.publish_time));
    fields->f_popularity   = Some(f64(song.popularity));
    auto tags              = make_wire_box<::p_qcm::p_msg::p_entity::M_StringList>();
    tags->f_values         = song_tags(song);
    fields->f_tags         = Some(rstd::move(tags));
    return fields;
}

auto Impl<convert::From<qcm::backend::Album>, WireBox<p_qcm::p_msg::p_entity::M_AlbumFields>>::from(
    qcm::backend::Album album) -> WireBox<p_qcm::p_msg::p_entity::M_AlbumFields> {
    using namespace qcm::backend::conversion_detail;
    auto fields            = make_wire_box<::p_qcm::p_msg::p_entity::M_AlbumFields>();
    fields->f_name         = Some(make_wire_text(album.name));
    fields->f_sort_name    = Some(text_value(rstd::move(album.sort_name)));
    fields->f_type         = Some(i32(static_cast<int>(album.type)));
    fields->f_duration     = Some(i64(album.duration));
    fields->f_track_count  = Some(i32(album.track_count));
    fields->f_disc_count   = Some(i32(album.disc_count));
    fields->f_description  = Some(text_value(rstd::move(album.description)));
    fields->f_company      = Some(text_value(rstd::move(album.company)));
    fields->f_language     = Some(text_value(rstd::move(album.language)));
    fields->f_publish_time = Some(time_value(album.publish_time));
    fields->f_added_at     = Some(time_value(album.added_at));
    return fields;
}

auto Impl<convert::From<qcm::backend::Artist>,
          WireBox<p_qcm::p_msg::p_entity::M_ArtistFields>>::from(qcm::backend::Artist artist)
    -> WireBox<p_qcm::p_msg::p_entity::M_ArtistFields> {
    using namespace qcm::backend::conversion_detail;
    auto fields           = make_wire_box<::p_qcm::p_msg::p_entity::M_ArtistFields>();
    fields->f_name        = Some(make_wire_text(artist.name));
    fields->f_sort_name   = Some(text_value(rstd::move(artist.sort_name)));
    fields->f_description = Some(make_wire_text(artist.description));
    fields->f_album_count = Some(i32(artist.album_count));
    fields->f_music_count = Some(i32(artist.music_count));
    fields->f_added_at    = Some(time_value(artist.added_at));
    return fields;
}

auto Impl<convert::From<qcm::backend::Mix>, WireBox<p_qcm::p_msg::p_entity::M_MixFields>>::from(
    qcm::backend::Mix mix) -> WireBox<p_qcm::p_msg::p_entity::M_MixFields> {
    using namespace qcm::backend::conversion_detail;
    auto fields           = make_wire_box<::p_qcm::p_msg::p_entity::M_MixFields>();
    fields->f_name        = Some(make_wire_text(mix.name));
    fields->f_sort_name   = Some(text_value(rstd::move(mix.sort_name)));
    fields->f_track_count = Some(i32(mix.track_count));
    fields->f_description = Some(make_wire_text(mix.description));
    fields->f_mix_type    = Some(i32(static_cast<int>(mix.mix_type)));
    fields->f_update_at   = Some(time_value(Some(mix.update_at)));
    return fields;
}

auto Impl<convert::From<ref<qcm::backend::Song>>, WireBox<p_qcm::p_msg::p_model::M_Song>>::from(
    ref<qcm::backend::Song> value) -> WireBox<p_qcm::p_msg::p_model::M_Song> {
    using namespace qcm::backend::conversion_detail;
    const auto& model   = *value;
    auto        result  = make_wire_box<::p_qcm::p_msg::p_model::M_Song>();
    auto        id      = make_wire_box<::p_qcm::p_msg::p_id::M_SongId>();
    id->f_value         = model.id;
    result->f_id        = Some(rstd::move(id));
    result->f_name      = make_wire_text(model.name);
    result->f_sort_name = make_wire_text(model.sort_name).unwrap_or(rstd::string::SmallStr {});
    if (model.album_id.is_some()) {
        auto album         = make_wire_box<::p_qcm::p_msg::p_id::M_AlbumId>();
        album->f_value     = *model.album_id;
        result->f_album_id = Some(rstd::move(album));
    }
    result->f_track_number = model.track_number;
    result->f_disc_number  = model.disc_number;
    result->f_duration     = f64(static_cast<double>(model.duration.to_primitive()));
    result->f_can_play     = model.can_play;
    result->f_popularity   = model.popularity;
    result->f_publish_time = optional_timestamp_millis(model.publish_time);
    result->f_tags         = song_tags(model);
    return result;
}

auto Impl<convert::From<ref<qcm::backend::Album>>, WireBox<p_qcm::p_msg::p_model::M_Album>>::from(
    ref<qcm::backend::Album> value) -> WireBox<p_qcm::p_msg::p_model::M_Album> {
    using namespace qcm::backend::conversion_detail;
    const auto& model      = *value;
    auto        result     = make_wire_box<::p_qcm::p_msg::p_model::M_Album>();
    auto        id         = make_wire_box<::p_qcm::p_msg::p_id::M_AlbumId>();
    id->f_value            = model.id;
    result->f_id           = Some(rstd::move(id));
    result->f_name         = make_wire_text(model.name);
    result->f_sort_name    = make_wire_text(model.sort_name).unwrap_or(rstd::string::SmallStr {});
    result->f_type         = i32(static_cast<int>(model.type));
    result->f_duration     = model.duration;
    result->f_track_count  = model.track_count;
    result->f_disc_count   = model.disc_count;
    result->f_description  = make_wire_text(model.description).unwrap_or(rstd::string::SmallStr {});
    result->f_company      = make_wire_text(model.company).unwrap_or(rstd::string::SmallStr {});
    result->f_language     = make_wire_text(model.language).unwrap_or(rstd::string::SmallStr {});
    result->f_publish_time = optional_timestamp_millis(model.publish_time);
    result->f_added_at     = optional_timestamp_millis(model.added_at);
    return result;
}

auto Impl<convert::From<ref<qcm::backend::Artist>>, WireBox<p_qcm::p_msg::p_model::M_Artist>>::from(
    ref<qcm::backend::Artist> value) -> WireBox<p_qcm::p_msg::p_model::M_Artist> {
    using namespace qcm::backend::conversion_detail;
    const auto& model     = *value;
    auto        result    = make_wire_box<::p_qcm::p_msg::p_model::M_Artist>();
    auto        id        = make_wire_box<::p_qcm::p_msg::p_id::M_ArtistId>();
    id->f_value           = model.id;
    result->f_id          = Some(rstd::move(id));
    result->f_name        = make_wire_text(model.name);
    result->f_sort_name   = make_wire_text(model.sort_name).unwrap_or(rstd::string::SmallStr {});
    result->f_description = make_wire_text(model.description);
    result->f_album_count = model.album_count;
    result->f_music_count = model.music_count;
    result->f_added_at    = optional_timestamp_millis(model.added_at);
    return result;
}

auto Impl<convert::From<ref<qcm::backend::Mix>>, WireBox<p_qcm::p_msg::p_model::M_Mix>>::from(
    ref<qcm::backend::Mix> value) -> WireBox<p_qcm::p_msg::p_model::M_Mix> {
    using namespace qcm::backend::conversion_detail;
    const auto& model     = *value;
    auto        result    = make_wire_box<::p_qcm::p_msg::p_model::M_Mix>();
    auto        id        = make_wire_box<::p_qcm::p_msg::p_id::M_MixId>();
    id->f_value           = model.id;
    result->f_id          = Some(rstd::move(id));
    result->f_name        = make_wire_text(model.name);
    result->f_sort_name   = make_wire_text(model.sort_name).unwrap_or(rstd::string::SmallStr {});
    result->f_track_count = model.track_count;
    result->f_mix_type    = i32(static_cast<int>(model.mix_type));
    result->f_description = make_wire_text(model.description);
    if (model.update_at > qcm::backend::Timestamp()) {
        result->f_update_at = Some(timestamp_millis(model.update_at));
    }
    return result;
}

auto Impl<convert::From<qcm::backend::Timestamp>, WireBox<p_google::p_protobuf::M_Timestamp>>::from(
    qcm::backend::Timestamp value) -> WireBox<p_google::p_protobuf::M_Timestamp> {
    return qcm::backend::conversion_detail::timestamp_millis(value);
}

auto Impl<convert::From<qcm::backend::DatabaseDateTime>,
          WireBox<p_google::p_protobuf::M_Timestamp>>::from(qcm::backend::DatabaseDateTime value)
    -> WireBox<p_google::p_protobuf::M_Timestamp> {
    auto stamp       = make_wire_box<p_google::p_protobuf::M_Timestamp>();
    stamp->f_seconds = value.seconds;
    stamp->f_nanos   = i32(static_cast<int>(value.nanoseconds));
    return stamp;
}

auto Impl<convert::From<qcm::backend::Library>, WireBox<p_qcm::p_msg::p_model::M_Library>>::from(
    qcm::backend::Library value) -> WireBox<p_qcm::p_msg::p_model::M_Library> {
    auto result           = make_wire_box<p_qcm::p_msg::p_model::M_Library>();
    auto id               = make_wire_box<p_qcm::p_msg::p_id::M_LibraryId>();
    id->f_value           = value.id;
    result->f_library_id  = Some(rstd::move(id));
    auto provider         = make_wire_box<p_qcm::p_msg::p_id::M_ProviderId>();
    provider->f_value     = value.provider_id;
    result->f_provider_id = Some(rstd::move(provider));
    result->f_name        = make_wire_text(value.name);
    result->f_native_id   = make_wire_text(value.native_id);
    result->f_edit_time =
        Some(rstd::into<WireBox<p_google::p_protobuf::M_Timestamp>>(value.edit_time));
    return result;
}

auto Impl<convert::From<qcm::backend::HomeBlock>,
          WireBox<p_qcm::p_msg::p_model::M_HomeBlock>>::from(qcm::backend::HomeBlock value)
    -> WireBox<p_qcm::p_msg::p_model::M_HomeBlock> {
    auto block           = make_wire_box<p_qcm::p_msg::p_model::M_HomeBlock>();
    block->f_native_id   = make_wire_text(value.native_id);
    block->f_title       = make_wire_text(value.title);
    block->f_subtitle    = make_wire_text(value.subtitle).unwrap_or(rstd::string::SmallStr {});
    block->f_description = make_wire_text(value.description).unwrap_or(rstd::string::SmallStr {});
    block->f_style       = i32(static_cast<int>(value.style));
    block->f_item_type   = i32(static_cast<int>(value.item_type));
    return block;
}

auto Impl<convert::From<ref<qcm::backend::HomeBlock>>,
          WireBox<p_qcm::p_msg::p_model::M_HomeBlock>>::from(ref<qcm::backend::HomeBlock> value)
    -> WireBox<p_qcm::p_msg::p_model::M_HomeBlock> {
    auto block           = make_wire_box<p_qcm::p_msg::p_model::M_HomeBlock>();
    block->f_native_id   = make_wire_text(value->native_id);
    block->f_title       = make_wire_text(value->title);
    block->f_subtitle    = make_wire_text(value->subtitle).unwrap_or(rstd::string::SmallStr {});
    block->f_description = make_wire_text(value->description).unwrap_or(rstd::string::SmallStr {});
    block->f_style       = i32(static_cast<int>(value->style));
    block->f_item_type   = i32(static_cast<int>(value->item_type));
    return block;
}
} // namespace rstd
