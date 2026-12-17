module;
#include <rstd/macro.hpp>
export module qcm.backend:db.local.sql;
export import :db.local;
export import liorm.sqlito;
using namespace rstd::prelude;
using namespace rstd::literals;

export namespace qcm::backend::local::detail
{
using liorm::sqlito::Reader;
template<class T>
using SqlResult = Result<T, sqlito::Error>;

template<class T, class... Rest>
auto bind(sqlito::Statement& stmt, usize slot, const T& value, const Rest&... rest)
    -> SqlResult<empty> {
    rstd_try(liorm::sqlito::Codec<T>::write(stmt, slot, value));
    if constexpr (sizeof...(rest) > 0) return bind(stmt, slot + usize(1), rest...);
    return Ok(empty {});
}
template<class Database, class... Args>
auto query(Database& db, ref<str> sql, const Args&... args) -> SqlResult<sqlito::Statement> {
    auto stmt = rstd_try(db.prepare(sql));
    if constexpr (sizeof...(args) > 0) rstd_try(bind(stmt, usize(1), args...));
    return Ok(rstd::move(stmt));
}
template<class... Args>
auto execute(sqlito::Transaction& tx, ref<str> sql, const Args&... args) -> SqlResult<empty> {
    auto stmt = rstd_try(query(tx, sql, args...));
    rstd_try(stmt.step());
    return Ok(empty {});
}
inline auto returning_id(sqlito::Statement stmt) -> DbWriteResult<i64> {
    if (rstd_try(stmt.step()) != sqlito::Step::Row)
        return Err(DbWriteError::Invalid(String::make("missing local database row"_str)));
    auto id = rstd_try(Reader(stmt).read<i64>(usize()));
    rstd_try(stmt.step());
    return Ok(id);
}
} // namespace qcm::backend::local::detail
