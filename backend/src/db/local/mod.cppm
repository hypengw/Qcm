export module qcm.backend:db.local;
export import :local.types;
export import :db.error.write;
using namespace rstd::prelude;

export namespace qcm::backend::local
{
auto load_index(sqlito::Connection& db, i64 provider) -> Result<Index, sqlito::Error>;
auto apply_scan(sqlito::Transaction& tx, i64 provider, const Scan& scan) -> DbWriteResult<u32>;
auto lookup(sqlito::Connection& db, i64 provider, ref<str> native)
    -> Result<Option<Source>, sqlito::Error>;
} // namespace qcm::backend::local
