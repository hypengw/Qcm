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
    CommentStatus   status { CommentStatus::Loading };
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
    auto list =
        cx::column(rstd::move(content))
            .style(NodeStyleBuilder {}.width(viewport.width).padding(page_inset).gap(8).build());
    return cx::scroll_view(rstd::move(list), { .motion = { .enabled = true } })
        .style(NodeStyleBuilder {}.width(viewport.width).height(viewport.height).build());
}

auto label(ref<str> value, const mat::Theme& theme, mat::TypographyRole role, Color color,
           Index lines = 0) -> cx::Element {
    auto format      = theme.typography.get(role).format();
    format.max_lines = lines;
    if (lines) format.overflow = TextOverflow::Ellipsis;
    return cx::with_semantics(cx::text(value).format(format).color(color),
                              { .role = SemanticsRole::Text, .label = String::make(value) });
}

auto comment_row(const CommentRow& row, const mat::Theme& theme) -> cx::Element {
    auto content = cx::elements({
        label(row.author.is_empty() ? "Unknown user"_str : row.author.as_str(),
              theme,
              mat::TypographyRole::LabelLarge,
              theme.colors.on_surface,
              2),
    });
    if (! row.timestamp.is_empty())
        content.push(label(row.timestamp.as_str(),
                           theme,
                           mat::TypographyRole::LabelSmall,
                           theme.colors.on_surface_variant,
                           1));
    content.push(
        label(row.body.as_str(), theme, mat::TypographyRole::BodyMedium, theme.colors.on_surface));
    return cx::column(rstd::move(content))
        .style(NodeStyleBuilder {}.horizontal(Alignment::Stretch).padding(8).gap(4).build());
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
        content.push(cx::Stack { label(text.as_str(),
                                       theme,
                                       mat::TypographyRole::LabelMedium,
                                       theme.colors.on_primary_container) }
                         .style(NodeStyleBuilder {}
                                    .horizontal(Alignment::Stretch)
                                    .padding(8)
                                    .background(theme.colors.primary_container)
                                    .radius(8)
                                    .build()));
    }

    auto name = label(
        row.name.as_str(), theme, mat::TypographyRole::TitleMedium, theme.colors.on_surface, 2);
    auto             sync_button  = mat::button({
        .label = busy ? "Syncing..."_Str : "Sync"_Str,
        .on_click =
            [id = row.id, sync] {
                sync(id);
            },
        .enabled = ! busy && row.id.value != 0,
        .variant = mat::ButtonVariant::Outlined,
    });
    constexpr Scalar action_width = 112;
    constexpr Scalar gap          = 8;
    const auto       name_width   = width - Scalar(24) - action_width - gap;
    if (name_width >= 64) {
        content.push(cx::Row {
            rstd::move(name).style(
                NodeStyleBuilder {}.width(name_width).vertical(Alignment::Center).build()),
            cx::Stack { rstd::move(sync_button) }.style(
                NodeStyleBuilder {}.width(action_width).build()) }
                         .gap(gap));
    } else {
        content.push(rstd::move(name));
        content.push(rstd::move(sync_button));
    }

    if (row.status == ProviderSyncStatus::Finished)
        content.push(label("Sync complete"_str,
                           theme,
                           mat::TypographyRole::BodyMedium,
                           theme.colors.on_surface_variant));
    else if (row.status == ProviderSyncStatus::Error)
        content.push(label(row.error.is_empty() ? "Sync failed"_str : row.error.as_str(),
                           theme,
                           mat::TypographyRole::BodyMedium,
                           theme.colors.error));

    return cx::column(rstd::move(content))
        .style(NodeStyleBuilder {}
                   .width(width)
                   .padding(12)
                   .gap(8)
                   .background(theme.colors.surface_container)
                   .radius(8)
                   .build());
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
        content.push(label(snapshot.title.as_str(),
                           theme,
                           mat::TypographyRole::TitleMedium,
                           theme.colors.on_surface,
                           2));

    if (snapshot.status == CommentStatus::Loading) {
        content.push(
            cx::Stack { mat::circular_progress_indicator(
                            { .extent = Some(Scalar(24)), .label = "Loading comments"_Str }) }
                .style(NodeStyleBuilder {}.horizontal(Alignment::Center).build()));
    } else if (snapshot.status == CommentStatus::Error) {
        content.push(label("Couldn't load comments"_str,
                           theme,
                           mat::TypographyRole::BodyMedium,
                           theme.colors.error));
        if (! snapshot.error.is_empty())
            content.push(label(snapshot.error.as_str(),
                               theme,
                               mat::TypographyRole::BodyMedium,
                               theme.colors.on_surface_variant));
        content.push(mat::button({
                                     .label    = "Retry"_Str,
                                     .on_click = retry,
                                     .variant  = mat::ButtonVariant::Outlined,
                                 })
                         .style(NodeStyleBuilder {}.horizontal(Alignment::Start).build()));
    } else if (snapshot.status == CommentStatus::Empty || snapshot.rows.is_empty()) {
        content.push(label("No comments yet"_str,
                           theme,
                           mat::TypographyRole::BodyMedium,
                           theme.colors.on_surface_variant));
    } else {
        for (const auto& row : snapshot.rows) content.push(comment_row(row, theme));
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
        content.push(label("No providers"_str,
                           theme,
                           mat::TypographyRole::BodyMedium,
                           theme.colors.on_surface_variant));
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
