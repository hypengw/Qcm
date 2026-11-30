export module qcm.vui_ui:window.recompose_stats;
import rstd;
import vui.compose;

using namespace rstd::prelude;
using namespace rstd::literals;

export namespace qcm::vui_ui
{
class WindowRecomposeStats {
    using Entry    = vui::compose::RecomposeTraceEntry;
    using Activity = vui::compose::RecomposeActivity;
    using Reason   = vui::compose::RecomposeReason;

    struct Summary {
        struct Row {
            ref<str>    sample, file, function;
            unsigned    line, column;
            Reason      reason;
            bool        speculative;
            vui::Serial count;
        };

        Vec<Row>    sources;
        vui::Serial visited {}, skipped {}, evaluated {}, speculative {}, omitted {}, ungrouped {};

        static auto source_text(const char* value) -> ref<str> {
            return rstd::ffi::CStr::from_ptr(value).to_str().unwrap_or(""_str);
        }

        void add(ref<str> sample, const Entry& entry) {
            switch (entry.activity) {
            case Activity::Visited: ++visited; return;
            case Activity::Skipped: ++skipped; return;
            case Activity::Evaluated: break;
            }
            if (entry.speculative)
                ++speculative;
            else
                ++evaluated;
            const auto file     = source_text(entry.source.file_name());
            const auto function = source_text(entry.source.function_name());
            for (auto& row : sources) {
                if (row.sample != sample || row.line != entry.source.line() ||
                    row.column != entry.source.column() || row.reason != entry.reason ||
                    row.speculative != entry.speculative || row.file != file ||
                    row.function != function)
                    continue;
                ++row.count;
                return;
            }
            if (sources.len() >= usize(256)) {
                ++ungrouped;
                return;
            }
            sources.push(Row { sample,
                               file,
                               function,
                               entry.source.line(),
                               entry.source.column(),
                               entry.reason,
                               entry.speculative,
                               1 });
        }

        void print(ref<str> scope) {
            if (! visited && ! skipped && ! evaluated && ! speculative && ! omitted) return;
            rstd::io::eprintln("Qcm Vui recompose {} visited={} skipped={} evaluated={} "
                               "speculative={} trace_omitted={} ungrouped={}",
                               scope,
                               visited,
                               skipped,
                               evaluated,
                               speculative,
                               omitted,
                               ungrouped);
            rstd::slice_::sort_unstable_by(sources.as_mut_slice().as_mut_ref(),
                                           [](const Row& a, const Row& b) {
                                               return a.count > b.count;
                                           });
            for (usize i {}; i < sources.len() && i < usize(12); ++i) {
                const auto& row = sources[i];
                String      reasons;
                for (const auto reason : vui::compose::recompose_reasons()) {
                    if ((unsigned(row.reason) & unsigned(reason)) == 0) continue;
                    if (! reasons.is_empty()) reasons.push_str("|"_str);
                    reasons.push_str(vui::compose::recompose_reason_label(reason));
                }
                rstd::io::eprintln("Qcm Vui recompose {} home_outer={} source={}:{}:{} "
                                   "function={} reasons={} speculative={} evaluated={}",
                                   scope,
                                   row.sample,
                                   row.file,
                                   row.line,
                                   row.column,
                                   row.function,
                                   reasons.is_empty() ? "none"_str : reasons.as_str(),
                                   row.speculative,
                                   row.count);
            }
        }
    };

    Summary interval_, run_;

public:
    void observe(ref<str> sample, const vui::compose::RecomposeTrace& batch) {
        interval_.omitted += batch.omitted;
        run_.omitted += batch.omitted;
        for (const auto& entry : batch.entries) {
            interval_.add(sample, entry);
            run_.add(sample, entry);
        }
    }

    void interval() {
        interval_.print("interval"_str);
        interval_ = {};
    }

    void finish() { run_.print("exit"_str); }
};
} // namespace qcm::vui_ui
