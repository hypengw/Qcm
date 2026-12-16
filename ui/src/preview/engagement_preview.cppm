export module qcm.vui_ui:preview.engagement_preview;
import :media.browse;
import :memory;
import :preview.engagement;
import :settings;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

export namespace qcm::vui_ui::preview
{
struct CommentSession {
    MediaKey                     item;
    SmallStr                     title;
    vui::compose::FocusRequester restore;
    CommentStatus                status { CommentStatus::Loading };
    bool                         retry {};
};

using CommentSessionRef = rstd::rc::Rc<const CommentSession>;

struct SyncRun {
    SettingsId         provider;
    ProviderSyncStatus status;
};

using SyncRuns = rstd::rc::Rc<const Vec<SyncRun>>;

struct EngagementState {
    CommentSessionRef comments;
    SyncRuns          sync;

    friend auto operator==(const EngagementState& a, const EngagementState& b) -> bool {
        return CommentSessionRef::ptr_eq(a.comments, b.comments) &&
               SyncRuns::ptr_eq(a.sync, b.sync);
    }
};

auto comments_snapshot(const CommentSession& session) -> CommentSnapshotRef {
    CommentSnapshot result { .title = session.title.clone(), .status = session.status };
    if (session.status == CommentStatus::Ready) {
        result.rows.push({ store_text("Mina"_str),
                           store_text("2 days ago"_str),
                           store_text("I keep coming back to this one."_str) });
        result.rows.push({ store_text("Sam"_str),
                           store_text("5 days ago"_str),
                           store_text("The ending is worth waiting for."_str) });
    }
    return make_store_rc<CommentSnapshot>(rstd::move(result)).to_const();
}

auto sync_snapshot(const SettingsSnapshot& settings, const SyncRuns& runs) -> SyncSnapshotRef {
    SyncSnapshot snapshot;
    for (const auto& provider : settings.providers) {
        auto status = ProviderSyncStatus::Idle;
        if (runs) {
            for (const auto& run : *runs.get()) {
                if (run.provider == provider.id) status = run.status;
            }
        }
        snapshot.providers.push({ { provider.id }, provider.name.clone(), status, { 12, 5, 48 } });
    }
    return rstd::rc::make_rc<SyncSnapshot>(rstd::move(snapshot)).to_const();
}

class EngagementPreview {
    vui::state::Cell<EngagementState> state_;
    CommentSessionRef                 pending_comment_;
    SyncRuns                          pending_sync_;

public:
    explicit EngagementPreview(vui::state::Cell<EngagementState> state)
        : state_(rstd::move(state)) {}

    auto value() const -> vui::state::Value<EngagementState> { return state_.value(); }

    void open(MediaKey item, String title, vui::compose::FocusRequester restore) {
        if (const auto current = vui::state::read(value())) {
            auto next = current->value();
            next.comments =
                make_store_rc<CommentSession>(CommentSession { rstd::move(item),
                                                               store_text(title.as_str()),
                                                               rstd::move(restore) })
                    .to_const();
            (void)state_.set(rstd::move(next));
        }
    }

    void close() {
        if (const auto current = vui::state::read(value()); current && current->value().comments) {
            auto       next  = current->value();
            const auto focus = next.comments->restore;
            next.comments    = {};
            if (state_.set(rstd::move(next)).is_ok()) (void)focus.request_focus_when_ready();
        }
    }

    void retry() {
        if (const auto current = vui::state::read(value());
            current && current->value().comments &&
            current->value().comments->status == CommentStatus::Error) {
            auto        next = current->value();
            const auto& old  = *next.comments.get();
            next.comments =
                make_store_rc<CommentSession>(
                    CommentSession {
                        old.item, old.title.clone(), old.restore, CommentStatus::Loading, true })
                    .to_const();
            (void)state_.set(rstd::move(next));
        }
    }

    void sync(SettingsId id) {
        if (! id) return;
        if (const auto current = vui::state::read(value())) {
            auto next = current->value();
            auto runs = rstd::rc::make_rc<Vec<SyncRun>>();
            if (next.sync) {
                for (const auto& run : *next.sync.get()) {
                    if (run.provider != id)
                        runs.get()->push(SyncRun(run));
                    else if (run.status == ProviderSyncStatus::Busy)
                        return;
                }
            }
            runs.get()->push({ id, ProviderSyncStatus::Busy });
            next.sync = runs.to_const();
            (void)state_.set(rstd::move(next));
        }
    }

    auto present() -> bool {
        const auto current = vui::state::read(value());
        if (! current) return false;
        auto next = current->value();
        bool changed {}, repaint {};
        if (next.comments && next.comments->status == CommentStatus::Loading) {
            if (! CommentSessionRef::ptr_eq(pending_comment_, next.comments)) {
                pending_comment_ = next.comments;
                repaint          = true;
            } else {
                const auto& old    = *next.comments.get();
                auto        status = CommentStatus::Ready;
                if (old.item.kind == MediaKind::Song && ! old.retry) status = CommentStatus::Error;
                if (old.item.kind == MediaKind::Album && old.item.id.as_str() == "3"_str)
                    status = CommentStatus::Empty;
                next.comments =
                    make_store_rc<CommentSession>(
                        CommentSession {
                            old.item, old.title.clone(), old.restore, status, old.retry })
                        .to_const();
                pending_comment_ = {};
                changed          = true;
            }
        } else {
            pending_comment_ = {};
        }
        if (next.sync) {
            bool has_busy = false;
            for (const auto& run : *next.sync.get())
                has_busy |= run.status == ProviderSyncStatus::Busy;
            if (! has_busy) {
                pending_sync_ = {};
            } else if (! SyncRuns::ptr_eq(pending_sync_, next.sync)) {
                pending_sync_ = next.sync;
                repaint       = true;
            } else {
                auto runs = rstd::rc::make_rc<Vec<SyncRun>>();
                for (const auto& run : *next.sync.get())
                    runs.get()->push({ run.provider,
                                       run.status == ProviderSyncStatus::Busy
                                           ? ProviderSyncStatus::Finished
                                           : run.status });
                next.sync     = runs.to_const();
                pending_sync_ = {};
                changed       = true;
            }
        }
        if (changed) (void)state_.set(rstd::move(next));
        return changed || repaint;
    }
};

using EngagementHandle = rstd::rc::Rc<EngagementPreview>;
} // namespace qcm::vui_ui::preview
