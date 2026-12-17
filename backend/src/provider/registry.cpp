module;
#include <rstd/macro.hpp>
module qcm.backend;
import :provider.registry;
import :provider.local;
import :provider.lua_plugin;
using namespace rstd::prelude;

namespace qcm::backend
{
auto ProviderRegistry::load_default() -> ProviderResult<ProviderRegistry> {
    ProviderRegistry registry;
    rstd_try(registry.register_provider(local_provider()));
    auto plugins = rstd_try(LuaProviderPlugin::load_default());
    for (auto& meta : plugins.metas_) {
        if (! registry.find(meta.type_name.as_str()))
            rstd_try(registry.register_provider(rstd::move(meta)));
    }
    return Ok(rstd::move(registry));
}
} // namespace qcm::backend
