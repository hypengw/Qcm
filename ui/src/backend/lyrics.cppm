export module qcm.vui_ui:backend.lyrics;
import :memory;
import :playback.lyrics;
import qcm.protocol.wire;
import rstd;

using namespace rstd::prelude;

namespace wire = qcm::protocol::wire;

export namespace qcm::vui_ui
{
auto subtitle_request(i64 song_id) -> wire::M_QcmMessage::C_o_payload {
    auto request       = make_wire_box<wire::M_GetSubtitleReq>();
    auto id            = make_wire_box<wire::p_id::M_SongId>();
    id->f_value        = song_id;
    request->f_song_id = Some(rstd::move(id));
    return wire::M_QcmMessage::C_o_payload::make_get_subtitle_req(rstd::move(request));
}

auto project_subtitle(const wire::M_QcmMessage& message) -> Result<LyricsData, LyricsError> {
    const auto& payload = message.o_payload;
    if (payload && payload->is_rsp()) {
        const auto& rsp = *payload->as_rsp();
        using Code      = wire::E_ErrorCode;
        if (rsp.f_code == i32(int(Code::v_ERROR_CODE_NOT_FOUND)))
            return Ok(make_store_rc<LyricLines>(store_allocator()).to_const());
        if (rsp.f_code == i32(int(Code::v_ERROR_CODE_NOT_IMPLEMENTED)))
            return Err(LyricsError { LyricsErrorKind::Unsupported });
        if (rsp.f_code != i32(int(Code::v_ERROR_CODE_OK)))
            return Err(
                LyricsError { LyricsErrorKind::LoadFailed, store_text(rsp.f_message.as_str()) });
    }
    if (! payload || ! payload->is_get_subtitle_rsp()) return Err(LyricsError {});

    const auto& subtitle = payload->as_get_subtitle_rsp()->f_subtitle;
    if (! subtitle) return Err(LyricsError {});
    const auto         items = (*subtitle)->f_items.as_slice();
    StoreVector<usize> order { store_allocator() };
    order.reserve(items.len());
    for (usize i; i < items.len(); ++i) order.push(usize(i));

    // Keep the searchable timed prefix ordered by exact milliseconds and preserve wire order
    // for ties and for text without timestamps.
    rstd::slice_::sort_by(order.as_mut_slice().as_mut_ref(), [&](usize a, usize b) {
        const auto first = items[a]->f_start, second = items[b]->f_start;
        const bool untimed_a = first < i64(), untimed_b = second < i64();
        if (untimed_a != untimed_b) return untimed_a <=> untimed_b;
        if (! untimed_a && first != second) return first <=> second;
        return a <=> b;
    });
    auto lines = make_store_rc<LyricLines>(store_allocator());
    lines.get()->reserve(order.len());
    for (auto i : order.as_slice()) {
        const auto& item  = *items[i];
        const bool  timed = item.f_start >= i64();
        lines.get()->push({ uint64_t(i.to_primitive()) + 1,
                            timed ? static_cast<double>(item.f_start.to_primitive()) / 1000.0 : 0,
                            store_text(item.f_text.as_str()),
                            timed });
    }
    return Ok(lines.to_const());
}
} // namespace qcm::vui_ui
