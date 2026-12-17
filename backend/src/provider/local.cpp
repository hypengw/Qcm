module;
#include <rstd/macro.hpp>
module qcm.backend;
import :provider.local;
import :provider.registry;
import :local.library;
import :local.scan;
import :db.local;
import :db.database;
import qcm.protocol.local;
import rstd;
using rstd::async::coro;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::backend
{
namespace
{
class LocalProvider final : public Provider {
    ProviderCommonData             common_;
    ProviderGeneration             generation_;
    CookieSession                  session_;
    Option<sqlito::ExecutorHandle> db_;
    Option<String>                 key_;
    Vec<String>                    roots_;

    auto source(String native) -> coro<ProviderResult<local::Source>> {
        if (! db_ || ! common_.id() || ! session_epoch()) co_return Err(ProviderError::NotAuth());
        auto generation = generation_check();
        auto result     = rstd_co_try(co_await database_run(
            db_->clone(),
            [id = *common_.id(), native = rstd::move(native)](sqlito::Connection& db) {
                return local::lookup(db, id, native.as_str());
            }));
        if (! generation.is_current()) co_return Err(ProviderError::NotAuth());
        if (result) {
            for (const auto& root : roots_)
                if (root == result->audio.root) co_return Ok(rstd::move(*result));
        }
        co_return Err(ProviderError::NotFound());
    }

public:
    LocalProvider(ProviderOptions options, CookieSession session)
        : common_(rstd::move(options.type_name), rstd::move(options.name),
                  rstd::move(options.base_url), rstd::move(options.settings), None(),
                  rstd::move(options.device_id), options.id),
          session_(rstd::move(session)) {}

    auto status_snapshot() const -> ProviderCommonSnapshot override {
        return common_.status_snapshot();
    }
    auto base_url() const -> String override { return String::make(common_.base_url()); }
    auto auth_method() const -> Option<AuthMethod> override { return None(); }
    auto settings() const -> SettingsSnapshot override { return common_.settings().clone(); }
    auto set_settings(SettingsSnapshot settings) -> ProviderResult<empty> override {
        common_.set_settings(rstd::move(settings));
        return Ok(empty {});
    }
    auto set_name(ref<str> name) -> ProviderResult<empty> override {
        common_.set_name(name);
        return Ok(empty {});
    }
    auto set_identity(i64 id, ref<str> name) -> ProviderResult<empty> override {
        common_.set_identity(id, name);
        return Ok(empty {});
    }
    auto set_auth_info(AuthInput input) -> ProviderResult<empty> override {
        if (input.method || db_) return Err(ProviderError::NotAuth());
        roots_.clear();
        common_.set_auth_info(rstd::move(input));
        return Ok(empty {});
    }
    auto auth_async(AuthInput input) -> coro<ProviderResult<AuthOutcome>> override {
        rstd_co_try(set_auth_info(rstd::move(input)));
        auto paths = qcm::protocol::decode_local_roots(common_.base_url());
        auto task  = rstd_co_try(rstd::async::spawn_blocking([paths = rstd::move(paths)] {
                                    return local::canonical_roots(paths);
                                 }),
                                 ProviderError::internal(rstd::move(_e)));
        auto resolved =
            rstd_co_try(co_await rstd::move(task),
                        ProviderError::internal("local directory access interrupted"_str));
        if (! resolved || resolved->is_empty())
            co_return Ok(AuthOutcome::Failed(String::make(qcm::protocol::invalid_local_roots)));
        if (! session_.active()) co_return Err(ProviderError::NotAuth());
        roots_ = rstd::move(*resolved);
        common_.set_auth_info(AuthInput { qcm::protocol::encode_local_roots(roots_), None() });
        co_return Ok(AuthOutcome::Ok());
    }
    auto save_cookie() -> ProviderResult<String> override { return Ok(String::make()); }
    auto load_cookie(ref<str>) -> ProviderResult<empty> override { return Ok(empty {}); }
    auto load_session(ref<str>) -> ProviderResult<empty> override {
        // A saved root may be temporarily unmounted. Only a scan updates availability.
        roots_ = qcm::protocol::decode_local_roots(common_.base_url());
        if (roots_.is_empty()) return Err(ProviderError::NotAuth());
        return Ok(empty {});
    }
    auto save_session() -> ProviderResult<String> override {
        if (! session_epoch()) return Err(ProviderError::NotAuth());
        return Ok(String::make());
    }
    auto set_session_store(sqlito::ExecutorHandle db, i64, String key) -> void override {
        db_  = Some(rstd::move(db));
        key_ = Some(rstd::move(key));
    }
    auto matches_session(i64 id, ref<str> key) const -> bool override {
        return session_.active() && common_.id() == Some(id) && key_ && *key_ == key;
    }
    auto session_key() const -> Option<String> override { return key_.clone(); }
    auto invalidate() -> void override {
        generation_.invalidate();
        session_.invalidate();
    }
    auto resource_cookie_session() const -> CookieSession override { return session_.clone(); }
    auto session_epoch() const -> Option<u64> override {
        return ! roots_.is_empty() && session_.active() ? Some(generation_.current()) : None();
    }
    auto lifecycle_epoch() const -> u64 override { return generation_.current(); }
    auto generation_check() const -> ProviderGenerationCheck override {
        return generation_.snapshot();
    }
    auto sync_async(ProviderContext context, Option<Item>) -> coro<ProviderResult<u32>> override {
        if (! session_epoch() || common_.id() != Some(context.provider_id))
            co_return Err(ProviderError::NotAuth());
        co_return co_await local::synchronize(
            rstd::move(context), generation_check(), roots_.clone());
    }
    auto prepare_resource_async(Resource resource, const lihttpto::Headers& headers)
        -> coro<ProviderResult<resource_cache::PreparedResource>> override {
        if (! common_.id()) co_return Err(ProviderError::NotAuth());
        const bool image = resource.is_Image();
        if (image && ! resource.as_Image().image_id) co_return Err(ProviderError::NotFound());
        auto native   = image ? rstd::move(*resource.as_Image().image_id)
                              : rstd::move(resource.as_Audio().item_id);
        auto identity = rstd_co_try(
            lihttpto::Url::parse(
                rstd::format("qcm-local:{}/{}/{}", *common_.id(), image ? "image" : "audio", native)
                    .as_str()),
            ProviderError::external(rstd::move(_e)));
        auto media = rstd_co_try(co_await source(rstd::move(native)));
        co_return local::prepare(rstd::move(media),
                                 image,
                                 rstd::move(identity),
                                 headers,
                                 resource_cookie_session(),
                                 generation_check());
    }
    auto subtitle_async(String native) -> coro<ProviderResult<SubtitleData>> override {
        auto media = rstd_co_try(co_await source(rstd::move(native)));
        if (! media.lyrics) co_return Ok(SubtitleData {});
        co_return co_await local::subtitle(rstd::move(*media.lyrics));
    }
    auto favorite_async(ProviderContext context, String, ItemType, bool)
        -> coro<ProviderResult<empty>> override {
        if (! session_epoch() || ! context.is_writable()) co_return Err(ProviderError::NotAuth());
        co_return Ok(empty {});
    }
};
} // namespace

auto local_provider() -> ProviderMetaInfo {
    ProviderMetaInfo meta;
    meta.type_name = String::make(qcm::protocol::local_provider_type);
    meta.svg =
        R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path d="M10 4H4a2 2 0 0 0-2 2v12a2 2 0 0 0 2 2h16a2 2 0 0 0 2-2V8a2 2 0 0 0-2-2h-8zm4 4h4v3h-3v4a3 3 0 1 1-2-2.83V8z" fill-rule="evenodd"/></svg>)"_Str;
    meta.sync.sync_on_update = true;
    meta.creator =
        ProviderFactory::make([](ProviderOptions options) -> ProviderResult<ProviderHandle> {
            auto session = rstd_try(CookieSession::make(), ProviderError::request);
            return Ok(ProviderHandle(new LocalProvider(rstd::move(options), rstd::move(session))));
        });
    return meta;
}
} // namespace qcm::backend
