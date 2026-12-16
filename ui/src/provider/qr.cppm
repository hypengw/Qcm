module;
#include <rstd/enum.hpp>

export module qcm.vui_ui:provider.qr;
import liqrc;
import rstd;
import vui;
import vui.compose;

using namespace rstd::prelude;
using namespace rstd::literals;
namespace cx = vui::compose;

namespace qcm::vui_ui
{
namespace
{
class QrImageError {
    RSTD_ENUM(QrImageError,
              (Encode, (liqrc::EncodeError cause;)),
              (Pixels, (::alloc::collections::TryReserveError cause;)),
              (Image, (vui::ImageError cause;)))
};

auto encode_qr(ref<str> url) -> Result<vui::ImageData, QrImageError> {
    auto qr = liqrc::QrCode::encode_binary(url.as_bytes());
    if (qr.is_err()) return Err(QrImageError::Encode(qr.unwrap_err()));

    constexpr int quiet_zone = 4;
    const auto    modules    = qr->size();
    const auto    side       = modules + 2 * quiet_zone;
    const auto    byte_count = usize(side * side * 4);
    auto          buffer     = rstd::bytes::BytesMut::try_with_capacity_in(
        byte_count, vui::image_allocator(vui::ImageMemoryKind::Pixels));
    if (buffer.is_err()) return Err(QrImageError::Pixels(buffer.unwrap_err()));
    auto pixels = buffer.unwrap_unchecked();
    pixels.resize(byte_count, u8(255));
    for (int y = 0; y < modules; ++y) {
        for (int x = 0; x < modules; ++x) {
            if (! qr->dark(x, y)) continue;
            const auto i         = usize(((y + quiet_zone) * side + x + quiet_zone) * 4);
            pixels[i]            = u8();
            pixels[i + usize(1)] = u8();
            pixels[i + usize(2)] = u8();
        }
    }
    return vui::ImageData::rgba8_srgb_owned(side, side, pixels.freeze()).map_err([](auto cause) {
        return QrImageError::Image(cause);
    });
}

void report_qr_error(const QrImageError& error) {
    RSTD_MATCH(error) {
        RSTD_CASE(Encode, cause) { rstd::io::eprintln("provider QR encoding failed: {}", cause); }
        RSTD_CASE(Pixels, cause) {
            rstd::io::eprintln("provider QR pixel allocation failed: {}", static_cast<int>(cause));
        }
        RSTD_CASE(Image, cause) {
            rstd::io::eprintln("provider QR image creation failed: {}", static_cast<int>(cause));
        }
    }
}

struct QrPainter {
    struct Node {
        Option<vui::ImageData> image;

        auto draw(vui::ModifierDrawContext& ctx) -> Result<empty, vui::UiError> {
            auto content = ctx.draw_content();
            if (content.is_err()) return content;
            auto&      paint = ctx.paint();
            const auto size  = paint.size();
            const auto side  = rstd::cmp::min(size.width, size.height);
            if (side <= 0) return Ok(empty {});
            if (image) {
                const vui::Scalar pixels = image->width();
                paint.canvas().image(
                    vui::ImageData(*image),
                    { (size.width - side) / 2, (size.height - side) / 2, side, side },
                    { 0, 0, pixels, pixels },
                    vui::ImageSampling::Nearest);
            } else {
                const auto width  = rstd::cmp::min(16.0, side / 4);
                const auto height = rstd::cmp::min(2.0, side / 16);
                paint.canvas().rect(
                    { (size.width - width) / 2, (size.height - height) / 2, width, height },
                    { .45f, .45f, .45f, 1 });
            }
            return Ok(empty {});
        }
    };

    Option<vui::ImageData> image;

    auto operator==(const QrPainter&) const -> bool = default;

    auto create() const -> cx::ComposeResult<Node> {
        return Ok(Node { image ? Some(vui::ImageData(*image)) : None<vui::ImageData>() });
    }
    auto update(Node& node, cx::BehaviorContext&) const -> cx::ComposeResult<empty> {
        node.image = image ? Some(vui::ImageData(*image)) : None<vui::ImageData>();
        return Ok(empty {});
    }
};
} // namespace

export auto provider_qr_code(ref<str> url, vui::Scalar extent) -> vui::compose::Element {
    if (! vui::finite(extent) || extent < 0) extent = 0;
    auto tile =
        cx::native(vui::LayoutKind::Leaf,
                   { .style    = { .layout           = { .horizontal = vui::Alignment::Center,
                                                         .vertical   = vui::Alignment::Center },
                                   .hit_test_visible = false },
                     .modifier = cx::Modifier {}.size(extent, extent).background({ 1, 1, 1, 1 }) },
                   {});
    if (extent == 0) return tile;
    Option<vui::ImageData> image;
    if (! url.is_empty()) {
        auto result = encode_qr(url);
        if (result.is_ok())
            image = Some(result.unwrap_unchecked());
        else
            report_qr_error(result.unwrap_err());
    }
    return rstd::move(tile).behavior(QrPainter { rstd::move(image) });
}
} // namespace qcm::vui_ui
