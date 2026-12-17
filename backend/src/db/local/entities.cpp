module;
#include <rstd/macro.hpp>
module qcm.backend;
import :db.local.write;
import :db.sync.run;
import :datetime;
using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::collections::HashSet;

namespace qcm::backend::local::detail
{
namespace
{
auto published(ref<str> date) -> Option<Timestamp> {
    if (date.is_empty()) return None();
    auto text = date.len() == usize(4)   ? rstd::format("{}-01-01", date)
                : date.len() == usize(7) ? rstd::format("{}-01", date)
                                         : String::make(date);
    if (text.len() == usize(10)) text.push_str(" 00:00:00"_str);
    if (auto parsed = parse_database_datetime(text.as_str()))
        return Some(Timestamp::from_millis(parsed->seconds * i64(1000)));
    return None();
}

auto album_group(i64 root, const File& file, slice<Artist> credits) -> String {
    auto dir =
        ref<rstd::path::Path>(file.path.as_str()).parent().unwrap_or(ref<rstd::path::Path>());
    if (auto name = dir.file_name()) {
        auto part = name->to_str().unwrap_or(""_str);
        if (part.starts_with("CD"_str) || part.starts_with("Disc "_str) ||
            part.starts_with("cd"_str) || part.starts_with("disc "_str))
            dir = dir.parent().unwrap_or(dir);
    }
    const auto& tags  = *file.metadata;
    auto        path  = dir.to_str().unwrap_or(""_str);
    auto        group = rstd::format("{}:{}:{}:{}:{}:{}:{}",
                                     root,
                                     path.len(),
                                     path,
                                     tags.album.len(),
                                     tags.album,
                                     tags.date.len(),
                                     tags.date);
    for (const auto& artist : credits)
        group.push_str(rstd::format(":{}:{}", artist.name.len(), artist.name).as_str());
    return group;
}

auto add_key(sqlito::Transaction& tx, i64 item, ref<str> kind, ref<str> value)
    -> DbWriteResult<empty> {
    if (! value.is_empty())
        rstd_try(execute(tx,
                         "INSERT INTO local_item_key(item_id,kind,value) VALUES(?1,?2,?3) "
                         "ON CONFLICT DO NOTHING"_str,
                         item,
                         kind,
                         value));
    return Ok(empty {});
}
} // namespace

auto LibraryWriter::create(ItemType type) -> DbWriteResult<i64> {
    auto uuid = try_new_instance_id();
    if (! uuid) return Err(DbWriteError::Invalid("cannot generate local item UUID"_Str));
    ItemKey key { rstd::move(*uuid), Patch<Option<i64>>::Set(Some(library)), type, None() };
    array<ItemType, 1> expected { type };
    auto               item =
        rstd_try(allocate(tx, provider, ItemRef::Key(rstd::move(key)), expected.as_slice()));
    created.push(i64(item.id));
    return Ok(item.id);
}

auto LibraryWriter::identify(ItemType type, ref<str> mbid, ref<str> fallback)
    -> DbWriteResult<i64> {
    auto find = [&](ref<str> kind, ref<str> value) -> DbWriteResult<Option<i64>> {
        auto stmt = rstd_try(
            query(tx,
                  "SELECT k.item_id FROM local_item_key k JOIN item i ON i.id=k.item_id "
                  "WHERE k.kind=?1 AND k.value=?2 AND i.library_id=?3 AND i.type=?4 "
                  "AND (?5='' OR NOT EXISTS(SELECT 1 FROM local_item_key m WHERE m.item_id=i.id "
                  "AND m.kind='mbid' AND m.value<>?5)) LIMIT 2"_str,
                  kind,
                  value,
                  library,
                  i32(static_cast<int>(type)),
                  mbid));
        if (rstd_try(stmt.step()) == sqlito::Step::Done) return Ok(None<i64>());
        auto id = rstd_try(Reader(stmt).read<i64>(usize()));
        if (rstd_try(stmt.step()) == sqlito::Step::Row) return Ok(None<i64>());
        return Ok(Some(id));
    };
    Option<i64> match;
    if (! mbid.is_empty()) match = rstd_try(find("mbid"_str, mbid));
    if (! match) match = rstd_try(find("group"_str, fallback));
    auto id = match ? *match : rstd_try(create(type));
    rstd_try(add_key(tx, id, "group"_str, fallback));
    rstd_try(add_key(tx, id, "mbid"_str, mbid));
    return Ok(id);
}

auto LibraryWriter::artists(i64 owner, bool album, slice<Artist> credits) -> DbWriteResult<empty> {
    RelationInput relation { ItemRef::Id(owner), RelationMode::Replace, {} };
    HashSet<i64>  members;
    for (const auto& credit : credits) {
        if (credit.name.is_empty()) continue;
        auto id = rstd_try(identify(ItemType::Artist, credit.mbid.as_str(), credit.name.as_str()));
        if (! members.insert(id)) continue;
        if (updated.insert(id)) {
            ArtistInput input { .item = ItemRef::Id(id) };
            input.name = Patch<String>::Set(credit.name.clone());
            ArtistFields initial;
            initial.added_at = Patch<Option<Timestamp>>::Set(Some(Timestamp::now()));
            input.on_insert  = Some(rstd::move(initial));
            array<ArtistInput, 1> values { rstd::move(input) };
            rstd_try(write_artists(tx, provider, values.as_slice(), {}));
        }
        relation.targets.push(ItemRef::Id(id));
    }
    array<RelationInput, 1> values { rstd::move(relation) };
    if (album) return write_album_artists(tx, provider, values.as_slice());
    return write_song_artists(tx, provider, values.as_slice());
}

auto LibraryWriter::album(i64 root, const File& file) -> DbWriteResult<Option<i64>> {
    const auto& tags = *file.metadata;
    if (tags.album.is_empty()) return Ok(None<i64>());
    auto credits =
        tags.album_artists.is_empty() ? tags.artists.as_slice() : tags.album_artists.as_slice();
    auto fallback = album_group(root, file, credits);
    auto id       = rstd_try(identify(ItemType::Album, tags.album_id.as_str(), fallback.as_str()));
    if (updated.insert(id)) {
        AlbumInput input { .item = ItemRef::Id(id) };
        input.name         = Patch<String>::Set(tags.album.clone());
        input.publish_time = Patch<Option<Timestamp>>::Set(published(tags.date.as_str()));
        AlbumFields initial;
        initial.added_at = Patch<Option<Timestamp>>::Set(Some(Timestamp::now()));
        input.on_insert  = Some(rstd::move(initial));
        array<AlbumInput, 1> values { rstd::move(input) };
        rstd_try(write_albums(tx, provider, values.as_slice(), {}));
        rstd_try(artists(id, true, credits));
    }
    return Ok(Some(id));
}

auto LibraryWriter::song(i64 root, const File& file, Option<i64> previous) -> DbWriteResult<i64> {
    const auto& tags     = *file.metadata;
    auto        id       = previous ? *previous : rstd_try(create(ItemType::Song));
    auto        album_id = rstd_try(album(root, file));
    SongInput   input { .item = ItemRef::Id(id) };
    input.name         = Patch<String>::Set(tags.title.clone());
    input.track_number = Patch<i32>::Set(tags.track);
    input.disc_number  = Patch<i32>::Set(tags.disc);
    input.duration     = Patch<i64>::Set(tags.duration_ms);
    input.can_play     = Patch<bool>::Set(true);
    input.publish_time = Patch<Option<Timestamp>>::Set(published(tags.date.as_str()));
    input.album_id =
        Patch<Option<ItemRef>>::Set(album_id ? Some(ItemRef::Id(*album_id)) : None<ItemRef>());
    Vec<String> genres;
    if (! tags.genre.is_empty()) genres.push(tags.genre.clone());
    input.tags = Patch<Vec<String>>::Set(rstd::move(genres));
    SongFields initial;
    initial.added_at = Patch<Option<Timestamp>>::Set(Some(Timestamp::now()));
    input.on_insert  = Some(rstd::move(initial));
    array<SongInput, 1> values { rstd::move(input) };
    auto                result = rstd_try(write_songs(tx, provider, values.as_slice(), {}));
    rstd_try(
        write_song_albums(tx, provider, values.as_slice(), {}, true, result.inserted.as_slice()));
    rstd_try(artists(id, false, tags.artists.as_slice()));
    if (previous) rstd_try(execute(tx, "DELETE FROM local_item_key WHERE item_id=?1"_str, id));
    rstd_try(add_key(tx, id, "release_track"_str, tags.release_track_id.as_str()));
    rstd_try(add_key(tx, id, "recording"_str, tags.recording_id.as_str()));
    return Ok(id);
}
} // namespace qcm::backend::local::detail
