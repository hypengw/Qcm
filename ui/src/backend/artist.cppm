export module qcm.vui_ui:backend.artist;
import :memory;
import :pages.artist;
import :backend.entities;
import :media.browse;
import :pages.library;
import qcm.protocol.wire;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;
namespace wire = qcm::protocol::wire;

namespace qcm::vui_ui
{
namespace
{
auto wire_sort(ArtistAlbumSort sort) -> i32 {
    using Sort = wire::p_model::E_AlbumSort;
    switch (sort) {
    case ArtistAlbumSort::Title: return i32(int(Sort::v_ALBUM_SORT_TITLE));
    case ArtistAlbumSort::SortTitle: return i32(int(Sort::v_ALBUM_SORT_SORT_TITLE));
    case ArtistAlbumSort::Year: return i32(int(Sort::v_ALBUM_SORT_YEAR));
    case ArtistAlbumSort::TrackCount: return i32(int(Sort::v_ALBUM_SORT_TRACK_COUNT));
    case ArtistAlbumSort::DiscCount: return i32(int(Sort::v_ALBUM_SORT_DISC_COUNT));
    case ArtistAlbumSort::PublishTime: return i32(int(Sort::v_ALBUM_SORT_PUBLISH_TIME));
    case ArtistAlbumSort::AddedTime: return i32(int(Sort::v_ALBUM_SORT_ADDED_TIME));
    }
    return i32(int(Sort::v_ALBUM_SORT_PUBLISH_TIME));
}
} // namespace

export struct BackendArtistPage {
    ArtistDetailsData  profile;
    AlbumResults       albums { make_store_rc<AlbumLibraryResults>().to_const() };
    Rc<const SmallStr> error;
    ArtistAlbumOrder   order;
    AlbumLibraryFooter append { AlbumLibraryFooter::Loading };
    bool               has_more {}, favorite_pending {};
};

export auto artist_album_request(i64 id, MediaKind kind, ArtistAlbumOrder order, i32 page,
                                 slice<i64> libraries) -> WireBox<wire::M_GetAlbumsReq> {
    namespace filter      = wire::p_filter;
    auto request          = make_wire_box<wire::M_GetAlbumsReq>();
    auto scope            = make_wire_box<wire::p_id::M_LibraryIds>();
    scope->f_values       = wire_values(libraries);
    request->f_library_id = Some(rstd::move(scope));
    request->f_page       = page;
    request->f_page_size  = i32(48);
    request->f_sort       = wire_sort(order.sort);
    request->f_sort_asc   = order.ascending;

    auto artist     = make_wire_box<wire::p_id::M_ArtistId>();
    artist->f_value = id;
    auto relation   = make_wire_box<filter::M_AlbumFilter>();
    if (kind == MediaKind::AlbumArtist) {
        auto match          = make_wire_box<filter::M_AlbumArtistIdFilter>();
        match->f_value      = Some(rstd::move(artist));
        relation->f_type    = i32(int(filter::E_FilterType::v_FILTER_TYPE_ALBUM_ARTIST_ID));
        relation->o_payload = Some(
            filter::M_AlbumFilter::C_o_payload::make_album_artist_id_filter(rstd::move(match)));
    } else {
        auto match       = make_wire_box<filter::M_ArtistIdFilter>();
        match->f_value   = Some(rstd::move(artist));
        relation->f_type = i32(int(filter::E_FilterType::v_FILTER_TYPE_ARTIST_ID));
        relation->o_payload =
            Some(filter::M_AlbumFilter::C_o_payload::make_artist_id_filter(rstd::move(match)));
    }
    request->f_filters.push(rstd::move(relation));
    return request;
}

export auto artist_profile(i64 id, MediaKind kind, const BackendEntities& owner,
                           vui::state::GraphUpdate& pending) -> ArtistDetailsData {
    const auto artist = owner.read(&pending).artist(id);
    if (! artist || ! artist->name.value) return {};
    const auto& favorite = artist->favorite.value;
    return make_store_rc<ArtistDetails>(ArtistDetails { { kind, id },
                                                        artist->name.value->clone(),
                                                        artist->description.value
                                                            ? artist->description.value->clone()
                                                            : SmallStr(),
                                                        favorite ? Some(bool(*favorite)) : None() })
        .to_const();
}

export auto project_artist_reply(const wire::M_QcmMessage& message, i64 id, MediaKind kind,
                                 const BackendEntities& owner, vui::state::GraphUpdate& pending)
    -> Result<ArtistDetailsData, String> {
    const auto& payload = message.o_payload;
    if (payload && payload->is_rsp() && ! payload->as_rsp()->f_message.is_empty())
        return Err(String::make(payload->as_rsp()->f_message.as_str()));
    if (! payload || ! payload->is_get_artist_rsp()) return Err("Invalid artist response"_Str);
    const auto& result = payload->as_get_artist_rsp()->f_id;
    if (! result || (*result)->f_value != id)
        return Err("Artist response does not match the request"_Str);
    auto profile = artist_profile(id, kind, owner, pending);
    if (! profile) return Err("Artist details are unavailable"_Str);
    return Ok(rstd::move(profile));
}
} // namespace qcm::vui_ui
