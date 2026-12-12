export module qcm.vui_ui:preview.connection;
import :icons;
import :l10n.settings;
import :l10n.window;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
enum class ConnectionPhase
{
    Ready,
    Connecting,
    Disconnected
};

[[vui::compose]]
auto connection_page(ConnectionPhase phase, vui::Size size, mat::ClickAction retry,
                     mat::ClickAction open_settings) -> cx::Element {
    using namespace vui;
    const auto       theme   = mat::current_theme();
    const bool       waiting = phase == ConnectionPhase::Connecting;
    auto title = waiting ? l10n::window::connecting_to_qcm() : l10n::window::could_not_connect();
    constexpr Scalar inset   = 16;
    const auto       width =
        rstd::cmp::min(Scalar(380), rstd::cmp::max(Scalar(0), size.width - 2 * inset));
    const auto centered = NodeStyleBuilder {}.horizontal(Alignment::Center).build();
    auto       label    = cx::with_semantics(
        cx::text(title.as_str())
            .format(theme.typography.get(mat::TypographyRole::TitleMedium).format())
            .color(waiting ? theme.colors.on_surface : theme.colors.error)
            .style(centered),
        { .role = SemanticsRole::Text, .label = title.clone() });
    auto control =
        waiting
            ? cx::Stack { mat::circular_progress_indicator(
                              { .extent = Some(Scalar(32)), .label = l10n::window::connecting() }) }
                  .style(centered)
            : mat::button({
                              .label    = l10n::window::retry_connection(),
                              .on_click = retry,
                              .variant  = mat::ButtonVariant::Text,
                          })
                  .style(centered);
    auto body = cx::Column { rstd::move(label), rstd::move(control) }.style(
        NodeStyleBuilder {}
            .width(width)
            .gap(12)
            .horizontal(Alignment::Center)
            .vertical(Alignment::Center)
            .build());
    if (waiting) return cx::Stack { rstd::move(body) };
    auto settings = mat::icon_button({
        .label    = l10n::settings::settings(),
        .on_click = open_settings,
        .content =
            [](const mat::ButtonContentScope& scope) {
                return mat::symbol(icons::settings(), scope.icon_size, scope.color).unwrap();
            },
    });
    return cx::Stack { rstd::move(body),
                       cx::Stack { rstd::move(settings) }.style(NodeStyleBuilder {}
                                                                    .horizontal(Alignment::Start)
                                                                    .vertical(Alignment::End)
                                                                    .padding(inset)
                                                                    .build()) };
}
} // namespace qcm::vui_ui

export namespace qcm::vui_ui::preview
{
class Connection {
    vui::state::Cell<ConnectionPhase> phase_;
    vui::UiSession*                   session_ {};
    vui::MotionRegistration           wake_;
    Option<vui::Serial>               deadline_;

public:
    explicit Connection(vui::state::Cell<ConnectionPhase> phase): phase_(rstd::move(phase)) {}

    auto value() const -> vui::state::Value<ConnectionPhase> { return phase_.value(); }
    auto attach(vui::UiSession& session, rstd::rc::Weak<Connection> owner)
        -> Result<empty, vui::MotionError>;

    auto disconnect() -> bool {
        deadline_ = None();
        return phase_.set(ConnectionPhase::Disconnected).is_ok();
    }

    void retry() {
        const auto current = vui::state::read(value());
        if (! current || current->value() != ConnectionPhase::Disconnected || ! session_) return;
        deadline_ = None();
        if (phase_.set(ConnectionPhase::Connecting).is_ok() &&
            session_->motion().request(wake_.id).is_err())
            (void)disconnect();
    }

    auto sample(vui::MotionContext& clock) -> Result<vui::MotionStatus, vui::MotionError> {
        const auto phase = vui::state::read(value());
        if (! phase || phase->value() != ConnectionPhase::Connecting)
            return Ok(vui::MotionStatus::Idle);
        const auto time = clock.now_ns();
        if (! deadline_)
            deadline_ =
                Some(time + rstd::cmp::min(vui::Serial(900'000'000), ~vui::Serial {} - time));
        if (time < *deadline_) {
            auto wake = clock.request_tick(*deadline_);
            if (wake.is_err()) return Err(wake.unwrap_err());
            return Ok(vui::MotionStatus::Running);
        }
        deadline_ = None();
        (void)phase_.set(ConnectionPhase::Ready);
        return Ok(vui::MotionStatus::Finished);
    }
};

using ConnectionHandle = rstd::rc::Rc<Connection>;
} // namespace qcm::vui_ui::preview

namespace rstd
{
template<>
struct Impl<vui::MotionDriver, qcm::vui_ui::preview::Connection>
    : ImplBase<qcm::vui_ui::preview::Connection> {
    auto sample(vui::MotionContext& context, vui::FrameTiming)
        -> Result<vui::MotionStatus, vui::MotionError> {
        return self().sample(context);
    }
};
} // namespace rstd

namespace qcm::vui_ui::preview
{
auto Connection::attach(vui::UiSession& session, rstd::rc::Weak<Connection> owner)
    -> Result<empty, vui::MotionError> {
    auto wake = session.motion().bind(rstd::move(owner));
    if (wake.is_err()) return Err(wake.unwrap_err());
    session_ = &session;
    wake_    = wake.unwrap();
    return Ok(empty {});
}
} // namespace qcm::vui_ui::preview
