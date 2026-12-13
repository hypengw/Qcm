export module qcm.vui_ui:pages.comments.session;
import :memory;
import :backend.comments;
import :media.browse;
import :pages.comments;
import qcm.protocol.wire;
import rstd;
import vui.controls;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;
namespace wire = qcm::protocol::wire;

namespace qcm::vui_ui
{
namespace
{
struct CommentList {
    vui::PageId           id;
    SmallStr              parent;
    CommentOrder          requested {};
    StoreVector<SmallStr> ids { store_allocator() };
    StoreSet<SmallStr>    seen = StoreSet<SmallStr>::make_in(store_allocator());
    CommentPageView       view;
    Option<SmallStr>      token;
    i32                   pending;
    u64                   read_revision;
    bool                  appending {};
};

struct CommentRecord {
    CommentEntry entry;
    u64          reaction_revision;
};
} // namespace

export class CommentSession {
    Option<MediaKey>                   item_;
    SmallStr                           title_, scope_;
    i64                                provider_id_;
    u64                                epoch_, revision_;
    vui::Serial                        publication_ {};
    StoreVector<CommentList>           pages_ { store_allocator() };
    Rc<const StoreVector<vui::PageId>> page_ids_;
    StoreMap<SmallStr, CommentRecord>  records_ =
        StoreMap<SmallStr, CommentRecord>::make_in(store_allocator());
    StoreMap<i32, SmallStr> reactions_ = StoreMap<i32, SmallStr>::make_in(store_allocator());

    auto active() -> CommentList& { return pages_[pages_.len() - usize(1)]; }

    void add_page(SmallStr parent = {}) {
        pages_.push({ .id = vui::new_page_id(), .parent = rstd::move(parent) });
        page_ids_ = {};
    }

    void invalidate() {
        const auto order = pages_[usize()].requested;
        scope_           = {};
        provider_id_     = {};
        epoch_           = {};
        pages_           = StoreVector<CommentList>(store_allocator());
        records_         = StoreMap<SmallStr, CommentRecord>::make_in(store_allocator());
        reactions_       = StoreMap<i32, SmallStr>::make_in(store_allocator());
        add_page();
        active().requested        = order;
        active().view.order       = order;
        active().view.local_error = CommentPageError::ContextChanged;
    }

    void merge(CommentList& page, CommentEntry entry) {
        if (entry.id.is_empty()) return;
        if (page.seen.insert(entry.id.clone())) page.ids.push(entry.id.clone());
        auto previous = records_.get_mut(entry.id);
        if (! previous) {
            auto id = entry.id.clone();
            (void)records_.insert(rstd::move(id), { rstd::move(entry), {} });
            return;
        }
        auto& record = **previous;
        // A read already in flight must not overwrite a completed reaction.
        if (record.entry.pending || page.read_revision < record.reaction_revision) {
            entry.liked      = record.entry.liked.clone();
            entry.like_count = record.entry.like_count.clone();
            entry.pending    = record.entry.pending;
            entry.uncertain  = record.entry.uncertain;
        }
        record.entry = rstd::move(entry);
    }

    void accept(CommentList& list, BackendCommentPage page) {
        auto& view = list.view;
        if (page.supported) {
            if (! scope_.is_empty() && (scope_ != page.scope || provider_id_ != page.provider_id ||
                                        epoch_ != page.epoch)) {
                invalidate();
                return;
            }
            if (page.has_more &&
                (! page.next_token || page.next_token->is_empty() || page.rows.is_empty() ||
                 (list.token && *list.token == *page.next_token))) {
                view.local_error = CommentPageError::ContinuationFailed;
                return;
            }
            scope_       = rstd::move(page.scope);
            provider_id_ = page.provider_id;
            epoch_       = page.epoch;
        }
        if (! list.appending || ! page.supported) {
            list.ids  = StoreVector<SmallStr>(store_allocator());
            list.seen = StoreSet<SmallStr>::make_in(store_allocator());
        }
        for (auto& row : page.rows) merge(list, rstd::move(row));
        list.token     = rstd::move(page.next_token);
        view.total     = rstd::move(page.total);
        view.order     = page.order;
        view.supported = page.supported;
        view.loaded    = true;
        view.has_more  = page.has_more;
        view.can_reply = page.can_reply;
        view.can_like  = page.can_like;
        view.latest    = page.latest;
        view.hot       = page.hot;
    }

    auto snapshot_at(usize depth) const -> CommentDialogView {
        const auto&               list = pages_[depth];
        auto                      view = list.view.clone();
        StoreVector<CommentEntry> rows { store_allocator() };
        rows.reserve(list.ids.len());
        for (const auto& id : list.ids.as_slice())
            if (auto record = records_.get(id)) rows.push((**record).entry.clone());
        view.rows = make_store_rc<StoreVector<CommentEntry>>(rstd::move(rows)).to_const();
        if (auto parent = records_.get(list.parent))
            view.parent = Some(make_store_rc<CommentEntry>((**parent).entry.clone()).to_const());
        return { title_.clone(), list.id, rstd::move(view), u32(depth.to_primitive()) };
    }

public:
    auto opened() const -> bool { return item_.is_some(); }

    void open(MediaKey item, ref<str> title) {
        close();
        item_  = Some(rstd::move(item));
        title_ = store_text(title);
        add_page();
    }

    void close() {
        item_        = None();
        title_       = {};
        scope_       = {};
        provider_id_ = {};
        epoch_       = {};
        pages_       = StoreVector<CommentList>(store_allocator());
        page_ids_    = {};
        records_     = StoreMap<SmallStr, CommentRecord>::make_in(store_allocator());
        reactions_   = StoreMap<i32, SmallStr>::make_in(store_allocator());
    }

    auto navigation_snapshot() -> CommentNavigationView {
        if (! opened()) return {};
        if (! page_ids_) {
            StoreVector<vui::PageId> ids { store_allocator() };
            ids.reserve(pages_.len());
            for (const auto& page : pages_.as_slice()) ids.push(vui::PageId(page.id));
            page_ids_ = make_store_rc<StoreVector<vui::PageId>>(rstd::move(ids)).to_const();
        }
        return { page_ids_,
                 make_store_rc<CommentDialogView>(snapshot_at(pages_.len() - usize(1))).to_const(),
                 ++publication_ };
    }

    auto project_page(vui::PageId id, vui::Serial publication) const -> Option<CommentDialogView> {
        if (publication != publication_) return None();
        for (usize i; i < pages_.len(); ++i)
            if (pages_[i].id == id) return Some(snapshot_at(i));
        return None();
    }

    auto back(vui::PageId from, vui::PageId to) -> bool {
        if (pages_.len() <= usize(1) || active().id != from ||
            pages_[pages_.len() - usize(2)].id != to)
            return false;
        (void)pages_.pop();
        page_ids_ = {};
        return true;
    }

    auto replies(vui::PageId from, ref<str> parent) -> bool {
        if (! opened() || active().id != from || scope_.is_empty() || ! active().view.can_reply ||
            ! active().seen.contains(parent))
            return false;
        const auto record = records_.get(parent);
        if (! record) return false;
        const auto& count = (**record).entry.reply_count;
        if (! count || *count == u64()) return false;
        add_page((**record).entry.id.clone());
        return true;
    }

    auto sort(CommentOrder order) -> bool {
        if (! opened()) return false;
        auto& list = active();
        if (! list.parent.is_empty() || order == list.view.order ||
            (order == CommentOrder::Latest ? ! list.view.latest : ! list.view.hot))
            return false;
        list.requested = order;
        // Recreate the scroller for a different ordering, but keep provider capabilities.
        list.id          = vui::new_page_id();
        page_ids_        = {};
        list.ids         = StoreVector<SmallStr>(store_allocator());
        list.seen        = StoreSet<SmallStr>::make_in(store_allocator());
        list.view.loaded = false;
        list.view.order  = order;
        list.view.total  = None();
        return true;
    }

private:
    auto load_page(CommentList& list, bool more, auto send) -> bool {
        if (more && (! list.view.has_more || ! list.token || list.view.busy)) return false;
        if (! more) {
            list.pending       = {};
            list.token         = None();
            list.view.has_more = false;
        }
        list.view.error       = {};
        list.view.local_error = {};
        list.appending        = more;
        list.read_revision    = ++revision_;
        auto request = comments_request(*item_,
                                        list.requested,
                                        list.token ? Some(list.token->as_str()) : None<ref<str>>(),
                                        list.parent.as_str(),
                                        scope_.as_str());
        if (! request) {
            list.view.busy        = false;
            list.view.local_error = CommentPageError::Unavailable;
            return true;
        }
        auto serial = send(request->type, rstd::move(request->payload));
        if (serial.is_ok()) {
            list.pending   = *serial;
            list.view.busy = true;
        } else {
            list.view.busy  = false;
            list.view.error = store_text(serial.unwrap_err().as_str());
        }
        return true;
    }

public:
    auto load(bool more, auto send) -> bool { return opened() && load_page(active(), more, send); }

    auto toggle_like(ref<str> id, auto send, const auto& notify) -> bool {
        if (! opened() || scope_.is_empty() || ! active().view.can_like ||
            (! active().seen.contains(id) && active().parent != id))
            return false;
        auto found = records_.get_mut(id);
        if (! found) return false;
        auto& record = **found;
        auto& entry  = record.entry;
        if (! entry.liked || entry.deleted || entry.pending || entry.uncertain) return false;
        auto request = comment_like_request(*item_, id, ! *entry.liked, scope_.as_str());
        if (! request) return false;
        auto serial = send(request->type, rstd::move(request->payload));
        if (serial.is_err()) {
            notify(rstd::move(serial).unwrap_err());
        } else {
            entry.pending            = true;
            record.reaction_revision = ++revision_;
            (void)reactions_.insert(*serial, entry.id.clone());
        }
        return true;
    }

    auto receive(const wire::M_QcmMessage& message, auto send, const auto& notify) -> bool {
        if (! opened() || message.f_id == i32()) return false;
        for (usize i; i < pages_.len(); ++i) {
            auto& list = pages_[i];
            if (list.pending != message.f_id) continue;
            list.pending   = {};
            list.view.busy = false;
            auto result    = project_comments(message, ! list.parent.is_empty());
            if (result.is_err())
                list.view.error = store_text(result.unwrap_err().as_str());
            else
                accept(list, rstd::move(result).unwrap());
            return true;
        }
        auto id = reactions_.remove(message.f_id);
        if (! id) return false;
        auto record = records_.get_mut(*id);
        if (! record) return true;
        auto  result                 = project_comment_like(message);
        auto& entry                  = (**record).entry;
        entry.pending                = false;
        (**record).reaction_revision = ++revision_;
        if (result.is_err()) {
            entry.uncertain = true;
            notify(rstd::move(result).unwrap_err());
            for (usize i; i < pages_.len(); ++i)
                if (pages_[i].seen.contains(*id)) (void)load_page(pages_[i], false, send);
            return true;
        }
        if (result->like_count) {
            entry.like_count = result->like_count.clone();
        } else if (entry.liked && *entry.liked != result->liked && entry.like_count) {
            if (result->liked && *entry.like_count < u64::MAX)
                ++*entry.like_count;
            else if (! result->liked && *entry.like_count > u64())
                --*entry.like_count;
        }
        entry.liked = Some(bool(result->liked));
        return true;
    }

    auto update_providers(const wire::M_ProviderStatusMsg& status) -> bool {
        if (! opened() || provider_id_ <= i64()) return false;
        for (const auto& provider : status.f_statuses.as_slice()) {
            if (! provider->f_id || (*provider->f_id)->f_value != provider_id_) continue;
            if (provider->f_epoch == epoch_) return false;
            invalidate();
            return true;
        }
        if (! status.f_full) return false;
        invalidate();
        return true;
    }
};
} // namespace qcm::vui_ui
