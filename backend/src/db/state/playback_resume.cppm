export module qcm.backend:db.state.playback_resume;
export import rstd;
export import sqlito;
using namespace rstd::prelude;

export namespace qcm::backend
{
struct PlaybackResumeRadio {
    static constexpr usize max_songs { 16 };

    i64    provider_id {};
    String provider_session_key;
    i64    queue_id {};
    String queue_native_id;
    String checkpoint;
};

struct PlaybackResume {
    static constexpr usize max_songs { 100000 };

    String                      name;
    Vec<i64>                    song_ids;
    i32                         current_index { -1 };
    i64                         position_ms {};
    Option<PlaybackResumeRadio> radio;
    bool                        pruned {};
};

auto load_playback_resume(sqlito::Connection& db) -> Result<Option<PlaybackResume>, sqlito::Error>;
auto replace_playback_resume(sqlito::Connection& db, const PlaybackResume& resume)
    -> Result<empty, sqlito::Error>;
// Replace a pruned snapshot before updating its cursor; indices refer to stored ordinals.
auto update_playback_resume_cursor(sqlito::Connection& db, i32 current_index, i64 position_ms)
    -> Result<empty, sqlito::Error>;
} // namespace qcm::backend
