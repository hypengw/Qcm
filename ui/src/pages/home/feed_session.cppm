export module qcm.vui_ui:pages.home.feed_session;
import :backend.entities;
import :backend.home;
import :backend.playback;
import :memory;
import :pages.home.recommendations;
import qcm.protocol.wire;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;
namespace wire = qcm::protocol::wire;

namespace qcm::vui_ui
{
namespace
{
using Type    = wire::E_MessageType;
using Payload = wire::M_QcmMessage::C_o_payload;

struct HomeProviderStamp {
    i64         id;
    u64         epoch;
    friend auto operator==(const HomeProviderStamp&, const HomeProviderStamp&) -> bool = default;
};

struct HomeRadioRequest {
    HomeRadioState view;
    i32            probe {}, playback {};
    bool           probed {};
};

auto queue_current_cover(const PlaybackQueueData& queue) -> Option<MediaKey> {
    const auto* entry = queue.indexed_entry();
    if (! entry) return None();
    return Some(MediaKey { MediaKind::Song, entry->song_id });
}
} // namespace

export class HomeFeedSession {
    StoreVector<HomeProviderStamp> providers_ { store_allocator() };
    StoreVector<HomeRadioRequest>  radios_ { store_allocator() };
    HomeCards                      cards_;
    BrowseRows                     mixes_;
    SmallStr                       feed_error_, mix_error_, radio_error_;
    HomeRadioError                 local_radio_error_ {};
    i32                            feed_request_ {}, mixes_request_ {};

    auto find(i64 id) -> HomeRadioRequest* {
        for (usize i; i < radios_.len(); ++i)
            if (radios_[i].view.definition && radios_[i].view.definition->id == id)
                return &radios_[i];
        return nullptr;
    }

    auto known(i64 provider, u64 epoch) const -> bool {
        for (const auto& entry : providers_.as_slice())
            if (entry == HomeProviderStamp { provider, epoch }) return true;
        return false;
    }

    void accept_feed(const wire::M_QcmMessage& message) {
        feed_request_ = {};
        feed_error_   = {};
        auto result   = project_home_recommendations(message);
        if (result.is_err()) {
            feed_error_ = store_text(rstd::move(result).unwrap_err().as_str());
            return;
        }
        auto                          cards = make_store_rc<HomeCardList>(store_allocator());
        StoreVector<HomeRadioRequest> radios { store_allocator() };
        auto                          error = StoreString::make_in(store_allocator());
        for (auto& provider : *result) {
            if (! known(provider.id, provider.epoch)) {
                bool listed = false;
                for (const auto& item : providers_.as_slice())
                    if (item.id == provider.id) listed = true;
                if (! listed || provider.epoch != u64() || provider.error.is_empty()) continue;
            }
            if (! provider.error.is_empty()) {
                if (! error.is_empty()) error.push_str("\n"_str);
                error.push_str(provider.error.as_str());
                continue;
            }
            for (const auto& note : provider.diagnostics.as_slice())
                rstd::io::eprintln("Qcm home provider {}: {}", provider.id, note.as_str());
            for (auto& card : provider.for_you) cards.get()->push(rstd::move(card));
            auto add_radio = [&](const Rc<const HomeRadio>& definition, bool listed) {
                for (usize i; i < radios.len(); ++i)
                    if (radios[i].view.definition->id == definition->id) return;
                HomeRadioRequest entry;
                if (auto* old = find(definition->id))
                    entry = rstd::move(*old);
                else
                    entry.view.values = home_default_radio_values(*definition);
                entry.view.definition = definition;
                entry.view.listed     = listed;
                radios.push(rstd::move(entry));
            };
            for (const auto& definition : provider.radios.as_slice()) add_radio(definition, true);
            for (const auto& definition : provider.for_you_radios.as_slice())
                add_radio(definition, false);
        }
        radios_     = rstd::move(radios);
        cards_      = cards.to_const();
        feed_error_ = store_text(error.as_str());
    }

public:
    auto update_providers(const wire::M_ProviderStatusMsg& status) -> bool {
        if (! status.f_full) return false;
        StoreVector<HomeProviderStamp> next { store_allocator() };
        for (const auto& item : status.f_statuses.as_slice()) {
            if (! item->f_id || (*item->f_id)->f_value <= i64()) continue;
            next.push({ (*item->f_id)->f_value, item->f_epoch });
        }
        rstd::slice_::sort_by(next.as_mut_slice().as_mut_ref(), [](const auto& a, const auto& b) {
            return a.id <=> b.id;
        });
        if (next == providers_) return false;
        *this      = {};
        providers_ = rstd::move(next);
        return true;
    }

    void reload(auto send) {
        if (providers_.is_empty()) return;
        if (feed_request_ == i32()) {
            StoreVector<i64> ids { store_allocator() };
            for (const auto& entry : providers_.as_slice()) ids.push(i64(entry.id));
            feed_error_ = {};
            auto result = send(Type::v_GET_HOME_RECOMMENDATIONS_REQ,
                               home_recommendations_request(ids.as_slice()));
            if (result)
                feed_request_ = *result;
            else
                feed_error_ = store_text(rstd::move(result).unwrap_err().as_str());
        }
        if (mixes_request_ == i32()) {
            mix_error_  = {};
            auto result = send(Type::v_GET_REMOTE_MIXS_REQ, home_recommended_mixes_request());
            if (result)
                mixes_request_ = *result;
            else
                mix_error_ = store_text(rstd::move(result).unwrap_err().as_str());
        }
    }

    auto expects(i32 serial) const -> bool {
        if (serial == i32()) return false;
        if (serial == feed_request_ || serial == mixes_request_) return true;
        for (const auto& entry : radios_.as_slice())
            if (entry.probe == serial || entry.playback == serial) return true;
        return false;
    }

    void accept(const wire::M_QcmMessage& message, const BackendEntities& entities,
                vui::state::GraphUpdate& pending) {
        if (message.f_id == feed_request_) {
            accept_feed(message);
        } else if (message.f_id == mixes_request_) {
            mixes_request_ = {};
            auto result    = project_home_recommended_mixes(message, entities, pending);
            if (result)
                mixes_ = rstd::move(result).unwrap();
            else
                mix_error_ = store_text(rstd::move(result).unwrap_err().as_str());
        } else
            for (usize i; i < radios_.len(); ++i) {
                auto& entry = radios_[i];
                if (entry.probe == message.f_id) {
                    entry.probe        = {};
                    entry.view.loading = false;
                    entry.probed       = true;
                    auto result        = project_home_radio_preview(message);
                    if (result && ! entry.view.active) {
                        entry.view.cover       = rstd::move(result->cover);
                        entry.view.values      = rstd::move(result->values);
                        entry.view.description = Some(rstd::move(result->description));
                    } else if (result.is_err() && ! entry.view.active) {
                        rstd::io::eprintln("Qcm radio preview: {}", result.unwrap_err().as_str());
                    }
                    return;
                }
                if (entry.playback == message.f_id) {
                    entry.playback      = {};
                    entry.view.busy     = false;
                    const auto& payload = message.o_payload;
                    if (! payload || ! payload->is_rsp()) {
                        local_radio_error_ = HomeRadioError::InvalidResponse;
                    } else if (const auto& response = *payload->as_rsp();
                               response.f_code != i32(int(wire::E_ErrorCode::v_ERROR_CODE_OK))) {
                        if (response.f_message.is_empty())
                            local_radio_error_ = HomeRadioError::StartFailed;
                        else
                            radio_error_ = store_text(response.f_message.as_str());
                    }
                    return;
                }
            }
    }

    void update_queue(const PlaybackQueueData* queue) {
        for (usize i; i < radios_.len(); ++i) radios_[i].view.active = false;
        if (! queue || ! queue->is_radio()) return;
        if (auto* entry = find(queue->radio_id)) {
            entry->view.active      = true;
            entry->view.exhausted   = queue->exhausted;
            entry->view.values      = queue->radio_values;
            entry->view.cover       = queue_current_cover(*queue);
            entry->view.description = queue->radio_description.clone();
            entry->view.loading     = false;
            entry->probe            = {};
            entry->probed           = true;
        }
    }

    void request_previews(auto send) {
        for (usize i; i < radios_.len(); ++i) {
            auto& entry = radios_[i];
            if (entry.view.active || entry.probed || entry.probe != i32()) continue;
            auto result =
                send(Type::v_GET_RADIO_PREVIEW_REQ,
                     home_radio_preview_request(entry.view.definition->id, entry.view.values));
            if (result) {
                entry.probe        = *result;
                entry.view.loading = true;
            }
        }
    }

    void play_radio(i64 id, HomeRadioReason reason, ref<str> key, ref<str> value, u64 revision,
                    auto send) {
        auto* entry = find(id);
        if (! entry ||
            (reason == HomeRadioReason::Restart && ! entry->view.definition->can_restart))
            return;
        for (const auto& radio : radios_.as_slice())
            if (radio.playback != i32()) return;
        auto values = entry->view.values;
        if (reason == HomeRadioReason::Reconfigure) {
            bool allowed = false;
            for (const auto& field : entry->view.definition->fields.as_slice()) {
                if (field.key.as_str() != key) continue;
                for (const auto& option : field.options.as_slice())
                    if (option.value.as_str() == value) allowed = true;
            }
            if (! allowed) return;
            HomeRadioValueList changed { store_allocator() };
            if (values)
                for (const auto& current : values->as_slice())
                    if (current.key.as_str() != key)
                        changed.push({ current.key.clone(), current.value.clone() });
            changed.push({ store_text(key), store_text(value) });
            values = make_store_rc<HomeRadioValueList>(rstd::move(changed)).to_const();
        }
        radio_error_       = {};
        local_radio_error_ = {};
        auto request =
            home_radio_queue_request(id, entry->view.definition->name.as_str(), values, reason);
        request.f_expected_revision = revision;
        auto result = send(Type::v_PLAYER_QUEUE_REQ,
                           Payload::make_player_queue_req(
                               make_wire_box<wire::M_PlayerQueueReq>(rstd::move(request))));
        if (result) {
            entry->playback  = *result;
            entry->view.busy = true;
        } else {
            radio_error_ = store_text(rstd::move(result).unwrap_err().as_str());
        }
    }

    auto snapshot() const -> HomeRecommendations {
        auto radios = make_store_rc<HomeRadioStateList>(store_allocator());
        radios.get()->reserve(radios_.len());
        for (const auto& entry : radios_.as_slice()) radios.get()->push(HomeRadioState(entry.view));
        auto error = StoreString::make_in(store_allocator());
        for (const auto* message : { &feed_error_, &mix_error_, &radio_error_ }) {
            if (message->is_empty()) continue;
            if (! error.is_empty()) error.push_str("\n"_str);
            error.push_str(message->as_str());
        }
        return { .for_you     = cards_,
                 .radios      = radios.to_const(),
                 .recommended = mixes_,
                 .error =
                     error.is_empty() ? Rc<const SmallStr>() : share_store_text(error.as_str()),
                 .loading            = feed_request_ != i32() || mixes_request_ != i32(),
                 .provider_available = ! providers_.is_empty(),
                 .radio_error        = local_radio_error_ };
    }
};
} // namespace qcm::vui_ui
