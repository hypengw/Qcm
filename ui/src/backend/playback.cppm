export module qcm.vui_ui:backend.playback;
import :memory;
import :backend.entities;
import :backend.home;
import :pages.home.recommendations;
import :playback;
import :playback.presence;
import qcm.protocol.wire;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;

namespace qcm::vui_ui
{
namespace wire = qcm::protocol::wire;
}

export namespace qcm::vui_ui
{
struct PlaybackCredit {
    SmallStr              title, artist;
    StoreVector<SmallStr> artists;
};

struct PlaybackStateData {
    u64                      revision, source_epoch;
    Rc<const PlaybackCredit> credit;
    SmallStr                 album;
    i64                      song_id, position_ms, duration_ms;
    f64                      volume, cache_begin, cache_end;
    u32                      fade_ms;
    bool                     connected, has_source, playing, busy, seekable, has_error;
};

struct PlaybackQueueEntryData {
    u64 id;
    i64 song_id;
};

struct PlaybackQueueData {
    u64                                 revision, current_entry_id;
    StoreVector<PlaybackQueueEntryData> entries;
    SmallStr                            name;
    PlaybackMode                        mode;
    bool                                shuffle;
    Option<usize>                       current_index;
    i64                                 radio_id;
    HomeRadioValues                     radio_values;
    Option<SmallStr>                    radio_description;
    bool can_next, can_previous, can_jump, can_remove, exhausted, random_mode;

    auto is_radio() const -> bool { return radio_id > i64(); }

    auto indexed_entry() const -> const PlaybackQueueEntryData* {
        return current_index ? &entries[*current_index] : nullptr;
    }

    auto same_songs(const PlaybackQueueData& other) const -> bool {
        if (entries.len() != other.entries.len()) return false;
        for (usize i; i < entries.len(); ++i)
            if (entries[i].song_id != other.entries[i].song_id) return false;
        return true;
    }
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using PlayerAction = wire::E_PlayerAction;
using QueueAction  = wire::E_PlayerQueueAction;
using LoopMode     = wire::E_PlayerLoopMode;

constexpr i32 playing_state { 0 };

auto playback_mode(i32 loop_mode) -> PlaybackMode {
    switch (static_cast<LoopMode>(loop_mode.to_primitive())) {
    case LoopMode::v_PLAYER_LOOP_MODE_TRACK: return PlaybackMode::RepeatTrack;
    case LoopMode::v_PLAYER_LOOP_MODE_PLAYLIST: return PlaybackMode::RepeatQueue;
    case LoopMode::v_PLAYER_LOOP_MODE_NONE:
    default: return PlaybackMode::Sequential;
    }
}

auto loop_mode(PlaybackMode mode) -> LoopMode {
    switch (mode) {
    case PlaybackMode::Sequential: return LoopMode::v_PLAYER_LOOP_MODE_NONE;
    case PlaybackMode::RepeatTrack: return LoopMode::v_PLAYER_LOOP_MODE_TRACK;
    case PlaybackMode::RepeatQueue: return LoopMode::v_PLAYER_LOOP_MODE_PLAYLIST;
    }
    rstd::unreachable();
}

auto artist_names(slice<SmallStr> artists) -> SmallStr {
    if (artists.len() == usize(1)) return artists[usize()].clone();
    auto names = StoreString::make_in(store_allocator());
    for (const auto& artist : artists) {
        if (artist.is_empty()) continue;
        if (! names.is_empty()) names.push_str("/"_str);
        names.push_str(artist.as_str());
    }
    return names.to_small_str_in(store_allocator());
}

auto same_artist_names(slice<SmallStr> saved, const auto& incoming) -> bool {
    if (saved.len() != incoming.len()) return false;
    for (usize i; i < saved.len(); ++i)
        if (saved[i].as_str() != incoming[i].as_str()) return false;
    return true;
}

auto playback_credit(const wire::M_PlayerStateMsg& state, const PlaybackStateData* previous)
    -> Rc<const PlaybackCredit> {
    if (previous && previous->credit->title.as_str() == state.f_title.as_str() &&
        same_artist_names(previous->credit->artists.as_slice(), state.f_artists))
        return previous->credit;
    auto artists =
        StoreVector<SmallStr>::with_capacity_in(state.f_artists.len(), store_allocator());
    for (const auto& artist : state.f_artists.as_slice()) artists.push(store_text(artist.as_str()));
    auto display_artist = artist_names(artists.as_slice());
    return make_store_rc<PlaybackCredit>(PlaybackCredit { store_text(state.f_title.as_str()),
                                                          rstd::move(display_artist),
                                                          rstd::move(artists) })
        .to_const();
}

auto entry_at(const PlaybackQueueData& queue, u64 id) -> Option<usize> {
    if (id == u64()) return None();
    for (usize i; i < queue.entries.len(); ++i)
        if (queue.entries[i].id == id) return Some(i);
    return None();
}

auto selected_entry(const PlaybackQueueData* queue) -> const PlaybackQueueEntryData* {
    if (! queue) return nullptr;
    const auto* entry = queue->indexed_entry();
    return entry && entry->id == queue->current_entry_id ? entry : nullptr;
}

auto current_entry(i64 song, const PlaybackQueueEntryData* selected) -> Option<QueueEntryId> {
    if (selected && selected->song_id == song)
        return Some(QueueEntryId { selected->id.to_primitive() });
    return None();
}

auto can_seek(const PlaybackStateData& state) -> bool {
    return state.connected && state.seekable && ! state.busy && state.source_epoch != u64() &&
           state.duration_ms > i64();
}

auto can_play(const PlaybackStateData& state, const PlaybackQueueData* queue) -> bool {
    return state.has_source || (queue && ! queue->entries.is_empty());
}

auto has_queue_revision(const PlaybackQueueData* queue) -> bool {
    return queue && queue->revision != u64();
}

auto player_request(PlayerAction action, const PlaybackStateData& state)
    -> wire::M_PlayerControlReq {
    return { .f_action                = i32(static_cast<int>(action)),
             .f_expected_source_epoch = state.source_epoch };
}

auto queue_request(QueueAction action, const PlaybackQueueData& queue) -> wire::M_PlayerQueueReq {
    return { .f_action = i32(static_cast<int>(action)), .f_expected_revision = queue.revision };
}

auto index_in_range(usize length) -> bool {
    return length <= usize(static_cast<rstd::size_t>(i32::MAX.to_primitive()));
}

auto wire_index(usize index) -> i32 { return i32(static_cast<int>(index.to_primitive())); }
} // namespace
} // namespace qcm::vui_ui

export namespace qcm::vui_ui
{
auto accept_playback_state(const wire::M_PlayerStateMsg& state, const PlaybackStateData* previous)
    -> PlaybackStateData {
    return { .revision     = state.f_revision,
             .source_epoch = state.f_source_epoch,
             .credit       = playback_credit(state, previous),
             .album        = previous && previous->album.as_str() == state.f_album.as_str()
                                 ? previous->album.clone()
                                 : store_text(state.f_album.as_str()),
             .song_id      = state.f_song_id ? (*state.f_song_id)->f_value : i64(),
             .position_ms  = state.f_position_ms,
             .duration_ms  = state.f_duration_ms,
             .volume       = state.f_volume,
             .cache_begin  = state.f_cache_begin,
             .cache_end    = state.f_cache_end,
             .fade_ms      = state.f_fade_ms,
             .connected    = state.f_connected,
             .has_source   = ! state.f_source.is_empty(),
             .playing      = state.f_playback_state == playing_state,
             .busy         = state.f_busy,
             .seekable     = state.f_seekable,
             .has_error    = ! state.f_error.is_empty() };
}

auto accept_playback_queue(const wire::M_PlayerQueueMsg& queue)
    -> Result<PlaybackQueueData, String> {
    const auto length = queue.f_entry_ids.len();
    if (length != queue.f_song_ids.len() || ! index_in_range(length))
        return Err("Invalid playback queue entry count"_Str);

    auto allocator = store_allocator();
    auto entries = StoreVector<PlaybackQueueEntryData>::with_capacity_in(length, allocator.clone());
    auto ids     = StoreSet<u64>::with_capacity_in(length, rstd::move(allocator));
    for (usize i; i < length; ++i) {
        const auto id   = queue.f_entry_ids[i];
        const auto song = queue.f_song_ids[i];
        if (id == u64() || ! ids.insert(id) || song <= i64())
            return Err("Invalid playback queue entry identity"_Str);
        entries.push({ id, song });
    }
    if (queue.f_current_entry_id != u64() && ! ids.contains(queue.f_current_entry_id))
        return Err("Current playback entry is not in the queue"_Str);

    Option<usize> current;
    if (queue.f_current_index >= i32()) {
        const auto index = usize(queue.f_current_index.to_primitive());
        if (index < length) current = Some(usize(index));
    }
    const auto radio_id = queue.f_radio_queue_id ? (*queue.f_radio_queue_id)->f_value : i64();
    return Ok(PlaybackQueueData {
        .revision         = queue.f_revision,
        .current_entry_id = queue.f_current_entry_id,
        .entries          = rstd::move(entries),
        .name             = store_text(queue.f_name.as_str()),
        .mode             = playback_mode(queue.f_loop_mode),
        .shuffle          = queue.f_shuffle,
        .current_index    = current,
        .radio_id         = radio_id,
        .radio_values     = radio_id > i64() ? project_home_radio_values(queue) : HomeRadioValues(),
        .radio_description = queue.f_presentation
                                 ? Some(store_text((*queue.f_presentation)->f_description.as_str()))
                                 : None<SmallStr>(),
        .can_next          = queue.f_can_next,
        .can_previous      = queue.f_can_previous,
        .can_jump          = queue.f_can_jump,
        .can_remove        = queue.f_can_remove,
        .exhausted         = queue.f_exhausted,
        .random_mode       = queue.f_random_mode });
}

auto playback_song_id(const PlaybackStateData* state) -> i64 {
    return state ? state->song_id : i64();
}

auto same_playback_credit(const PlaybackStateData* previous, const PlaybackStateData& next)
    -> bool {
    return previous && previous->song_id == next.song_id &&
           previous->credit.get() == next.credit.get();
}

struct PlaybackProjection {
    PlaybackState    state;
    PlaybackPosition position;
};

auto project_playback(const PlaybackStateData* state, const PlaybackQueueData* queue, bool online,
                      const Rc<const PlaybackTrack>& track_with_same_credit = {})
    -> PlaybackProjection {
    PlaybackProjection projection;
    auto&              snapshot = projection.state;
    auto&              position = projection.position;
    snapshot.connected          = online && state && state->connected;
    snapshot.can_play_pause     = snapshot.connected && can_play(*state, queue);
    snapshot.can_set_volume     = snapshot.connected;
    snapshot.can_change_order   = online && has_queue_revision(queue);
    if (queue) {
        snapshot.mode            = queue->mode;
        snapshot.shuffle         = queue->shuffle;
        snapshot.random_playback = queue->random_mode;
        snapshot.can_previous    = snapshot.connected && queue->can_previous;
        snapshot.can_next        = snapshot.connected && queue->can_next;
    }

    // A queue clear can arrive before the player drops its old song.
    const auto song           = playback_song_id(state);
    const auto selected       = selected_entry(queue);
    const auto entry          = current_entry(song, selected);
    const bool has_song       = song > i64();
    const bool has_source     = state && state->has_source;
    const bool has_track      = has_song || has_source;
    const bool terminal_error = state && ! has_track && state->has_error;
    if (online) {
        if (selected) {
            if (entry)
                snapshot.bar_mode = PlaybackBarMode::Available;
            else if (! terminal_error)
                snapshot.bar_mode = PlaybackBarMode::Waiting;
        } else if (queue ? has_source && ! has_song : has_track) {
            snapshot.bar_mode = PlaybackBarMode::Available;
        }
    }
    if (! state) return projection;

    const auto entry_id   = entry ? *entry : QueueEntryId {};
    snapshot.source_epoch = state->source_epoch.to_primitive();
    snapshot.playing      = snapshot.connected && state->playing;
    snapshot.busy         = state->busy;
    position.source_epoch = snapshot.source_epoch;
    position.entry_id     = entry_id;
    position.position.seconds =
        static_cast<double>(state->position_ms.max(i64()).to_primitive()) / 1000;
    snapshot.duration.seconds =
        static_cast<double>(state->duration_ms.max(i64()).to_primitive()) / 1000;
    if (state->volume.is_finite())
        snapshot.volume.ratio = state->volume.max(f64()).min(f64(1)).to_primitive();
    if (snapshot.connected && snapshot.duration.seconds > 0 && state->cache_begin.is_finite() &&
        state->cache_end.is_finite()) {
        const auto begin = state->cache_begin.max(f64()).min(f64(1)).to_primitive();
        const auto end   = state->cache_end.max(f64()).min(f64(1)).to_primitive();
        if (end > begin) position.buffer = Some(PlaybackBuffer { begin, end });
    }

    snapshot.seekable = snapshot.connected && entry && can_seek(*state);
    if (has_track) {
        if (track_with_same_credit && track_with_same_credit->entry_id == entry_id &&
            track_with_same_credit->album == state->album) {
            snapshot.track = track_with_same_credit;
        } else {
            snapshot.track = make_store_rc<PlaybackTrack>(
                                 PlaybackTrack { .entry_id = entry_id,
                                                 .title    = state->credit->title.clone(),
                                                 .artist   = state->credit->artist.clone(),
                                                 .album    = state->album.clone(),
                                                 .cover    = None(),
                                                 .song_id  = song > i64() ? song : i64() })
                                 .to_const();
        }
    }
    return projection;
}

auto project_queue(const PlaybackStateData* state, const PlaybackQueueData& queue, bool online,
                   const BackendEntities& entities, vui::state::GraphUpdate* pending = nullptr)
    -> QueueSnapshot {
    QueueSnapshot snapshot;
    snapshot.title     = queue.name.clone();
    snapshot.connected = online;
    snapshot.can_jump  = online && has_queue_revision(&queue) && queue.can_jump;
    snapshot.radio     = queue.is_radio();
    snapshot.can_remove =
        online && has_queue_revision(&queue) && queue.can_remove && ! snapshot.radio;
    snapshot.exhausted = queue.exhausted;

    const auto playing_song = playback_song_id(state);
    auto       rows = QueueRowList::with_capacity_in(queue.entries.len(), store_allocator());
    for (const auto& entry : queue.entries.as_slice()) {
        QueueEntry row { .entry_id = { entry.id.to_primitive() }, .song_id = entry.song_id };
        if (auto credit = entities.song_credit(entry.song_id, pending)) {
            row.title  = rstd::move(credit->title);
            row.artist = rstd::move(credit->artist);
        }
        if (entry.song_id == playing_song) {
            if (row.title.is_empty()) row.title = state->credit->title.clone();
            if (row.artist.is_empty()) row.artist = state->credit->artist.clone();
        }
        rows.push(rstd::move(row));
    }
    if (queue.current_entry_id != u64())
        snapshot.current_entry_id = Some(QueueEntryId { queue.current_entry_id.to_primitive() });
    snapshot.entries = make_store_rc<QueueRowList>(rstd::move(rows)).to_const();
    return snapshot;
}

auto player_control(PlaybackControl control, const PlaybackStateData* state,
                    const PlaybackQueueData* queue) -> Option<wire::M_PlayerControlReq> {
    if (! state || ! state->connected) return None();
    switch (control) {
    case PlaybackControl::Play:
        if (can_play(*state, queue))
            return Some(player_request(PlayerAction::v_PLAYER_ACTION_PLAY, *state));
        break;
    case PlaybackControl::Pause:
        if (can_play(*state, queue))
            return Some(player_request(PlayerAction::v_PLAYER_ACTION_PAUSE, *state));
        break;
    case PlaybackControl::Previous:
        if (queue && queue->can_previous)
            return Some(player_request(PlayerAction::v_PLAYER_ACTION_PREVIOUS, *state));
        break;
    case PlaybackControl::Next:
        if (queue && queue->can_next)
            return Some(player_request(PlayerAction::v_PLAYER_ACTION_NEXT, *state));
        break;
    default: break;
    }
    return None();
}

auto player_seek(SeekRequest seek, const PlaybackStateData* state, const PlaybackQueueData* queue)
    -> Option<wire::M_PlayerControlReq> {
    const auto seconds = f64(seek.position.seconds);
    if (! state || ! can_seek(*state) || ! seconds.is_finite() ||
        (seek.source_epoch && state->source_epoch != u64(seek.source_epoch)) ||
        current_entry(playback_song_id(state), selected_entry(queue)) != Some(seek.entry_id))
        return None();
    const auto limit   = f64(state->duration_ms.min(i64(i32::MAX.to_primitive())).to_primitive());
    const auto ms      = seconds.max(f64()).min(limit / f64(1000)) * f64(1000);
    auto       request = player_request(PlayerAction::v_PLAYER_ACTION_SEEK, *state);
    request.f_position_ms = i64(static_cast<rstd::int64_t>(ms.to_primitive()));
    return Some(rstd::move(request));
}

auto player_volume(VolumeLevel volume, const PlaybackStateData* state, const PlaybackQueueData*)
    -> Option<wire::M_PlayerControlReq> {
    const auto value = f64(volume.ratio);
    if (! state || ! state->connected || ! value.is_finite()) return None();
    auto request     = player_request(PlayerAction::v_PLAYER_ACTION_VOLUME, *state);
    request.f_volume = value.max(f64()).min(f64(1));
    return Some(rstd::move(request));
}

struct PlaybackSettingsView {
    unsigned    fade_ms { 500 };
    bool        random {}, fade_enabled {}, random_enabled {};
    friend auto operator==(const PlaybackSettingsView&, const PlaybackSettingsView&)
        -> bool = default;
};

auto project_playback_settings(const PlaybackStateData* state, const PlaybackQueueData* queue)
    -> PlaybackSettingsView {
    return { .fade_ms        = state ? state->fade_ms.to_primitive() : 500u,
             .random         = queue && queue->random_mode,
             .fade_enabled   = state && state->connected,
             .random_enabled = has_queue_revision(queue) && ! queue->is_radio() };
}

auto player_fade(unsigned milliseconds, const PlaybackStateData* state)
    -> Option<wire::M_PlayerControlReq> {
    if (! state || ! state->connected || milliseconds > 1000 || milliseconds % 20 ||
        state->fade_ms == u32(milliseconds))
        return None();
    auto request      = player_request(PlayerAction::v_PLAYER_ACTION_FADE, *state);
    request.f_fade_ms = u32(milliseconds);
    return Some(rstd::move(request));
}

auto queue_random(bool enabled, const PlaybackQueueData* queue) -> Option<wire::M_PlayerQueueReq> {
    if (! has_queue_revision(queue) || queue->is_radio() || queue->random_mode == enabled)
        return None();
    auto request          = queue_request(QueueAction::v_PLAYER_QUEUE_ACTION_RANDOM, *queue);
    request.f_random_mode = enabled;
    return Some(rstd::move(request));
}

auto queue_control(PlaybackControl control, const PlaybackQueueData* queue)
    -> Option<wire::M_PlayerQueueReq> {
    if (! has_queue_revision(queue)) return None();
    if (control == PlaybackControl::ClearQueue && queue->can_remove && ! queue->is_radio() &&
        ! queue->entries.is_empty())
        return Some(queue_request(QueueAction::v_PLAYER_QUEUE_ACTION_CLEAR, *queue));
    if (control == PlaybackControl::ToggleShuffle) {
        auto request      = queue_request(QueueAction::v_PLAYER_QUEUE_ACTION_SHUFFLE, *queue);
        request.f_shuffle = Some(! queue->shuffle);
        return Some(rstd::move(request));
    }
    if (control == PlaybackControl::CycleMode) {
        auto request        = queue_request(QueueAction::v_PLAYER_QUEUE_ACTION_LOOP, *queue);
        const auto mode     = next_playback_mode(queue->mode);
        request.f_loop_mode = i32(static_cast<int>(loop_mode(mode)));
        return Some(rstd::move(request));
    }
    return None();
}

auto queue_select(QueueEntryId entry, const PlaybackQueueData* queue)
    -> Option<wire::M_PlayerQueueReq> {
    if (! has_queue_revision(queue) || ! queue->can_jump) return None();
    const auto index = entry_at(*queue, u64(entry.value));
    if (! index || ! index_in_range(*index)) return None();
    auto request    = queue_request(QueueAction::v_PLAYER_QUEUE_ACTION_SELECT, *queue);
    request.f_index = wire_index(*index);
    request.f_play  = true;
    return Some(rstd::move(request));
}

auto queue_remove(QueueEntryId entry, const PlaybackQueueData* queue)
    -> Option<wire::M_PlayerQueueReq> {
    if (! has_queue_revision(queue) || ! queue->can_remove || queue->is_radio()) return None();
    const auto index = entry_at(*queue, u64(entry.value));
    if (! index || ! index_in_range(*index)) return None();
    auto request    = queue_request(QueueAction::v_PLAYER_QUEUE_ACTION_REMOVE, *queue);
    request.f_index = wire_index(*index);
    request.f_count = i32(1);
    return Some(rstd::move(request));
}

auto queue_move(MoveQueueEntry move, const PlaybackQueueData* queue)
    -> Option<wire::M_PlayerQueueReq> {
    if (! has_queue_revision(queue) || ! queue->can_remove || queue->is_radio()) return None();
    const auto from = entry_at(*queue, u64(move.entry_id.value));
    if (! from || ! index_in_range(queue->entries.len())) return None();

    auto to = queue->entries.len();
    if (move.before) {
        const auto anchor = entry_at(*queue, u64(move.before->value));
        if (! anchor) return None();
        to = *anchor;
    }
    // The backend expects the destination in the queue after removing the moving entry.
    if (*from < to) --to;
    if (*from == to) return None();

    auto request          = queue_request(QueueAction::v_PLAYER_QUEUE_ACTION_MOVE, *queue);
    request.f_index       = wire_index(*from);
    request.f_destination = wire_index(to);
    request.f_count       = i32(1);
    return Some(rstd::move(request));
}
} // namespace qcm::vui_ui
