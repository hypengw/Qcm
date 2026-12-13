export module qcm.backend:api.provider_status;
export import :event;
export import :model.library;
export import :provider.runtime;
import :protocol.message;
import :protocol.provider;
import :convert;
import licrypto;
import qcm.protocol.wire;
using qcm::protocol::make_wire_box;
using qcm::protocol::make_wire_text;
using qcm::protocol::WireBox;
using rstd::collections::BTreeMap;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::backend
{
namespace
{
auto image_cache_partition(ref<str> profile, slice<ProviderStatusSnapshot> snapshots) -> String {
    if (profile.is_empty() || snapshots.is_empty()) return {};
    BTreeMap<i64, const ProviderStatusSnapshot*> ordered;
    for (const auto& snapshot : snapshots) {
        if (! snapshot.session_key || snapshot.session_key->is_empty()) return {};
        ordered.insert(snapshot.check.provider_id, &snapshot);
    }
    auto input = rstd::format("qcm-image-cache-v1:{}:{}", profile.as_bytes().len(), profile);
    for (auto value : ordered.values()) {
        const auto* snapshot = *value;
        const auto  key      = snapshot->session_key->as_str();
        input.push_str(rstd::format("\n{}:{}:{}:{}",
                                    snapshot->check.provider_id,
                                    snapshot->settings_revision,
                                    key.as_bytes().len(),
                                    key)
                           .as_str());
    }
    return licrypto::sha256_hex(input.as_str().as_bytes()).unwrap_or(String {});
}
} // namespace
} // namespace qcm::backend

export namespace qcm::backend
{
struct ProviderSyncStatus {
    i64 provider_id {};
    i32 state {}, albums {}, artists {}, songs {};
};

auto provider_status_response(Vec<ProviderStatusSnapshot> snapshots, Vec<Library> libraries,
                              slice<ProviderSyncStatus> sync_statuses, ref<str> profile)
    -> QcmMessage {
    auto rsp = make_wire_box<p_qcm::p_msg::M_ProviderStatusMsg>();
    rsp->f_image_cache_partition =
        make_wire_text(image_cache_partition(profile, snapshots.as_slice()));
    BTreeMap<i64, Vec<Library>> grouped_libraries;
    for (auto& library : libraries) {
        auto provider_id = library.provider_id;
        if (auto group = grouped_libraries.get_mut(provider_id)) {
            (*group)->push(rstd::move(library));
        } else {
            Vec<Library> values;
            values.push(rstd::move(library));
            grouped_libraries.insert(provider_id, rstd::move(values));
        }
    }
    for (auto& entry : snapshots) {
        auto provider_id    = entry.check.provider_id;
        auto status         = make_wire_box<p_qcm::p_msg::p_model::M_ProviderStatus>();
        auto id             = make_wire_box<p_qcm::p_msg::p_id::M_ProviderId>();
        id->f_value         = provider_id;
        status->f_id        = Some(rstd::move(id));
        status->f_name      = make_wire_text(entry.common.name);
        status->f_type_name = make_wire_text(entry.common.type_name);
        auto sync           = make_wire_box<p_qcm::p_msg::p_model::M_ProviderSyncStatus>();
        auto sync_id        = make_wire_box<p_qcm::p_msg::p_id::M_ProviderId>();
        sync_id->f_value    = provider_id;
        sync->f_id          = Some(rstd::move(sync_id));
        for (const auto& current : sync_statuses) {
            if (current.provider_id != provider_id) continue;
            sync->f_state  = current.state;
            sync->f_album  = current.albums;
            sync->f_artist = current.artists;
            sync->f_song   = current.songs;
            break;
        }
        status->f_sync_status = Some(rstd::move(sync));
        status->f_auth_info   = Some(
            rstd::into<WireBox<p_qcm::p_msg::p_model::M_AuthInfo>>(rstd::move(entry.common.auth)));
        status->f_epoch = entry.check.epoch;
        if (auto group = grouped_libraries.remove(provider_id))
            for (auto& library : *group)
                status->f_libraries.push(
                    rstd::into<WireBox<p_qcm::p_msg::p_model::M_Library>>(rstd::move(library)));
        rsp->f_statuses.push(rstd::move(status));
    }
    rsp->f_full = true;
    return qcm_message(i32(), rstd::move(rsp));
}
} // namespace qcm::backend
