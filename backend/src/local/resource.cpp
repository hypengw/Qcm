module;
#include <rstd/macro.hpp>
module qcm.backend;
import :local.library;
import :local.scan;
import :provider.interface;
import :resource.policy;
import :resource.format;
import :memory;
import rstd;
using rstd::async::coro;
using rstd::bytes::Bytes;
using rstd::sync::Arc;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::backend::local
{
namespace
{
using namespace resource_cache;
struct FileBody {
    Arc<rstd::fs::File> file;
    Range               range;

    auto next() -> coro<Result<Option<Bytes>, Error>> {
        if (range.start == range.end) co_return Ok(None());
        const auto length = rstd::cmp::min(range.end - range.start, u64(128 * 1024));
        auto       task   = rstd_co_try(
            rstd::async::spawn_blocking(
                [input = file.clone(), offset = range.start, length]() -> Result<Bytes, Error> {
                    Vec<u8, rstd::alloc::SharedAllocator> bytes(
                        backend_memory_allocator(BackendMemoryKind::Resource));
                    bytes.resize(usize(length.to_primitive()), u8());
                    rstd_try(input->read_exact_at(bytes.as_mut_slice().as_mut_ref(), offset));
                    return Ok(Bytes::from_vec(rstd::move(bytes)));
                }),
            Error::state("cannot schedule local read"_str, rstd::move(_e)));
        auto result = rstd_co_try(co_await rstd::move(task), Error::invalidated());
        auto data   = rstd_co_try(rstd::move(result));
        if (range.start == range.end) co_return Err(Error::invalidated());
        range.start += length;
        co_return Ok(Some(rstd::move(data)));
    }
    void cancel() { range.start = range.end; }
    auto close() -> coro<empty> {
        cancel();
        co_return empty {};
    }
};

auto file_response(const Entry& entry, const lihttpto::Headers& request)
    -> ProviderResult<Response> {
    auto file = open_file(entry);
    if (! file) return Err(ProviderError::NotFound());
    lihttpto::Headers headers;
    (void)headers.set("content-type"_str, mime_type(entry.path.as_str()));
    (void)headers.set("accept-ranges"_str, "bytes"_str);
    (void)headers.set("cache-control"_str, "no-store"_str);
    const auto length   = u64(entry.size.to_primitive());
    auto       selected = select_range(request, length);
    if (! selected) {
        (void)headers.set("content-range"_str, rstd::format("bytes */{}", length).as_str());
        (void)headers.set("content-length"_str, "0"_str);
        return Ok(Response { i32(416), rstd::move(headers), {}, None() });
    }
    auto [range, partial] = *selected;
    (void)headers.set("content-length"_str, rstd::format("{}", range.end - range.start).as_str());
    if (partial)
        (void)headers.set(
            "content-range"_str,
            rstd::format("bytes {}-{}/{}", range.start, range.end - u64(1), length).as_str());
    auto body = resource_body(FileBody { Arc<rstd::fs::File>::make(rstd::move(*file)), range });
    return Ok(Response { i32(partial ? 206 : 200), rstd::move(headers), rstd::move(body), None() });
}

auto respond(const Source& source, bool image, const lihttpto::Headers& headers)
    -> ProviderResult<Response> {
    if (! image) return file_response(source.audio, headers);
    if (source.cover) {
        auto sidecar = file_response(*source.cover, headers);
        if (sidecar.is_ok() || ! source.embedded_cover) return sidecar;
    }
    if (! source.embedded_cover) return Err(ProviderError::NotFound());
    auto art = embedded_art(source.audio);
    if (! art) return Err(ProviderError::NotFound());
    Response response { i32(200), {}, {}, None() };
    (void)response.headers.set("content-type"_str, art->mime.as_str());
    (void)response.headers.set("cache-control"_str, "no-store"_str);
    rstd_try(response.set_body(Bytes::from_vec(rstd::move(art->bytes))),
             ProviderError::internal(rstd::move(_e)));
    return Ok(rstd::move(response));
}

auto fetch(Arc<Source> source, bool image, PreparedRequest request)
    -> coro<ProviderResult<Response>> {
    auto task =
        rstd_co_try(rstd::async::spawn_blocking(
                        [source = rstd::move(source), image, request = rstd::move(request)] {
                            return respond(*source, image, request.delivery_headers());
                        }),
                    ProviderError::internal(rstd::move(_e)));
    co_return rstd_co_try(co_await rstd::move(task),
                          ProviderError::internal("local file open interrupted"_str));
}

auto read_lyrics(const Entry& lyrics) -> ProviderResult<SubtitleData> {
    if (lyrics.size < i64() || lyrics.size > i64(4 * 1024 * 1024))
        return Err(ProviderError::ParseSubtitle("invalid local subtitle size"_Str));
    auto file = open_file(lyrics);
    if (! file) return Err(ProviderError::NotFound());
    Vec<u8> bytes;
    bytes.resize(usize(lyrics.size.to_primitive()), u8());
    rstd_try(file->read_exact_at(bytes.as_mut_slice().as_mut_ref(), u64()));
    auto text   = rstd_try(rstd::str_::from_utf8(bytes.as_slice()),
                           ProviderError::ParseSubtitle("subtitle must be valid UTF-8"_Str));
    auto parsed = parse_lrc(text.strip_prefix("\xEF\xBB\xBF"_str).unwrap_or(text));
    if (parsed.is_err())
        return Err(
            ProviderError::ParseSubtitle(rstd::format("{:?}", parsed.as_ref().unwrap_err())));
    return Ok(rstd::move(*parsed));
}
} // namespace

auto prepare(Source source, bool image, lihttpto::Url identity, const lihttpto::Headers& headers,
             CookieSession session, ProviderGenerationCheck generation)
    -> ProviderResult<resource_cache::PreparedResource> {
    auto request = rstd_try(PreparedRequest::direct(rstd::move(identity), headers));
    auto open    = PreparedResource::Fetch::make(
        [source = Arc<Source>::make(rstd::move(source)), image](PreparedRequest request, bool) {
            return fetch(source.clone(), image, rstd::move(request));
        });
    auto check = PreparedResource::Check::make([generation = rstd::move(generation)] {
        return generation.is_current();
    });
    return Ok(PreparedResource(
        rstd::move(request), rstd::move(open), rstd::move(session), None(), rstd::move(check)));
}

auto subtitle(Entry lyrics) -> coro<ProviderResult<SubtitleData>> {
    auto task = rstd_co_try(rstd::async::spawn_blocking([lyrics = rstd::move(lyrics)] {
                                return read_lyrics(lyrics);
                            }),
                            ProviderError::internal(rstd::move(_e)));
    co_return rstd_co_try(co_await rstd::move(task),
                          ProviderError::internal("local subtitle read interrupted"_str));
}
} // namespace qcm::backend::local
