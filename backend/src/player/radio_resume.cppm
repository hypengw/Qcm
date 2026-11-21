module;
#include <rstd/macro.hpp>
export module qcm.backend:player.radio_resume;
export import rstd;
import rstd.json;
import rstd.serde;

using rstd::path::Path;
using namespace rstd::prelude;
using namespace rstd::literals;

export namespace qcm::backend
{
struct RadioResume {
    static constexpr usize max_songs { 16 };

    i64      provider_id {};
    String   provider_session_key;
    i64      queue_id {};
    String   queue_native_id;
    Vec<i64> song_ids;
    i32      current_index {};
    i64      position_ms {};
    String   checkpoint;

    static auto load(ref<Path> file) -> Result<Option<RadioResume>, String>;
    auto        save(ref<Path> file) const -> Result<empty, String>;
    static auto clear(ref<Path> file) -> Result<empty, String>;
};
} // namespace qcm::backend

namespace qcm::backend
{
struct [[pmacro::derive("serde::derive")]] RadioResumeFile {
    u32      version;
    i64      provider_id;
    String   provider_session_key;
    i64      queue_id;
    String   queue_native_id;
    Vec<i64> song_ids;
    i32      current_index;
    i64      position_ms;
    String   checkpoint;
};

namespace
{
constexpr u32   resume_version { 1 };
constexpr usize max_file_bytes { 64 * 1024 };
using rstd::io::ErrorKind;

auto validate(const RadioResume& value) -> Result<empty, String> {
    if (value.provider_id <= i64() || value.queue_id <= i64() ||
        value.provider_session_key.is_empty() || value.queue_native_id.is_empty())
        return Err("invalid radio provider or queue identifier"_Str);
    if (value.song_ids.is_empty() || value.song_ids.len() > RadioResume::max_songs)
        return Err("invalid radio resume song count"_Str);
    for (const auto& id : value.song_ids.as_slice())
        if (id <= i64()) return Err("invalid radio resume song identifier"_Str);
    if (value.current_index < i32() ||
        usize(static_cast<rstd::size_t>(value.current_index.to_primitive())) >=
            value.song_ids.len())
        return Err("invalid radio resume current index"_Str);
    if (value.position_ms < i64()) return Err("invalid radio resume position"_Str);
    return Ok(empty {});
}

auto read_resume_bytes(ref<Path> file) -> rstd::io::Result<Vec<u8>> {
    using rstd::io::Error;
    auto metadata = rstd_try(rstd::fs::metadata(file));
    if (! metadata.is_file())
        return Err(Error::make_const(ErrorKind { ErrorKind::InvalidData },
                                     "radio resume is not a regular file"));
    if (metadata.len() > u64(max_file_bytes.to_primitive()))
        return Err(
            Error::make_const(ErrorKind { ErrorKind::InvalidData }, "radio resume exceeds 64 KiB"));

    auto input = rstd_try(rstd::fs::File::open(file));
    auto bytes = Vec<u8>::make();
    // Read one extra byte so the limit holds even if the file grows after the metadata check.
    bytes.resize(max_file_bytes + usize(1), u8());
    usize size {};
    while (size < bytes.len()) {
        auto [prefix, tail] = rstd::slice_::split_at_mut(bytes.as_mut_slice().as_mut_ref(), size);
        auto count          = input.read(tail);
        if (count.is_err()) {
            auto error = rstd::move(count).unwrap_err();
            if (error.kind().code == ErrorKind::Interrupted) continue;
            return Err(rstd::move(error));
        }
        if (*count == usize()) break;
        size += *count;
    }
    if (size > max_file_bytes)
        return Err(
            Error::make_const(ErrorKind { ErrorKind::InvalidData }, "radio resume exceeds 64 KiB"));
    bytes.truncate(size);
    return Ok(rstd::move(bytes));
}
} // namespace

auto RadioResume::load(ref<Path> file) -> Result<Option<RadioResume>, String> {
    auto bytes = read_resume_bytes(file);
    if (bytes.is_err()) {
        auto error = rstd::move(bytes).unwrap_err();
        if (error.kind().code == ErrorKind::NotFound) return Ok(None());
        return Err(rstd::format("cannot read radio resume '{}': {}", file, error));
    }
    auto input = rstd_try(rstd::str_::from_utf8(bytes->as_slice()),
                          rstd::format("cannot decode radio resume '{}': {}", file, _e));
    auto data  = rstd_try(rstd::json::decode_direct<RadioResumeFile>(input),
                          rstd::format("cannot decode radio resume '{}': {}", file, _e));
    if (data.version != resume_version)
        return Err(rstd::format("unsupported radio resume version {} in '{}'", data.version, file));
    RadioResume result { data.provider_id,
                         rstd::move(data.provider_session_key),
                         data.queue_id,
                         rstd::move(data.queue_native_id),
                         rstd::move(data.song_ids),
                         data.current_index,
                         data.position_ms,
                         rstd::move(data.checkpoint) };
    rstd_try(validate(result), rstd::format("invalid radio resume '{}': {}", file, _e));
    return Ok(Some(rstd::move(result)));
}

auto RadioResume::save(ref<Path> file) const -> Result<empty, String> {
    rstd_try(validate(*this), rstd::format("invalid radio resume '{}': {}", file, _e));
    auto key_size    = provider_session_key.len();
    auto native_size = queue_native_id.len();
    if (key_size > max_file_bytes || native_size > max_file_bytes - key_size ||
        checkpoint.len() > max_file_bytes - key_size - native_size)
        return Err(rstd::format("radio resume '{}' exceeds 64 KiB", file));

    auto output = rstd_try(rstd::json::encode(RadioResumeFile { resume_version,
                                                                provider_id,
                                                                provider_session_key.clone(),
                                                                queue_id,
                                                                queue_native_id.clone(),
                                                                song_ids.clone(),
                                                                current_index,
                                                                position_ms,
                                                                checkpoint.clone() }),
                           rstd::format("cannot encode radio resume '{}': {}", file, _e));
    if (output.len() > max_file_bytes)
        return Err(rstd::format("radio resume '{}' exceeds 64 KiB", file));
    if (auto parent = file.parent(); parent.is_some() && ! parent->as_os_str().is_empty())
        rstd_try(rstd::fs::create_dir_all(*parent),
                 rstd::format("cannot create radio resume directory '{}': {}", *parent, _e));
    rstd_try(rstd::fs::write_atomic(file, output.as_str().as_bytes()),
             rstd::format("cannot save radio resume '{}': {}", file, _e));
    return Ok(empty {});
}

auto RadioResume::clear(ref<Path> file) -> Result<empty, String> {
    auto removed = rstd::fs::remove_file(file);
    if (removed.is_err()) {
        auto error = rstd::move(removed).unwrap_err();
        if (error.kind().code != ErrorKind::NotFound)
            return Err(rstd::format("cannot clear radio resume '{}': {}", file, error));
    }
    return Ok(empty {});
}
} // namespace qcm::backend
