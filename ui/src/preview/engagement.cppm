export module qcm.vui_ui:preview.engagement;
import :memory;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
enum class CommentStatus
{
    Loading,
    Empty,
    Error,
    Ready
};

struct CommentRow {
    SmallStr author, timestamp, body;
};

struct CommentSnapshot {
    SmallStr                title;
    StoreVector<CommentRow> rows { store_allocator() };
    CommentStatus           status { CommentStatus::Loading };
    SmallStr                error;
};
using CommentSnapshotRef = rstd::rc::Rc<const CommentSnapshot>;

struct ProviderSyncId {
    vui::Index  value {};
    friend auto operator==(const ProviderSyncId&, const ProviderSyncId&) -> bool = default;
};

enum class ProviderSyncStatus
{
    Idle,
    Busy,
    Finished,
    Error
};

struct ProviderSyncCounts {
    rstd::uint64_t albums {}, artists {}, songs {};
};

struct ProviderSyncRow {
    ProviderSyncId     id;
    String             name;
    ProviderSyncStatus status { ProviderSyncStatus::Idle };
    ProviderSyncCounts counts;
    String             error;
};

struct SyncSnapshot {
    Vec<ProviderSyncRow> providers;
};
using SyncSnapshotRef = rstd::rc::Rc<const SyncSnapshot>;

using RequestProviderSync = cx::Action<void(ProviderSyncId)>;
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using namespace vui;
using rstd::cmp::max;

constexpr Scalar page_inset = 16;

auto usable(Size size) -> bool {
    return finite(size.width) && finite(size.height) && size.width > 0 && size.height > 0;
}

auto content_viewport(Vec<cx::Element> content, Size viewport) -> cx::Element {
    auto list = cx::column(
        { .modifier = cx::Modifier {}.width(viewport.width).padding(page_inset), .gap = 8 },
        rstd::move(content));
    return cx::scroll_view(rstd::move(list), { .motion = { .enabled = true } })
        .modifier(cx::Modifier {}.size(viewport));
}

[[vui::compose]]
auto label(ref<str> value, mat::TypographyRole role, Color color, Index lines = 0,
           cx::Modifier modifier = {}) -> cx::Element {
    return mat::text({ .value     = String::make(value),
                       .role      = role,
                       .color     = Some(color),
                       .modifier  = modifier,
                       .max_lines = Some(lines),
                       .overflow  = lines ? Some(TextOverflow::Ellipsis) : None<TextOverflow>() });
}

[[vui::compose]]
auto comment_row(CommentSnapshotRef data, usize index) -> cx::Element {
    const auto& row     = data->rows[index];
    const auto  theme   = mat::current_theme();
    auto        content = cx::elements({
        label(row.author.is_empty() ? "Unknown user"_str : row.author.as_str(),
              mat::TypographyRole::LabelLarge,
              theme.colors.on_surface,
              2),
    });
    if (! row.timestamp.is_empty())
        content.push(label(row.timestamp.as_str(),
                           mat::TypographyRole::LabelSmall,
                           theme.colors.on_surface_variant,
                           1));
    content.push(
        label(row.body.as_str(), mat::TypographyRole::BodyMedium, theme.colors.on_surface));
    return cx::column({ .modifier = cx::Modifier {}.padding(8), .gap = 4 }, rstd::move(content))
        .align_x(Alignment::Stretch);
}

[[vui::compose]]
auto sync_row(SyncSnapshotRef snapshot, usize index, Scalar width, RequestProviderSync sync)
    -> cx::Element {
    const auto& row   = snapshot->providers[index];
    const auto  theme = mat::current_theme();
    const bool  busy  = row.status == ProviderSyncStatus::Busy;

    Vec<cx::Element> content;
    if (busy) {
        const auto& counts = row.counts;
        const auto  text   = rstd::format(
            "Albums: {}   Artists: {}   Songs: {}", counts.albums, counts.artists, counts.songs);
        content.push(
            cx::stack(
                { .modifier =
                      cx::Modifier {}.background(theme.colors.primary_container, 8).padding(8) },
                { label(text.as_str(),
                        mat::TypographyRole::LabelMedium,
                        theme.colors.on_primary_container) })
                .align_x(Alignment::Stretch));
    }

    auto             sync_button   = mat::button({
        .label = busy ? "Syncing..."_Str : "Sync"_Str,
        .on_click =
            [id = row.id, sync] {
                sync(id);
            },
        .enabled = ! busy && row.id.value != 0,
        .variant = mat::ButtonVariant::Outlined,
    });
    constexpr Scalar action_width  = 112;
    constexpr Scalar gap           = 8;
    const auto       name_width    = width - Scalar(24) - action_width - gap;
    const bool       inline_button = name_width >= 64;
    auto name = label(row.name.as_str(),
                      mat::TypographyRole::TitleMedium,
                      theme.colors.on_surface,
                      2,
                      inline_button ? cx::Modifier {}.width(name_width) : cx::Modifier {});
    if (inline_button) {
        content.push(cx::row({ .gap = gap, .vertical = Some(Alignment::Center) },
                             { rstd::move(name),
                               cx::stack({ .modifier = cx::Modifier {}.width(action_width) },
                                         { rstd::move(sync_button) }) }));
    } else {
        content.push(rstd::move(name));
        content.push(rstd::move(sync_button));
    }

    if (row.status == ProviderSyncStatus::Finished)
        content.push(label(
            "Sync complete"_str, mat::TypographyRole::BodyMedium, theme.colors.on_surface_variant));
    else if (row.status == ProviderSyncStatus::Error)
        content.push(label(row.error.is_empty() ? "Sync failed"_str : row.error.as_str(),
                           mat::TypographyRole::BodyMedium,
                           theme.colors.error));

    return cx::column({ .modifier = cx::Modifier {}
                                        .width(width)
                                        .background(theme.colors.surface_container, 8)
                                        .padding(12),
                        .gap      = 8 },
                      rstd::move(content));
}
} // namespace

export [[vui::compose]]
auto comments_content(CommentSnapshotRef data, mat::ClickAction retry, vui::Size viewport)
    -> cx::Element {
    if (! usable(viewport) || ! data) return {};
    const auto&      snapshot = *data.get();
    const auto       theme    = mat::current_theme();
    Vec<cx::Element> content;
    if (! snapshot.title.is_empty())
        content.push(label(
            snapshot.title.as_str(), mat::TypographyRole::TitleMedium, theme.colors.on_surface, 2));

    if (snapshot.status == CommentStatus::Loading) {
        content.push(mat::circular_progress_indicator(
                         { .extent = Some(Scalar(24)), .label = "Loading comments"_Str })
                         .align_x(Alignment::Center));
    } else if (snapshot.status == CommentStatus::Error) {
        content.push(label(
            "Couldn't load comments"_str, mat::TypographyRole::BodyMedium, theme.colors.error));
        if (! snapshot.error.is_empty())
            content.push(label(snapshot.error.as_str(),
                               mat::TypographyRole::BodyMedium,
                               theme.colors.on_surface_variant));
        content.push(mat::button({
                                     .label    = "Retry"_Str,
                                     .on_click = retry,
                                     .variant  = mat::ButtonVariant::Outlined,
                                 })
                         .align_x(Alignment::Start));
    } else if (snapshot.status == CommentStatus::Empty || snapshot.rows.is_empty()) {
        content.push(label("No comments yet"_str,
                           mat::TypographyRole::BodyMedium,
                           theme.colors.on_surface_variant));
    } else {
        for (usize index {}; index < snapshot.rows.len(); ++index)
            content.push(comment_row(data, index));
    }
    return content_viewport(rstd::move(content), viewport);
}

export [[vui::compose]]
auto sync_content(SyncSnapshotRef snapshot, RequestProviderSync sync, vui::Size viewport)
    -> cx::Element {
    if (! usable(viewport)) return {};
    const auto       width = max(Scalar(0), viewport.width - 2 * page_inset);
    Vec<cx::Element> content;
    if (! snapshot || snapshot->providers.is_empty()) {
        const auto theme = mat::current_theme();
        content.push(label(
            "No providers"_str, mat::TypographyRole::BodyMedium, theme.colors.on_surface_variant));
    } else {
        for (usize index; index < snapshot->providers.len(); ++index) {
            const auto id   = snapshot->providers[index].id.value;
            auto       item = sync_row(snapshot, index, width, sync);
            content.push(id == 0 ? rstd::move(item)
                                 : rstd::move(item).key(cx::Key { vui::Serial(id) }));
        }
    }
    return content_viewport(rstd::move(content), viewport);
}
} // namespace qcm::vui_ui
