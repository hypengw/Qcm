module;
#include <rstd/macro.hpp>

module qcm.vui_ui:images.backdrop_effects;
import :images.backdrop_spirv;
import rstd;
import vui.render;
import vui.render.effect;

using namespace rstd::prelude;
using namespace rstd::literals;
namespace vk  = vrento::vulkan;
namespace tex = vrento::texture;

namespace qcm::vui_ui
{
namespace
{
template<rstd::size_t N>
auto load_effect(const unsigned (&words)[N], ref<str> name, vui::EffectLayout layout)
    -> Option<vui::EffectProgram> {
    auto program = vui::load_spirv_effect({
        .words      = slice<rstd::uint32_t>::from_raw_parts(words, usize(N)),
        .layout     = layout,
        .debug_name = name,
    });
    if (program.is_err()) return None();
    return Some(program.unwrap());
}

auto downsample_program() -> const Option<vui::EffectProgram>& {
    static const auto program =
        load_effect(backdrop_spirv::cover_downsample.words, "backdrop downsample"_str, {});
    return program;
}

auto freeze_program() -> const Option<vui::EffectProgram>& {
    static const auto program =
        load_effect(backdrop_spirv::cover_freeze.words, "cover freeze"_str, { .sampler_count = 3 });
    return program;
}

} // namespace

auto make_playbar_glass(vui::Size size) -> Option<vui::BackdropEffect> {
    constexpr vui::Scalar padding     = 32;
    constexpr float       blur_amount = 0.8f, blur_max = 32;
    static const auto     mix =
        load_effect(backdrop_spirv::playbar_mix.words,
                    "playbar blur mix"_str,
                    { .abi_version = 2, .sampler_count = 5, .params_bytes = 32 });
    const auto& downsample = downsample_program();
    if (! mix || ! downsample) return None();
    static const auto weights = [] {
        // MultiEffect normalizes all six weights; the sixth is zero at this blur setting.
        const auto      lod = __builtin_sqrtf(blur_amount * blur_max / 64.f) * 1.2f - 0.2f;
        constexpr float centers[] { 0.1f, 0.3f, 0.5f, 0.7f, 0.9f, 1.1f };
        float           values[8] {};
        float           sum {};
        for (unsigned i = 0; i < 6; ++i) {
            values[i] = rstd::cmp::max(0.f, 1.f - 2.f * __builtin_fabsf(lod - centers[i]));
            sum += values[i];
        }
        for (auto& value : values) value /= sum;
        Vec<rstd::u8> raw;
        raw.resize(usize(sizeof(values)), rstd::u8 {});
        rstd::mem::memcpy(raw.as_mut_slice().as_raw_ptr(), values, usize(sizeof(values)));
        return vui::effect_params(*mix, rstd::bytes::Bytes::from_vec(rstd::move(raw))).unwrap();
    }();
    static const auto filter = vui::effect_params(*downsample, {}).unwrap();
    const auto        first  = vui::Size { __builtin_ceil((size.width + 2 * padding) / 16) * 8,
                                           __builtin_ceil((size.height + 2 * padding) / 16) * 8 };
    const vui::BackdropPass passes[] {
        { *downsample, filter, first, { 0 } },
        { *downsample, filter, { first.width / 2, first.height / 2 }, { 1 } },
        { *downsample, filter, { first.width / 4, first.height / 4 }, { 2 } },
        { *downsample, filter, { first.width / 8, first.height / 8 }, { 3 } },
        { *mix, weights, {}, { 0, 1, 2, 3, 4 } },
    };
    auto effect =
        vui::BackdropEffect::make({ padding, padding, vui::EffectScale::Half, 2048 },
                                  slice<vui::BackdropPass>::from_raw_parts(passes, usize(5)));
    if (effect.is_err()) return None();
    return Some(effect.unwrap());
}

auto frozen_source(vui::TextureFrame frame) -> Result<vui::ContentSource, vui::ContentError> {
    auto source = rstd_try(vui::ContentSource::create(frame.info().producer_session));
    rstd_try(source.publish(rstd::move(frame)));
    return Ok(rstd::move(source));
}

class BackdropBaker {
    using Error = vui::gpu::Error;
    using Stage = vui::gpu::Stage;
    static constexpr vui::Index work_side { 64 }, frozen_side { 256 };

    vk::DeviceSession               device_;
    Option<vk::TextureContext>      textures_;
    Option<Box<vui::gpu::Renderer>> renderer_;

    auto initialize() -> Result<empty, Error> {
        if (renderer_) return Ok(empty {});
        auto isolated =
            rstd_try(device_.with_isolated_graphics(), Err(Error::session(rstd::move(_e))));
        auto textures = rstd_try(vk::TextureContext::create(isolated),
                                 Err(Error::texture(Stage::Allocation, rstd::move(_e))));
        auto renderer = Box<vui::gpu::Renderer>::make();
        rstd_try(renderer->initialize(rstd::move(isolated), false));
        renderer_ = Some(rstd::move(renderer));
        textures_ = Some(rstd::move(textures));
        return Ok(empty {});
    }

    auto render(vui::Index side, const vui::EffectProgram& program,
                slice<vui::EffectTexture> inputs, bool freeze) -> Result<vui::TextureFrame, Error> {
        const auto size   = vui::Size { vui::Scalar(side), vui::Scalar(side) };
        auto       params = rstd_try(vui::effect_params(program, {}), Err(Error { Stage::Shader }));
        vui::DisplayListRecorder recorder;
        recorder.texture_effect({ 0, 0, size.width, size.height }, program, params, inputs);
        auto draw = rstd_try(rstd::move(recorder).finish(), Err(Error { Stage::Record }));
        constexpr vui::RenderId root { 1, 0, 1 };
        vui::RenderScene        scene(1);
        vui::TransactionBuilder transaction({ 1, 0, 1, 1 });
        transaction.create(root, {}, rstd::move(draw));
        transaction.root(Some(vui::RenderId(root)));
        rstd_try(scene.apply(rstd::move(transaction).finish()), Err(Error { Stage::Record }));
        auto plan = rstd_try(vui::FramePlanner {}.build(scene, { size, 1, 1 }, 1),
                             Err(Error { Stage::Record }));

        tex::TextureDesc desc;
        desc.extent  = { side, side };
        desc.format  = vrento::TextureFormat::RGBA8_SRGB;
        desc.usage   = tex::Usage::ColorAttachment | tex::Usage::Sampled;
        auto texture = rstd_try(textures_->CreateTexture(desc),
                                Err(Error::texture(Stage::Allocation, rstd::move(_e))));
        auto target  = rstd_try(textures_->CreateView(texture, {}),
                                Err(Error::texture(Stage::Allocation, rstd::move(_e))));
        auto work =
            rstd_try(textures_->Begin(), Err(Error::texture(Stage::Record, rstd::move(_e))));
        rstd_try((*renderer_)->record(work, rstd::move(plan), target, vk::AttachmentLoad::Clear));
        const auto stats = (*renderer_)->draw_stats();
        if (! stats || stats->effect_passes != 1) return Err(Error { Stage::Shader });
        auto token = rstd_try(textures_->Submit(rstd::move(work)),
                              Err(Error::texture(Stage::Submit, rstd::move(_e))));
        if (freeze)
            rstd_try(textures_->wait(token), Err(Error::texture(Stage::Submit, rstd::move(_e))));
        return Ok(rstd_try(
            vui::gpu::NativeTextureFrame::wrap(rstd::move(target),
                                               { .producer_session = vui::new_session(),
                                                 .frame_version    = 1,
                                                 .color_space = vui::ContentColorSpace::Srgb }),
            Err(Error { Stage::ExternalContent })));
    }

public:
    explicit BackdropBaker(vk::DeviceSession device): device_(rstd::move(device)) {}

    template<class Cancelled>
    auto bake(vui::ImageData input, Cancelled cancelled)
        -> Result<Option<vui::TextureFrame>, Error> {
        if (cancelled()) return Ok(None());
        const auto& downsample = downsample_program();
        const auto& freeze     = freeze_program();
        if (! downsample || ! freeze) return Err(Error { Stage::Shader });
        rstd_try(initialize());
        rstd_try(textures_->Poll(), Err(Error::texture(Stage::Submit, rstd::move(_e))));
        auto                    source = vui::EffectTexture::image(rstd::move(input));
        Vec<vui::EffectTexture> levels;
        for (auto side = work_side / 2; side >= 2; side /= 2) {
            if (cancelled()) return Ok(None());
            auto frame =
                rstd_try(render(side,
                                *downsample,
                                slice<vui::EffectTexture>::from_raw_parts(&source, usize(1)),
                                false));
            auto next =
                rstd_try(frozen_source(rstd::move(frame)), Err(Error { Stage::ExternalContent }));
            source = vui::EffectTexture::content(rstd::move(next));
            if (side <= 8) levels.push(vui::EffectTexture(source));
        }
        if (cancelled()) return Ok(None());
        return Ok(Some(rstd_try(render(frozen_side, *freeze, levels.as_slice(), true))));
    }
};
} // namespace qcm::vui_ui
