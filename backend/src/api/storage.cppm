module;
#include <rstd/macro.hpp>
export module qcm.backend:api.storage;
export import :protocol.message;
export import rstd;
import :resource.model;
import qcm.protocol.wire;
using qcm::protocol::make_wire_box;
using namespace rstd::prelude;
using namespace rstd::literals;
using QcmMessage = p_qcm::p_msg::M_QcmMessage;

export namespace qcm::backend
{
auto storage_info_response(u64 database_size, const resource_cache::Usage& usage, i32 request_id)
    -> QcmMessage {
    auto bytes = [](u64 value) {
        return value > u64(i64::MAX.to_primitive()) ? i64::MAX : i64(value.to_primitive());
    };
    auto rsp                 = make_wire_box<p_qcm::p_msg::M_GetStorageInfoRsp>();
    rsp->f_media_size        = bytes(usage.audio);
    rsp->f_image_size        = bytes(usage.image);
    rsp->f_database_size     = bytes(database_size);
    rsp->f_media_limit_bytes = usage.maximum_bytes;
    return qcm_message(request_id, rstd::move(rsp));
}
} // namespace qcm::backend
