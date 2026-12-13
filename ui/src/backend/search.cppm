export module qcm.vui_ui:backend.search;
import :memory;
import :backend.entities;
import :media.browse;
import :pages.search;
import qcm.protocol.wire;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;
namespace wire = qcm::protocol::wire;

export namespace qcm::vui_ui
{
constexpr usize search_index(SearchCategory category) {
    switch (category) {
    case SearchCategory::Song: return usize(0);
    case SearchCategory::Album: return usize(1);
    case SearchCategory::Artist: return usize(2);
    }
    return usize(0);
}

constexpr i32 search_wire_type(SearchCategory category) {
    using Type = wire::E_SearchType;
    switch (category) {
    case SearchCategory::Song: return i32(static_cast<int>(Type::v_SEARCH_TYPE_SONG));
    case SearchCategory::Album: return i32(static_cast<int>(Type::v_SEARCH_TYPE_ALBUM));
    case SearchCategory::Artist: return i32(static_cast<int>(Type::v_SEARCH_TYPE_ARTIST));
    }
    return i32(static_cast<int>(Type::v_SEARCH_TYPE_SONG));
}

struct BackendSearchSnapshot {
    SearchCategory     category { SearchCategory::Song };
    BrowseRows         rows;
    Rc<const SmallStr> error;
    bool               loading {}, has_more {}, submitted {};
};

struct SearchPageItem {
    i64         id;
    BrowseEntry row;
};

struct BackendSearchPage {
    Vec<SearchPageItem> items;
    bool                has_more {};
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
auto album_subtitle(const auto& album, const BackendEntities::Read& entities) -> SmallStr {
    auto text = entities.artist_names(album.artists.value);
    if (const auto& time = album.publish_time.value; time && time->nanos >= i32()) {
        const auto published = rstd::time::OffsetDateTime::from_unix_time(
            time->seconds, u32(time->nanos.to_primitive()));
        if (published.is_ok() && published->date().year() > i32()) {
            auto combined = StoreString::make_in(text.as_str(), store_allocator());
            if (! text.is_empty()) combined.push_str(" \u2022 "_str);
            combined.push_str(rstd::format("{}", published->date().year()).as_str());
            return combined.to_small_str_in(store_allocator());
        }
    }
    return text;
}

template<class Page, class Project>
auto read_page(const Option<WireBox<Page>>& response, Project project)
    -> Result<BackendSearchPage, String> {
    if (! response || ! (*response)->f_ids) return Err("Search response is missing result IDs"_Str);
    BackendSearchPage page { .has_more = (*response)->f_has_more };
    for (auto id : (*(*response)->f_ids)->f_values.as_slice())
        if (auto row = project(id)) page.items.push({ id, rstd::move(row).unwrap() });
    return Ok(rstd::move(page));
}
} // namespace

export auto project_search_page(const wire::M_QcmMessage& message, SearchCategory category,
                                const BackendEntities& owner, vui::state::GraphUpdate& pending)
    -> Result<BackendSearchPage, String> {
    const auto& payload = message.o_payload;
    if (! payload || ! payload->is_search_rsp()) {
        if (payload && payload->is_rsp() && ! payload->as_rsp()->f_message.is_empty())
            return Err(String::make(payload->as_rsp()->f_message.as_str()));
        return Err("Invalid search response"_Str);
    }
    const auto& response = *payload->as_search_rsp();
    const auto  entities = owner.read(&pending);
    switch (category) {
    case SearchCategory::Song:
        return read_page(response.f_songs, [&](i64 id) -> Option<BrowseEntry> {
            const auto song = entities.song(id);
            if (! song || ! song->name.value) return None();
            return Some(BrowseEntry { { MediaKind::Song, id },
                                      song->name.value->clone(),
                                      entities.song_album_credit(*song) });
        });
    case SearchCategory::Album:
        return read_page(response.f_albums, [&](i64 id) -> Option<BrowseEntry> {
            const auto album = entities.album(id);
            if (! album || ! album->name.value) return None();
            return Some(BrowseEntry { { MediaKind::Album, id },
                                      album->name.value->clone(),
                                      album_subtitle(*album, entities) });
        });
    case SearchCategory::Artist:
        return read_page(response.f_artists, [&](i64 id) -> Option<BrowseEntry> {
            const auto artist = entities.artist(id);
            if (! artist || ! artist->name.value) return None();
            const auto& count = artist->album_count.value;
            return Some(
                BrowseEntry { { MediaKind::Artist, id },
                              artist->name.value->clone(),
                              {},
                              { .albums = Some(count ? i64(count->to_primitive()) : i64()) } });
        });
    }
    return Err("Invalid search category"_Str);
}
} // namespace qcm::vui_ui
