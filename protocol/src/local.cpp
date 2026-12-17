module qcm.protocol.local;
import rstd;
import rstd.json;
using namespace rstd::prelude;

namespace qcm::protocol
{
auto encode_local_roots(const Vec<String>& roots) -> String {
    return rstd::json::encode(roots).unwrap_or(String::make());
}
auto decode_local_roots(ref<str> value) -> Vec<String> {
    return rstd::json::decode<Vec<String>>(value).unwrap_or(Vec<String> {});
}
} // namespace qcm::protocol
