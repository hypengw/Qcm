module;
#include <rstd/macro.hpp>
export module qcm.backend:db.size;
export import rstd;
export import sqlito;
using namespace rstd::prelude;
using namespace rstd::literals;

export namespace qcm::backend
{
auto pragma_integer(sqlito::Connection& db, ref<str> sql) -> Result<i64, sqlito::Error> {
    auto statement = rstd_try(db.prepare(sql));
    if (rstd_try(statement.step()) == sqlito::Step::Row) {
        auto value = rstd_try(statement.integer(usize()));
        if (value.is_some() && *value >= i64()) return Ok(*value);
    }
    return Err(sqlito::Error::from(sqlito::ErrorKind::Range, 0, rstd::format("invalid {}", sql)));
}
auto sqlite_disk_bytes(sqlito::Connection& db) -> Result<i64, sqlito::Error> {
    auto pages = rstd_try(pragma_integer(db, "PRAGMA page_count"_str));
    auto size  = rstd_try(pragma_integer(db, "PRAGMA page_size"_str));
    return Ok(pages * size);
}
} // namespace qcm::backend
