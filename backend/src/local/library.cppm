export module qcm.backend:local.library;
import :provider.interface;
import :local.types;
using namespace rstd::prelude;
using rstd::async::coro;

export namespace qcm::backend::local
{
auto synchronize(ProviderContext context, ProviderGenerationCheck generation, Vec<String> roots)
    -> coro<ProviderResult<u32>>;
auto prepare(Source source, bool image, lihttpto::Url identity, const lihttpto::Headers& headers,
             CookieSession session, ProviderGenerationCheck generation)
    -> ProviderResult<resource_cache::PreparedResource>;
auto subtitle(Entry lyrics) -> coro<ProviderResult<SubtitleData>>;
} // namespace qcm::backend::local
