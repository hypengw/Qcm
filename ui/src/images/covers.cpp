module qcm.vui_ui;
import :images.covers;
import :images.backdrop_effects;
import :images.backdrop_transition;
import :media.browse;
import ncrequest;
import qcm.protocol.wire;
import rstd;
import vui;
import vui.material3;
import vui.render;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::async::RuntimeHandle;
using rstd::async::coro;
using rstd::path::PathBuf;
using rstd::sync::Arc;
using rstd::sync::Mutex;
using rstd::sync::atomic::Atomic;
using rstd::sync::atomic::Ordering;
namespace cx  = vui::compose;
namespace mat = vui::material3;
namespace http = lifetchto::http;

namespace qcm::vui_ui
{
auto stamp(const BackdropSample& sample) -> ArtworkStamp {
    return { sample.status, sample.value ? sample.value->source.id() : 0 };
}

namespace
{
constexpr usize         cover_entry_limit { 512 };
constexpr unsigned      cover_concurrency         = 4;
constexpr int           backdrop_side             = 64;
constexpr mat::Argb     fallback_backdrop_seed    = 0xff2d466b_u32;
constexpr unsigned char fallback_backdrop_channel = 0x26;

auto cover_extent(vui::Scalar side, vui::Scalar scale) -> vui::Index {
    using vui::Index;
    const auto pixels = side * scale;
    constexpr auto max_extent = ~Index {};
    if (! vui::finite(pixels) || pixels >= vui::Scalar(max_extent)) return max_extent;
    const auto required = Index(__builtin_ceil(pixels));
    for (Index edge : { 64, 128, 192, 256, 384, 512 })
        if (required <= edge) return edge;
    Index edge = 512;
    while (edge < required && edge <= max_extent / 2) edge *= 2;
    return edge >= required ? edge : max_extent;
}

auto backdrop_colors(mat::Argb seed) -> mat::ColorScheme {
    return mat::color_scheme_from_seed(
               mat::color_from_argb(seed),
               { .variant = mat::ColorSchemeVariant::Neutral, .dark = true })
        .unwrap_or_else([](vui::UiError) {
            return mat::dark_color_scheme();
        });
}

auto backdrop_seed(const vui::ImageData& image) -> mat::Argb {
    constexpr int sample_side = 16;
    mat::Argb     samples[sample_side * sample_side];
    const auto    pixels = image.pixels();
    const auto    width = vui::Serial(image.width()), height = vui::Serial(image.height());
    for (int y = 0; y < sample_side; ++y) {
        const auto row = (2 * y + 1) * height / (2 * sample_side);
        for (int x = 0; x < sample_side; ++x) {
            const auto col               = (2 * x + 1) * width / (2 * sample_side);
            const auto i                 = usize((row * width + col) * 4);
            samples[y * sample_side + x] = mat::argb_from_rgba(u8(pixels[i]),
                                                               u8(pixels[i + 1_usize]),
                                                               u8(pixels[i + 2_usize]),
                                                               u8(pixels[i + 3_usize]));
        }
    }
    return mat::seed_color_from_pixels(
               slice<mat::Argb>::from_raw_parts(samples, usize(sample_side * sample_side)),
               16_u32,
               { .fallback = fallback_backdrop_seed })
        .unwrap_or(mat::Argb(fallback_backdrop_seed));
}

auto crop_backdrop(const vui::ImageData& image, const Atomic<bool>& cancel)
    -> Option<vui::ImageData> {
    constexpr int side = backdrop_side;
    unsigned char pixels[side * side * 4];
    const auto    width = vui::Serial(image.width()), height = vui::Serial(image.height());
    const auto    crop = rstd::cmp::min(width, height);
    const auto    left = (width - crop) / 2, top = (height - crop) / 2;
    const auto    source = image.pixels();
    for (int y = 0; y < side; ++y) {
        if (cancel.load(Ordering::Relaxed)) return None();
        const auto y0 = top + y * crop / side;
        const auto y1 = top + ((y + 1) * crop + side - 1) / side;
        for (int x = 0; x < side; ++x) {
            const auto x0 = left + x * crop / side;
            const auto x1 = left + ((x + 1) * crop + side - 1) / side;
            double     sum[3] {};
            for (auto sy = y0; sy < y1; ++sy) {
                for (auto sx = x0; sx < x1; ++sx) {
                    const auto     i     = usize((sy * width + sx) * 4);
                    const unsigned alpha = source[i + 3_usize];
                    for (unsigned c = 0; c < 3; ++c)
                        sum[c] += source[i + usize(c)] * alpha +
                                  fallback_backdrop_channel * (255 - alpha);
                }
            }
            const auto weight = double((x1 - x0) * (y1 - y0)) * 255;
            for (int c = 0; c < 3; ++c)
                pixels[(y * side + x) * 4 + c] =
                    static_cast<unsigned char>(sum[c] / weight + 0.5);
            pixels[(y * side + x) * 4 + 3] = 255;
        }
    }

    if (cancel.load(Ordering::Relaxed)) return None();
    auto crop_image = vui::ImageData::rgba8_srgb(
        side, side, slice<unsigned char>::from_raw_parts(pixels, usize(sizeof pixels)));
    return crop_image.is_ok() ? Some(crop_image.unwrap()) : None<vui::ImageData>();
}

auto fallback_backdrop_colors() -> const mat::ColorScheme& {
    static const auto colors = backdrop_colors(fallback_backdrop_seed);
    return colors;
}

struct FrozenCover {
    using Node = FrozenCover;
    vui::ContentSource source;
    auto               create() const -> cx::ComposeResult<Node> { return Ok(Node(*this)); }
    auto update(Node& node, cx::BehaviorContext&) const -> cx::ComposeResult<empty> {
        node.source = source;
        return Ok(empty {});
    }
    auto draw(vui::ModifierDrawContext& ctx) -> Result<empty, vui::UiError> {
        auto& paint = ctx.paint();
        const auto size = paint.size();
        paint.canvas().external(source, { 0, 0, size.width, size.height }, vui::ImageFit::Cover);
        return Ok(empty {});
    }
};

struct PlayingMask {
    struct Node {
        static constexpr bool auto_invalidate = false;
        vui::Scalar           height {};
        Option<vui::Gradient> gradient;

        auto draw(vui::ModifierDrawContext& ctx) -> Result<empty, vui::UiError> {
            auto&      paint = ctx.paint();
            const auto size  = paint.size();
            if (size.height <= 0 || size.width <= 0) return Ok(empty {});
            if (! gradient || height != size.height) {
                constexpr struct Sample {
                    int   row;
                    float alpha;
                } samples[] = {
                    { 0, 0x7a },    { 140, 0x7b },  { 287, 0x74 },  { 362, 0x6f },  { 379, 0x6f },
                    { 482, 0x6b },  { 484, 0x6b },  { 781, 0x6b },  { 881, 0x70 },  { 890, 0x70 },
                    { 986, 0x7a },  { 1073, 0x87 }, { 1115, 0x8f }, { 1265, 0xad }, { 1291, 0xb0 },
                    { 1297, 0xb2 }, { 1360, 0xbb }, { 1361, 0xb8 },
                };
                // Keep the nine-patch borders at their logical size and stretch the middle row.
                const auto             border = 1 / rstd::cmp::max(1361.0, size.height * 3);
                Vec<vui::GradientStop> stops;
                for (const auto& sample : samples) {
                    const auto offset = sample.row < 483 ? (sample.row + .5) * border
                                                         : 1 - (1362 - sample.row - .5) * border;
                    // Translate the sRGB mask's attenuation into Vui's linear blend space.
                    const auto transmission = 1 - sample.alpha / 255;
                    const auto linear       = vui::Color::from_srgba(transmission, 0, 0).unwrap().r;
                    stops.push({ offset, { 0, 0, 0, 1 - linear } });
                }
                auto built = vui::Gradient::linear({}, { 0, size.height }, stops.as_slice());
                if (built.is_err()) return Err(built.unwrap_err());
                gradient = Some(rstd::move(built).unwrap());
                height   = size.height;
            }
            paint.canvas().fill(vui::Shape::rectangle({ 0, 0, size.width, size.height }),
                                vui::GradientPaint { *gradient });
            return Ok(empty {});
        }
    };

    auto create() const -> cx::ComposeResult<Node> { return Ok(Node {}); }
    auto update(Node&, cx::BehaviorContext&) const -> cx::ComposeResult<empty> {
        return Ok(empty {});
    }
};

constexpr vui::Scalar playbar_corner_radius = 24;

struct PlaybackGlass {
    vui::Color tint, fallback;
    struct Node {
        vui::Color tint, fallback;
        vui::Size effect_size {};
        Option<vui::BackdropEffect> effect;
        auto       draw(vui::ModifierDrawContext& ctx) -> Result<empty, vui::UiError> {
            auto&      paint = ctx.paint();
            const auto size  = paint.size();
            if (size.width <= 0 || size.height <= 0) return Ok(empty {});
            const auto shape = vui::Shape::rounded_rect({ 0, 0, size.width, size.height },
                                                        playbar_corner_radius);
            auto&      canvas = paint.canvas();
            if (effect_size != size) {
                effect_size = size;
                effect = make_playbar_glass(size);
            }
            if (! effect) {
                canvas.fill(shape, fallback);
            } else {
                canvas.backdrop_effect(shape, *effect);
                if (tint.a > 0) canvas.fill(shape, tint);
            }
            return Ok(empty {});
        }
    };
    auto create() const -> cx::ComposeResult<Node> {
        return Ok(Node { tint, fallback, {}, None() });
    }
    auto update(Node& node, cx::BehaviorContext&) const -> cx::ComposeResult<empty> {
        node.tint     = tint;
        node.fallback = fallback;
        return Ok(empty {});
    }
};

struct PlaybackElevation {
    vui::Color shadow, outline;

    struct Node {
        vui::Color shadow, outline;
        auto draw(vui::ModifierDrawContext& ctx) -> Result<empty, vui::UiError> {
            auto&      paint = ctx.paint();
            const auto size  = paint.size();
            const auto shape =
                vui::Shape::rounded_rect({ 0, 0, size.width, size.height }, playbar_corner_radius);
            constexpr vui::Scalar elevation = 3;
            auto&                 canvas    = paint.canvas();
            canvas.shadow(shape,
                          { .color = shadow.modulate({ .039f, .039f, .039f, .039f }),
                            .sigma = .5 * elevation,
                            .outer = true });
            canvas.shadow(shape,
                          { .color  = shadow.modulate({ .25f, .25f, .25f, .25f }),
                            .offset = { 0, elevation },
                            .sigma  = .75 * elevation,
                            .outer  = true });
            canvas.border(shape, 1, outline.modulate({ .12f, .12f, .12f, .12f }));
            return Ok(empty {});
        }
    };

    auto create() const -> cx::ComposeResult<Node> { return Ok(Node { shadow, outline }); }
    auto update(Node& node, cx::BehaviorContext&) const -> cx::ComposeResult<empty> {
        node.shadow  = shadow;
        node.outline = outline;
        return Ok(empty {});
    }
};

auto image_segment(MediaKind kind) -> ref<str> {
    switch (kind) {
    case MediaKind::Album: return "Album"_str;
    case MediaKind::Playlist: return "Mix"_str;
    case MediaKind::AlbumArtist:
    case MediaKind::Artist: return "Artist"_str;
    case MediaKind::Song: return "Song"_str;
    }
    return ""_str;
}

} // namespace

auto CoverSource::request(u16 port, ref<str> media_partition) const -> Option<ncrequest::Request> {
    String local_url;
    if (is_Media()) {
        const auto& key = as_Media().key;
        local_url       = rstd::format("http://127.0.0.1:{}/image/{}/{}/Primary",
                                       port,
                                       image_segment(key.kind),
                                       key.id.as_str());
    }
    auto result = ncrequest::Request::from_url(is_Media() ? local_url.as_str() : value());
    if (result.is_err()) return None();
    auto request = rstd::move(result).unwrap();
    auto& execution = request.options().execution;
    if (is_ProviderAvatar()) {
        if (request.url_info().http_origin().is_none() ||
            request.url_info().userinfo().is_some())
            return None();
        execution.cookies = ncrequest::RequestCookies::Disabled();
        execution.partition = "provider-avatar"_Str;
    } else if (media_partition.is_empty() ||
               request.try_set_header(protocol::image_cache_partition_header, media_partition).is_err()) {
        execution.policy = Some(http::ExecutionPolicy { .cache = http::CacheMode::Bypass });
    } else {
        execution.partition = String::make(media_partition);
    }
    return Some(rstd::move(request));
}

auto open_cover_cache(RuntimeHandle runtime, Option<String> configured_root)
    -> coro<Option<Arc<dyn<http::CacheStore>>>> {
    PathBuf root;
    if (configured_root && ! configured_root->is_empty()) {
        root = PathBuf::from(configured_root->as_str());
    } else {
        auto dirs = rstd::dirs::BaseDirs::detect();
        if (dirs.is_err() || ! dirs->cache_dir()) co_return None();
        root = PathBuf::from(*dirs->cache_dir()).join("Qcm/Qcm"_str);
#ifdef _WIN32
        root.push("cache"_str);
#endif
    }
    auto cache = co_await http::DiskCache::open_in(
        rstd::move(runtime), root.join("vui-images"_str),
        vui::image_allocator(vui::ImageMemoryKind::Control),
        { .max_bytes = usize(128 * 1024 * 1024) });
    if (cache.is_err()) {
        rstd::io::eprintln("Qcm cover disk cache unavailable: {}", cache.as_ref().unwrap_err());
        co_return None();
    }
    co_return Some(cache->store());
}

CoverStore::CoverStore(RuntimeHandle runtime, vui::state::Graph& graph, u16 port,
                       Option<vrento::vulkan::DeviceSession> device,
                       Option<Arc<dyn<http::CacheStore>>> cache, WakeAction wake)
    : runtime_(rstd::move(runtime)),
      baker_(device ? Some(Baker::make_in(control_allocator(), BackdropBaker(device.unwrap())))
                    : None()),
      port_(port),
      inbox_(Arc<Inbox>::make_in(control_allocator(), rstd::move(wake))),
      loader_(runtime_.clone(), inbox_->wake.clone(),
              { .max_sources = cover_entry_limit, .concurrency = cover_concurrency }),
      scope_changes_(graph.cell(Ticket()).unwrap()),
      scale_(graph.cell(vui::Scalar(1)).unwrap()) {
    ncrequest::SessionOptions options;
    options.http.total_timeout     = Some(rstd::time::Duration::from_secs(u64(12)));
    options.response.collect_bytes = usize::MAX;
    options.buffer_allocator       = vui::image_allocator(vui::ImageMemoryKind::Encoded);
    if (cache) {
        options.http.policy.cache = http::CacheMode::Default;
        options.http.persistent_cache_scope = Some("qcm-vui-images"_Str);
        options.http.cache = Some(http::CacheBinding::Store(
            http::StoreBinding::Owned(rstd::move(cache).unwrap())));
    }
    auto session = ncrequest::Session::make(runtime_.clone(), {}, options);
    if (session.is_ok())
        session_ = Some(rstd::move(session).unwrap());
    else
        rstd::io::eprintln("Qcm cover HTTP session unavailable");
}

CoverStore::~CoverStore() {
    stop_backdrops();
    loader_.reset();
    if (session_) (*session_)->request_close();
}

auto CoverStore::fetch(Arc<ncrequest::Session> session, Option<ncrequest::Request> request,
                       vui::AsyncImageCancellation cancel)
    -> coro<Result<vui::AsyncImageInput, vui::ImageReadError>> {
    using vui::ImageReadStage;
    if (! request || cancel.cancelled())
        co_return Err(response_error(cancel, ImageReadStage::InvalidInput));
    auto control = Arc<ncrequest::RequestControl>::make_in(control_allocator());
    cancel.on_cancel(Box<rstd::dyn<Fn<void()>>>::make([control = control.clone()] {
        control->cancel();
    }));
    auto pending = session->get(rstd::move(request).unwrap(), Some(rstd::move(control)));
    if (pending.is_err()) co_return Err(response_error(cancel, ImageReadStage::Io));

    auto response = co_await pending->response();
    if (response.is_err()) co_return Err(response_error(cancel, ImageReadStage::Io));
    if ((*response)->head().status.value() != u16(200)) {
        (*response)->cancel();
        co_return Err(response_error(cancel, ImageReadStage::Io));
    }
    auto bytes = co_await (*response)->bytes();
    if (bytes.is_err() || cancel.cancelled())
        co_return Err(response_error(cancel, ImageReadStage::Io));
    co_return Ok(vui::AsyncImageInput(rstd::move(bytes).unwrap()));
}

auto CoverStore::image_source(CoverSource source) const -> vui::AsyncImageSource {
    using Open = rstd::dyn<Fn<coro<Result<vui::AsyncImageInput, vui::ImageReadError>>(
        vui::AsyncImageCancellation)>>;
    constexpr auto max_bytes = u64::MAX.to_primitive();
    return {
        .open = Box<Open>::make([session = (*session_).clone(), source = rstd::move(source),
                                port = port_, partition = media_partition_.clone()](
                                   vui::AsyncImageCancellation cancel) {
            return fetch(session.clone(), source.request(port, partition.as_str()), rstd::move(cancel));
        }),
        .options = { .max_encoded_bytes = max_bytes, .max_decoded_bytes = max_bytes,
                     .max_working_bytes = max_bytes },
        .allow_gif_first_frame = true,
    };
}

auto CoverStore::prepare_backdrop(Arc<Inbox> inbox, RuntimeHandle runtime, Baker baker, Ticket ticket,
                                  vui::ImageData image, CancelFlag cancel) -> coro<void> {
    Option<BakedBackdrop> backdrop;
    auto     prepared =
        runtime.spawn_blocking([image = rstd::move(image), cancel = cancel.clone(),
                                baker = rstd::move(baker)]() -> Option<BakedBackdrop> {
            auto input = crop_backdrop(image, *cancel);
            if (! input) return None();
            auto colors = backdrop_colors(backdrop_seed(image));
            auto instance = baker->lock().unwrap();
            auto baked = instance->bake(input.unwrap(), [&] { return cancel->load(Ordering::Relaxed); });
            if (baked.is_err()) {
                const auto error = baked.unwrap_err();
                rstd::io::eprintln("Qcm cover blur: stage={} vk={}", unsigned(error.stage), int(error.result));
                if (error.graph_error)
                    rstd::io::eprintln("Qcm cover blur: {}", error.graph_error->diagnostic.message.as_str());
                return None();
            }
            auto output = baked.unwrap();
            if (! output) return None();
            return Some(BakedBackdrop { output.unwrap(), colors });
        });
    if (prepared.is_ok()) {
        auto result = co_await rstd::move(prepared).unwrap();
        if (result.is_ok()) backdrop = rstd::move(result).unwrap();
    }
    {
        auto ready = inbox->ready.lock().unwrap();
        ready->push({ ticket, rstd::move(backdrop) });
    }
    (*inbox->wake)();
}

auto CoverStore::find_backdrop(const vui::ImageKey& key) const -> const Backdrop* {
    for (const auto& backdrop : backdrops_.as_slice())
        if (backdrop.key == key) return &backdrop;
    return nullptr;
}

auto CoverStore::find_backdrop(Ticket ticket) -> Backdrop* {
    for (auto& backdrop : backdrops_)
        if (backdrop.ticket == ticket) return &backdrop;
    return nullptr;
}

void CoverStore::stop_backdrops() {
    for (const auto& backdrop : backdrops_.as_slice())
        if (backdrop.baking) (**backdrop.baking).store(true, Ordering::Relaxed);
    backdrops_.clear();
}

void CoverStore::trim_retained() {
    vui::Serial idle_bytes {};
    for (const auto& backdrop : backdrops_.as_slice())
        if (backdrop.watches.is_empty() && backdrop.value) idle_bytes += backdrop.value->bytes;
    for (usize i; i < backdrops_.len();) {
        const auto& backdrop = backdrops_[i];
        if (! backdrop.watches.is_empty() || backdrop.baking ||
            (backdrop.value && idle_bytes <= retained_limit_ && backdrops_.len() <= cover_entry_limit)) {
            ++i;
            continue;
        }
        if (backdrop.value) idle_bytes -= backdrop.value->bytes;
        (void)backdrops_.remove(i);
    }
    loader_.set_retained_bytes(retained_limit_ - idle_bytes);
}

void CoverStore::start_backdrop(Backdrop& backdrop, vui::ImageData pixels) {
    auto cancel = CancelFlag::try_make_in(control_allocator(), false);
    if (cancel.is_err()) {
        fail(backdrop);
        return;
    }
    backdrop.baking = Some(cancel->clone());
    backdrop_running_ = true;
    (void)runtime_.spawn_with([inbox = inbox_.clone(), runtime = runtime_.clone(),
                               baker = baker_->clone(), ticket = backdrop.ticket,
                               pixels = rstd::move(pixels),
                               cancel = rstd::move(cancel).unwrap()]() mutable {
        return prepare_backdrop(rstd::move(inbox), rstd::move(runtime), rstd::move(baker),
                                ticket, rstd::move(pixels), rstd::move(cancel));
    });
}

void CoverStore::finish_backdrop(Completion completion) {
    backdrop_running_ = false;
    auto* backdrop = find_backdrop(completion.ticket);
    if (! backdrop) return;
    auto cancel = rstd::exchange(backdrop->baking, None<CancelFlag>());
    if (cancel && (**cancel).load(Ordering::Relaxed)) return;
    if (completion.backdrop) {
        const auto info = completion.backdrop->texture.info();
        const auto bytes = vui::Serial(info.width) * info.height * 4;
        auto published = frozen_source(rstd::move(completion.backdrop->texture));
        if (published.is_ok())
            backdrop->value = Some(PlayingBackdrop { published.unwrap(), bytes, completion.backdrop->colors });
    }
    if (! backdrop->value) {
        fail(*backdrop);
        return;
    }
    backdrop->pixels = None();
    for (const auto& watch : backdrop->watches.as_slice()) watch.changed();
}

auto CoverStore::set_scale(vui::Scalar value) -> Result<empty, vui::UiError> {
    if (! vui::finite(value) || value <= 0 || scale_.set(value).is_err())
        return Err(vui::UiError::InvalidValue);
    return Ok(empty {});
}

void CoverStore::set_retained_limit(vui::Serial bytes) {
    if (retained_limit_ == bytes) return;
    retained_limit_ = bytes;
    trim_retained();
}

auto CoverStore::image_sample(const vui::ImageKey& key, vui::Index extent, bool pixels_only) const
    -> vui::AsyncImageSample {
    if (! active_) return {};
    if (! session_) return { vui::AsyncImageState::Failed };
    return loader_.sample(key, image_request(extent, pixels_only));
}

auto CoverStore::watch_image(CoverSource source, vui::ImageKey key, vui::Index extent, bool pixels_only,
                             vui::AsyncImageStamp seen, bool fetch_image, cx::Action<void()> changed)
    -> cx::EffectLease {
    if (! active_ || ! session_) return {};
    auto lease = loader_.watch(rstd::move(key), image_request(extent, pixels_only),
                               fetch_image ? Some(image_source(rstd::move(source))) : None(),
                               seen, Box<rstd::dyn<Fn<void()>>>::make(rstd::move(changed)));
    return cx::EffectLease([lease = rstd::move(lease)]() mutable { lease.reset(); });
}

auto CoverStore::backdrop_sample(const vui::ImageKey& key) const -> BackdropSample {
    if (! active_) return {};
    if (! session_ || ! baker_) return { ArtworkLoad::Failed };
    if (const auto* backdrop = find_backdrop(key)) {
        if (backdrop->value)
            return { ArtworkLoad::Ready, Some(PlayingBackdrop(*backdrop->value)) };
        if (backdrop->failed) return { ArtworkLoad::Failed };
    }
    return { ArtworkLoad::Pending };
}

auto CoverStore::watch_backdrop(CoverSource source, vui::ImageKey key, ArtworkStamp seen,
                                cx::Action<void()> changed) -> cx::EffectLease {
    if (! active_ || ! session_ || ! baker_) return {};
    auto* backdrop = [&] {
        for (auto& backdrop : backdrops_)
            if (backdrop.key == key) return &backdrop;
        backdrops_.push({ .key = key.clone(), .ticket = ++next_backdrop_ });
        return &backdrops_[backdrops_.len() - 1_usize];
    }();
    const auto ticket = backdrop->ticket, id = ++next_watch_;
    backdrop->watches.push({ id, changed });
    if (! backdrop->value && ! backdrop->failed && ! backdrop->pixels) {
        const auto request = image_request(backdrop_side, true);
        const auto sampled = loader_.sample(key, request).stamp();
        backdrop->pixels = Some(loader_.watch(
            rstd::move(key), request, Some(image_source(rstd::move(source))), sampled,
            Box<rstd::dyn<Fn<void()>>>::make([wake = inbox_->wake.clone()] { (*wake)(); })));
    }
    if (seen != stamp(backdrop_sample(backdrop->key))) changed();
    backdrop_activity_changed_ = true;
    (*inbox_->wake)();
    return cx::EffectLease([this, ticket, id] {
        if (auto* backdrop = find_backdrop(ticket)) {
            for (usize i; i < backdrop->watches.len(); ++i) {
                if (backdrop->watches[i].id != id) continue;
                (void)backdrop->watches.remove(i);
                backdrop_activity_changed_ = true;
                (*inbox_->wake)();
                break;
            }
        }
    });
}

void CoverStore::observe_resident(slice<vui::ImageResidentResult> results) {
    loader_.observe_resident(results);
}

void CoverStore::advance(bool active, Ticket scope, ref<str> media_partition) {
    const bool reset = active_ != active || scope != epoch_ ||
                       media_partition_.as_str() != media_partition;
    if (reset) {
        stop_backdrops();
        loader_.reset();
        active_ = active;
        epoch_ = scope;
        media_partition_ = String::make(media_partition);
    }
    const bool activity_changed = rstd::exchange(backdrop_activity_changed_, false);
    if (activity_changed) {
        for (auto& backdrop : backdrops_) {
            if (! backdrop.watches.is_empty()) continue;
            backdrop.pixels = None();
            backdrop.failed = false;
            if (backdrop.baking) (**backdrop.baking).store(true, Ordering::Relaxed);
        }
    }
    auto completed = [&] {
        auto ready = inbox_->ready.lock().unwrap();
        return rstd::exchange(*ready, ControlVector<Completion>(ready->allocator().clone()));
    }();
    for (auto& completion : completed) finish_backdrop(rstd::move(completion));
    if (reset || activity_changed || ! completed.is_empty()) trim_retained();
    loader_.advance();

    if (! backdrop_running_) {
        for (auto& backdrop : backdrops_) {
            if (! backdrop.pixels) continue;
            auto sample = loader_.sample(backdrop.key, image_request(backdrop_side, true));
            if (sample.image) {
                start_backdrop(backdrop, rstd::move(sample.image).unwrap());
                if (backdrop_running_) break;
            } else if (sample.status == vui::AsyncImageState::Failed) {
                fail(backdrop);
            }
        }
    }
    if (reset) (void)scope_changes_.set(++scope_revision_);
}

enum class ArtworkRequest
{
    Cached,
    Fetch,
    RetainWhileLoading
};

auto artwork_changed(cx::State<vui::Serial> revision) -> cx::Action<void()> {
    return cx::Action<void()> { [revision] {
        (void)revision.update([](vui::Serial n) { return n + 1; });
    } };
}

auto artwork_frame(cx::Element content, vui::Scalar side, vui::Scalar radius) -> cx::Element {
    using namespace vui;
    return cx::Stack { rstd::move(content) }.style(NodeStyleBuilder {}
                                                       .width(side)
                                                       .height(side)
                                                       .clip({ true, { 0, 0, side, side }, radius })
                                                       .horizontal(Alignment::Center)
                                                       .vertical(Alignment::Center)
                                                       .hit_test_visible(false)
                                                       .build());
}

[[vui::compose]]
auto image_art(CoverSource source, vui::Scalar side, cx::Element placeholder,
               vui::Scalar corner_radius, ArtworkRequest request = ArtworkRequest::Fetch)
    -> cx::Element {
    using namespace vui;
    auto* store = cx::read(current_covers).value();
    if (! finite(side) || side <= 0) return placeholder;
    if (! store || ! source.valid()) return artwork_frame(rstd::move(placeholder), side, corner_radius);
    const auto generation = cx::read(store->scope_changes()).value();
    const auto extent = cover_extent(side, cx::read(store->scale()).value());
    const bool pixels_only = request == ArtworkRequest::RetainWhileLoading;
    auto key = source.image_key();
    auto sample = store->image_sample(key, extent, pixels_only);
    if (store->active()) {
        const auto revision = cx::state(Serial {});
        (void)cx::read(revision.value());
        cx::effect({ cx::Key { Serial(reinterpret_cast<rstd::uintptr_t>(store)) },
                     cx::Key { generation },
                     source.effect_key(),
                     cx::Key { source.value() },
                     cx::Key { Serial(extent) },
                     cx::Key { Serial(request) } },
                   [store, source = source.clone(), key = rstd::move(key), pixels_only, extent,
                    seen = sample.stamp(), request, revision](cx::CommittedContext&) {
                       return store->watch_image(source.clone(), key.clone(), extent, pixels_only, seen,
                                                 request != ArtworkRequest::Cached, artwork_changed(revision));
                   });
    }
    Option<ImageData> data;
    if (request == ArtworkRequest::RetainWhileLoading) {
        const auto saved = cx::remember<Option<ImageData>>(
            { cx::Key { Serial(reinterpret_cast<rstd::uintptr_t>(store)) },
              cx::Key { generation } },
            [] {
                return None<ImageData>();
            });
        const auto& previous = *cx::require(saved.get());
        if (sample.status == AsyncImageState::Pending && previous) {
            data = Some(ImageData(*previous));
        } else if (sample.image) {
            if (! previous || previous->id() != sample.image->id()) {
                cx::on_commit([saved, next = ImageData(*sample.image)](
                                  cx::CommittedContext&) mutable -> cx::ComposeResult<empty> {
                    auto slot = saved.get();
                    if (slot.is_err()) return Err(slot.unwrap_err());
                    *slot.unwrap() = Some(rstd::move(next));
                    return Ok(empty {});
                });
            }
            data = rstd::move(sample.image);
        } else if (previous) {
            cx::on_commit([saved](cx::CommittedContext&) -> cx::ComposeResult<empty> {
                auto slot = saved.get();
                if (slot.is_err()) return Err(slot.unwrap_err());
                *slot.unwrap() = None();
                return Ok(empty {});
            });
        }
    } else {
        data = rstd::move(sample.image);
    }
    if (data)
        placeholder = cx::image(rstd::move(data).unwrap(), ImageFit::Cover)
                          .style(NodeStyleBuilder {}.width(side).height(side).build());
    else if (sample.resident)
        placeholder = cx::resident_image(sample.resident->image, sample.resident->ticket, ImageFit::Cover)
                          .style(NodeStyleBuilder {}.width(side).height(side).build());
    return artwork_frame(rstd::move(placeholder), side, corner_radius);
}

auto cover_art(MediaKey key, vui::Scalar side, cx::Element placeholder,
               vui::Scalar corner_radius) -> cx::Element {
    return image_art(
        CoverSource::Media(rstd::move(key)), side, rstd::move(placeholder), corner_radius);
}

auto playback_cover_art(MediaKey key, vui::Scalar side, cx::Element placeholder,
                        vui::Scalar corner_radius) -> cx::Element {
    return image_art(CoverSource::Media(rstd::move(key)),
                     side,
                     rstd::move(placeholder),
                     corner_radius,
                     ArtworkRequest::RetainWhileLoading);
}

auto avatar_art(String url, vui::Scalar side, cx::Element placeholder) -> cx::Element {
    return image_art(
        CoverSource::ProviderAvatar(rstd::move(url)), side, rstd::move(placeholder), side / 2);
}

auto cached_avatar_art(String url, vui::Scalar side, cx::Element placeholder) -> cx::Element {
    return image_art(CoverSource::ProviderAvatar(rstd::move(url)),
                     side,
                     rstd::move(placeholder),
                     side / 2,
                     ArtworkRequest::Cached);
}

using BackdropContent = cx::ContentFor<const BackdropFrame&>;

[[vui::compose]]
auto with_cover_backdrop(MediaKey key, bool enabled, BackdropContent content) -> cx::Element {
    using namespace vui;
    auto*          store = cx::read(current_covers).value();
    Serial         generation {};
    BackdropSample sample;
    if (store && enabled) {
        generation = cx::read(store->scope_changes()).value();
        if (store->active()) {
            auto source = CoverSource::Media(key);
            if (source.valid()) {
                auto image_key = source.image_key();
                sample = store->backdrop_sample(image_key);
                const auto revision = cx::state(Serial {});
                (void)cx::read(revision.value());
                cx::effect({ cx::Key { Serial(reinterpret_cast<rstd::uintptr_t>(store)) },
                             cx::Key { generation },
                             source.effect_key(),
                             cx::Key { source.value() } },
                           [store, source = source.clone(), image_key = rstd::move(image_key),
                            seen = stamp(sample), revision](cx::CommittedContext&) {
                               return store->watch_backdrop(source.clone(), image_key.clone(), seen,
                                                            artwork_changed(revision));
                           });
            }
        }
    }
    // Background modes must keep the controls and their popup anchors in the same composition.
    return with_backdrop_transition(key, generation, rstd::move(sample), content);
}

auto backdrop_layers(const BackdropFrame& frame, vui::Size size) -> Vec<cx::Element> {
    using namespace vui;
    const auto passive =
        NodeStyleBuilder {}.width(size.width).height(size.height).hit_test_visible(false);
    Vec<cx::Element> layers;
    const auto append = [&](const PlayingBackdrop& cover, Scalar opacity) {
        layers.push(cx::native(LayoutKind::Leaf)
                        .style(NodeStyleBuilder(passive).opacity(opacity).build())
                        .behavior(FrozenCover { cover.source })
                        .key(cx::Key { cover.source.id() }));
    };
    if (frame.current) append(*frame.current, 1);
    if (frame.incoming) append(*frame.incoming, frame.progress);
    return layers;
}

auto frame_colors(const BackdropFrame& frame) -> mat::ColorScheme {
    if (! frame.current) return fallback_backdrop_colors();
    auto& primary = frame.current->colors;
    return frame.incoming
               ? mat::interpolate_color_scheme(primary, frame.incoming->colors, frame.progress)
               : primary;
}

[[vui::compose]]
auto playback_bar_frame(const BackdropFrame& frame, vui::Size size, cx::Content content)
    -> cx::Element {
    using namespace vui;
    auto       theme   = cx::require(mat::current_theme());
    const auto style   = NodeStyleBuilder {}.width(size.width).height(size.height);
    const auto passive = NodeStyleBuilder(style).hit_test_visible(false);
    const bool art     = bool(frame.current);
    const auto tint    = art ? Color { 0, 0, 0, 0 }
                             : theme.colors.surface_container.modulate({ .72f, .72f, .72f, .72f });
    Vec<cx::Element> layers;
    layers.push(cx::native(LayoutKind::Leaf)
                    .style(passive.build())
                    .behavior(PlaybackGlass { tint, theme.colors.surface_container })
                    .key(cx::Key { "playbar-glass"_str }));
    if (art) {
        theme        = mat::dark_theme();
        theme.colors = frame_colors(frame);
        auto artwork = backdrop_layers(frame, size);
        artwork.push(cx::native(LayoutKind::Leaf)
                         .style(passive.build())
                         .behavior(PlayingMask {}));
        layers.push(cx::stack(rstd::move(artwork))
                        .style(NodeStyleBuilder(passive).opacity(.72).build())
                        .key(cx::Key { "playbar-art"_str }));
        layers.push(cx::native(LayoutKind::Leaf)
                        .style(NodeStyleBuilder(passive).background({ 0, 0, 0, .46f }).build())
                        .key(cx::Key { "playbar-scrim"_str }));
    }
    const auto shadow  = theme.colors.shadow;
    const auto outline = theme.colors.outline;
    layers.push(mat::with_theme(rstd::move(theme), rstd::move(content))
                    .key(cx::Key { "playbar-controls"_str }));
    auto surface = cx::stack(rstd::move(layers))
                       .key(cx::Key { "playbar-surface"_str })
                       .style(NodeStyleBuilder(style)
                                  .clip({ true, { 0, 0, size.width, size.height },
                                          playbar_corner_radius })
                                  .build());
    // Draw the outer shadow after the glass so it is not part of the backdrop input.
    auto elevation = cx::native(LayoutKind::Leaf)
                         .key(cx::Key { "playbar-elevation"_str })
                         .style(passive.build())
                         .behavior(PlaybackElevation { shadow, outline });
    return cx::Stack { rstd::move(surface), rstd::move(elevation) }.style(
        NodeStyleBuilder(style).hit_self(false).build());
}

auto playback_bar_surface(MediaKey track, bool album_art, vui::Size size, cx::Content content)
    -> cx::Element {
    return with_cover_backdrop(rstd::move(track),
                               album_art,
                               BackdropContent { [size, content](const BackdropFrame& frame) {
                                   return playback_bar_frame(frame, size, content);
                               } });
}

[[vui::compose]]
auto playing_background_frame(const BackdropFrame& frame, vui::Size window, cx::Content content)
    -> cx::Element {
    using namespace vui;
    auto theme   = mat::dark_theme();
    theme.colors = frame_colors(frame);
    const auto passive =
        NodeStyleBuilder {}.width(window.width).height(window.height).hit_test_visible(false);
    auto layers = backdrop_layers(frame, window);
    if (! frame.current)
        layers.push(cx::native(LayoutKind::Leaf)
                        .style(NodeStyleBuilder(passive)
                                   .background(Color::from_srgba8(fallback_backdrop_channel,
                                                                  fallback_backdrop_channel,
                                                                  fallback_backdrop_channel)
                                                   .unwrap())
                                   .build())
                        .key(cx::Key { "playing-background-fill"_str }));
    auto mask = cx::native(LayoutKind::Leaf)
                    .style(passive.build())
                    .behavior(PlayingMask {});
    layers.push(rstd::move(mask).key(cx::Key { "playing-background-mask"_str }));
    layers.push(mat::with_theme(rstd::move(theme), rstd::move(content))
                    .key(cx::Key { "playing-background-controls"_str }));
    return cx::stack(rstd::move(layers))
        .style(NodeStyleBuilder {}.width(window.width).height(window.height).build());
}

auto playing_background(MediaKey key, vui::Size window, cx::Content content) -> cx::Element {
    if (! window.valid() || ! window.width || ! window.height) {
        auto theme   = mat::dark_theme();
        theme.colors = fallback_backdrop_colors();
        return mat::with_theme(rstd::move(theme), rstd::move(content));
    }
    return with_cover_backdrop(
        rstd::move(key),
        true,
        BackdropContent { [window, content] [[vui::compose]] (const BackdropFrame& frame) {
            return playing_background_frame(frame, window, content);
        } });
}
} // namespace qcm::vui_ui
