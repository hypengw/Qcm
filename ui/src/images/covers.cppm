module;
#include <rstd/enum.hpp>

export module qcm.vui_ui:images.covers;
import :images.backdrop_effects;
import :images.backdrop_transition;
import :media.browse;
import ncrequest;
import rstd;
import vui;
import vui.material3;
import vui.render;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::async::RuntimeHandle;
using rstd::async::coro;
using rstd::sync::Arc;
using rstd::sync::Mutex;
using rstd::sync::atomic::Atomic;
namespace cx  = vui::compose;
namespace mat = vui::material3;
namespace http = lifetchto::http;

namespace qcm::vui_ui
{
struct ArtworkStamp {
    ArtworkLoad status;
    vui::Serial image;

    auto operator==(const ArtworkStamp&) const -> bool = default;
};

class CoverSource {
    RSTD_ENUM(CoverSource, (Media, (MediaKey key;)), (ProviderAvatar, (String url;)))

public:
    auto clone() const -> CoverSource {
        return is_Media() ? Media(as_Media().key) : ProviderAvatar(as_ProviderAvatar().url.clone());
    }

    auto value() const -> ref<str> {
        return is_Media() ? as_Media().key.id.as_str() : as_ProviderAvatar().url.as_str();
    }

    auto valid() const -> bool {
        if (! is_Media()) return ! value().is_empty();
        const auto id = rstd::from_str<i64>(value());
        return id && *id > i64();
    }

    auto effect_key() const -> cx::Key {
        return is_Media() ? cx::Key { vui::Serial(as_Media().key.kind) }
                          : cx::Key { "provider-avatar"_str };
    }

    friend auto operator==(const CoverSource& a, const CoverSource& b) -> bool {
        return a.is_Media() ? b.is_Media() && a.as_Media().key == b.as_Media().key
                            : b.is_ProviderAvatar() && a.value() == b.value();
    }

    auto image_key() const -> vui::ImageKey {
        const auto kind = is_Media() ? vui::Serial(as_Media().key.kind) + 1 : 0;
        return vui::ImageKey::make<CoverSource>(String::make(value()), { kind });
    }

    auto request(u16 port, ref<str> media_partition) const -> Option<ncrequest::Request>;
};
} // namespace qcm::vui_ui

namespace rstd
{
template<>
struct Impl<clone::Clone, qcm::vui_ui::CoverSource>
    : DefaultInImpl<clone::Clone, qcm::vui_ui::CoverSource> {
    auto clone() const -> qcm::vui_ui::CoverSource { return self().clone(); }
};
} // namespace rstd

namespace qcm::vui_ui
{
export auto open_cover_cache(RuntimeHandle runtime, Option<String> configured_root)
    -> coro<Option<Arc<dyn<http::CacheStore>>>>;

export class CoverStore {
    using Baker      = Arc<Mutex<BackdropBaker>>;
    using CancelFlag = Arc<Atomic<bool>>;
    using Ticket     = vui::Serial;
    using WakeAction = Arc<rstd::dyn<Fn<void()>>>;

    template<class T>
    using ControlVector = Vec<T, rstd::alloc::SharedAllocator>;

    static auto control_allocator() -> rstd::alloc::SharedAllocator {
        return vui::image_allocator(vui::ImageMemoryKind::Control);
    }

    struct BakedBackdrop {
        vui::TextureFrame texture;
        mat::ColorScheme  colors;
    };
    struct Completion {
        Ticket                ticket;
        Option<BakedBackdrop> backdrop;
    };
    struct Inbox {
        Mutex<ControlVector<Completion>> ready { control_allocator() };
        WakeAction                       wake;
        explicit Inbox(WakeAction wake): wake(rstd::move(wake)) {}
    };
    struct BackdropWatch {
        Ticket             id;
        cx::Action<void()> changed;
    };
    struct Backdrop {
        vui::ImageKey                key;
        Ticket                       ticket;
        ControlVector<BackdropWatch> watches { control_allocator() };
        Option<vui::AsyncImageLease> pixels;
        Option<CancelFlag>           baking;
        Option<PlayingBackdrop>      value;
        bool                         failed {};
    };

    RuntimeHandle                  runtime_;
    Option<Arc<ncrequest::Session>>  session_;
    Option<Baker>                   baker_;
    const u16                       port_;
    String                          media_partition_;
    Arc<Inbox>                      inbox_;
    vui::AsyncImageLoader           loader_;
    vui::state::Cell<Ticket>        scope_changes_;
    vui::state::Cell<vui::Scalar>    scale_;
    ControlVector<Backdrop>         backdrops_ { control_allocator() };
    Ticket                          epoch_ {}, next_backdrop_ {}, scope_revision_ {}, next_watch_ {};
    vui::Serial                     retained_limit_ { 16 * 1024 * 1024 };
    bool                            active_ {}, backdrop_activity_changed_ {}, backdrop_running_ {};

    static auto image_request(vui::Index extent, bool pixels_only) -> vui::AsyncImageRequest {
        return { { extent, extent, 1 }, vui::ImageFit::Cover, pixels_only };
    }

    static auto response_error(const vui::AsyncImageCancellation& cancel, vui::ImageReadStage stage)
        -> vui::ImageReadError {
        return { cancel.cancelled() ? vui::ImageReadStage::Cancelled : stage };
    }

    static auto fetch(Arc<ncrequest::Session> session, Option<ncrequest::Request> request,
                      vui::AsyncImageCancellation cancel)
        -> coro<Result<vui::AsyncImageInput, vui::ImageReadError>>;

    auto image_source(CoverSource source) const -> vui::AsyncImageSource;

    static auto prepare_backdrop(Arc<Inbox> inbox, RuntimeHandle runtime, Baker baker, Ticket ticket,
                                 vui::ImageData image, CancelFlag cancel) -> coro<void>;

    auto find_backdrop(const vui::ImageKey& key) const -> const Backdrop*;

    auto find_backdrop(Ticket ticket) -> Backdrop*;

    void stop_backdrops();

    void trim_retained();

    static void fail(Backdrop& backdrop) {
        backdrop.failed = true;
        backdrop.pixels = None();
        for (const auto& watch : backdrop.watches.as_slice()) watch.changed();
    }

    void start_backdrop(Backdrop& backdrop, vui::ImageData pixels);

    void finish_backdrop(Completion completion);

    CoverStore(RuntimeHandle runtime, vui::state::Graph& graph, u16 port,
               Option<vrento::vulkan::DeviceSession> device,
               Option<Arc<dyn<http::CacheStore>>> cache, WakeAction wake);

public:
    template<class Wake>
    CoverStore(RuntimeHandle runtime, vui::state::Graph& graph, u16 port,
               Option<vrento::vulkan::DeviceSession> device, Wake wake,
               Option<Arc<dyn<http::CacheStore>>> cache = {})
        : CoverStore(rstd::move(runtime), graph, port, rstd::move(device), rstd::move(cache),
                     WakeAction::make_in(control_allocator(), rstd::move(wake))) {}

    ~CoverStore();

    auto scope_changes() const -> vui::state::Value<Ticket> { return scope_changes_.value(); }
    auto scale() const -> vui::state::Value<vui::Scalar> { return scale_.value(); }

    auto set_scale(vui::Scalar value) -> Result<empty, vui::UiError>;

    void set_retained_limit(vui::Serial bytes);

    auto image_sample(const vui::ImageKey& key, vui::Index extent, bool pixels_only) const
        -> vui::AsyncImageSample;

    auto watch_image(CoverSource source, vui::ImageKey key, vui::Index extent, bool pixels_only,
                     vui::AsyncImageStamp seen, bool fetch_image, cx::Action<void()> changed)
        -> cx::EffectLease;

    auto backdrop_sample(const vui::ImageKey& key) const -> BackdropSample;

    auto watch_backdrop(CoverSource source, vui::ImageKey key, ArtworkStamp seen,
                        cx::Action<void()> changed) -> cx::EffectLease;

    void observe_resident(slice<vui::ImageResidentResult> results);

    void advance(bool active, Ticket scope, ref<str> media_partition = ""_str);

    auto active() const -> bool { return active_; }
};

export inline const cx::CompositionLocal<CoverStore*> current_covers { static_cast<CoverStore*>(
    nullptr) };

export [[vui::compose]]
auto cover_art(MediaKey key, vui::Scalar side, cx::Element placeholder,
               vui::Scalar corner_radius = 8) -> cx::Element;

export [[vui::compose]]
auto playback_cover_art(MediaKey key, vui::Scalar side, cx::Element placeholder,
                        vui::Scalar corner_radius = 8) -> cx::Element;

export [[vui::compose]]
auto avatar_art(String url, vui::Scalar side, cx::Element placeholder) -> cx::Element;

export [[vui::compose]]
auto cached_avatar_art(String url, vui::Scalar side, cx::Element placeholder) -> cx::Element;

export [[vui::compose]]
auto playback_bar_surface(MediaKey track, bool album_art, vui::Size size, cx::Content content)
    -> cx::Element;

export [[vui::compose]]
auto playing_background(MediaKey key, vui::Size window, cx::Content content) -> cx::Element;
} // namespace qcm::vui_ui
