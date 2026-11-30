export module qcm.vui_ui:playback.lyrics;
import :memory;
import rstd;
import vui.compose;

using namespace rstd::prelude;
using namespace vui;
using namespace vui::compose;
using rstd::rc::Rc;

namespace cx  = vui::compose;

export namespace qcm::vui_ui
{
struct LyricLine {
    vui::Serial id;
    vui::Scalar seconds;
    SmallStr    text;
    bool        timed { true };
};

// Lines have unique stable IDs. Timed lines are sorted by seconds before untimed lines.
using LyricLines = StoreVector<LyricLine>;
using LyricsData = Rc<const LyricLines>;

enum class LyricsErrorKind
{
    LoadFailed,
    Unsupported
};

struct LyricsError {
    LyricsErrorKind        kind { LyricsErrorKind::LoadFailed };
    rstd::string::SmallStr detail;
};

struct LyricsFeedback {
    bool                         loading {};
    Rc<const LyricsError>        error;
    Rc<const cx::Action<void()>> retry;
};
} // namespace qcm::vui_ui

export namespace qcm::vui_ui
{
[[vui::compose]]
auto lyrics_pane(LyricsData lyrics, vui::compose::Key entry, Scalar position, Size size,
                 bool visible, Option<Action<void(Scalar)>> seek, LyricsFeedback feedback = {},
                 bool playback_busy = false) -> Element;
} // namespace qcm::vui_ui
