module;
#include <rstd/macro.hpp>
module qcm.backend;
import :db.local.sql;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::backend::local
{
namespace
{
using namespace detail;
auto read_entry(Reader& row, ref<str> root, usize offset) -> SqlResult<Entry> {
    return Ok(Entry { String::make(root),
                      rstd_try(row.read<String>(offset)),
                      rstd_try(row.read<String>(offset + usize(1))),
                      rstd_try(row.read<i64>(offset + usize(2))),
                      rstd_try(row.read<i64>(offset + usize(3))) });
}
auto read_sidecar(Reader& row, ref<str> root, usize offset) -> SqlResult<Option<Entry>> {
    if (rstd_try(row.read<Option<i64>>(offset)).is_none()) return Ok(None<Entry>());
    return Ok(Some(rstd_try(read_entry(row, root, offset + usize(1)))));
}
} // namespace

auto load_index(sqlito::Connection& db, i64 provider) -> Result<Index, sqlito::Error> {
    auto           stmt = rstd_try(detail::query(
        db,
        "SELECT r.location,f.relative_path,f.file_key,f.size_bytes,f.mtime_ns FROM library l "
        "JOIN local_root r ON r.library_id=l.library_id JOIN local_file f ON f.root_id=r.id "
        "JOIN local_track t ON t.audio_file_id=f.id AND t.cue_track_no=0 "
        "WHERE l.provider_id=?1 AND f.kind=?2 AND f.state='ready' AND f.parse_version=?3"_str,
        provider,
        i32(static_cast<int>(Kind::Audio)),
        parse_version));
    Index          result;
    detail::Reader row(stmt);
    while (rstd_try(stmt.step()) == sqlito::Step::Row) {
        auto root = rstd_try(row.read<String>(usize()));
        result.push(rstd_try(read_entry(row, root.as_str(), usize(1))));
    }
    return Ok(rstd::move(result));
}

auto lookup(sqlito::Connection& db, i64 provider, ref<str> native)
    -> Result<Option<Source>, sqlito::Error> {
    auto stmt = rstd_try(detail::query(
        db,
        "SELECT r.location,a.relative_path,a.file_key,a.size_bytes,a.mtime_ns,t.embedded_cover,"
        "c.id,c.relative_path,c.file_key,c.size_bytes,c.mtime_ns,"
        "s.id,s.relative_path,s.file_key,s.size_bytes,s.mtime_ns "
        "FROM item i JOIN local_track t ON t.song_id=i.id "
        "JOIN local_file a ON a.id=t.audio_file_id AND a.kind=?3 AND a.state='ready' "
        "JOIN local_root r ON r.id=a.root_id AND r.library_id=i.library_id AND r.online=1 "
        "LEFT JOIN local_file c ON c.id=t.cover_file_id AND c.root_id=r.id AND c.kind=?4 "
        "AND c.state='ready' "
        "LEFT JOIN local_file s ON s.id=t.lyrics_file_id AND s.root_id=r.id AND s.kind=?5 "
        "AND s.state='ready' WHERE i.provider_id=?1 AND i.native_id=?2"_str,
        provider,
        native,
        i32(static_cast<int>(Kind::Audio)),
        i32(static_cast<int>(Kind::Cover)),
        i32(static_cast<int>(Kind::Lyrics))));
    if (rstd_try(stmt.step()) != sqlito::Step::Row) return Ok(None<Source>());
    detail::Reader row(stmt);
    auto           root = rstd_try(row.read<String>(usize()));
    return Ok(Some(Source { rstd_try(read_entry(row, root.as_str(), usize(1))),
                            rstd_try(read_sidecar(row, root.as_str(), usize(6))),
                            rstd_try(read_sidecar(row, root.as_str(), usize(11))),
                            rstd_try(row.read<bool>(usize(5))) }));
}
} // namespace qcm::backend::local
