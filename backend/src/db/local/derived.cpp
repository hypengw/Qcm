module;
#include <rstd/macro.hpp>
module qcm.backend;
import :db.local.write;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::backend::local::detail
{
auto LibraryWriter::images() -> DbWriteResult<empty> {
    Vec<ImageInput> updates;
    auto            stmt = rstd_try(query(
        tx,
        "WITH picture AS ("
        "SELECT s.id,s.album_id,i.native_id,"
        "printf('%lld-%lld-%lld',p.id,p.size_bytes,p.mtime_ns) AS fresh,"
        "row_number() OVER (PARTITION BY s.album_id ORDER BY s.can_play DESC,s.id) AS priority "
        "FROM item i JOIN song s ON s.id=i.id JOIN local_track t ON t.song_id=s.id "
        "JOIN local_file p ON p.id=coalesce(t.cover_file_id,"
        "CASE WHEN t.embedded_cover THEN t.audio_file_id END) "
        "WHERE i.library_id=?1),"
        "art AS (SELECT id,native_id,fresh FROM picture "
        "UNION ALL SELECT album_id,native_id,fresh FROM picture WHERE priority=1 AND album_id IS "
        "NOT NULL) "
        "SELECT i.id,a.native_id,a.fresh FROM item i LEFT JOIN art a ON a.id=i.id "
        "LEFT JOIN image m ON m.item_id=i.id AND m.image_type=?2 "
        "WHERE i.library_id=?1 AND (a.native_id IS NOT m.native_id OR a.fresh IS NOT m.fresh)"_str,
        library,
        i32(static_cast<int>(ImageType::Primary))));
    Reader          row(stmt);
    while (rstd_try(stmt.step()) == sqlito::Step::Row) {
        auto       id     = rstd_try(row.read<i64>(usize()));
        auto       native = rstd_try(stmt.text(usize(1)));
        ImageInput input { .item_id = ItemRef::Id(id), .image_type = ImageType::Primary };
        if (native) {
            input.native_id = Patch<Option<String>>::Set(rstd::move(native));
            input.fresh     = Patch<String>::Set(rstd_try(row.read<String>(usize(2))));
        } else {
            input.remove = true;
        }
        updates.push(rstd::move(input));
    }
    for (auto chunk : rstd::slice_::chunks(updates.as_slice(), usize(256)))
        rstd_try(write_images(tx, provider, chunk));
    return Ok(empty {});
}

auto LibraryWriter::finalize() -> DbWriteResult<empty> {
    rstd_try(ensure_dynamic_rows(tx, created.as_slice()));
    rstd_try(execute(
        tx,
        "UPDATE song SET can_play=(r.online AND f.state='ready') "
        "FROM local_track t JOIN local_file f ON f.id=t.audio_file_id "
        "JOIN local_root r ON r.id=f.root_id "
        "WHERE t.song_id=song.id AND r.library_id=?1 AND song.can_play<>(r.online AND f.state='ready')"_str,
        library));
    rstd_try(
        execute(tx,
                "WITH totals AS (SELECT a.id AS owner,count(s.id) AS tracks,"
                "coalesce(max(max(1,s.disc_number)),0) AS discs,coalesce(sum(s.duration),0) AS ms "
                "FROM item i JOIN album a ON a.id=i.id LEFT JOIN song s ON s.album_id=a.id "
                "WHERE i.library_id=?1 GROUP BY a.id) "
                "UPDATE album SET track_count=tracks,disc_count=discs,duration=ms FROM totals "
                "WHERE id=owner AND (track_count<>tracks OR disc_count<>discs OR duration<>ms)"_str,
                library));
    rstd_try(execute(tx,
                     "WITH totals AS (SELECT a.id AS owner,"
                     "(SELECT count(*) FROM rel_album_artist WHERE artist_id=a.id) AS albums,"
                     "(SELECT count(*) FROM rel_song_artist WHERE artist_id=a.id) AS songs "
                     "FROM item i JOIN artist a ON a.id=i.id WHERE i.library_id=?1) "
                     "UPDATE artist SET album_count=albums,music_count=songs FROM totals "
                     "WHERE id=owner AND (album_count<>albums OR music_count<>songs)"_str,
                     library));
    return images();
}
} // namespace qcm::backend::local::detail
