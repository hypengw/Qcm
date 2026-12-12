export module qcm.vui_ui:window.layout_diagnostics;
import rstd;
import vui.compose;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::vui_ui
{
namespace
{
auto source_text(const char* text) -> ref<str> {
    return text ? rstd::ffi::CStr::from_ptr(text).to_str().unwrap_or(""_str) : ""_str;
}

void print_node_source(vui::UiId node, const vui::compose::NodeSource& trace) {
    const auto& source = trace.element;
    rstd::io::eprintln("Qcm layout element node={}.{} function={} source={}:{}:{}",
                       node.slot,
                       node.generation,
                       source_text(source.function_name()),
                       source_text(source.file_name()),
                       source.line(),
                       source.column());
    for (const auto& frame : trace.components.as_slice()) {
        const auto& site = frame.source;
        rstd::io::eprintln("Qcm layout component={} caller={} source={}:{}:{}",
                           frame.name ? source_text(frame.name) : "<anonymous>"_str,
                           source_text(site.function_name()),
                           source_text(site.file_name()),
                           site.line(),
                           site.column());
    }
}

void print_layout_path(vui::UiDocument& ui, const vui::compose::Composition& composition,
                       vui::UiId node) {
    auto path  = rstd::format("{}.{}", node.slot, node.generation);
    auto owner = node;
    auto trace = composition.node_source(node);
    for (;;) {
        auto link = ui.parent_relation(node);
        if (link.is_err() || ! *link) break;
        node = (*link)->parent;
        path.push_str(rstd::format(" <- {}.{}", node.slot, node.generation).as_str());
        if (! trace) {
            owner = node;
            trace = composition.node_source(node);
        }
    }
    rstd::io::eprintln("Qcm layout path session={} leaf_to_root={}", node.session, path.as_str());
    if (trace) print_node_source(owner, *trace);
}
} // namespace

export void print_layout_failures(vui::UiDocument&                 ui,
                                  const vui::compose::Composition& composition) {
    const auto failures = ui.layout_failures();
    if (failures.is_empty()) return;
    for (const auto& entry : failures) {
        const auto children = ui.child_ids(entry.node);
        rstd::io::eprintln(
            "Qcm layout failure node={}.{} issue={} op={} reason={} child={} children={}",
            entry.node.slot,
            entry.node.generation,
            entry.issue_name(),
            entry.operation,
            entry.reason,
            entry.child ? i64(entry.child->to_primitive()) : i64(-1),
            children ? i64(children->len().to_primitive()) : i64(-1));
    }
    // Outer modifiers may propagate the same error after the original failing node.
    print_layout_path(ui, composition, failures[usize()].node);
}
} // namespace qcm::vui_ui
