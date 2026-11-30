export module qcm.protocol.wire;
export import proto.p_message;
import rstd;
using namespace rstd::literals;

export namespace qcm::protocol
{
namespace wire = ::p_qcm::p_msg;

template<typename T>
using WireBox = rstd::prelude::Box<T, rstd::alloc::SharedAllocator>;

template<typename T>
using WireVector = rstd::prelude::Vec<T, rstd::alloc::SharedAllocator>;

template<typename T, typename... Args>
auto make_wire_box(Args&&... args) -> WireBox<T> {
    return WireBox<T>::make_in({}, rstd::forward<Args>(args)...);
}

inline auto make_wire_text(rstd::ref<rstd::str> value) -> rstd::string::SmallStr {
    return rstd::string::SmallStr::make_in(value, rstd::alloc::SharedAllocator {});
}

inline auto make_wire_text(const rstd::prelude::Option<rstd::string::String>& value)
    -> rstd::prelude::Option<rstd::string::SmallStr> {
    if (! value) return rstd::prelude::None();
    return rstd::prelude::Some(make_wire_text((*value).as_str()));
}

template<typename T>
auto make_wire_values(rstd::slice<T> values) -> WireVector<T> {
    auto result = WireVector<T>::with_capacity_in(values.len(), {});
    result.extend_from_slice(values);
    return result;
}

inline auto make_wire_texts(rstd::slice<rstd::string::String> values)
    -> WireVector<rstd::string::SmallStr> {
    auto result = WireVector<rstd::string::SmallStr>::with_capacity_in(values.len(), {});
    for (const auto& value : values) result.push(make_wire_text(value.as_str()));
    return result;
}

inline auto copy_wire_texts(rstd::slice<rstd::string::SmallStr> values)
    -> rstd::prelude::Vec<rstd::string::String> {
    auto result = rstd::prelude::Vec<rstd::string::String>::with_capacity(values.len());
    for (const auto& value : values) result.push(rstd::string::String::make(value.as_str()));
    return result;
}

inline constexpr rstd::prelude::u32 version { 3 };
inline constexpr auto image_cache_partition_header = "qcm-image-cache-partition"_str;

template<typename T>
auto encode_bytes_in(const T&                    value,
                     rstd::alloc::SharedAllocator allocator,
                     rstd::prelude::usize         limit = rstd::prelude::usize(64 * 1024 * 1024))
    -> rstd::Result<rstd::bytes::Bytes, liproto::Error> {
    auto encoded = liproto::encode_to_vec_in(value, rstd::move(allocator), limit);
    if (encoded.is_err()) return rstd::Err(encoded.unwrap_err());
    return rstd::Ok(rstd::bytes::Bytes::from_vec(rstd::move(encoded).unwrap()));
}
} // namespace qcm::protocol
