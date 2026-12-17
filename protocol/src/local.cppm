export module qcm.protocol.local;
import rstd;
using namespace rstd::prelude;
using namespace rstd::literals;

export namespace qcm::protocol
{
inline constexpr auto local_provider_type = "local"_str;
inline constexpr auto invalid_local_roots = "Select accessible, non-overlapping music folders"_str;
auto                  encode_local_roots(const Vec<String>& roots) -> String;
auto                  decode_local_roots(ref<str> value) -> Vec<String>;
} // namespace qcm::protocol
