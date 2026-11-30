export module qcm.vui_ui:backend.mix_management;
import :backend.entities;
import :media.browse;
import qcm.protocol.wire;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::string::SmallStr;

namespace wire = qcm::protocol::wire;

export namespace qcm::vui_ui
{
struct BackendMixRequest {
    wire::E_MessageType             type;
    wire::M_QcmMessage::C_o_payload payload;
};

struct BackendMixChoices {
    Vec<BrowseEntry> rows;
    bool             has_more {};
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
namespace filter = wire::p_filter;
using Message    = wire::E_MessageType;
using Payload    = wire::M_QcmMessage::C_o_payload;
using MixType    = wire::p_model::E_MixType;
using MixOper    = wire::p_model::E_MixManipulateOper;

constexpr i32 mix_page_size { 48 };

template<class Ids>
auto single_id(i64 id) -> Option<WireBox<Ids>> {
    auto ids = make_wire_box<Ids>();
    ids->f_values.push(i64(id));
    return Some(rstd::move(ids));
}

auto response_error(const wire::M_Rsp& response) -> String {
    if (! response.f_message.is_empty()) return String::make(response.f_message.as_str());
    return rstd::format("Mix response code {}", response.f_code);
}

auto project_choices(const auto& response, const BackendEntities::Read& entities)
    -> Result<BackendMixChoices, String> {
    if (! response.f_ids) return Err("Mix response is missing result IDs"_Str);
    const auto        ids = (*response.f_ids)->f_values.as_slice();
    BackendMixChoices choices { .has_more = response.f_has_more };
    choices.rows.reserve(ids.len());
    for (const auto id : ids) {
        if (id <= i64()) continue;
        const auto mix = entities.mix(id);
        if (! mix || ! mix->name.value) continue;
        const auto& count = mix->track_count.value;
        choices.rows.push({ { MediaKind::Playlist, id },
                            mix->name.value->clone(),
                            {},
                            { .songs = count ? Some(i64(count->to_primitive())) : None<i64>() } });
    }
    return Ok(rstd::move(choices));
}
} // namespace

export auto mix_candidates_request(i32 page) -> BackendMixRequest {
    using RemoteFilter = filter::M_RemoteMixFilter;
    using FilterType   = filter::E_FilterType;
    using Condition    = filter::E_TypeCondition;

    auto request         = make_wire_box<wire::M_GetRemoteMixsReq>();
    request->f_page      = page;
    request->f_page_size = mix_page_size;
    request->f_sort      = i32(int(wire::p_model::E_MixSort::v_MIX_SORT_NAME));
    request->f_sort_asc  = false;

    auto user         = make_wire_box<filter::M_TypeStringFilter>();
    user->f_value     = wire_text("user"_str);
    user->f_condition = i32(int(Condition::v_TYPE_CONDITION_IS));
    auto remote       = make_wire_box<RemoteFilter>();
    remote->f_type    = i32(int(FilterType::v_FILTER_TYPE_TYPE_STRING));
    remote->o_payload = Some(RemoteFilter::C_o_payload::make_type_filter(rstd::move(user)));
    request->f_filters.push(rstd::move(remote));

    auto unlinked         = make_wire_box<filter::M_TypeFilter>();
    unlinked->f_value     = i32(int(MixType::v_MIX_TYPE_LINK));
    unlinked->f_condition = i32(int(Condition::v_TYPE_CONDITION_IS_NOT));
    auto local            = make_wire_box<RemoteFilter>();
    local->f_type         = i32(int(FilterType::v_FILTER_TYPE_TYPE));
    local->o_payload =
        Some(RemoteFilter::C_o_payload::make_local_type_filter(rstd::move(unlinked)));
    request->f_filters.push(rstd::move(local));

    return { Message::v_GET_REMOTE_MIXS_REQ,
             Payload::make_get_remote_mixs_req(rstd::move(request)) };
}

export auto create_mix_request(String name) -> BackendMixRequest {
    auto request    = make_wire_box<wire::M_CreateMixReq>();
    request->f_name = wire_text(name.as_str());
    return { Message::v_CREATE_MIX_REQ, Payload::make_create_mix_req(rstd::move(request)) };
}

export auto link_mix_request(i64 id) -> BackendMixRequest {
    auto request   = make_wire_box<wire::M_LinkMixReq>();
    request->f_ids = single_id<wire::p_id::M_MixIds>(id);
    return { Message::v_LINK_MIX_REQ, Payload::make_link_mix_req(rstd::move(request)) };
}

export auto delete_mix_request(i64 id) -> BackendMixRequest {
    auto request   = make_wire_box<wire::M_DeleteMixReq>();
    request->f_ids = single_id<wire::p_id::M_MixIds>(id);
    return { Message::v_DELETE_MIX_REQ, Payload::make_delete_mix_req(rstd::move(request)) };
}

export auto editable_mixes_request(i32 page) -> BackendMixRequest {
    auto request         = make_wire_box<wire::M_GetMixsReq>();
    request->f_page      = page;
    request->f_page_size = mix_page_size;
    request->f_sort      = i32(int(wire::p_model::E_MixSort::v_MIX_SORT_NAME));
    request->f_sort_asc  = true;
    return { Message::v_GET_MIXS_REQ, Payload::make_get_mixs_req(rstd::move(request)) };
}

export auto append_to_mix_request(i64 mix, i64 subject, MediaKind kind) -> BackendMixRequest {
    auto request  = make_wire_box<wire::M_MixManipulateReq>();
    auto id       = make_wire_box<wire::p_id::M_MixId>();
    id->f_value   = mix;
    request->f_id = Some(rstd::move(id));
    switch (kind) {
    case MediaKind::Album:
        request->f_oper      = i32(int(MixOper::v_MIX_MANIPULATE_OPER_ADD_ALBUMS));
        request->f_album_ids = single_id<wire::p_id::M_AlbumIds>(subject);
        break;
    case MediaKind::Song:
        request->f_oper     = i32(int(MixOper::v_MIX_MANIPULATE_OPER_ADD_SONGS));
        request->f_song_ids = single_id<wire::p_id::M_SongIds>(subject);
        break;
    default: request->f_oper = i32(int(MixOper::v_MIX_MANIPULATE_OPER_UNSPECIFIED)); break;
    }
    return { Message::v_MIX_MANIPULATE_REQ, Payload::make_mix_manipulate_req(rstd::move(request)) };
}

export auto project_mix_choices(const wire::M_QcmMessage& message, bool remote,
                                const BackendEntities& owner, vui::state::GraphUpdate& pending)
    -> Result<BackendMixChoices, String> {
    const auto& payload = message.o_payload;
    if (payload) {
        if (payload->is_rsp()) return Err(response_error(*payload->as_rsp()));
        if (remote && payload->is_get_remote_mixs_rsp())
            return project_choices(*payload->as_get_remote_mixs_rsp(), owner.read(&pending));
        if (! remote && payload->is_get_mixs_rsp())
            return project_choices(*payload->as_get_mixs_rsp(), owner.read(&pending));
    }
    return Err(remote ? "Expected GetRemoteMixsRsp payload"_Str
                      : "Expected GetMixsRsp payload"_Str);
}

export auto project_mix_write(const wire::M_QcmMessage& message, wire::E_MessageType request)
    -> Result<empty, String> {
    const auto& payload = message.o_payload;
    if (payload && payload->is_rsp()) {
        const auto& response = *payload->as_rsp();
        if (response.f_code != i32(int(wire::E_ErrorCode::v_ERROR_CODE_OK)))
            return Err(response_error(response));
    }

    switch (request) {
    case Message::v_CREATE_MIX_REQ:
        if (payload && payload->is_create_mix_rsp()) return Ok(empty {});
        return Err("Expected CreateMixRsp payload"_Str);
    case Message::v_MIX_MANIPULATE_REQ:
        if (payload && payload->is_mix_manipulate_rsp()) return Ok(empty {});
        return Err("Expected MixManipulateRsp payload"_Str);
    case Message::v_LINK_MIX_REQ:
    case Message::v_DELETE_MIX_REQ:
        if (payload && payload->is_rsp()) return Ok(empty {});
        return Err("Expected Rsp payload"_Str);
    default: return Err("Unsupported mix write request"_Str);
    }
}
} // namespace qcm::vui_ui
