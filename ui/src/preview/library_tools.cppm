export module qcm.vui_ui:preview.library_tools;
import rstd;
import vui.compose;

using namespace rstd::prelude;

namespace cx = vui::compose;

export namespace qcm::vui_ui
{
enum class LibrarySort
{
    Original,
    Name
};

struct LibraryCriteria {
    LibrarySort sort { LibrarySort::Original };
    bool        ascending { true };
    String      filter;

    LibraryCriteria() = default;
    LibraryCriteria(const LibraryCriteria& other)
        : sort(other.sort), ascending(other.ascending), filter(other.filter.clone()) {}
    LibraryCriteria(LibraryCriteria&&) = default;
    auto operator=(LibraryCriteria other) -> LibraryCriteria& {
        sort      = other.sort;
        ascending = other.ascending;
        filter    = rstd::move(other.filter);
        return *this;
    }
    friend auto operator==(const LibraryCriteria&, const LibraryCriteria&) -> bool = default;
};

using ChangeLibraryCriteria = cx::Action<void(LibraryCriteria)>;
} // namespace qcm::vui_ui

export namespace qcm::vui_ui
{
[[vui::compose]]
auto library_tools(const LibraryCriteria& criteria, ChangeLibraryCriteria change,
                   cx::Modifier modifier, cx::ContentFor<cx::Element> body) -> cx::Element;
} // namespace qcm::vui_ui
