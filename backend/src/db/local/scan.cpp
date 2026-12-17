module;
#include <rstd/macro.hpp>
module qcm.backend;
import :db.local.write;
using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::collections::HashSet;

namespace qcm::backend::local
{
namespace
{
using namespace detail;
struct Directory {
    const Root* root;
    i64         id;
    i64         seq;
};
struct Previous {
    i64         id;
    Option<i64> song;
    bool        embedded;
};
struct UniqueValues {
    HashSet<String> seen;
    HashSet<String> duplicates;

    void add(const String& value) {
        if (! value.is_empty() && ! seen.insert(value.clone())) duplicates.insert(value.clone());
    }
    auto unique(const String& value) const -> ref<str> {
        return duplicates.contains(value) ? ""_str : value.as_str();
    }
};
auto path_key(i64 root, ref<str> path) -> String { return rstd::format("{}:{}", root, path); }

struct Batch {
    LibraryWriter   writer;
    Vec<Directory>  directories;
    HashSet<String> paths;
    UniqueValues    keys;
    UniqueValues    releases;

    auto register_roots(const Scan& scan) -> DbWriteResult<empty>;
    auto previous(const Directory&, const File&) -> DbWriteResult<Option<Previous>>;
    auto index(const Directory&, const File&) -> DbWriteResult<empty>;
    auto apply(const Scan& scan) -> DbWriteResult<u32>;
};

auto Batch::register_roots(const Scan& scan) -> DbWriteResult<empty> {
    auto&           tx = writer.tx;
    HashSet<String> roots;
    UniqueValues    dir_keys;
    for (const auto& root : scan.roots.as_slice()) {
        if (root.path.is_empty() || ! roots.insert(root.path.clone()))
            return Err(DbWriteError::Invalid("empty or duplicate music directory"_Str));
        dir_keys.add(root.key);
    }
    // Match against the previous set of directory identities before updating any of them.
    for (const auto& root : scan.roots.as_slice()) {
        if (! root.online || dir_keys.unique(root.key).is_empty()) continue;
        auto prior = rstd_try(
            query(tx,
                  "SELECT location FROM local_root WHERE library_id=?1 AND dir_key=?2 LIMIT 2"_str,
                  writer.library,
                  root.key));
        if (rstd_try(prior.step()) != sqlito::Step::Row) continue;
        auto old = rstd_try(Reader(prior).read<String>(usize()));
        if (roots.contains(old) || rstd_try(prior.step()) != sqlito::Step::Done) continue;
        rstd_try(
            execute(tx,
                    "UPDATE local_root SET location=?3 WHERE library_id=?1 AND location=?2 AND "
                    "NOT EXISTS(SELECT 1 FROM local_root WHERE library_id=?1 AND location=?3)"_str,
                    writer.library,
                    old,
                    root.path));
    }
    rstd_try(execute(tx, "UPDATE local_root SET online=0 WHERE library_id=?1"_str, writer.library));
    for (const auto& root : scan.roots.as_slice()) {
        auto stmt = rstd_try(
            query(tx,
                  "INSERT INTO local_root(library_id,location,online,scan_seq,dir_key) "
                  "VALUES(?1,?2,?3,1,?4) "
                  "ON CONFLICT(library_id,location) DO UPDATE SET online=excluded.online,"
                  "dir_key=CASE WHEN excluded.online THEN excluded.dir_key ELSE dir_key END,"
                  "scan_seq=scan_seq+1 RETURNING id,scan_seq"_str,
                  writer.library,
                  root.path,
                  root.online,
                  root.online ? root.key.as_str() : ""_str));
        if (rstd_try(stmt.step()) != sqlito::Step::Row)
            return Err(DbWriteError::Invalid("music directory was not saved"_Str));
        Reader row(stmt);
        auto   id  = rstd_try(row.read<i64>(usize()));
        auto   seq = rstd_try(row.read<i64>(usize(1)));
        rstd_try(stmt.step());
        if (! root.online) continue;
        directories.push(Directory { &root, id, seq });
        for (const auto& file : root.files.as_slice()) {
            if (file.path.is_empty() || ! paths.insert(path_key(id, file.path.as_str())))
                return Err(DbWriteError::Invalid("empty or duplicate music file path"_Str));
            if (file.kind != Kind::Audio) continue;
            keys.add(file.key);
            if (file.metadata) releases.add(file.metadata->release_track_id);
        }
    }
    return Ok(empty {});
}

auto Batch::previous(const Directory& dir, const File& file) -> DbWriteResult<Option<Previous>> {
    auto audio   = file.kind == Kind::Audio;
    auto key     = audio ? keys.unique(file.key) : ""_str;
    auto release = file.metadata ? releases.unique(file.metadata->release_track_id) : ""_str;
    auto stmt    = rstd_try(
        query(writer.tx,
              "SELECT f.id,f.root_id,f.relative_path,f.file_key,f.size_bytes,f.mtime_ns,"
              "f.state,t.song_id,t.embedded_cover,s.duration,k.value,m.value "
              "FROM local_file f JOIN local_root r ON r.id=f.root_id "
              "LEFT JOIN local_track t ON t.audio_file_id=f.id AND t.cue_track_no=0 "
              "LEFT JOIN song s ON s.id=t.song_id "
              "LEFT JOIN local_item_key k ON k.item_id=s.id AND k.kind='release_track' "
              "LEFT JOIN local_item_key m ON m.item_id=s.id AND m.kind='recording' "
              "WHERE f.id IN (SELECT id FROM local_file WHERE root_id=?1 AND relative_path=?2 "
              "UNION SELECT id FROM local_file WHERE file_key=?3 AND ?3<>'' "
              "UNION SELECT t.audio_file_id FROM local_item_key k JOIN local_track t ON "
              "k.item_id=t.song_id "
              "WHERE k.kind='release_track' AND k.value=?4 AND ?4<>'') "
              "AND r.library_id=?5 AND r.online=1 AND f.kind=?6 AND f.seen_seq<>r.scan_seq"_str,
              dir.id,
              file.path,
              key,
              release,
              writer.library,
              i32(static_cast<int>(file.kind))));
    Reader           row(stmt);
    Option<Previous> candidate;
    int              best = 0;
    while (rstd_try(stmt.step()) == sqlito::Step::Row) {
        auto root      = rstd_try(row.read<i64>(usize(1)));
        auto path      = rstd_try(row.read<String>(usize(2)));
        auto same_path = root == dir.id && path == file.path;
        if (! same_path && paths.contains(path_key(root, path.as_str()))) continue;
        auto old_key    = rstd_try(row.read<String>(usize(3)));
        auto same_file  = ! file.key.is_empty() && old_key == file.key;
        auto same_stamp = rstd_try(row.read<i64>(usize(4))) == file.size &&
                          rstd_try(row.read<i64>(usize(5))) == file.mtime_ns;
        auto active     = rstd_try(row.read<String>(usize(6))) != "missing"_str;
        auto song       = rstd_try(stmt.integer(usize(7)));
        auto embedded   = rstd_try(row.read<Option<bool>>(usize(8))).unwrap_or(false);
        bool strong     = false;
        if (file.unchanged &&
            (! same_path || ! same_stamp || old_key != file.key || ! active || ! song))
            continue;
        if (audio && song && file.metadata) {
            const auto& tags      = *file.metadata;
            auto        old_track = rstd_try(stmt.text(usize(10)));
            auto        recording = rstd_try(stmt.text(usize(11)));
            strong                = old_track && ! release.is_empty() && *old_track == release;
            if ((old_track && ! tags.release_track_id.is_empty() &&
                 *old_track != tags.release_track_id) ||
                (recording && ! tags.recording_id.is_empty() && *recording != tags.recording_id))
                continue;
            auto duration = rstd_try(row.read<i64>(usize(9)));
            if (! strong && ! same_stamp &&
                (duration > tags.duration_ms + i64(1000) ||
                 tags.duration_ms > duration + i64(1000)))
                continue;
        }
        if (audio && ! strong && ! same_file && ! (same_stamp && same_path && old_key == file.key))
            continue;
        if (! active && audio && ! same_stamp && ! strong) continue;
        int rank = (same_path ? 8 : 0) + (same_file ? 4 : 0) + (active ? 2 : 0) + (strong ? 1 : 0);
        if (rank < best) continue;
        if (rank == best) {
            candidate = None();
            continue;
        }
        best      = rank;
        candidate = Some(Previous { rstd_try(row.read<i64>(usize())), song, embedded });
    }
    return Ok(rstd::move(candidate));
}

auto Batch::index(const Directory& dir, const File& file) -> DbWriteResult<empty> {
    auto& tx  = writer.tx;
    auto  old = rstd_try(previous(dir, file));
    if (file.unchanged && ! old)
        return Err(DbWriteError::Invalid("local audio snapshot changed during scan"_Str));
    auto previous_id = old ? Some(old->id) : None<i64>();
    rstd_try(
        execute(tx,
                "UPDATE local_file SET state='missing',missing_since=?3 "
                "WHERE root_id=?1 AND relative_path=?2 AND state<>'missing' AND id IS NOT ?4"_str,
                dir.id,
                file.path,
                current_millis(),
                previous_id));
    auto id = rstd_try(returning_id(rstd_try(query(
        tx,
        "INSERT INTO local_file(id,root_id,relative_path,kind,file_key,size_bytes,mtime_ns,"
        "parse_version,seen_seq,state,last_error) VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,"
        "CASE WHEN ?10='' THEN 'ready' ELSE 'error' END,NULLIF(?10,'')) "
        "ON CONFLICT(id) DO UPDATE SET "
        "root_id=excluded.root_id,relative_path=excluded.relative_path,"
        "file_key=excluded.file_key,size_bytes=excluded.size_bytes,mtime_ns=excluded.mtime_ns,"
        "parse_version=excluded.parse_version,seen_seq=excluded.seen_seq,state=excluded.state,"
        "last_error=excluded.last_error,missing_since=NULL RETURNING id"_str,
        previous_id,
        dir.id,
        file.path,
        i32(static_cast<int>(file.kind)),
        file.key,
        file.size,
        file.mtime_ns,
        parse_version,
        dir.seq,
        file.error))));
    if (file.kind != Kind::Audio || ! file.error.is_empty()) return Ok(empty {});
    if (! file.unchanged && ! file.metadata)
        return Err(DbWriteError::Invalid("missing audio metadata"_Str));
    auto previous_song = old ? old->song : None<i64>();
    auto song =
        file.unchanged ? *previous_song : rstd_try(writer.song(dir.id, file, previous_song));
    auto embedded = file.unchanged ? old->embedded : file.metadata->embedded_cover;
    rstd_try(
        execute(tx,
                "INSERT INTO "
                "local_track(song_id,audio_file_id,embedded_cover,cover_file_id,lyrics_file_id) "
                "VALUES(?1,?2,?3,"
                "(SELECT id FROM local_file WHERE root_id=?4 AND relative_path=?5 AND kind=?6 "
                "AND state='ready' AND seen_seq=?9),"
                "(SELECT id FROM local_file WHERE root_id=?4 AND relative_path=?7 AND kind=?8 "
                "AND state='ready' AND seen_seq=?9)) "
                "ON CONFLICT(song_id) DO UPDATE SET embedded_cover=excluded.embedded_cover,"
                "cover_file_id=excluded.cover_file_id,lyrics_file_id=excluded.lyrics_file_id "
                "WHERE embedded_cover<>excluded.embedded_cover OR cover_file_id IS NOT "
                "excluded.cover_file_id "
                "OR lyrics_file_id IS NOT excluded.lyrics_file_id"_str,
                song,
                id,
                embedded,
                dir.id,
                file.cover,
                i32(static_cast<int>(Kind::Cover)),
                file.lyrics,
                i32(static_cast<int>(Kind::Lyrics)),
                dir.seq));
    return Ok(empty {});
}

auto Batch::apply(const Scan& scan) -> DbWriteResult<u32> {
    rstd_try(register_roots(scan));
    u32 songs {};
    for (const auto& dir : directories.as_slice()) {
        for (const auto& file : dir.root->files.as_slice()) {
            if (file.kind != Kind::Audio) rstd_try(index(dir, file));
        }
        for (const auto& file : dir.root->files.as_slice()) {
            if (file.kind != Kind::Audio) continue;
            rstd_try(index(dir, file));
            if (file.error.is_empty()) songs += u32(1);
        }
    }
    for (const auto& dir : directories.as_slice()) {
        rstd_try(execute(writer.tx,
                         "UPDATE local_file SET state='missing',missing_since=?3 "
                         "WHERE root_id=?1 AND seen_seq<>?2 AND state<>'missing'"_str,
                         dir.id,
                         dir.seq,
                         current_millis()));
        rstd_try(execute(
            writer.tx, "UPDATE local_root SET completed_seq=scan_seq WHERE id=?1"_str, dir.id));
    }
    rstd_try(writer.finalize());
    return Ok(songs);
}
} // namespace

auto apply_scan(sqlito::Transaction& tx, i64 provider, const Scan& scan) -> DbWriteResult<u32> {
    if (scan.roots.is_empty()) return Err(DbWriteError::Invalid("empty local music scan"_Str));
    array<LibraryInput, 1> input { LibraryInput { "local"_Str, "Local Music"_Str } };
    auto                   libraries = rstd_try(write_libraries(tx, provider, input.as_slice()));
    Batch                  batch { .writer = { tx, provider, libraries[usize()].id } };
    return batch.apply(scan);
}
} // namespace qcm::backend::local
