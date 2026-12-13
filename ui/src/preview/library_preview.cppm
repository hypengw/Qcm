export module qcm.vui_ui:preview.library_preview;
import :media.browse;
import :memory;
import :pages.library;
import :preview.library_tools;
import rstd;

using namespace rstd::prelude;
using rstd::rc::Rc;

namespace qcm::vui_ui::preview
{
namespace
{
auto normalized(ref<str> text) -> StoreString {
    auto value = StoreString::make_in(text, store_allocator());
    value.as_mut_str().make_ascii_lowercase();
    return value;
}

auto copy(const AlbumSummary& row) -> AlbumSummary {
    return { row.id.clone(), row.title.clone(), row.artist.clone(), row.track_count };
}

auto copy(const BrowseEntry& row) -> BrowseEntry { return row.clone(); }

template<class RowList>
auto project(Rc<const RowList> data, const LibraryCriteria& criteria) -> Rc<const RowList> {
    const auto filter = criteria.filter.as_str()->trim_ascii();
    if (! data ||
        (filter.is_empty() && criteria.sort == LibrarySort::Original && criteria.ascending))
        return data;

    struct Match {
        usize       index;
        StoreString name;
    };
    const auto         query = normalized(filter);
    const auto&        input = *data.get();
    StoreVector<Match> matches { store_allocator() };
    for (usize i; i < input.len(); ++i) {
        auto name = normalized(input[i].title.as_str());
        if (name.as_str().contains(query.as_str())) matches.push({ i, rstd::move(name) });
    }
    if (criteria.sort == LibrarySort::Name)
        rstd::slice_::sort_by(matches.as_mut_slice().as_mut_ref(),
                              [ascending = criteria.ascending](const Match& a, const Match& b) {
                                  return ascending ? a.name <=> b.name : b.name <=> a.name;
                              });

    auto output = make_store_rc<RowList>(store_allocator());
    output.get()->reserve(matches.len());
    const auto reverse = criteria.sort == LibrarySort::Original && ! criteria.ascending;
    for (usize i; i < matches.len(); ++i) {
        const auto match = reverse ? matches.len() - i - usize(1) : i;
        output.get()->push(copy(input[matches[match].index]));
    }
    return output.to_const();
}
} // namespace

export auto library_rows(AlbumLibraryData data, const LibraryCriteria& criteria)
    -> AlbumLibraryData {
    return project(rstd::move(data), criteria);
}

export auto library_rows(BrowseRows data, const LibraryCriteria& criteria) -> BrowseRows {
    return project(rstd::move(data), criteria);
}
} // namespace qcm::vui_ui::preview
