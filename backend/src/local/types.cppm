export module qcm.backend:local.types;
export import rstd;
using namespace rstd::prelude;

export namespace qcm::backend::local
{
inline constexpr i32 parse_version { 1 };
enum class Kind
{
    Audio,
    Cover,
    Lyrics,
    Cue
};
struct Artist {
    String name;
    String mbid;
};
struct Metadata {
    String      title;
    String      album;
    String      album_id;
    String      release_track_id;
    String      recording_id;
    String      genre;
    String      date;
    Vec<Artist> artists;
    Vec<Artist> album_artists;
    i32         track {};
    i32         disc {};
    i64         duration_ms {};
    bool        embedded_cover {};
};
struct Entry {
    String root;
    String path;
    String key;
    i64    size {};
    i64    mtime_ns {};
};
using Index = Vec<Entry>;
struct File {
    String           path;
    String           key;
    i64              size {};
    i64              mtime_ns {};
    Kind             kind { Kind::Audio };
    Option<Metadata> metadata;
    String           cover;
    String           lyrics;
    String           error;
    bool             unchanged {};
};
struct Root {
    String    path;
    Vec<File> files;
    bool      online {};
    String    key;
};
struct Scan {
    Vec<Root> roots;
};
struct Source {
    Entry         audio;
    Option<Entry> cover;
    Option<Entry> lyrics;
    bool          embedded_cover {};
};
} // namespace qcm::backend::local
