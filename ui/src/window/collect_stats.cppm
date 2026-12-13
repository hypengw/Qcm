export module qcm.vui_ui:window.collect_stats;
import rstd;
import vui.compose;
import vui.host;
import vui.render;
import :window.recompose_stats;

using namespace rstd::prelude;
using namespace rstd::literals;

export namespace qcm::vui_ui
{
class WindowCompositionStats {
    Option<vui::compose::StatisticsSession> session_;
    rstd::time::Instant                     since_ = rstd::time::Instant::now();

    static auto source_text(const char* value) -> ref<str> {
        return value ? rstd::ffi::CStr::from_ptr(value).to_str().unwrap_or(""_str) : ""_str;
    }

    void print(ref<str> sample) const {
        const auto  snapshot     = session_->snapshot();
        const auto& transactions = snapshot.transactions;
        rstd::io::eprintln("Qcm Vui compose_statistics {} cumulative transactions_started={} "
                           "transactions_committed={} "
                           "transactions_failed={} omitted_sites={}",
                           sample,
                           transactions.started,
                           transactions.committed,
                           transactions.failed,
                           snapshot.omitted_sites);
        for (const auto& row : snapshot.scopes) {
            const auto  name   = source_text(row.name);
            const auto& source = row.source;
            rstd::io::eprintln(
                "Qcm Vui compose_statistics {} scope name={} source={}:{}:{} visited={} skipped={} "
                "executed={} speculative={}",
                sample,
                name.is_empty() ? source_text(source.function_name()) : name,
                source_text(source.file_name()),
                source.line(),
                source.column(),
                row.visited,
                row.skipped,
                row.executed,
                row.speculative);
        }
        for (const auto& row : snapshot.lazy_content) {
            const auto& source = row.source;
            rstd::io::eprintln("Qcm Vui compose_statistics {} provider source={}:{}:{} "
                               "speculative={} created={} reused={}",
                               sample,
                               source_text(source.file_name()),
                               source.line(),
                               source.column(),
                               row.speculative,
                               row.created,
                               row.reused);
        }
        for (const auto& row : snapshot.lazy) {
            const auto& source = row.source;
            rstd::io::eprintln("Qcm Vui compose_statistics {} lazy cause={} source={}:{}:{} "
                               "function={} requested={} "
                               "replaced={} committed={} reconciled={} skipped={}",
                               sample,
                               static_cast<unsigned>(row.cause),
                               source_text(source.file_name()),
                               source.line(),
                               source.column(),
                               source_text(source.function_name()),
                               row.requested,
                               row.replaced,
                               row.committed,
                               row.reconciled,
                               row.skipped);
        }
    }

public:
    explicit WindowCompositionStats(vui::compose::Composition& composition) {
        const auto flag = rstd::env::var("QCM_VUI_COMPOSE_STATISTICS"_str);
        if (! flag || flag->as_str() != "1"_str) return;
        session_ = composition.start_statistics();
        if (! session_)
            rstd::io::eprintln(
                "Qcm Vui compose_statistics unavailable; check the vui/compose-statistics feature");
    }

    void observe() {
        if (! session_) return;
        const auto now = rstd::time::Instant::now();
        if (now - since_ < rstd::time::Duration::from_secs(u64(1))) return;
        since_ = now;
        print("interval"_str);
    }

    void finish() {
        if (! session_) return;
        print("exit"_str);
        session_->stop();
        session_ = None();
    }
};

class WindowCollectStats {
    using Layout = vui::compose::LazyLayoutInfo;
    enum Sample
    {
        SameVisibleMoved,
        VisibleChanged,
        NoCurrent,
        Baseline,
        Unmoved,
        Unattributed,
        SampleCount
    };

    static auto classify(const Option<Layout>& previous, const Option<Layout>& current) -> Sample {
        if (! current) return NoCurrent;
        if (! previous) return Baseline;
        const auto before = previous->visible_items();
        const auto after  = current->visible_items();
        if (before.len() != after.len()) return VisibleChanged;
        for (usize i {}; i < after.len(); ++i) {
            if (before[i].index != after[i].index || before[i].key != after[i].key)
                return VisibleChanged;
        }
        if (! after.is_empty() && (previous->first_visible_index != current->first_visible_index ||
                                   previous->first_visible_offset != current->first_visible_offset))
            return SameVisibleMoved;
        return Unmoved;
    }

    static auto sample_name(Sample key) -> ref<str> {
        static constexpr ref<str> names[] {
            "same_visible_position_changed"_str,    "visible_items_changed"_str,
            "other_no_current_layout"_str,          "other_first_layout"_str,
            "other_no_visible_position_change"_str, "other_frame_unattributed"_str
        };
        static_assert(sizeof(names) / sizeof(names[0]) == SampleCount);
        return names[key];
    }

    struct Summary {
        struct Count {
            vui::Serial           advances {}, full_collect {};
            vui::SceneBuildStats  scene;
            vui::ContentScanStats content;

            void add(const vui::AdvanceResult& result) {
                scene.checked += result.scene.checked;
                scene.operations += result.scene.operations;
                scene.initial_scans += result.scene.initial_scans;
                scene.full_fallbacks += result.scene.full_fallbacks;
                content.checked += result.content.checked;
                content.lists += result.content.lists;
                content.operations += result.content.operations;
                content.notified_sources += result.content.notified_sources;
                content.initial_scans += result.content.initial_scans;
                content.full_fallbacks += result.content.full_fallbacks;
            }
        };
        Count                 samples[SampleCount] {};
        vui::Serial           advances {}, collected_nodes {}, geometry_overrides {};
        vui::FullCollectStats reasons;

        void add(Sample sample, const vui::AdvanceResult& result) {
            const auto& stats = result.stats;
            samples[sample].add(result);
            ++advances;
            collected_nodes += stats.collected_nodes;
            geometry_overrides += stats.geometry_overrides;
            reasons.add(stats.full_collect);
            ++samples[sample].advances;
            samples[sample].full_collect += stats.full_collect.total();
        }

        void print(ref<str> scope) const {
            rstd::io::eprintln(
                "Qcm Vui collect {} total advances={} full_collect={} collected_nodes={} "
                "geometry_overrides={} {}",
                scope,
                advances,
                reasons.total(),
                collected_nodes,
                geometry_overrides,
                reasons);
            const auto row = [&](Sample sample, ref<str> name) {
                const auto& count = samples[sample];
                rstd::io::eprintln("Qcm Vui collect {} home_outer={} advances={} full_collect={}",
                                   scope,
                                   name,
                                   count.advances,
                                   count.full_collect);
                if (count.advances)
                    rstd::io::eprintln(
                        "Qcm Vui publish {} home_outer={} scene_checked={} scene_ops={} "
                        "scene_initial={} scene_fallback={} content_checked={} content_lists={} "
                        "content_ops_scanned={} content_notified={} content_initial={} "
                        "content_fallback={}",
                        scope,
                        name,
                        count.scene.checked,
                        count.scene.operations,
                        count.scene.initial_scans,
                        count.scene.full_fallbacks,
                        count.content.checked,
                        count.content.lists,
                        count.content.operations,
                        count.content.notified_sources,
                        count.content.initial_scans,
                        count.content.full_fallbacks);
            };
            for (unsigned i {}; i < SampleCount; ++i) row(Sample(i), sample_name(Sample(i)));
        }
    };

    struct WorkSummary {
        vui::Serial submitted {}, queued {}, rejected {}, skipped {}, gpu_complete {};
        vui::Serial feedback_presented {}, feedback_unavailable {}, feedback_without_timestamp {};
        vui::Serial presentation_gaps {}, total_gap_ns {}, longest_gap_ns {};
        vui::Serial render_samples {}, path_mesh_hits {}, path_mesh_builds {},
            path_mesh_vertices {};
        vui::Serial peak_path_mesh_cache_bytes {};
        vui::Serial graph_scratch_samples {}, peak_graph_scratch_used {},
            peak_graph_scratch_reserved {};
        vui::Serial image_prepare_visits {}, image_bindings {}, resolved_items {};
        vui::Serial retained_resolve_hits {}, retained_cull_hits {}, retained_resolve_items {},
            retained_cull_items {};
        vui::Serial pipeline_bind_attempts {}, pipeline_binds_issued {},
            pipeline_binds_redundant {}, descriptor_bind_attempts {}, descriptor_binds_issued {},
            descriptor_binds_redundant {}, scissor_set_attempts {}, scissor_sets_issued {},
            scissor_sets_redundant {}, descriptor_pool_creates {}, descriptor_set_allocations {},
            descriptor_update_calls {}, descriptor_writes {}, descriptor_cache_hits {},
            unmatched_render_samples {};
        vui::CpuTiming prepare, resolve, visibility, record, graph_shape, graph_compile, graph_bind,
            graph_instantiate, path_prepare, instance_data, path_upload, draw_prepare,
            descriptor_prepare;
        vui::Serial backend_wakes {}, backend_events {}, backend_empty_updates {},
            backend_state_batches {}, backend_position_batches {}, backend_playback_batches {},
            backend_auth_changes {}, backend_with_visual_opportunity {};
        struct Group {
            vui::Serial advances {}, paint_only {}, events {}, without_input {}, frame_needed {},
                no_input_no_frame {}, dropped {};
            vui::UiWorkMeasure stages[unsigned(vui::UiWork::Count)] {};

            void add(const vui::AdvanceResult& result, const vui::UiWorkSample* work) {
                ++advances;
                paint_only += result.paint_only;
                events += result.processed_events.to_primitive();
                without_input += result.processed_events == usize();
                frame_needed += result.frame_needed;
                no_input_no_frame += result.processed_events == usize() && ! result.frame_needed;
                if (work) {
                    dropped += work->dropped;
                    for (unsigned i {}; i < unsigned(vui::UiWork::Count); ++i)
                        stages[i].add(work->stages[i]);
                }
            }
        };
        Group       samples[SampleCount] {};
        Group       position;
        vui::Serial position_mixed {}, position_with_host_opportunity {};

        void add_frame(const vui::host::FrameEvent& event, Option<vui::Serial> gap) {
            using vui::host::FrameEventType;
            using vui::host::PresentationFeedback;
            switch (event.type) {
            case FrameEventType::Submitted: ++submitted; break;
            case FrameEventType::PresentQueued: ++queued; break;
            case FrameEventType::PresentRejected: ++rejected; break;
            case FrameEventType::Skipped: ++skipped; break;
            case FrameEventType::GpuComplete: ++gpu_complete; break;
            case FrameEventType::PresentationComplete:
                if (event.presentation == PresentationFeedback::Presented) {
                    ++feedback_presented;
                    feedback_without_timestamp += ! event.presented_ns;
                } else {
                    ++feedback_unavailable;
                }
                if (gap) {
                    ++presentation_gaps;
                    total_gap_ns += *gap;
                    if (*gap > longest_gap_ns) longest_gap_ns = *gap;
                }
                break;
            default: break;
            }
        }

        void add_render(const vui::host::RenderSnapshot& snapshot) {
            const auto& draws = *snapshot.draws;
            ++render_samples;
            resolved_items += draws.resolved_items;
            path_mesh_hits += draws.path_mesh_hits;
            path_mesh_builds += draws.path_mesh_builds;
            path_mesh_vertices += draws.path_mesh_vertices;
            peak_path_mesh_cache_bytes =
                rstd::cmp::max(peak_path_mesh_cache_bytes, draws.path_mesh_cache_bytes);
            graph_scratch_samples += draws.graph_scratch_reserved_bytes != 0;
            peak_graph_scratch_used =
                rstd::cmp::max(peak_graph_scratch_used, draws.graph_scratch_used_bytes);
            peak_graph_scratch_reserved =
                rstd::cmp::max(peak_graph_scratch_reserved, draws.graph_scratch_reserved_bytes);
            image_prepare_visits += draws.image_prepare_visits;
            image_bindings += draws.image_bindings;
            retained_resolve_hits += draws.retained_resolve_hits;
            retained_cull_hits += draws.retained_cull_hits;
            retained_resolve_items += draws.retained_resolve_items;
            retained_cull_items += draws.retained_cull_items;
            pipeline_bind_attempts += draws.pipeline_bind_attempts;
            pipeline_binds_issued += draws.pipeline_binds_issued;
            pipeline_binds_redundant += draws.pipeline_binds_redundant;
            descriptor_bind_attempts += draws.descriptor_bind_attempts;
            descriptor_binds_issued += draws.descriptor_binds_issued;
            descriptor_binds_redundant += draws.descriptor_binds_redundant;
            scissor_set_attempts += draws.scissor_set_attempts;
            scissor_sets_issued += draws.scissor_sets_issued;
            scissor_sets_redundant += draws.scissor_sets_redundant;
            descriptor_pool_creates += draws.descriptor_pool_creates;
            descriptor_set_allocations += draws.descriptor_set_allocations;
            descriptor_update_calls += draws.descriptor_update_calls;
            descriptor_writes += draws.descriptor_writes;
            descriptor_cache_hits += draws.descriptor_cache_hits;
            if (snapshot.timings && snapshot.timings->frame == draws.frame) {
                prepare.add(snapshot.timings->prepare);
                resolve.add(snapshot.timings->resolve);
                visibility.add(snapshot.timings->visibility);
                record.add(snapshot.timings->record);
                graph_shape.add(snapshot.timings->graph_shape);
                graph_compile.add(snapshot.timings->graph_compile);
                graph_bind.add(snapshot.timings->graph_bind);
                graph_instantiate.add(snapshot.timings->graph_instantiate);
                path_prepare.add(snapshot.timings->path_prepare);
                instance_data.add(snapshot.timings->instance_data);
                path_upload.add(snapshot.timings->path_upload);
                draw_prepare.add(snapshot.timings->draw_prepare);
                descriptor_prepare.add(snapshot.timings->descriptor_prepare);
            }
        }

        void print(ref<str> scope) const {
            if (backend_wakes)
                rstd::io::eprintln(
                    "Qcm Vui bench {} backend wakes={} events={} empty_updates={} "
                    "state_batches={} position_batches={} playback_batches={} auth_changes={} "
                    "with_visual_opportunity={}",
                    scope,
                    backend_wakes,
                    backend_events,
                    backend_empty_updates,
                    backend_state_batches,
                    backend_position_batches,
                    backend_playback_batches,
                    backend_auth_changes,
                    backend_with_visual_opportunity);
            rstd::io::eprintln("Qcm Vui bench {} render submitted={} queued={} rejected={} "
                               "skipped={} gpu_complete={}",
                               scope,
                               submitted,
                               queued,
                               rejected,
                               skipped,
                               gpu_complete);
            rstd::io::eprintln(
                "Qcm Vui bench {} presentation feedback_presented={} feedback_unavailable={} "
                "feedback_without_timestamp={} gaps={} total_gap_ns={} longest_gap_ns={}",
                scope,
                feedback_presented,
                feedback_unavailable,
                feedback_without_timestamp,
                presentation_gaps,
                total_gap_ns,
                longest_gap_ns);
            if (render_samples)
                rstd::io::eprintln(
                    "Qcm Vui bench {} sampled_renderer frames={} resolved={} path_mesh_hits={} "
                    "path_mesh_builds={} "
                    "path_mesh_vertices={} peak_path_mesh_cache_bytes={} "
                    "image_prepare_visits={} image_bindings={} timed_prepare={} prepare_ns={} "
                    "resolve_ns={} "
                    "visibility_ns={} record_ns={} retained_resolve_hits={} retained_cull_hits={} "
                    "retained_resolve_items={} retained_cull_items={}",
                    scope,
                    render_samples,
                    resolved_items,
                    path_mesh_hits,
                    path_mesh_builds,
                    path_mesh_vertices,
                    peak_path_mesh_cache_bytes,
                    image_prepare_visits,
                    image_bindings,
                    prepare.calls,
                    prepare.nanoseconds,
                    resolve.nanoseconds,
                    visibility.nanoseconds,
                    record.nanoseconds,
                    retained_resolve_hits,
                    retained_cull_hits,
                    retained_resolve_items,
                    retained_cull_items);
            if (graph_scratch_samples)
                rstd::io::eprintln("Qcm Vui bench {} graph_scratch frames={} peak_used_bytes={} "
                                   "peak_reserved_bytes={}",
                                   scope,
                                   graph_scratch_samples,
                                   peak_graph_scratch_used,
                                   peak_graph_scratch_reserved);
            if (render_samples || unmatched_render_samples)
                rstd::io::eprintln(
                    "Qcm Vui bench {} recorded_state frames={} unmatched_samples={} "
                    "pipeline_attempts={} pipeline_issued={} pipeline_redundant={} "
                    "descriptor_attempts={} descriptor_issued={} descriptor_redundant={} "
                    "scissor_attempts={} scissor_issued={} scissor_redundant={} pools={} "
                    "allocations={} "
                    "descriptor_updates={} descriptor_writes={} descriptor_cache_hits={}",
                    scope,
                    render_samples,
                    unmatched_render_samples,
                    pipeline_bind_attempts,
                    pipeline_binds_issued,
                    pipeline_binds_redundant,
                    descriptor_bind_attempts,
                    descriptor_binds_issued,
                    descriptor_binds_redundant,
                    scissor_set_attempts,
                    scissor_sets_issued,
                    scissor_sets_redundant,
                    descriptor_pool_creates,
                    descriptor_set_allocations,
                    descriptor_update_calls,
                    descriptor_writes,
                    descriptor_cache_hits);
            if (graph_instantiate.calls)
                rstd::io::eprintln(
                    "Qcm Vui bench {} graph_prepare frames={} shape_ns={} compile_calls={} "
                    "compile_ns={} "
                    "bind_ns={} instantiate_ns={} draw_prepare_ns={} descriptor_prepare_ns={}",
                    scope,
                    graph_instantiate.calls,
                    graph_shape.nanoseconds,
                    graph_compile.calls,
                    graph_compile.nanoseconds,
                    graph_bind.nanoseconds,
                    graph_instantiate.nanoseconds,
                    draw_prepare.nanoseconds,
                    descriptor_prepare.nanoseconds);
            if (prepare.calls)
                rstd::io::eprintln("Qcm Vui bench {} draw_data frames={} path_prepare_ns={} "
                                   "instance_data_ns={} path_upload_ns={}",
                                   scope,
                                   prepare.calls,
                                   path_prepare.nanoseconds,
                                   instance_data.nanoseconds,
                                   path_upload.nanoseconds);
            for (unsigned k {}; k < SampleCount; ++k) {
                const auto& group = samples[k];
                if (! group.advances) continue;
                const auto name = sample_name(Sample(k));
                rstd::io::eprintln(
                    "Qcm Vui bench {} home_outer={} advances={} paint_only={} input_events={} "
                    "without_input={} frame_needed={} no_input_no_frame={} dropped_samples={}",
                    scope,
                    name,
                    group.advances,
                    group.paint_only,
                    group.events,
                    group.without_input,
                    group.frame_needed,
                    group.no_input_no_frame,
                    group.dropped);
                for (unsigned i {}; i < unsigned(vui::UiWork::Count); ++i) {
                    const auto& stage = group.stages[i];
                    if (! stage.calls && ! stage.checked) continue;
                    rstd::io::eprintln("Qcm Vui bench {} home_outer={} probe={} calls={} "
                                       "inclusive_ns={} checked={} changed={}",
                                       scope,
                                       name,
                                       vui::work_label(vui::UiWork(i)),
                                       stage.calls,
                                       stage.inclusive_ns,
                                       stage.checked,
                                       stage.changed);
                }
            }
            if (position.advances) {
                rstd::io::eprintln("Qcm Vui bench {} position_advance advances={} full={} "
                                   "paint_only={} input_events={} "
                                   "frame_needed={} mixed_or_multiple_packets={} "
                                   "with_host_opportunity={} dropped_samples={}",
                                   scope,
                                   position.advances,
                                   position.advances - position.paint_only,
                                   position.paint_only,
                                   position.events,
                                   position.frame_needed,
                                   position_mixed,
                                   position_with_host_opportunity,
                                   position.dropped);
                for (unsigned i {}; i < unsigned(vui::UiWork::Count); ++i) {
                    const auto& stage = position.stages[i];
                    if (! stage.calls && ! stage.checked) continue;
                    rstd::io::eprintln("Qcm Vui bench {} position_probe={} calls={} "
                                       "inclusive_ns={} checked={} changed={}",
                                       scope,
                                       vui::work_label(vui::UiWork(i)),
                                       stage.calls,
                                       stage.inclusive_ns,
                                       stage.checked,
                                       stage.changed);
                }
            }
        }
    };
    struct Bench {
        vui::UiWorkProbes*  probes {};
        WorkSummary         interval {}, run {};
        Option<vui::Serial> last_present_ns;
        vui::Serial         present_generation {};
        struct PositionWake {
            bool observed {}, mixed {}, host_opportunity {};
        } position_wake;

        void observe(Sample sample, const vui::AdvanceResult& result,
                     const vui::UiWorkSample* work) {
            const auto wake = rstd::exchange(position_wake, PositionWake {});
            auto       add  = [&](WorkSummary& summary) {
                summary.samples[sample].add(result, work);
                if (wake.observed) {
                    summary.position.add(result, work);
                    summary.position_mixed += wake.mixed;
                    summary.position_with_host_opportunity += wake.host_opportunity;
                }
            };
            add(interval);
            add(run);
        }

        void frame(const vui::host::FrameEvent& event) {
            Option<vui::Serial> gap;
            if (event.type == vui::host::FrameEventType::PresentationComplete &&
                event.presentation == vui::host::PresentationFeedback::Presented && event.frame &&
                event.presented_ns && event.frame->surface_generation >= present_generation) {
                if (present_generation != event.frame->surface_generation) {
                    present_generation = event.frame->surface_generation;
                    last_present_ns    = None();
                }
                if (! last_present_ns || *event.presented_ns > *last_present_ns) {
                    if (last_present_ns) gap = Some(*event.presented_ns - *last_present_ns);
                    last_present_ns = event.presented_ns;
                }
            }
            interval.add_frame(event, gap);
            run.add_frame(event, gap);
        }
    };
    struct DamageSummary {
        struct Reason {
            vui::FrameDamageReason code;
            vui::Serial            count;
        };
        struct Count {
            vui::Serial empty {}, partial {}, full {}, hinted {}, damaged_px {}, surface_px {};
            Vec<Reason> reasons;
        };
        Count samples[SampleCount] {};

        void add(Sample sample, const vui::gpu::PresentDamage& damage) {
            auto& count = samples[sample];
            switch (damage.kind) {
            case vui::FrameDamageKind::Empty: ++count.empty; break;
            case vui::FrameDamageKind::Partial: ++count.partial; break;
            case vui::FrameDamageKind::Full: ++count.full; break;
            }
            count.hinted += damage.hinted;
            count.damaged_px +=
                vui::Serial(damage.pixels.extent.width) * damage.pixels.extent.height;
            count.surface_px += vui::Serial(damage.extent.width) * damage.extent.height;
            if (damage.kind != vui::FrameDamageKind::Full) return;
            for (auto& reason : count.reasons) {
                if (reason.code != damage.reason) continue;
                ++reason.count;
                return;
            }
            count.reasons.push(Reason { damage.reason, 1 });
        }

        void print(ref<str> scope) const {
            for (unsigned i {}; i < SampleCount; ++i) {
                const auto& count = samples[i];
                if (! count.empty && ! count.partial && ! count.full) continue;
                rstd::io::eprintln(
                    "Qcm Vui damage {} home_outer={} empty={} partial={} full={} hinted={} "
                    "damaged_px={} surface_px={}",
                    scope,
                    sample_name(Sample(i)),
                    count.empty,
                    count.partial,
                    count.full,
                    count.hinted,
                    count.damaged_px,
                    count.surface_px);
                for (const auto& reason : count.reasons)
                    rstd::io::eprintln("Qcm Vui damage {} home_outer={} full_reason={} frames={}",
                                       scope,
                                       sample_name(Sample(i)),
                                       vui::damage_reason_label(reason.code),
                                       reason.count);
            }
        }
    };
    struct FrameSamples {
        static constexpr vui::Serial capacity = 128;
        struct Entry {
            vui::Serial revision {};
            Sample      sample { Unattributed };
        };
        Entry keys[capacity] {};
        void  observe(vui::Serial revision, Sample sample) {
            keys[revision % capacity] = Entry { revision, sample };
        }
        auto get(vui::Serial revision, bool consume) -> Sample {
            auto& key = keys[revision % capacity];
            if (key.revision != revision) return Unattributed;
            const auto sample = key.sample;
            if (consume) key = {};
            return sample;
        }
    };
    struct DamageStats {
        DamageSummary interval, run;
    };
    struct PlanningSummary {
        struct Count {
            vui::FramePlanningStats work;
            vui::Serial             frames {}, reused {};
        };
        Count samples[SampleCount] {};

        void add(Sample sample, vui::FramePlanningStats work) {
            auto& count = samples[sample];
            ++count.frames;
            count.reused += work.retained_hits != 0;
            count.work.replayed_ops += work.replayed_ops;
            count.work.retained_hits += work.retained_hits;
            count.work.retained_builds += work.retained_builds;
            count.work.retained_draws += work.retained_draws;
            count.work.appended_nodes += work.appended_nodes;
            count.work.retained_visits += work.retained_visits;
            count.work.retained_fallbacks += work.retained_fallbacks;
            count.work.retained_clip_maps += work.retained_clip_maps;
            count.work.retained_clip_reuses += work.retained_clip_reuses;
            count.work.total.add(work.total);
            count.work.maintenance.add(work.maintenance);
            count.work.walk.add(work.walk);
            count.work.clips.add(work.clips);
        }

        void print(ref<str> scope) const {
            for (unsigned i {}; i < SampleCount; ++i) {
                const auto& count = samples[i];
                if (! count.frames) continue;
                rstd::io::eprintln(
                    "Qcm Vui frame_plan {} home_outer={} frames={} reused={} hits={} builds={} "
                    "replayed_ops={} retained_draws={} appended_nodes={} retained_visits={} "
                    "retained_fallbacks={} retained_clip_maps={} retained_clip_reuses={} "
                    "timed_plans={} total_ns={} maintenance_ns={} walk_ns={} clips_ns={}",
                    scope,
                    sample_name(Sample(i)),
                    count.frames,
                    count.reused,
                    count.work.retained_hits,
                    count.work.retained_builds,
                    count.work.replayed_ops,
                    count.work.retained_draws,
                    count.work.appended_nodes,
                    count.work.retained_visits,
                    count.work.retained_fallbacks,
                    count.work.retained_clip_maps,
                    count.work.retained_clip_reuses,
                    count.work.total.calls,
                    count.work.total.nanoseconds,
                    count.work.maintenance.nanoseconds,
                    count.work.walk.nanoseconds,
                    count.work.clips.nanoseconds);
            }
        }
    };
    struct PlanningStats {
        PlanningSummary interval, run;
    };
    Option<Box<Bench>>                bench_;
    Option<Box<FrameSamples>>         frame_samples_;
    Option<Box<DamageStats>>          damage_;
    Option<Box<PlanningStats>>        planning_;
    Option<Box<WindowRecomposeStats>> recompose_;
    vui::UiCollectTrace*              trace_ {};
    vui::FullCollectBatch             trace_batch_;
    bool                              summaries_ {};
    vui::Serial                       trace_lines_ {}, trace_dropped_ {}, advances_ {};
    Option<Layout>                    previous_;
    Summary                           interval_, run_;
    rstd::time::Instant               since_ = rstd::time::Instant::now();

    void trace_sample(Sample sample) {
        if (! trace_) return;
        trace_->drain_into(trace_batch_);
        trace_dropped_ += trace_batch_.dropped;
        for (const auto& e : trace_batch_.samples) {
            if (trace_lines_ >= 64) {
                ++trace_dropped_;
                continue;
            }
            ++trace_lines_;
            rstd::io::eprintln("Qcm Vui collect_trace advance={} home_outer={} {}",
                               advances_,
                               sample_name(sample),
                               e);
        }
    }
    void trace_overflow() const {
        if (trace_dropped_) rstd::io::eprintln("Qcm Vui collect_trace omitted={}", trace_dropped_);
    }

public:
    static auto from_env(vui::UiSession& session, bool damage) -> Option<WindowCollectStats> {
        const auto flag      = rstd::env::var("QCM_VUI_COLLECT_STATS"_str);
        const auto bench     = rstd::env::var("QCM_VUI_BENCH"_str);
        const auto trace     = rstd::env::var("QCM_VUI_COLLECT_TRACE"_str);
        const auto source    = rstd::env::var("QCM_VUI_RECOMPOSE_TRACE"_str);
        const auto plan      = rstd::env::var("QCM_VUI_FRAME_PLAN_STATS"_str);
        const bool profile   = bench && bench->as_str() == "1"_str;
        const bool frames    = bench && bench->as_str() == "frames"_str;
        const bool details   = trace && trace->as_str() == "1"_str;
        const bool summaries = profile || (flag && flag->as_str() == "1"_str);
        const bool recompose = source && source->as_str() == "1"_str;
        const bool planning  = plan && plan->as_str() == "1"_str;
        if (! summaries && ! details && ! damage && ! recompose && ! planning && ! frames)
            return None();
        WindowCollectStats stats;
        stats.summaries_ = summaries;
        if (details) stats.trace_ = &session.document().enable_collect_trace();
        if (profile || frames)
            stats.bench_ =
                Some(Box<Bench>::make(Bench { profile ? &session.enable_work_probes() : nullptr }));
        if (damage) stats.damage_ = Some(Box<DamageStats>::make());
        if (planning) {
            session.enable_frame_planner_timings();
            stats.planning_ = Some(Box<PlanningStats>::make());
        }
        if (damage || planning) stats.frame_samples_ = Some(Box<FrameSamples>::make());
        if (recompose) stats.recompose_ = Some(Box<WindowRecomposeStats>::make());
        return Some(rstd::move(stats));
    }

    void configure_recompose(vui::compose::Composition& composition) {
        if (recompose_) composition.enable_recompose_trace();
    }

    void reset_home() { previous_ = None(); }

    auto observes_backend_wakes() const -> bool { return bench_.is_some(); }

    void backend_wake(const vui::host::HostEvents& events, usize packets, bool state_changed,
                      bool position_changed, bool playback_changed, bool provider_changed,
                      bool auth_changed) {
        if (! bench_) return;
        auto& bench         = **bench_;
        bench.position_wake = { state_changed && position_changed,
                                packets > usize(1) || playback_changed || provider_changed ||
                                    auth_changed,
                                events.frame_opportunity && *events.frame_opportunity != 0 };
        auto add            = [&](WorkSummary& summary) {
            ++summary.backend_wakes;
            summary.backend_events += packets.to_primitive();
            summary.backend_empty_updates += packets != usize() && ! state_changed;
            summary.backend_state_batches += state_changed;
            summary.backend_position_batches += position_changed;
            summary.backend_playback_batches += playback_changed;
            summary.backend_auth_changes += auth_changed;
            summary.backend_with_visual_opportunity +=
                events.frame_opportunity && *events.frame_opportunity != 0;
        };
        add((*bench_)->interval);
        add((*bench_)->run);
    }

    auto wants_render_sample(const vui::host::FrameEvent& event) const -> bool {
        return bench_ && event.type == vui::host::FrameEventType::GpuComplete &&
               event.frame.is_some();
    }

    void render_sample(const vui::host::FrameEvent&     event,
                       const vui::host::RenderSnapshot& snapshot) {
        if (! wants_render_sample(event)) return;
        auto& bench = **bench_;
        if (! snapshot.draws || snapshot.draws->frame != *event.frame) {
            ++bench.interval.unmatched_render_samples;
            ++bench.run.unmatched_render_samples;
            return;
        }
        bench.interval.add_render(snapshot);
        bench.run.add_render(snapshot);
    }

    void frame_event(const vui::host::FrameEvent& event) {
        if (damage_ && event.type == vui::host::FrameEventType::PresentQueued && event.damage &&
            event.frame) {
            const auto sample = (*frame_samples_)->get(event.frame->ui_revision, ! planning_);
            (*damage_)->interval.add(sample, *event.damage);
            (*damage_)->run.add(sample, *event.damage);
        }
        if (planning_ && event.type == vui::host::FrameEventType::GpuComplete && event.view) {
            const auto sample = (*frame_samples_)->get(event.view->identity().ui_revision, true);
            const auto work   = event.view->plan().planning_stats();
            (*planning_)->interval.add(sample, work);
            (*planning_)->run.add(sample, work);
        }
        if (bench_) (*bench_)->frame(event);
    }

    void observe(const vui::AdvanceResult& result, Option<Layout> current,
                 vui::compose::Composition& composition) {
        const auto now = rstd::time::Instant::now();
        if (now - since_ >= rstd::time::Duration::from_secs(u64(1))) {
            trace_overflow();
            trace_lines_ = trace_dropped_ = 0;
            if (interval_.advances) interval_.print("interval"_str);
            if (bench_) {
                rstd::io::eprintln("Qcm Vui bench interval elapsed_ns={}",
                                   vui::elapsed_nanoseconds(since_));
                (*bench_)->interval.print("interval"_str);
                (*bench_)->interval = {};
            }
            if (damage_) {
                (*damage_)->interval.print("interval"_str);
                (*damage_)->interval = {};
            }
            if (planning_) {
                (*planning_)->interval.print("interval"_str);
                (*planning_)->interval = {};
            }
            if (recompose_) (*recompose_)->interval();
            interval_ = {};
            since_    = now;
        }
        const auto sample = classify(previous_, current);
        previous_         = rstd::move(current);
        ++advances_;
        trace_sample(sample);
        if (recompose_)
            (*recompose_)->observe(sample_name(sample), composition.drain_recompose_trace());
        if (frame_samples_ && result.frame_needed)
            (*frame_samples_)->observe(result.ui_revision, sample);
        if (summaries_) {
            interval_.add(sample, result);
            run_.add(sample, result);
        }
        if (bench_) {
            auto& bench = **bench_;
            if (bench.probes) {
                auto work = bench.probes->take();
                if (! work) rstd::io::eprintln("Qcm Vui bench could not drain completed spans");
                bench.observe(sample, result, work ? &*work : nullptr);
            } else {
                bench.observe(sample, result, nullptr);
            }
        }
    }

    void finish() {
        trace_overflow();
        if (summaries_) run_.print("exit"_str);
        if (bench_) (*bench_)->run.print("exit"_str);
        if (damage_) (*damage_)->run.print("exit"_str);
        if (planning_) (*planning_)->run.print("exit"_str);
        if (recompose_) (*recompose_)->finish();
    }
};
} // namespace qcm::vui_ui
