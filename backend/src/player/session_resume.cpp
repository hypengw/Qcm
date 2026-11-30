module qcm.backend;
import :player.session;
import :player.radio_resume;
import :api.radio;
import :db.database;
import :db.query.player;
import :db.state.playback_resume;
import rstd.log;

using rstd::async::coro;
using rstd::path::PathBuf;
using rstd::time::Duration;
using rstd::time::Instant;
using namespace rstd::prelude;

namespace qcm::backend
{
auto PlayerSession::resume_stamp() const -> ResumeStamp {
    ResumeStamp stamp { queue_.content_revision(), radio_resume_revision_, queue_.current_index() };
    if (auto current = queue_.current_entry_id()) {
        if (resume_position_.is_some() && resume_position_->entry == *current)
            stamp.position_ms = resume_position_->milliseconds;
        else if (source_entry_id_ == current)
            stamp.position_ms = state_.position_ms.max(i64());
    }
    return stamp;
}

auto PlayerSession::save_resume(bool flush) -> coro<empty> {
    const auto stamp  = resume_stamp();
    const bool paused = ! state_.busy && state_.playback_state != i32();
    if (! flush && last_resume_failure_.is_some() &&
        last_resume_failure_->elapsed() < Duration::from_secs(u64(2)))
        co_return empty {};

    const bool radio   = radio_id_ > i64();
    const bool moved   = stamp.index != saved_resume_.index;
    bool       replace = resume_needs_replace_ || stamp.contents != saved_resume_.contents ||
                         stamp.radio != saved_resume_.radio || (radio && moved);
    if (! replace && ! moved && stamp.position_ms == saved_resume_.position_ms &&
        ! (flush && radio))
        co_return empty {};
    if (! flush && ! replace && ! moved && ! paused && last_resume_write_.is_some() &&
        last_resume_write_->elapsed() < Duration::from_secs(u64(15)))
        co_return empty {};

    Option<PlaybackResumeRadio> checkpoint;
    if (radio_session_.is_some() && stamp.index >= i32())
        checkpoint = capture_radio_resume(*providers_.get(), *radios_.get(), radio_session_->id());
    const bool has_checkpoint = checkpoint.is_some();
    replace                   = replace || has_checkpoint != resume_has_radio_;
    if (! replace && radio && ! has_checkpoint) {
        saved_resume_ = stamp;
        co_return empty {};
    }

    // The live radio cursor is relative to the full queue; only a small window is on disk.
    const auto offset = radio && stamp.index > i32() ? stamp.index - i32(1) : i32();
    const auto index  = stamp.index - offset;
    Result<empty, sqlito::Error> saved = Ok(empty {});
    if (replace) {
        PlaybackResume snapshot;
        if (! radio || has_checkpoint) {
            auto begin = usize(static_cast<rstd::size_t>(offset.to_primitive()));
            auto end   = radio ? (begin + PlaybackResumeRadio::max_songs).min(queue_.ids().len())
                               : queue_.ids().len();
            snapshot.song_ids = Vec<i64>::with_capacity(end - begin);
            for (auto i = begin; i < end; ++i) snapshot.song_ids.push(i64(queue_.ids()[i]));
            if (! snapshot.song_ids.is_empty()) snapshot.name = name_.clone();
            snapshot.current_index = index;
            snapshot.position_ms   = stamp.position_ms;
            snapshot.radio         = rstd::move(checkpoint);
        }
        saved = co_await database_run(db_.clone(),
                                      [snapshot = rstd::move(snapshot)](sqlito::Connection& db) {
                                          return replace_playback_resume(db, snapshot);
                                      });
    } else if (moved || stamp.position_ms != saved_resume_.position_ms) {
        saved = co_await database_run(
            db_.clone(), [index, position = stamp.position_ms](sqlito::Connection& db) {
                return update_playback_resume_cursor(db, index, position);
            });
    }
    if (saved.is_err()) {
        last_resume_failure_ = Some(Instant::now());
        rstd::log::warn("cannot save playback resume: {}", saved.unwrap_err());
        co_return empty {};
    }
    saved_resume_         = stamp;
    resume_has_radio_     = has_checkpoint;
    resume_needs_replace_ = false;
    last_resume_write_    = Some(Instant::now());
    last_resume_failure_  = None();
    if (auto imported = imported_radio_file_.take()) {
        auto removed = remove_legacy_radio_resume(imported->as_path());
        if (removed.is_err()) rstd::log::warn("{}", removed.unwrap_err());
    }
    co_return empty {};
}

auto PlayerSession::persist_resume(rstd::rc::Weak<PlayerSession>     weak,
                                   rstd::async::watch::Receiver<u64> changes) -> coro<empty> {
    while ((co_await changes.changed()).is_ok()) {
        auto session = weak.upgrade();
        if (! session || session->get()->stopping_) break;
        co_await session->get()->save_resume();
    }
    co_return empty {};
}

auto PlayerSession::restore_resume(Option<PathBuf> legacy_file) -> coro<empty> {
    auto loaded = co_await database_run(db_.clone(), load_playback_resume);
    if (loaded.is_err()) {
        rstd::log::warn("cannot load playback resume: {}", loaded.unwrap_err());
        co_return empty {};
    }
    auto resume = rstd::move(loaded).unwrap();
    if (resume.is_none() && legacy_file.is_some()) {
        auto legacy = load_legacy_radio_resume(legacy_file->as_path());
        if (legacy.is_err()) {
            rstd::log::warn("{}", legacy.unwrap_err());
            co_return empty {};
        }
        resume = rstd::move(legacy).unwrap();
        if (resume.is_some()) imported_radio_file_ = rstd::move(legacy_file);
    }
    if (resume.is_none()) co_return empty {};
    resume_needs_replace_ = resume->pruned || imported_radio_file_.is_some();

    Option<RestoredRadioPage> radio_page;
    if (resume->radio.is_some()) {
        resume_needs_replace_ = true;
        auto restored         = co_await restore_radio_page_async(
            *providers_.get(), *radios_.get(), coordinator_, db_.clone(), *resume);
        if (restored.is_err()) {
            rstd::log::warn("cannot restore radio queue: {}", restored.unwrap_err());
            co_return empty {};
        }
        radio_page = rstd::move(restored).unwrap();
        if (radio_page.is_none()) co_return empty {};
    }

    Option<PlayerTrack> track;
    if (resume->current_index >= i32()) {
        auto index        = usize(static_cast<rstd::size_t>(resume->current_index.to_primitive()));
        auto loaded_track = co_await database_run(
            db_.clone(), [id = resume->song_ids[index]](sqlito::Connection& db) {
                return player_track(db, id);
            });
        if (loaded_track.is_ok() && loaded_track->can_play)
            track = Some(rstd::move(loaded_track).unwrap());
        else {
            resume->current_index = i32(-1);
            resume->position_ms   = i64();
            resume_needs_replace_ = true;
        }
    }
    if (radio_page.is_some()) {
        auto lease = radios_.get()->retain_for_playback(radio_page->page.session_id.as_str());
        if (track.is_none() || lease.is_none() || stopping_) {
            co_await radios_.get()->close(*providers_.get(),
                                          coordinator_,
                                          db_.clone(),
                                          rstd::move(radio_page->page.session_id));
            co_return empty {};
        }
        (void)queue_.set_shuffle(false);
        (void)queue_.set_loop_mode(LoopMode::None);
        (void)queue_.set_random_mode(false);
        if (resume->name.is_empty()) resume->name = rstd::move(radio_page->name);
        auto replaced =
            queue_.replace(rstd::move(radio_page->page.song_ids), resume->current_index);
        if (replaced.is_err()) {
            co_await radios_.get()->close(*providers_.get(),
                                          coordinator_,
                                          db_.clone(),
                                          rstd::move(radio_page->page.session_id));
            co_return empty {};
        }
        radio_id_      = resume->radio->queue_id;
        radio_session_ = rstd::move(lease);
        update_radio(radio_page->page);
        resume_has_radio_     = imported_radio_file_.is_none();
        resume_needs_replace_ = ! resume_has_radio_ || resume->current_index > i32(1);
    } else {
        auto replaced = queue_.replace(rstd::move(resume->song_ids), resume->current_index);
        if (replaced.is_err()) {
            rstd::log::warn("cannot restore playback queue: {}", replaced.unwrap_err());
            co_return empty {};
        }
    }
    name_ = rstd::move(resume->name);
    if (track.is_some()) {
        auto position = resume->position_ms.min(i64(i32::MAX.to_primitive()));
        if (track->duration > i64()) position = position.min(track->duration);
        track_           = rstd::move(track);
        resume_position_ = Some(ResumePosition { *queue_.current_entry_id(), position });
    }
    saved_resume_      = resume_stamp();
    last_resume_write_ = Some(Instant::now());
    if (imported_radio_file_.is_some()) co_await save_resume(true);
    co_return empty {};
}
} // namespace qcm::backend
