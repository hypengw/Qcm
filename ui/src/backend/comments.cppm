export module qcm.vui_ui:backend.comments;
import :backend.media_actions;
import :media.browse;
import :memory;
import :pages.comments;
import qcm.protocol.wire;
import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace wire = qcm::protocol::wire;

export namespace qcm::vui_ui
{
struct BackendCommentPage {
    StoreVector<CommentEntry> rows { store_allocator() };
    Option<u64>               total;
    CommentOrder              order { CommentOrder::Latest };
    bool             supported {}, has_more {}, can_reply {}, can_like {}, latest {}, hot {};
    SmallStr         scope;
    Option<SmallStr> next_token;
    i64              provider_id {};
    u64              epoch {};
};

struct BackendCommentLike {
    bool        liked {};
    Option<u64> like_count;
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
namespace model = wire::p_model;
using Order     = model::E_CommentOrder;
using Payload   = wire::M_QcmMessage::C_o_payload;

constexpr auto latest_order = i32(int(Order::v_COMMENT_ORDER_LATEST));
constexpr auto hot_order    = i32(int(Order::v_COMMENT_ORDER_HOT));

auto comment_error(const wire::M_QcmMessage& message, ref<str> expected) -> String {
    if (message.o_payload && message.o_payload->is_rsp()) {
        const auto& rsp = *message.o_payload->as_rsp();
        if (! rsp.f_message.is_empty()) return String::make(rsp.f_message.as_str());
        return rstd::format("Expected {}: backend response code {}", expected, rsp.f_code);
    }
    return rstd::format("Expected {} payload", expected);
}

auto comment_time(Option<i64> milliseconds) -> SmallStr {
    using namespace rstd::time;
    if (! milliseconds || *milliseconds < i64()) return {};
    const auto utc = OffsetDateTime::from_unix_time(
        *milliseconds / i64(1000), u32((*milliseconds % i64(1000)).to_primitive()) * u32(1000000));
    if (utc.is_err()) return {};
    auto local = *utc;
    if (const auto offset = UtcOffset::local_offset_at(local); offset.is_ok())
        if (const auto converted = local.checked_to_offset(*offset)) local = *converted;
    const auto date = local.date();
    const auto time = local.time();
    return store_format("{:04}.{:02}.{:02} {:02}:{:02}",
                        date.year(),
                        date.month().number(),
                        date.day(),
                        time.hour(),
                        time.minute());
}

auto project_summary(const auto& comment) -> CommentSummary {
    return { comment.f_author ? store_text((*comment.f_author)->f_name.as_str()) : SmallStr(),
             store_text(comment.f_content.as_str()),
             comment.f_deleted };
}

auto project_comment(const model::M_Comment& comment) -> CommentEntry {
    CommentEntry entry;
    entry.id          = store_text(comment.f_id.as_str());
    entry.content     = store_text(comment.f_content.as_str());
    entry.time        = comment_time(comment.f_time_ms);
    entry.liked       = comment.f_liked;
    entry.like_count  = comment.f_like_count;
    entry.reply_count = comment.f_reply_count;
    entry.deleted     = comment.f_deleted;
    if (comment.f_author) {
        const auto& author = **comment.f_author;
        entry.author       = store_text(author.f_name.as_str());
        if (author.f_avatar_url) entry.avatar = store_text(author.f_avatar_url->as_str());
    }
    if (comment.f_quote) entry.quote_summary = Some(project_summary(**comment.f_quote));
    if (! comment.f_previews.is_empty()) {
        auto previews = make_store_rc<StoreVector<CommentSummary>>(store_allocator());
        previews.get()->reserve(comment.f_previews.len());
        for (const auto& preview : comment.f_previews.as_slice())
            previews.get()->push(project_summary(*preview));
        entry.preview_summaries = previews.to_const();
    }
    return entry;
}

auto comments_result(const wire::M_QcmMessage& message, bool replies)
    -> const model::M_CommentsResult* {
    const auto& payload = message.o_payload;
    if (! payload) return nullptr;
    if (replies && payload->is_get_comment_replies_rsp()) {
        const auto& result = payload->as_get_comment_replies_rsp()->f_result;
        return result ? &**result : nullptr;
    }
    if (! replies && payload->is_get_comments_rsp()) {
        const auto& result = payload->as_get_comments_rsp()->f_result;
        return result ? &**result : nullptr;
    }
    return nullptr;
}
} // namespace

export auto comments_request(const MediaKey& key, CommentOrder order, Option<ref<str>> token,
                             ref<str> parent_id, ref<str> scope) -> Option<MediaActionRequest> {
    const auto id = key.numeric_id();
    if (! id || (! parent_id.is_empty() && scope.is_empty())) return None();

    auto query         = make_wire_box<wire::M_GetCommentsReq>();
    query->f_id        = *id;
    query->f_item_type = i32(int(media_item_type(key.kind)));
    query->f_order     = order == CommentOrder::Hot ? hot_order : latest_order;
    query->f_limit     = u32(20);
    if (token && ! token->is_empty()) query->f_token = Some(wire_text(*token));
    if (parent_id.is_empty())
        return Some(MediaActionRequest { wire::E_MessageType::v_GET_COMMENTS_REQ,
                                         Payload::make_get_comments_req(rstd::move(query)) });

    auto replies         = make_wire_box<wire::M_GetCommentRepliesReq>();
    replies->f_query     = Some(rstd::move(query));
    replies->f_parent_id = wire_text(parent_id);
    replies->f_scope     = wire_text(scope);
    return Some(MediaActionRequest { wire::E_MessageType::v_GET_COMMENT_REPLIES_REQ,
                                     Payload::make_get_comment_replies_req(rstd::move(replies)) });
}

export auto comment_like_request(const MediaKey& key, ref<str> id, bool liked, ref<str> scope)
    -> Option<MediaActionRequest> {
    const auto item = key.numeric_id();
    if (! item || id.is_empty() || scope.is_empty()) return None();
    auto request          = make_wire_box<wire::M_SetCommentLikeReq>();
    request->f_id         = *item;
    request->f_item_type  = i32(int(media_item_type(key.kind)));
    request->f_comment_id = wire_text(id);
    request->f_value      = liked;
    request->f_scope      = wire_text(scope);
    return Some(MediaActionRequest { wire::E_MessageType::v_SET_COMMENT_LIKE_REQ,
                                     Payload::make_set_comment_like_req(rstd::move(request)) });
}

export auto project_comments(const wire::M_QcmMessage& message, bool replies)
    -> Result<BackendCommentPage, String> {
    const auto* result = comments_result(message, replies);
    if (! result)
        return Err(
            comment_error(message, replies ? "GetCommentRepliesRsp"_str : "GetCommentsRsp"_str));
    if (! result->f_supported) return Ok(BackendCommentPage {});
    if (! result->f_page || ! result->f_provider_id || result->f_scope.is_empty())
        return Err("Invalid comments response"_Str);

    const auto& page = **result->f_page;
    if (page.f_order != latest_order && page.f_order != hot_order)
        return Err("Invalid comment order"_Str);
    BackendCommentPage projected { .total       = page.f_total,
                                   .order       = page.f_order == hot_order ? CommentOrder::Hot
                                                                            : CommentOrder::Latest,
                                   .supported   = true,
                                   .has_more    = page.f_has_more,
                                   .can_reply   = page.f_can_reply,
                                   .can_like    = page.f_can_like,
                                   .scope       = store_text(result->f_scope.as_str()),
                                   .provider_id = (*result->f_provider_id)->f_value,
                                   .epoch       = result->f_epoch };
    if (page.f_has_more && page.f_next_token)
        projected.next_token = Some(store_text(page.f_next_token->as_str()));
    for (const auto order : page.f_orders.as_slice()) {
        projected.latest |= order == latest_order;
        projected.hot |= order == hot_order;
    }
    projected.rows.reserve(page.f_comments.len());
    for (const auto& row : page.f_comments.as_slice()) projected.rows.push(project_comment(*row));
    return Ok(rstd::move(projected));
}

export auto project_comment_like(const wire::M_QcmMessage& message)
    -> Result<BackendCommentLike, String> {
    const auto& payload = message.o_payload;
    if (! payload || ! payload->is_set_comment_like_rsp())
        return Err(comment_error(message, "SetCommentLikeRsp"_str));
    const auto& result = payload->as_set_comment_like_rsp()->f_result;
    if (! result) return Err("Invalid comment reaction response"_Str);
    return Ok(BackendCommentLike { (*result)->f_liked, (*result)->f_like_count });
}
} // namespace qcm::vui_ui
