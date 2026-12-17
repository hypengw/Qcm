export module qcm.backend:db.local.write;
export import :db.local.sql;
export import :db.sync_batch;
using namespace rstd::prelude;
using rstd::collections::HashSet;

export namespace qcm::backend::local::detail
{
struct LibraryWriter {
    sqlito::Transaction& tx;
    i64                  provider;
    i64                  library;
    HashSet<i64>         updated;
    Vec<i64>             created;

    auto song(i64 root, const File& file, Option<i64> previous) -> DbWriteResult<i64>;
    auto finalize() -> DbWriteResult<empty>;

private:
    auto create(ItemType type) -> DbWriteResult<i64>;
    auto identify(ItemType type, ref<str> mbid, ref<str> fallback) -> DbWriteResult<i64>;
    auto album(i64 root, const File& file) -> DbWriteResult<Option<i64>>;
    auto artists(i64 id, bool album, slice<Artist> credits) -> DbWriteResult<empty>;
    auto images() -> DbWriteResult<empty>;
};
} // namespace qcm::backend::local::detail
