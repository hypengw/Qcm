module;
#include <rstd/macro.hpp>

export module qcm.vui_ui:debug.framing;
import rstd;
import rstd.json;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::vui_ui::debug
{
namespace
{
namespace json = rstd::json;
namespace io   = rstd::io;
using rstd::async::coro;
using rstd::bytes::Bytes;
using rstd::bytes::BytesMut;
using rstd::net::TcpStream;

constexpr usize header_limit { 16 * 1024 };
constexpr usize body_limit { 64 * 1024 * 1024 };
constexpr usize header_chunk_size { 4096 };
constexpr usize body_chunk_size { 65536 };
constexpr auto  body_bytes_key = "body_bytes"_str;
} // namespace

export struct Frame {
    json::Value header;
    Bytes       body;
};

export class FrameReader {
    Bytes pending_;

    auto read_header(const TcpStream& stream) -> coro<io::Result<Option<json::Value>>>;
    auto read_body(const TcpStream& stream, usize length) -> coro<io::Result<Bytes>>;

public:
    auto read(const TcpStream& stream) -> coro<io::Result<Option<Frame>>>;
};

auto FrameReader::read_header(const TcpStream& stream) -> coro<io::Result<Option<json::Value>>> {
    BytesMut header;
    while (true) {
        if (pending_.is_empty()) {
            const auto capacity = header_limit + usize(1) - header.len();
            pending_ =
                rstd_co_try(co_await stream.recv(rstd::cmp::min(header_chunk_size, capacity)));
            if (pending_.is_empty()) {
                if (header.is_empty()) co_return Ok(None());
                co_return Err(io::Error::make_const({ io::ErrorKind::UnexpectedEof },
                                                    "incomplete debug frame header"));
            }
        }

        const auto bytes = pending_.as_slice();
        usize      prefix {};
        while (prefix < bytes.len() && bytes[prefix] != u8('\n')) ++prefix;
        if (header.len() + prefix > header_limit)
            co_return Err(io::Error::make_const({ io::ErrorKind::InvalidData },
                                                "debug frame header exceeds the size limit"));

        header.put_slice(bytes.subslice(usize(), prefix));
        if (prefix == bytes.len()) {
            pending_ = {};
            continue;
        }

        pending_.advance(prefix + usize(1));
        auto parsed = json::from_slice(header.as_slice(), { .reject_duplicate_keys = true });
        if (parsed.is_err() || ! parsed->is_object())
            co_return Err(io::Error::make_const({ io::ErrorKind::InvalidData },
                                                "invalid JSON object in debug frame header"));
        co_return Ok(Some(rstd::move(parsed).unwrap()));
    }
}

auto FrameReader::read_body(const TcpStream& stream, usize length) -> coro<io::Result<Bytes>> {
    if (length == usize()) co_return Ok(Bytes {});
    if (length <= pending_.len()) co_return Ok(pending_.split_to(length));

    BytesMut body;
    body.put_slice(pending_.as_slice());
    pending_ = {};
    while (body.len() < length) {
        const auto size  = rstd::cmp::min(body_chunk_size, length - body.len());
        auto       chunk = rstd_co_try(co_await stream.recv(size));
        if (chunk.is_empty())
            co_return Err(io::Error::make_const({ io::ErrorKind::UnexpectedEof },
                                                "incomplete debug frame body"));
        body.put_slice(chunk.as_slice());
    }
    co_return Ok(body.freeze());
}

auto FrameReader::read(const TcpStream& stream) -> coro<io::Result<Option<Frame>>> {
    auto header = rstd_co_try(co_await read_header(stream));
    if (header.is_none()) co_return Ok(None());

    usize length {};
    if (auto field = header->get(body_bytes_key); field.is_some()) {
        const auto value = (*field)->as_u64();
        if (value.is_none() || *value > rstd::as_cast<u64>(body_limit))
            co_return Err(io::Error::make_const({ io::ErrorKind::InvalidData },
                                                "invalid body_bytes in debug frame header"));
        length = rstd::as_cast<usize>(*value);
    }

    auto body = rstd_co_try(co_await read_body(stream, length));
    co_return Ok(Some(Frame { rstd::move(header).unwrap(), rstd::move(body) }));
}

export auto write_frame(const TcpStream& stream, Frame frame) -> coro<io::Result<empty>> {
    auto object = frame.header.as_object_mut();
    if (object.is_none())
        co_return Err(io::Error::make_const({ io::ErrorKind::InvalidInput },
                                            "debug frame header must be a JSON object"));

    const auto length = frame.body.len();
    if (length > body_limit)
        co_return Err(io::Error::make_const({ io::ErrorKind::InvalidInput },
                                            "debug frame body exceeds the size limit"));

    if (length == usize())
        (*object)->remove(body_bytes_key);
    else
        (*object)->insert(String::make(body_bytes_key),
                          json::Value::Number(json::Number::from_u64(rstd::as_cast<u64>(length))));

    auto header = json::to_string(frame.header);
    if (header.len() > header_limit)
        co_return Err(io::Error::make_const({ io::ErrorKind::InvalidInput },
                                            "debug frame header exceeds the size limit"));

    header.push(U'\n');
    rstd_co_try(co_await stream.send_all(Bytes::from_vec(rstd::move(header).into_bytes())));
    if (length != usize()) {
        rstd_co_try(co_await stream.send_all(rstd::move(frame.body)));
    }
    co_return Ok(empty {});
}
} // namespace qcm::vui_ui::debug
