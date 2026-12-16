module qcm.backend:api.file_lease_http;
import :api.http;
import liserveto;
import rstd;
using namespace rstd::literals;

namespace qcm::backend
{
inline constexpr auto file_lease_prefix = "/resource-file-leases/"_str;
auto                  file_lease_endpoint(rstd::rc::Rc<QcmService> service) -> liserveto::Endpoint;
} // namespace qcm::backend
