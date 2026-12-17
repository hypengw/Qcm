export module qcm.backend:local.scan;
export import :local.types;
using namespace rstd::prelude;

export namespace qcm::backend::local
{
struct CoverArt {
    Vec<u8> bytes;
    String  mime;
};

auto canonical_roots(const Vec<String>& roots) -> Option<Vec<String>>;
auto validate_roots(const Vec<String>& roots) -> bool;
auto mime_type(ref<str> path) -> ref<str>;
auto scan(const Vec<String>& roots, const Index& previous, bool (*cancelled)(void*) = nullptr,
          void* context = nullptr) -> Scan;
auto open_file(const Entry& entry) -> Option<rstd::fs::File>;
auto embedded_art(const Entry& entry) -> Option<CoverArt>;
} // namespace qcm::backend::local

namespace qcm::backend::local::media
{
struct Cancel {
    bool (*cancelled)(void*) {};
    void* context {};

    auto operator()() const -> bool { return cancelled && cancelled(context); }
};
auto probe(rstd::fs::File&, i64, Cancel) -> Option<Metadata>;
} // namespace qcm::backend::local::media
