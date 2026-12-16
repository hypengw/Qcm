export module qcm.backend:resource.download_key;
export import rstd;
using namespace rstd::prelude;

export namespace qcm::backend::resource_cache
{
struct [[pmacro::derive("rstd::PartialEq", "rstd::Eq", "rstd::Hash")]] DownloadKey {
    i64 version {};
    u64 start {};
    u64 end {};
};
} // namespace qcm::backend::resource_cache
