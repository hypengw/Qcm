export module qcm.vui_ui:backend.library;
import :memory;
import :backend.albums;
import :backend.entities;
import :media.browse;
import :pages.library.page_state;
import qcm.protocol.wire;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::string::SmallStr;
namespace wire = qcm::protocol::wire;

export namespace qcm::vui_ui
{
struct BackendLibraryRequest {
    wire::E_MessageType             type;
    wire::M_QcmMessage::C_o_payload payload;
};

struct BackendLibraryItem {
    i64         id;
    BrowseEntry row;
};

struct BackendLibraryPage {
    StoreVector<AlbumPageItem>      albums { store_allocator() };
    StoreVector<BackendLibraryItem> rows { store_allocator() };
    bool                            has_more {};
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
namespace filters = wire::p_filter;
using Field       = LibraryOrderField;
using FilterField = LibraryFilterField;
using Condition   = LibraryFilterCondition;
using FilterType  = filters::E_FilterType;

auto album_sort(Field field) -> i32 {
    using Sort = wire::p_model::E_AlbumSort;
    switch (field) {
    case Field::Title: return i32(int(Sort::v_ALBUM_SORT_TITLE));
    case Field::SortTitle: return i32(int(Sort::v_ALBUM_SORT_SORT_TITLE));
    case Field::Year: return i32(int(Sort::v_ALBUM_SORT_YEAR));
    case Field::TrackCount: return i32(int(Sort::v_ALBUM_SORT_TRACK_COUNT));
    case Field::DiscCount: return i32(int(Sort::v_ALBUM_SORT_DISC_COUNT));
    case Field::PublishTime: return i32(int(Sort::v_ALBUM_SORT_PUBLISH_TIME));
    case Field::AddedTime: return i32(int(Sort::v_ALBUM_SORT_ADDED_TIME));
    default: return i32(int(Sort::v_ALBUM_SORT_TITLE));
    }
}

auto artist_sort(Field field) -> i32 {
    using Sort = wire::p_model::E_ArtistSort;
    switch (field) {
    case Field::Name: return i32(int(Sort::v_ARTIST_SORT_NAME));
    case Field::SortName: return i32(int(Sort::v_ARTIST_SORT_SORT_NAME));
    case Field::AlbumCount: return i32(int(Sort::v_ARTIST_SORT_ALBUM_COUNT));
    case Field::MusicCount: return i32(int(Sort::v_ARTIST_SORT_MUSIC_COUNT));
    default: return i32(int(Sort::v_ARTIST_SORT_NAME));
    }
}

auto mix_sort(Field field) -> i32 {
    using Sort = wire::p_model::E_MixSort;
    return i32(
        int(field == Field::TrackNumber ? Sort::v_MIX_SORT_TRACK_NUMBER : Sort::v_MIX_SORT_NAME));
}

auto string_condition(Condition condition) -> filters::E_StringCondition {
    using Wire = filters::E_StringCondition;
    switch (condition) {
    case Condition::Is: return Wire::v_STRING_CONDITION_IS;
    case Condition::IsNot: return Wire::v_STRING_CONDITION_IS_NOT;
    case Condition::Contains: return Wire::v_STRING_CONDITION_CONTAINS;
    case Condition::ContainsNot: return Wire::v_STRING_CONDITION_CONTAINS_NOT;
    default: return Wire::v_STRING_CONDITION_UNSPECIFIED;
    }
}

auto int_condition(Condition condition) -> filters::E_IntCondition {
    using Wire = filters::E_IntCondition;
    switch (condition) {
    case Condition::Equal: return Wire::v_INT_CONDITION_EQUAL;
    case Condition::NotEqual: return Wire::v_INT_CONDITION_EQUAL_NOT;
    case Condition::Less: return Wire::v_INT_CONDITION_LESS;
    case Condition::LessEqual: return Wire::v_INT_CONDITION_LESS_EQUAL;
    case Condition::Greater: return Wire::v_INT_CONDITION_GREATER;
    case Condition::GreaterEqual: return Wire::v_INT_CONDITION_GREATER_EQUAL;
    default: return Wire::v_INT_CONDITION_UNSPECIFIED;
    }
}

auto type_condition(Condition condition) -> filters::E_TypeCondition {
    using Wire = filters::E_TypeCondition;
    switch (condition) {
    case Condition::Is: return Wire::v_TYPE_CONDITION_IS;
    case Condition::IsNot: return Wire::v_TYPE_CONDITION_IS_NOT;
    default: return Wire::v_TYPE_CONDITION_UNSPECIFIED;
    }
}

template<class Filter, class Match>
auto encode_filter(const LibraryRule& rule, FilterType type,
                   typename Filter::C_o_payload (*make_payload)(WireBox<Match>))
    -> Option<WireBox<Filter>> {
    auto match = make_wire_box<Match>();
    if constexpr (rstd::mtp::same_as<decltype(Match::f_value), SmallStr>) {
        if (! rule.text) return None();
        match->f_value     = wire_text(rule.text->as_str());
        match->f_condition = i32(int(string_condition(rule.condition)));
    } else {
        match->f_value = rule.number;
        if constexpr (rstd::mtp::same_as<Match, filters::M_TypeFilter>)
            match->f_condition = i32(int(type_condition(rule.condition)));
        else
            match->f_condition = i32(int(int_condition(rule.condition)));
    }
    if (match->f_condition == i32()) return None();

    auto filter       = make_wire_box<Filter>();
    filter->f_type    = i32(int(type));
    filter->f_group   = rule.group;
    filter->o_payload = Some(make_payload(rstd::move(match)));
    return Some(rstd::move(filter));
}

auto album_filter(const LibraryRule& rule) -> Option<WireBox<filters::M_AlbumFilter>> {
    using Filter  = filters::M_AlbumFilter;
    using Payload = Filter::C_o_payload;
    switch (rule.field) {
    case FilterField::Title:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_TITLE, Payload::make_title_filter);
    case FilterField::TrackCount:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_TRACK_COUNT, Payload::make_track_filter);
    case FilterField::Year:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_YEAR, Payload::make_year_filter);
    case FilterField::Duration:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_DURATION, Payload::make_duration_filter);
    case FilterField::Type:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_TYPE, Payload::make_type_filter);
    case FilterField::DiscCount:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_DISC_COUNT, Payload::make_disc_count_filter);
    case FilterField::ArtistName:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_ARTIST_NAME, Payload::make_artist_name_filter);
    default: return None();
    }
}

auto artist_filter(const LibraryRule& rule) -> Option<WireBox<filters::M_ArtistFilter>> {
    using Filter  = filters::M_ArtistFilter;
    using Payload = Filter::C_o_payload;
    switch (rule.field) {
    case FilterField::Name:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_NAME, Payload::make_name_filter);
    case FilterField::Year:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_YEAR, Payload::make_year_filter);
    case FilterField::AlbumTitle:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_ALBUM_TITLE, Payload::make_album_title_filter);
    default: return None();
    }
}

auto mix_filter(const LibraryRule& rule) -> Option<WireBox<filters::M_MixFilter>> {
    using Filter  = filters::M_MixFilter;
    using Payload = Filter::C_o_payload;
    switch (rule.field) {
    case FilterField::Name:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_NAME, Payload::make_name_filter);
    case FilterField::TrackCount:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_TRACK_COUNT, Payload::make_track_filter);
    case FilterField::Type:
        return encode_filter<Filter>(
            rule, FilterType::v_FILTER_TYPE_TYPE, Payload::make_type_filter);
    default: return None();
    }
}

template<class Filter>
void encode_rules(const LibraryRules& rules, WireVector<WireBox<Filter>>& predicates,
                  WireVector<WireBox<filters::M_FilterLogic>>& logics, auto encode) {
    if (! rules) return;
    for (const auto& rule : rules->rules.as_slice()) {
        if (rule.condition == Condition::Any) continue;
        if (auto filter = encode(rule)) predicates.push(rstd::move(filter).unwrap());
    }
    using Op = filters::E_LogicOp;
    for (const auto& link : rules->links.as_slice()) {
        auto logic       = make_wire_box<filters::M_FilterLogic>();
        logic->f_group_a = link.group_a;
        logic->f_group_b = link.group_b;
        logic->f_op      = i32(int(link.any ? Op::v_LOGIC_OP_OR : Op::v_LOGIC_OP_AND));
        logics.push(rstd::move(logic));
    }
}

auto library_scope(slice<i64> libraries) -> Option<WireBox<wire::p_id::M_LibraryIds>> {
    auto scope      = make_wire_box<wire::p_id::M_LibraryIds>();
    scope->f_values = wire_values(libraries);
    return Some(rstd::move(scope));
}

template<class Request>
auto list_request(i32 sort, bool ascending, const LibraryRules& rules, i32 page,
                  slice<i64> libraries, auto encode) -> WireBox<Request> {
    auto request          = make_wire_box<Request>();
    request->f_library_id = library_scope(libraries);
    request->f_page       = page;
    request->f_page_size  = i32(48);
    request->f_sort       = sort;
    request->f_sort_asc   = ascending;
    encode_rules(rules, request->f_filters, request->f_filter_logics, encode);
    return request;
}

auto library_response_error(const wire::M_Rsp& response) -> String {
    if (! response.f_message.is_empty()) return String::make(response.f_message.as_str());
    return rstd::format("Library response code {}", response.f_code);
}

template<class Response, class Project>
auto list_page(const Response& response, Project project) -> Result<BackendLibraryPage, String> {
    if (! response.f_ids) return Err("Library response is missing result IDs"_Str);
    const auto         ids = (*response.f_ids)->f_values.as_slice();
    BackendLibraryPage page { .has_more = response.f_has_more };
    page.rows.reserve(ids.len());
    for (auto id : ids)
        if (auto row = project(id)) page.rows.push({ id, rstd::move(row).unwrap() });
    return Ok(rstd::move(page));
}

auto mix_row(const BackendEntities::Read& entities, i64 id) -> Option<BrowseEntry> {
    const auto mix = entities.mix(id);
    if (! mix || ! mix->name.value) return None();
    const auto& count = mix->track_count.value;
    return Some(
        BrowseEntry { { MediaKind::Playlist, id },
                      mix->name.value->clone(),
                      {},
                      { .songs = count ? Some(i64(count->to_primitive())) : None<i64>() } });
}

auto artist_row(const BackendEntities::Read& entities, MediaKind kind, i64 id)
    -> Option<BrowseEntry> {
    const auto artist = entities.artist(id);
    if (! artist || ! artist->name.value) return None();
    const auto& albums = artist->album_count.value;
    const auto& songs  = artist->music_count.value;
    return Some(
        BrowseEntry { { kind, id },
                      artist->name.value->clone(),
                      {},
                      { .albums = albums ? Some(i64(albums->to_primitive())) : None<i64>(),
                        .songs  = songs ? Some(i64(songs->to_primitive())) : None<i64>() } });
}
} // namespace

export auto library_request(LibraryCategory category, LibraryOrder order, const LibraryRules& rules,
                            i32 page, slice<i64> libraries) -> BackendLibraryRequest {
    using Type    = wire::E_MessageType;
    using Payload = wire::M_QcmMessage::C_o_payload;
    switch (category) {
    case LibraryCategory::Albums:
        return {
            Type::v_GET_ALBUMS_REQ,
            Payload::make_get_albums_req(list_request<wire::M_GetAlbumsReq>(
                album_sort(order.field), order.ascending, rules, page, libraries, album_filter))
        };
    case LibraryCategory::Mixes:
        return { Type::v_GET_MIXS_REQ,
                 Payload::make_get_mixs_req(list_request<wire::M_GetMixsReq>(
                     mix_sort(order.field), order.ascending, rules, page, libraries, mix_filter)) };
    case LibraryCategory::AlbumArtists:
        return {
            Type::v_GET_ALBUM_ARTISTS_REQ,
            Payload::make_get_album_artists_req(list_request<wire::M_GetAlbumArtistsReq>(
                artist_sort(order.field), order.ascending, rules, page, libraries, artist_filter))
        };
    case LibraryCategory::Artists:
        return {
            Type::v_GET_ARTISTS_REQ,
            Payload::make_get_artists_req(list_request<wire::M_GetArtistsReq>(
                artist_sort(order.field), order.ascending, rules, page, libraries, artist_filter))
        };
    }
    rstd::unreachable();
}

export auto library_song_ids_request(LibraryOrder order, const LibraryRules& rules,
                                     slice<i64> libraries, bool shuffle) -> BackendLibraryRequest {
    using AlbumSort        = wire::p_model::E_AlbumSort;
    using SongSort         = wire::p_model::E_SongSort;
    auto request           = make_wire_box<wire::M_GetSongIdsReq>();
    request->f_library_ids = library_scope(libraries);
    request->f_album_sort =
        shuffle ? i32(int(AlbumSort::v_ALBUM_SORT_RANDOM)) : album_sort(order.field);
    request->f_album_asc = order.ascending;
    request->f_sort      = i32(int(SongSort::v_SONG_SORT_TRACK_NUMBER));
    request->f_asc       = true;
    encode_rules(rules, request->f_album_filters, request->f_album_filter_logics, album_filter);
    return { wire::E_MessageType::v_GET_SONG_IDS_REQ,
             wire::M_QcmMessage::C_o_payload::make_get_song_ids_req(rstd::move(request)) };
}

export auto project_library_song_ids(const wire::M_QcmMessage& message [[clang::lifetimebound]])
    -> Result<slice<i64>, String> {
    const auto& payload = message.o_payload;
    if (! payload) return Err("Library song IDs response is missing a payload"_Str);
    if (payload->is_rsp()) return Err(library_response_error(*payload->as_rsp()));
    if (! payload->is_get_song_ids_rsp()) return Err("Expected GetSongIdsRsp payload"_Str);
    const auto& response = *payload->as_get_song_ids_rsp();
    if (! response.f_ids) return Err("Library response is missing song IDs"_Str);
    return Ok((*response.f_ids)->f_values.as_slice());
}

export auto project_library_page(const wire::M_QcmMessage& message, LibraryCategory category,
                                 const BackendEntities& owner, vui::state::GraphUpdate& pending)
    -> Result<BackendLibraryPage, String> {
    if (category == LibraryCategory::Albums) {
        auto albums = project_album_page(message, owner, &pending);
        if (albums.is_err()) return Err(rstd::move(albums).unwrap_err());
        auto page = rstd::move(albums).unwrap();
        return Ok(
            BackendLibraryPage { .albums = rstd::move(page.items), .has_more = page.has_more });
    }

    const auto& payload = message.o_payload;
    if (! payload) return Err("Library response is missing a payload"_Str);
    if (payload->is_rsp()) return Err(library_response_error(*payload->as_rsp()));

    const auto entities = owner.read(&pending);
    switch (category) {
    case LibraryCategory::Albums: break;
    case LibraryCategory::Mixes:
        if (payload->is_get_mixs_rsp())
            return list_page(*payload->as_get_mixs_rsp(), [&](i64 id) {
                return mix_row(entities, id);
            });
        break;
    case LibraryCategory::AlbumArtists:
        if (payload->is_get_album_artists_rsp())
            return list_page(*payload->as_get_album_artists_rsp(), [&](i64 id) {
                return artist_row(entities, MediaKind::AlbumArtist, id);
            });
        break;
    case LibraryCategory::Artists:
        if (payload->is_get_artists_rsp())
            return list_page(*payload->as_get_artists_rsp(), [&](i64 id) {
                return artist_row(entities, MediaKind::Artist, id);
            });
        break;
    }
    return Err("Library response does not match the requested category"_Str);
}
} // namespace qcm::vui_ui
