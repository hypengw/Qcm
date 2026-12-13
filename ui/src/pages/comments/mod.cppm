export module qcm.vui_ui:pages.comments;
import :l10n.browse;
import :memory;
import :images.covers;
import :icons;
import :components.page_popup;
import :components.page_scrollbar;
import rstd;
import vui.compose;
import vui.controls;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
enum class CommentOrder
{
    Latest,
    Hot
};

struct CommentSummary {
    SmallStr author, content;
    bool     deleted {};

    auto clone() const -> CommentSummary { return { author.clone(), content.clone(), deleted }; }
};

struct CommentEntry {
    SmallStr                              id, author, avatar, content, time, quote;
    StoreVector<SmallStr>                 previews { store_allocator() };
    Option<bool>                          liked;
    Option<u64>                           like_count, reply_count;
    bool                                  deleted {}, pending {}, uncertain {};
    Option<CommentSummary>                quote_summary;
    Rc<const StoreVector<CommentSummary>> preview_summaries;

    auto clone() const -> CommentEntry {
        return {
            id.clone(),       author.clone(),
            avatar.clone(),   content.clone(),
            time.clone(),     quote.clone(),
            previews.clone(), liked,
            like_count,       reply_count,
            deleted,          pending,
            uncertain,        quote_summary ? Some(quote_summary->clone()) : None<CommentSummary>(),
            preview_summaries
        };
    }
};

enum class CommentPageError
{
    None,
    ContextChanged,
    ContinuationFailed,
    Unavailable
};

struct CommentPageView {
    Rc<const StoreVector<CommentEntry>> rows;
    Option<Rc<const CommentEntry>>      parent;
    Option<u64>                         total;
    CommentOrder                        order {};
    bool busy {}, loaded {}, supported {}, has_more {}, can_reply {}, can_like {}, latest {},
        hot {};
    SmallStr         error;
    CommentPageError local_error {};

    auto failed() const -> bool {
        return local_error != CommentPageError::None || ! error.is_empty();
    }

    auto clone() const -> CommentPageView {
        return { rows,     parent.clone(), total,    order,  busy, loaded,        supported,
                 has_more, can_reply,      can_like, latest, hot,  error.clone(), local_error };
    }
};

struct CommentDialogView {
    SmallStr        title;
    vui::PageId     id;
    CommentPageView page;
    u32             depth {};
};

struct CommentNavigationView {
    Rc<const StoreVector<vui::PageId>> pages;
    Rc<const CommentDialogView>        current;
    vui::Serial                        revision {};
};

using CommentPageProjector = cx::Action<Option<CommentDialogView>(vui::PageId, vui::Serial)>;

struct CommentDialogActions {
    mat::ClickAction                      dismiss, refresh, more;
    cx::Action<void(CommentOrder)>        order;
    cx::Action<bool(vui::PageId, String)> replies;
    cx::Action<void(String)>              toggle_like;
};

struct [[pmacro::derive("rstd::Clone")]] CommentNavigationArgs {
    Rc<const CommentNavigationView> view;
    CommentDialogActions            actions;
    CommentPageProjector            project;
    cx::PopAction                   on_pop;
    vui::Size                       window;
    vui::Size                       pane;
    cx::NavDisplayOptions           options {};
};

[[vui::compose]]
auto comments_navigation(CommentNavigationArgs args) -> cx::Element;
} // namespace qcm::vui_ui
