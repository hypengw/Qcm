export module qcm.vui_ui:provider.status;
import :backend.provider_admin;
import :memory;
import qcm.protocol.wire;
import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::collections::HashMap;
using rstd::collections::HashSet;
using rstd::rc::make_rc;
using rstd::rc::Rc;
namespace wire = qcm::protocol::wire;

export namespace qcm::vui_ui
{
struct ProviderLibrary {
    i64    id {};
    String name;
    bool   active { true };
};

enum class ProviderSyncIssueKind
{
    None,
    NotAuthenticated,
    Network,
    Database,
    Io,
    Unknown,
    RequestFailed,
    ResponseFailed,
    Remote
};

struct ProviderSyncIssue {
    ProviderSyncIssueKind kind {};
    SmallStr              detail;

    auto is_empty() const -> bool { return kind == ProviderSyncIssueKind::None; }
    auto clone() const -> ProviderSyncIssue { return { kind, detail.clone() }; }
};

struct ProviderStatusRow {
    i64                  id {};
    String               name, type;
    ProviderAccount      account;
    bool                 syncing {}, sync_pending {};
    i32                  albums {}, artists {}, songs {};
    ProviderSyncIssue    error;
    Vec<ProviderLibrary> libraries;
};

using ProviderStatusSnapshot = Rc<const Vec<ProviderStatusRow>>;

class ProviderStatusSession {
    using SyncState   = wire::p_model::E_SyncState;
    using MessageType = wire::E_MessageType;
    using Payload     = wire::M_QcmMessage::C_o_payload;
    using Issue       = ProviderSyncIssueKind;

    struct Provider {
        ProviderStatusRow row;
        u64               epoch {};
        i32               pending {};
        bool              sync_observed {};
        ProviderSyncIssue request_error;
    };

    Vec<Provider>     providers_;
    Vec<i64>          disabled_libraries_;
    HashMap<i32, i64> pending_;
    bool              ready_ {};

    template<class Id>
    static auto id_value(const Option<WireBox<Id>>& id) -> i64 {
        return id ? (*id)->f_value : i64();
    }

    auto find(i64 id) -> Provider* {
        for (auto& provider : providers_)
            if (provider.row.id == id) return &provider;
        return nullptr;
    }

    auto library_active(i64 id) const -> bool {
        for (auto disabled : disabled_libraries_.as_slice())
            if (disabled == id) return false;
        return true;
    }

    static auto sync_error(SyncState state) -> Issue {
        switch (state) {
        case SyncState::v_SYNC_STATE_FINISHED:
        case SyncState::v_SYNC_STATE_SYNCING: return Issue::None;
        case SyncState::v_SYNC_STATE_NOT_AUTH: return Issue::NotAuthenticated;
        case SyncState::v_SYNC_STATE_NETWORK_ERROR: return Issue::Network;
        case SyncState::v_SYNC_STATE_DB_ERROR: return Issue::Database;
        case SyncState::v_SYNC_STATE_IO_ERROR: return Issue::Io;
        default: return Issue::Unknown;
        }
    }

    static void update_sync(Provider& provider, const wire::p_model::M_ProviderSyncStatus& status,
                            bool progress_push) {
        auto&      row     = provider.row;
        const auto state   = static_cast<SyncState>(status.f_state.to_primitive());
        const bool syncing = state == SyncState::v_SYNC_STATE_SYNCING;
        const auto error   = sync_error(state);
        // An unchanged full snapshot need not reflect the request in flight.
        if (progress_push || row.syncing != syncing || row.error.kind != error ||
            row.albums != status.f_album || row.artists != status.f_artist ||
            row.songs != status.f_song) {
            provider.sync_observed = true;
            provider.request_error = {};
        }
        row.syncing = syncing;
        row.albums  = status.f_album;
        row.artists = status.f_artist;
        row.songs   = status.f_song;
        row.error   = { error };
    }

    auto update_provider(const wire::p_model::M_ProviderStatus& status) -> i64 {
        const auto id = id_value(status.f_id);
        if (id <= i64()) return {};
        auto* provider = find(id);
        if (! provider) {
            providers_.push(Provider {});
            provider = &providers_[providers_.len() - usize(1)];
        } else if (provider->epoch != status.f_epoch) {
            *provider = {};
        }
        provider->epoch = status.f_epoch;
        auto& row       = provider->row;
        row.id          = id;
        row.name        = String::make(status.f_name.as_str());
        row.type        = String::make(status.f_type_name.as_str());
        row.account =
            status.f_auth_info ? provider_account(**status.f_auth_info) : ProviderAccount {};
        row.libraries.clear();
        for (const auto& library : status.f_libraries.as_slice()) {
            const auto library_id = id_value(library->f_library_id);
            if (library_id > i64())
                row.libraries.push({ library_id, String::make(library->f_name.as_str()) });
        }
        if (status.f_sync_status) {
            const auto& sync = **status.f_sync_status;
            if (! sync.f_id || id_value(sync.f_id) == id) update_sync(*provider, sync, false);
        }
        return id;
    }

    static auto response_error(const wire::M_QcmMessage& message) -> ProviderSyncIssue {
        const auto& payload = message.o_payload;
        if (payload && payload->is_sync_rsp()) return {};
        if (payload && payload->is_rsp()) {
            const auto& rsp = *payload->as_rsp();
            if (rsp.f_code != i32(int(wire::E_ErrorCode::v_ERROR_CODE_OK))) {
                if (! rsp.f_message.is_empty())
                    return { Issue::Remote, store_text(rsp.f_message.as_str()) };
                return { Issue::ResponseFailed,
                         store_text(rstd::format("Sync response code {}", rsp.f_code).as_str()) };
            }
        }
        return { Issue::ResponseFailed, store_text("Expected SyncRsp payload"_str) };
    }

public:
    void update(const wire::M_ProviderStatusMsg& message) {
        HashSet<i64> seen;
        for (const auto& status : message.f_statuses.as_slice()) {
            const auto id = update_provider(*status);
            if (message.f_full && id > i64()) (void)seen.insert(id);
        }
        if (! message.f_full) return;
        providers_.retain([&](const auto& provider) {
            return seen.contains(provider.row.id);
        });
        ready_ = true;
    }

    void update(const wire::M_ProviderSyncStatusMsg& message) {
        for (const auto& status : message.f_statuses.as_slice()) (void)update_provider(*status);
        if (! message.f_status) return;
        const auto& status = **message.f_status;
        if (auto* provider = find(id_value(status.f_id))) update_sync(*provider, status, true);
    }

    auto snapshot() const -> ProviderStatusSnapshot {
        Vec<ProviderStatusRow> rows;
        rows.reserve(providers_.len());
        for (const auto& provider : providers_.as_slice()) {
            const auto&       live     = provider.row;
            const bool        starting = provider.pending != i32() && ! provider.sync_observed;
            ProviderStatusRow row { .id           = live.id,
                                    .name         = live.name.clone(),
                                    .type         = live.type.clone(),
                                    .account      = live.account.clone(),
                                    .syncing      = live.syncing,
                                    .sync_pending = provider.pending != i32(),
                                    .albums       = live.albums,
                                    .artists      = live.artists,
                                    .songs        = live.songs };
            if (! starting)
                row.error =
                    (provider.request_error.is_empty() ? live.error : provider.request_error)
                        .clone();
            row.libraries.reserve(live.libraries.len());
            for (const auto& library : live.libraries.as_slice())
                row.libraries.push(
                    { library.id, library.name.clone(), library_active(library.id) });
            rows.push(rstd::move(row));
        }
        return make_rc<Vec<ProviderStatusRow>>(rstd::move(rows)).to_const();
    }

    void reset() {
        providers_.clear();
        pending_ = {};
        ready_   = false;
    }

    auto toggle_library(i64 id, bool active) -> bool {
        if (id <= i64() || library_active(id) == active) return false;
        for (const auto& provider : providers_.as_slice()) {
            for (const auto& library : provider.row.libraries.as_slice()) {
                if (library.id != id) continue;
                if (active) {
                    disabled_libraries_.retain([id](i64 disabled) {
                        return disabled != id;
                    });
                } else {
                    disabled_libraries_.push(i64(id));
                }
                return true;
            }
        }
        return false;
    }

    auto library_scope() const -> StoreVector<i64> {
        StoreVector<i64> scope { store_allocator() };
        auto seen = StoreSet<i64>::make_in(store_allocator());
        for (const auto& provider : providers_.as_slice())
            for (const auto& library : provider.row.libraries.as_slice())
                if (library_active(library.id) && seen.insert(library.id))
                    scope.push(i64(library.id));
        rstd::slice_::sort_by(scope.as_mut_slice().as_mut_ref(), [](i64 a, i64 b) {
            return a <=> b;
        });
        return scope;
    }

    auto request_sync(i64 id, auto&& send) -> bool {
        auto* provider = find(id);
        if (! provider || provider->row.syncing || provider->pending != i32()) return false;

        auto request           = make_wire_box<wire::M_SyncReq>();
        auto provider_id       = make_wire_box<wire::p_id::M_ProviderId>();
        provider_id->f_value   = id;
        request->f_provider_id = Some(rstd::move(provider_id));
        auto serial            = rstd::forward<decltype(send)>(send)(
            MessageType::v_SYNC_REQ, Payload::make_sync_req(rstd::move(request)));
        if (serial.is_err()) {
            auto detail = rstd::move(serial).unwrap_err();
            provider->request_error =
                detail.is_empty() ? ProviderSyncIssue {}
                                  : ProviderSyncIssue { Issue::RequestFailed,
                                                        store_text(detail.as_str()) };
        } else if (*serial == i32() || pending_.contains_key(*serial)) {
            provider->request_error = { Issue::RequestFailed,
                                        store_text("Invalid sync request serial"_str) };
        } else {
            provider->request_error = {};
            provider->pending       = *serial;
            provider->sync_observed = false;
            (void)pending_.insert(*serial, i64(id));
        }
        return true;
    }

    auto receive(const wire::M_QcmMessage& message) -> bool {
        auto id = pending_.remove(message.f_id);
        if (! id) return false;
        auto* provider = find(*id);
        if (! provider || provider->pending != message.f_id) return true;
        // Acknowledgements do not advance or roll back live progress.
        provider->pending = {};
        if (! provider->sync_observed) provider->request_error = response_error(message);
        return true;
    }

    auto ready() const -> bool { return ready_; }

    void disabled_libraries(Vec<i64> ids) {
        HashSet<i64> seen;
        ids.retain([&](i64 id) {
            return id > i64() && seen.insert(id);
        });
        disabled_libraries_ = rstd::move(ids);
    }

    auto disabled_libraries() const -> const Vec<i64>& { return disabled_libraries_; }
};
} // namespace qcm::vui_ui
