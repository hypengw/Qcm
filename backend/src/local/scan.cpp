module;
#include <rstd/macro.hpp>
#if defined(__linux__)
#    include <fcntl.h>
#endif
module qcm.backend;
import :local.scan;
using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::collections::HashMap;
using rstd::fs::Dir;
using rstd::path::Path;
using rstd::time::SystemTime;

namespace qcm::backend::local
{
namespace
{
namespace fs = rstd::fs;

auto descend(Dir& dir, ref<Path> path) -> bool {
    auto options = fs::OpenOptions::make();
    options.read(true).nofollow(true);
#ifdef O_PATH
    // Portal mounts may grant search permission without listing parent directories.
    options.custom_flags(i32(O_PATH));
#endif
    auto components = path.components();
    while (auto part = components.next()) {
        auto name = ref<Path>(part->as_os_str());
        if (! part->is_normal() || ! name.is_file_name()) return false;
        auto next = dir.open_dir_with(name, options);
        if (next.is_err()) return false;
        dir = rstd::move(*next);
    }
    return true;
}
auto open_root(ref<str> text) -> Option<Dir> {
    auto path = ref<Path>(text);
    if (! path.is_absolute() || path.parent().is_none()) return None();
    auto parts = path.components();
    auto first = parts.next();
    if (! first || ! first->is_root_dir()) return None();
#if RSTD_OS_WINDOWS
    auto drive = text.get(usize(), usize(3));
    if (! drive || drive->as_bytes()[usize(1)] != u8(':')) return None();
    auto dir = Dir::open_nofollow(*drive);
#else
    auto dir = Dir::open_for_traversal("/"_str);
#endif
    if (dir.is_err() || ! descend(*dir, parts.as_path())) return None();
    return Some(rstd::move(*dir));
}
auto file_key(const fs::Metadata& info) -> String {
    return rstd::format("{}:{}", info.dev(), info.ino());
}
auto modified(const fs::Metadata& info) -> Option<i64> {
    auto time = info.modified();
    if (time.is_err()) return None();
    auto epoch   = SystemTime::unix_epoch();
    auto elapsed = time->duration_since(epoch);
    if (elapsed.is_ok()) return rstd::try_from<i64>(elapsed->as_nanos()).ok();
    auto before = epoch.duration_since(*time);
    if (before.is_err()) return None();
    auto ns = rstd::try_from<i64>(before->as_nanos());
    return ns.is_ok() ? Some(-*ns) : None();
}
auto matches(const fs::File& file, ref<str> key, i64 size, i64 mtime) -> bool {
    auto info = file.metadata();
    return info.is_ok() && info->is_file() && info->len() == u64(size.to_primitive()) &&
           modified(*info) == Some(mtime) && file_key(*info) == key;
}
auto open_checked(const Dir& dir, ref<Path> name, ref<str> key, i64 size, i64 mtime)
    -> Option<fs::File> {
    if (! name.is_file_name() || size < i64()) return None();
    auto options = fs::OpenOptions::make();
    options.read(true).nofollow(true).nonblock(true);
    auto file = dir.open_file_with(name, options);
    if (file.is_err() || ! matches(*file, key, size, mtime)) return None();
    return Some(rstd::move(*file));
}
struct Format {
    ref<str> extension;
    Kind     kind;
    ref<str> mime;
};
constexpr Format formats[] {
    { "m4a"_str, Kind::Audio, "audio/mp4"_str },
    { "m4b"_str, Kind::Audio, "audio/mp4"_str },
    { "mp3"_str, Kind::Audio, "audio/mpeg"_str },
    { "flac"_str, Kind::Audio, "audio/flac"_str },
    { "aac"_str, Kind::Audio, "audio/aac"_str },
    { "ogg"_str, Kind::Audio, "audio/ogg"_str },
    { "oga"_str, Kind::Audio, "audio/ogg"_str },
    { "opus"_str, Kind::Audio, "audio/ogg"_str },
    { "wav"_str, Kind::Audio, "audio/wav"_str },
    { "wv"_str, Kind::Audio, "audio/x-wavpack"_str },
    { "ape"_str, Kind::Audio, "audio/x-ape"_str },
    { "aif"_str, Kind::Audio, "audio/aiff"_str },
    { "aiff"_str, Kind::Audio, "audio/aiff"_str },
    { "mka"_str, Kind::Audio, "audio/x-matroska"_str },
    { "wma"_str, Kind::Audio, "audio/x-ms-wma"_str },
    { "jpg"_str, Kind::Cover, "image/jpeg"_str },
    { "jpeg"_str, Kind::Cover, "image/jpeg"_str },
    { "png"_str, Kind::Cover, "image/png"_str },
    { "webp"_str, Kind::Cover, "image/webp"_str },
    { "lrc"_str, Kind::Lyrics, "text/plain"_str },
    { "cue"_str, Kind::Cue, "text/plain"_str },
};
auto classify(ref<Path> name) -> const Format* {
    auto ext = name.extension();
    if (ext)
        for (const auto& format : formats)
            if (ext->eq_ignore_ascii_case(format.extension)) return &format;
    return nullptr;
}
auto stem(const File& file) -> ref<str> {
    return ref<Path>(file.path.as_str()).file_stem().unwrap().to_str().unwrap();
}
auto join(ref<str> prefix, ref<str> name) -> String {
    return prefix.is_empty() ? String::make(name) : rstd::format("{}/{}", prefix, name);
}

class Sidecars {
    HashMap<String, usize> lyrics_;
    HashMap<String, usize> covers_;
    Option<usize>          fallback_;
    int                    priority_ {};

public:
    void add(const File& file, usize index) {
        if (file.kind != Kind::Lyrics && file.kind != Kind::Cover) return;
        auto  name      = stem(file);
        auto& group     = file.kind == Kind::Lyrics ? lyrics_ : covers_;
        auto  duplicate = group.contains_key(name);
        group.insert(String::make(name), duplicate ? usize::MAX : index);
        if (file.kind != Kind::Cover) return;
        auto base = ref<Path>(name).as_os_str();
        int  rank = base.eq_ignore_ascii_case("cover"_str)    ? 3
                    : base.eq_ignore_ascii_case("folder"_str) ? 2
                    : base.eq_ignore_ascii_case("front"_str)  ? 1
                                                              : 0;
        if (rank > priority_) {
            priority_ = rank;
            fallback_ = Some(index);
        } else if (rank == priority_) {
            fallback_ = None();
        }
    }
    void associate(Vec<File>& files, usize start) const {
        for (usize i = start; i < files.len(); ++i) {
            auto& file = files[i];
            if (file.kind != Kind::Audio) continue;
            auto name   = stem(file);
            auto lyrics = lyrics_.get(name);
            if (lyrics && **lyrics != usize::MAX) file.lyrics = files[**lyrics].path.clone();
            auto cover = covers_.get(name);
            if (cover && **cover != usize::MAX)
                file.cover = files[**cover].path.clone();
            else if (fallback_)
                file.cover = files[*fallback_].path.clone();
        }
    }
};

class Walker {
    HashMap<String, const Entry*> index_;
    media::Cancel                 stop_;

    void parse(const Dir& dir, ref<Path> name, File& file) const {
        if (file.size == i64()) {
            file.error = String::make("Empty file"_str);
            return;
        }
        auto previous = index_.get(file.path.as_str());
        if (previous) {
            const auto& old = ***previous;
            if (old.key == file.key && old.size == file.size && old.mtime_ns == file.mtime_ns) {
                file.unchanged = true;
                return;
            }
        }
        auto input = open_checked(dir, name, file.key.as_str(), file.size, file.mtime_ns);
        if (! input) {
            file.error = String::make("Cannot open audio file"_str);
            return;
        }
        auto result = media::probe(*input, file.size, stop_);
        if (! result) {
            file.error = String::make("Cannot read audio metadata"_str);
            return;
        }
        if (! matches(*input, file.key.as_str(), file.size, file.mtime_ns)) {
            file.error = String::make("Audio file changed while reading"_str);
            return;
        }
        if (result->title.is_empty()) result->title = String::make(stem(file));
        file.metadata = rstd::move(result);
    }

public:
    Walker(ref<str> path, const Index& previous, media::Cancel stop): stop_(stop) {
        for (const auto& entry : previous)
            if (entry.root == path) index_.insert(entry.path.clone(), rstd::addressof(entry));
    }
    auto walk(const Dir& dir, ref<str> prefix, Vec<File>& files, unsigned depth = 0) const -> bool {
        if (depth > 128 || stop_()) return false;
        auto entries = dir.entries();
        if (entries.is_err()) return false;
        auto        first = files.len();
        Vec<String> children;
        Sidecars    sidecars;
        while (auto item = entries->next()) {
            if (item->is_err() || stop_()) return false;
            auto name = ref<Path>((*item)->file_name());
            auto text = name.to_str();
            if (! text || text->starts_with("."_str) || ! name.is_file_name()) continue;
            auto info = dir.symlink_metadata(name);
            if (info.is_err()) return false;
            if (info->is_dir()) {
                children.push(String::make(*text));
                continue;
            }
            if (! info->is_file()) continue;
            auto format = classify(name);
            if (! format) continue;
            auto mtime = modified(*info);
            auto size  = rstd::try_from<i64>(info->len());
            if (! mtime || size.is_err()) return false;
            File file;
            file.path     = join(prefix, *text);
            file.kind     = format->kind;
            file.key      = file_key(*info);
            file.size     = *size;
            file.mtime_ns = *mtime;
            if (file.kind == Kind::Audio)
                parse(dir, name, file);
            else
                sidecars.add(file, files.len());
            files.push(rstd::move(file));
        }
        sidecars.associate(files, first);
        for (const auto& name : children) {
            auto child = dir.open_dir_nofollow(name.as_str());
            if (child.is_err()) return false;
            auto path = join(prefix, name.as_str());
            if (! walk(*child, path.as_str(), files, depth + 1)) return false;
        }
        return true;
    }
};
} // namespace

auto canonical_roots(const Vec<String>& roots) -> Option<Vec<String>> {
    if (roots.is_empty()) return None();
    Vec<String> out;
    for (const auto& text : roots) {
        auto path = ref<Path>(text.as_str());
        if (! path.is_absolute()) return None();
        auto resolved = fs::canonicalize(path);
        if (resolved.is_err()) return None();
        auto canonical = resolved->as_path();
        auto location  = canonical.to_str();
        if (! location) return None();
        auto dir = open_root(*location);
        if (! dir || dir->entries().is_err()) return None();
        for (const auto& other : out) {
            auto parent = ref<Path>(other.as_str());
            if (canonical.starts_with(parent) || parent.starts_with(canonical)) return None();
        }
        out.push(String::make(*location));
    }
    return Some(rstd::move(out));
}
auto validate_roots(const Vec<String>& roots) -> bool { return canonical_roots(roots).is_some(); }
auto mime_type(ref<str> path) -> ref<str> {
    auto format = classify(path);
    return format ? format->mime : "application/octet-stream"_str;
}
auto scan(const Vec<String>& roots, const Index& previous, bool (*cancelled)(void*), void* context)
    -> Scan {
    Scan          out;
    media::Cancel stop { cancelled, context };
    for (const auto& path : roots) {
        if (stop()) return {};
        Root root;
        root.path = path.clone();
        auto dir  = open_root(path.as_str());
        if (dir) {
            auto info = dir->self_metadata();
            if (info.is_ok()) root.key = file_key(*info);
            Walker walker(path.as_str(), previous, stop);
            root.online = walker.walk(*dir, ""_str, root.files);
            if (stop()) return {};
            if (! root.online) root.files.clear();
        }
        out.roots.push(rstd::move(root));
    }
    return out;
}
auto open_file(const Entry& entry) -> Option<fs::File> {
    auto path = ref<Path>(entry.path.as_str());
    if (! path.is_safe_relative()) return None();
    auto name   = path.file_name();
    auto parent = path.parent();
    if (! name || ! parent) return None();
    auto dir = open_root(entry.root.as_str());
    if (! dir || ! descend(*dir, *parent)) return None();
    return open_checked(*dir, *name, entry.key.as_str(), entry.size, entry.mtime_ns);
}
} // namespace qcm::backend::local
