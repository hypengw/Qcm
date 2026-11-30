export module qcm.vui_ui:playback;
import :images.covers;
import :components.page_scrollbar;
import :l10n.playback;
import :memory;
import :playback.presence;
import rstd;
import vui.material3;
import :playback.lyrics;

using namespace rstd::prelude;
using namespace rstd::literals;
using namespace vui;
using namespace vui::compose;
using rstd::cmp::max;
using rstd::cmp::min;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace playback_detail
{
constexpr Scalar seek_track_width    = 220;
constexpr Scalar seek_time_width     = 38;
constexpr Scalar seek_gap            = 5;
constexpr Scalar seek_row_width      = seek_track_width + 2 * (seek_time_width + seek_gap);
constexpr Scalar playback_pane_inset = 16;
} // namespace
} // namespace qcm::vui_ui

export namespace qcm::vui_ui
{
struct QueueEntryId {
    rstd::uint64_t value {};
    friend auto    operator==(const QueueEntryId&, const QueueEntryId&) -> bool = default;
};

struct PlaybackTime {
    Scalar      seconds {};
    friend auto operator==(const PlaybackTime&, const PlaybackTime&) -> bool = default;
};

struct VolumeLevel {
    Scalar      ratio { 1 };
    friend auto operator==(const VolumeLevel&, const VolumeLevel&) -> bool = default;
};

struct PlaybackBuffer {
    Scalar      begin {}, end {};
    friend auto operator==(const PlaybackBuffer&, const PlaybackBuffer&) -> bool = default;
};

struct PlaybackTrack {
    QueueEntryId      entry_id;
    SmallStr          title, artist, album;
    Option<ImageData> cover;
    i64               song_id {};
};

enum class PlaybackOrder
{
    Sequential,
    RepeatQueue,
    RepeatTrack,
    Shuffle
};

struct PlaybackState {
    Rc<const PlaybackTrack> track;
    PlaybackTime            duration;
    VolumeLevel             volume;
    Serial                  source_epoch {};
    PlaybackOrder           order { PlaybackOrder::Sequential };
    bool                    random_playback {};
    bool                    connected {}, playing {}, can_previous {}, can_next {}, seekable {};
    bool can_play_pause { true }, can_set_volume { true }, can_change_order { true };
    bool busy {};
    PlaybackBarMode         bar_mode { PlaybackBarMode::Hidden };

    auto entry_id() const -> QueueEntryId { return track ? track->entry_id : QueueEntryId {}; }

    friend auto operator==(const PlaybackState& a, const PlaybackState& b) -> bool {
        return a.track.get() == b.track.get() && a.duration == b.duration && a.volume == b.volume &&
               a.source_epoch == b.source_epoch && a.order == b.order &&
               a.random_playback == b.random_playback && a.connected == b.connected &&
               a.playing == b.playing && a.can_previous == b.can_previous &&
               a.can_next == b.can_next && a.seekable == b.seekable &&
               a.can_play_pause == b.can_play_pause && a.can_set_volume == b.can_set_volume &&
               a.can_change_order == b.can_change_order && a.busy == b.busy &&
               a.bar_mode == b.bar_mode;
    }
};

struct PlaybackPosition {
    QueueEntryId           entry_id;
    Serial                 source_epoch {};
    PlaybackTime           position;
    Option<PlaybackBuffer> buffer;

    friend auto operator==(const PlaybackPosition&, const PlaybackPosition&) -> bool = default;
};

struct PlaybackPositionSource {
    vui::state::Value<PlaybackPosition> live;
    PlaybackPosition                   sample;

    auto has_live_value() const -> bool { return live.id() != vui::state::NodeId {}; }
};

// The preview supplies a fixed playback sample instead of a Store value.
struct PlaybackSnapshot : PlaybackState {
    PlaybackTime           position;
    Option<PlaybackBuffer> buffer;

    auto position_source() const -> PlaybackPositionSource {
        return { .sample = { entry_id(), source_epoch, position, buffer } };
    }
};

struct QueueEntry {
    QueueEntryId entry_id;
    SmallStr     title, artist;
    i64          song_id {};
};

using QueueRowList = Vec<QueueEntry, rstd::alloc::SharedAllocator>;

struct QueueSnapshot {
    SmallStr title;
    // Entry IDs must be unique within the queue and stable across snapshots.
    Rc<const QueueRowList> entries;
    Option<QueueEntryId>      current_entry_id;
    bool                      connected {}, can_jump {}, can_remove {}, can_restart_radio {};
    bool                      radio {}, exhausted {};

    QueueSnapshot() = default;
    QueueSnapshot(const QueueSnapshot& other)
        : title(other.title.clone()),
          entries(other.entries),
          current_entry_id(other.current_entry_id),
          connected(other.connected),
          can_jump(other.can_jump),
          can_remove(other.can_remove),
          can_restart_radio(other.can_restart_radio),
          radio(other.radio),
          exhausted(other.exhausted) {}
    QueueSnapshot(QueueSnapshot&&) = default;
    auto operator=(QueueSnapshot other) -> QueueSnapshot& {
        title             = rstd::move(other.title);
        entries           = rstd::move(other.entries);
        current_entry_id  = other.current_entry_id;
        connected         = other.connected;
        can_jump          = other.can_jump;
        can_remove        = other.can_remove;
        can_restart_radio = other.can_restart_radio;
        radio             = other.radio;
        exhausted         = other.exhausted;
        return *this;
    }
};

enum class PlaybackControl
{
    Expand,
    Collapse,
    ShowLyrics,
    HideLyrics,
    OpenQueue,
    Play,
    Pause,
    Previous,
    Next,
    CycleOrder,
    ClearQueue,
    RestartRadio
};

struct SeekRequest {
    QueueEntryId entry_id;
    PlaybackTime position;
    Serial       source_epoch {};
};

struct MoveQueueEntry {
    QueueEntryId entry_id;
    // An absent anchor appends the entry.
    Option<QueueEntryId> before;
};

struct PlaybackActions {
    Option<Action<void(PlaybackControl)>> control;
    Option<Action<void(SeekRequest)>>     seek;
    Option<Action<void(VolumeLevel)>>     set_volume;
    Option<Action<void(QueueEntryId)>>    select_entry, remove_entry;
    Option<Action<void(MoveQueueEntry)>>  move_entry;

    PlaybackActions() = default;
    PlaybackActions(const PlaybackActions& other)
        : control(other.control.clone()),
          seek(other.seek.clone()),
          set_volume(other.set_volume.clone()),
          select_entry(other.select_entry.clone()),
          remove_entry(other.remove_entry.clone()),
          move_entry(other.move_entry.clone()) {}
    PlaybackActions(PlaybackActions&&)                    = default;
    auto operator=(PlaybackActions&&) -> PlaybackActions& = default;
    auto operator=(const PlaybackActions& other) -> PlaybackActions& {
        return *this = PlaybackActions(other);
    }
};

using PlaybackIcon = mat::VectorIcon (*)();

struct PlaybackIcons {
    PlaybackIcon play {}, pause {}, previous {}, next {}, queue {}, collapse {}, track {},
        current {};
    PlaybackIcon remove {}, clear {}, restart {}, mute {}, volume_down {}, volume_up {};
    PlaybackIcon sequential {}, repeat_queue {}, repeat_track {}, shuffle {};
    PlaybackIcon drag_handle {};
};

struct PlaybackVolumePopup {
    vui::compose::NodeRef anchor;
    mat::ClickAction      open;
};

struct PlaybackViewOptions {
    Scalar                          width { 360 };
    PlaybackIcons                   icons;
    vui::Scalar                     height { 500 };
    LyricsData                      lyrics;
    PlaybackIcon                    lyrics_icon {};
    bool                            lyrics_only {};
    Rc<const vui::compose::Content> detail_actions;
    Rc<const PlaybackVolumePopup>   volume_popup;
    bool                            show_lyrics { true };
    Rc<const vui::compose::Content> favorite;
    LyricsFeedback                  lyrics_feedback;
    bool                            transparent_background {};
    bool                            compact_play_button {};
};

struct PlaybackBarActions {
    Option<mat::ClickAction>        open_album, open_artists;
    Rc<const vui::compose::Content> more;

    auto clone() const -> PlaybackBarActions {
        return { open_album.clone(), open_artists.clone(), more };
    }
};

constexpr vui::Scalar lyrics_split_width = 2 * (playback_detail::seek_row_width + 2 * playback_detail::playback_pane_inset);

constexpr auto play_bar_is_wide(Scalar width) -> bool { return width >= 650; }

constexpr auto play_bar_height(Scalar width) -> Scalar {
    return play_bar_is_wide(width) ? 104 : 72;
}

struct QueueViewOptions {
    Scalar                   width { 360 }, viewport_height { 320 };
    LazyState                scroll;
    PlaybackIcons            icons;
    Scalar                   bottom_inset {};
    Rc<const RemountContent> radio_header;
};

} // namespace qcm::vui_ui

export template<>
struct rstd::Impl<rstd::clone::Clone, qcm::vui_ui::PlaybackBarActions>
    : rstd::DefaultInImpl<rstd::clone::Clone, qcm::vui_ui::PlaybackBarActions> {
    auto clone() const -> qcm::vui_ui::PlaybackBarActions { return self().clone(); }
};

export namespace qcm::vui_ui
{
[[vui::compose]]
auto mini_play_bar(PlaybackState snapshot, PlaybackPositionSource position, PlaybackActions actions,
                   PlaybackViewOptions options = {}, PlaybackBarActions media = {}) -> Element;

[[vui::compose]]
auto mini_play_bar(PlaybackSnapshot snapshot, PlaybackActions actions,
                   PlaybackViewOptions options = {}, PlaybackBarActions media = {}) -> Element;

[[vui::compose]]
auto now_playing_page(PlaybackState snapshot, PlaybackPositionSource position,
                      PlaybackActions actions, PlaybackViewOptions options = {}) -> Element;

[[vui::compose]]
auto now_playing_page(PlaybackSnapshot snapshot, PlaybackActions actions,
                      PlaybackViewOptions options = {}) -> Element;

[[vui::compose]]
auto play_queue_actions(const QueueSnapshot& snapshot, const PlaybackActions& actions,
                        const PlaybackIcons& icons, Option<String> restart_label = {},
                        bool restart_busy = false) -> Element;

auto queue_content_height(const QueueSnapshot& snapshot) -> Scalar;

auto queue_radio_header_height(const LazyLayoutInfo& layout) -> Option<Scalar>;

[[vui::compose]]
auto play_queue(QueueSnapshot snapshot, PlaybackActions actions, QueueViewOptions options = {})
    -> Element;
} // namespace qcm::vui_ui
