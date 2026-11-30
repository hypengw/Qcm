export module qcm.vui_ui:window.about;
import :icons.brand;
import :components.page_popup;
import :l10n.window;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;
namespace window_text = qcm::vui_ui::l10n::window;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;
using enum PathVerb;

constexpr PathCommand globe_icon[] {
    { Move, { 12, 2 } },
    { Cubic, { 2, 12 }, { 6.48, 2 }, { 2, 6.48 } },
    { Cubic, { 12, 22 }, { 2, 17.52 }, { 6.48, 22 } },
    { Cubic, { 22, 12 }, { 17.52, 22 }, { 22, 17.52 } },
    { Cubic, { 12, 2 }, { 22, 6.48 }, { 17.52, 2 } },
    { Close },
    { Move, { 11, 19.93 } },
    { Cubic, { 4, 12 }, { 7.05, 19.44 }, { 4, 16.08 } },
    { Quadratic, { 4.21, 10.21 }, { 4, 11.08 } },
    { Line, { 9, 15 } },
    { Line, { 9, 16 } },
    { Quadratic, { 11, 18 }, { 9, 18 } },
    { Close },
    { Move, { 17.9, 17.39 } },
    { Quadratic, { 16, 16 }, { 17.45, 16 } },
    { Line, { 15, 16 } },
    { Line, { 15, 13 } },
    { Quadratic, { 14, 12 }, { 15, 12 } },
    { Line, { 8, 12 } },
    { Line, { 8, 10 } },
    { Line, { 10, 10 } },
    { Quadratic, { 11, 9 }, { 11, 10 } },
    { Line, { 11, 7 } },
    { Line, { 13, 7 } },
    { Quadratic, { 15, 5 }, { 15, 7 } },
    { Line, { 15, 4.59 } },
    { Cubic, { 20, 12 }, { 17.93, 5.78 }, { 20, 8.65 } },
    { Quadratic, { 17.9, 17.39 }, { 20, 15.1 } },
    { Close },
};

constexpr PathCommand flag_icon[] {
    { Move, { 5, 4 } },
    { Line, { 14, 4 } },
    { Line, { 14.4, 6 } },
    { Line, { 20, 6 } },
    { Line, { 20, 16 } },
    { Line, { 12, 16 } },
    { Line, { 11.6, 14 } },
    { Line, { 7, 14 } },
    { Line, { 7, 21 } },
    { Line, { 5, 21 } },
    { Close },
    { Move, { 7, 6 } },
    { Line, { 7, 12 } },
    { Line, { 13.2, 12 } },
    { Line, { 13.6, 14 } },
    { Line, { 18, 14 } },
    { Line, { 18, 8 } },
    { Line, { 12.8, 8 } },
    { Line, { 12.4, 6 } },
    { Close },
};

constexpr PathCommand launch_icon[] {
    { Move, { 5, 3 } },
    { Line, { 11, 3 } },
    { Line, { 11, 5 } },
    { Line, { 5, 5 } },
    { Line, { 5, 19 } },
    { Line, { 19, 19 } },
    { Line, { 19, 13 } },
    { Line, { 21, 13 } },
    { Line, { 21, 19 } },
    { Quadratic, { 19, 21 }, { 21, 21 } },
    { Line, { 5, 21 } },
    { Quadratic, { 3, 19 }, { 3, 21 } },
    { Line, { 3, 5 } },
    { Quadratic, { 5, 3 }, { 3, 3 } },
    { Close },
    { Move, { 13, 3 } },
    { Line, { 21, 3 } },
    { Line, { 21, 11 } },
    { Line, { 19, 11 } },
    { Line, { 19, 6.4 } },
    { Line, { 10.7, 14.7 } },
    { Line, { 9.3, 13.3 } },
    { Line, { 17.6, 5 } },
    { Line, { 13, 5 } },
    { Close },
};

template<const auto& path>
auto link_icon() -> mat::ButtonSlot {
    return mat::ButtonSlot { [](const mat::ButtonContentScope& scope) {
        static constexpr mat::IconPathSegment segments[] {
            { 0, slice<PathCommand>::from_array(path), {} }
        };
        return mat::symbol({ slice<mat::IconPathSegment>::from_array(segments) },
                           scope.icon_size,
                           scope.color)
            .unwrap();
    } };
}

enum class ProjectLink
{
    Website,
    Issues
};

#if defined(__linux__) && ! defined(__ANDROID__)
constexpr bool can_open_links = true;

void open_project_link(ProjectLink link) {
    auto worker = rstd::thread::spawn([link] {
        auto command = rstd::process::Command::make("xdg-open"_str);
        command
            .arg(link == ProjectLink::Website ? "https://github.com/hypengw/Qcm"_str
                                              : "https://github.com/hypengw/Qcm/issues"_str)
            .set_stdin(rstd::process::Stdio::null());
        auto status = command.status();
        if (status.is_err())
            rstd::io::eprintln("Qcm: could not run xdg-open: {}", status.unwrap_err());
        else if (! status->success())
            rstd::io::eprintln("Qcm: xdg-open did not complete successfully");
    });
    if (worker.is_err())
        rstd::io::eprintln("Qcm: could not start the project link opener: {}", worker.unwrap_err());
}
#else
constexpr bool can_open_links = false;

void open_project_link(ProjectLink) {}
#endif

[[vui::compose]]
auto project_link(ProjectLink link, String label, mat::ButtonSlot icon) -> cx::Element {
    auto             entry = cx::group(cx::Key { Serial(link) });
    mat::ClickAction activate { [link] {
        open_project_link(link);
    } };
    auto             item = mat::navigation_drawer_item(rstd::move(label),
                                                        false,
                                                        rstd::move(activate),
                                                        { .icon    = Some(rstd::move(icon)),
                                                          .badge   = Some(link_icon<launch_icon>()),
                                                          .enabled = can_open_links });
    return item;
}

auto space(Scalar height) -> cx::Element {
    return cx::native(LayoutKind::Leaf)
        .style(NodeStyleBuilder {}.height(height).hit_test_visible(false).build());
}

auto about_text(ref<str> value, const mat::Theme& theme, mat::TypographyRole role,
                float opacity = 1) -> cx::Element {
    auto format      = theme.typography.get(role).format();
    format.alignment = TextAlignment::Center;
    format.wrap      = TextWrap::WordOrCharacter;
    return cx::text(value)
        .format(format)
        .color(theme.colors.on_surface.modulate({ opacity, opacity, opacity, opacity }))
        .style(NodeStyleBuilder {}.horizontal(Alignment::Stretch).build());
}
} // namespace

export [[vui::compose]]
auto about_popup(vui::Size size, mat::ClickAction close, ref<str> version = {}) -> cx::Element {
    if (size.width <= 0 || size.height <= 0) return {};

    const auto pane       = page_popup_size(size, 400, size.height);
    const auto body       = page_popup_content(pane);
    const auto bottom     = rstd::cmp::min(page_popup_corner_radius(size), body.height);
    const bool fit_height = page_popup_corner_radius(size) > 0;
    const auto theme      = cx::require(mat::current_theme());
    const auto scroll     = cx::node();

    using Role = mat::TypographyRole;
    Vec<cx::Element> rows;
    if (auto logo = qcm_logo(96)) rows.push(rstd::move(*logo));
    rows.push(about_text("Qcm"_str, theme, Role::HeadlineSmall).key(cx::Key { "name"_str }));
    if (! version.is_empty())
        rows.push(
            about_text(version, theme, Role::LabelMedium, .8f).key(cx::Key { "version"_str }));
    rows.push(about_text("hypengw"_str, theme, Role::LabelLarge).key(cx::Key { "author"_str }));
    rows.push(cx::Column { space(8).key(cx::Key { "before-summary"_str }),
                           about_text(window_text::summary().as_str(), theme, Role::BodyLarge),
                           space(8).key(cx::Key { "after-summary"_str }) }
                  .style(NodeStyleBuilder {}.horizontal(Alignment::Stretch).build()));
    rows.push(
        project_link(ProjectLink::Website, window_text::project_website(), link_icon<globe_icon>())
            .key(cx::Key { "website"_str }));
    rows.push(project_link(ProjectLink::Issues, window_text::report_issue(), link_icon<flag_icon>())
                  .key(cx::Key { "issues"_str }));

    const auto inset   = rstd::cmp::min(Scalar(24), body.width / 4);
    auto       column  = cx::column(rstd::move(rows))
                             .style(NodeStyleBuilder {}
                                        .width(body.width - 2 * inset)
                                        .horizontal(Alignment::Center)
                                        .gap(8)
                                        .build());
    auto       content = cx::Column { space(4).key(cx::Key { "content-top"_str }),
                                      rstd::move(column),
                                      space(4).key(cx::Key { "content-bottom"_str }) }
                             .style(NodeStyleBuilder {}.width(body.width).build());
    auto       style   = NodeStyleBuilder {}.width(body.width);
    if (fit_height)
        style.max_height(body.height - bottom);
    else
        style.height(body.height);
    auto viewport = cx::scroll_view(rstd::move(content),
                                    { .motion          = { .enabled = true },
                                      .viewport_layout = { .fit_height = fit_height } })
                        .style(style.build())
                        .reference(scroll);
    auto page =
        cx::Column { mat::interactive_scrollbar(rstd::move(viewport), scroll), space(bottom) };
    return page_popup(size,
                      pane,
                      window_text::about(),
                      window_text::back_from_about(),
                      close,
                      close,
                      rstd::move(page),
                      {},
                      scroll,
                      fit_height);
}
} // namespace qcm::vui_ui
