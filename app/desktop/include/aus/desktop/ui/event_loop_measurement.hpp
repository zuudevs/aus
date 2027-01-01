#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <string>
#include <vector>

namespace aus::desktop::ui {

/// Process CPU time in seconds (user + kernel) for the current process.
/// Platform-specific: Windows GetProcessTimes, POSIX CLOCK_PROCESS_CPUTIME_ID,
/// with a std::clock fallback. Used as the default CPU sampler by the host.
[[nodiscard]] double process_cpu_seconds();

/// One recorded raw sample for the measurement contract.
struct MeasurementSample {
    const char *metric = nullptr; // metric id from the method document
    std::size_t index  = 0;       // sample index within the metric
    double value       = 0.0;     // value in the metric's unit
};

/// Drives a fixed measurement sequence for the desktop event loop and records
/// raw samples for the `desktop.event-loop` measurement method.
///
/// The host constructs this only when `AUS_MEASURE` is set, so a normal run
/// never pays for it. The sequence is: warm up, take `sample_count` idle
/// windows (each sampling process CPU and loop wakeups with no input), then
/// take `sample_count` input-to-frame latency samples (each posts one
/// synthetic input event via `poster` and times the frame that follows its
/// processing, retrying on timeout up to a bounded attempt budget).
///
/// The host calls `tick` once per loop iteration, `note_input` when it
/// dequeues a posted input event, and `note_frame` after presenting a frame.
/// `tick` returns true once the sequence is complete or exhausted, so the host
/// can write the samples and exit. The class is SDL-free by design: the clock,
/// event poster, and CPU sampler are injected, which keeps the state machine
/// unit-testable without a window system.
class EventLoopMeasurement {
public:
    struct Config {
        std::int64_t warmup_ms                  = 2000;
        std::int64_t idle_window_ms             = 3000;
        std::int64_t inter_sample_gap_ms        = 500;
        std::int64_t latency_inject_interval_ms = 200;
        std::int64_t latency_timeout_ms         = 1000;
        std::size_t sample_count                = 7;
        /// Total injection attempts across all latency samples; once spent,
        /// the sequence ends even if the sample count is not met (the host
        /// records the run invalid in that case).
        std::size_t max_latency_attempts        = 50;
    };

    using Clock       = std::function<std::int64_t()>; // monotonic milliseconds
    using EventPoster = std::function<void()>;         // posts one input event
    using CpuSampler  = std::function<double()>;       // process CPU seconds

    EventLoopMeasurement(
        Config config,
        Clock clock,
        EventPoster poster,
        CpuSampler cpu
    );

    EventLoopMeasurement(const EventLoopMeasurement &)            = delete;
    EventLoopMeasurement &operator=(const EventLoopMeasurement &) = delete;

    /// Advances the sequence. Call once per loop iteration with the current
    /// monotonic time in milliseconds. Returns true when the sequence is
    /// complete (or the retry budget is spent) and the host can exit.
    bool tick(std::int64_t now_ms);

    /// The host dequeued a posted input event.
    void note_input(std::int64_t now_ms);
    /// The host presented a frame.
    void note_frame(std::int64_t now_ms);

    [[nodiscard]] bool complete() const noexcept { return done_; }
    [[nodiscard]] const Config &config() const noexcept { return config_; }

    /// Writes a meta line followed by one line per sample as JSON lines.
    void write(std::ostream &out) const;

private:
    enum class Phase : std::uint8_t {
        Warmup,
        IdleWindow,
        IdleGap,
        LatencyAwaitFrame,
        LatencyGap,
        Done,
    };

    void open_idle_window(std::int64_t now_ms);
    void close_idle_window(std::int64_t now_ms);
    void inject(std::int64_t now_ms);
    // Moves to the next latency sample (or done) after one settles, whether
    // it produced a sample or timed out.
    void advance_after_latency_sample(std::int64_t now_ms);

    Config config_;
    Clock clock_;
    EventPoster poster_;
    CpuSampler cpu_;

    bool started_                 = false;
    Phase phase_                  = Phase::Warmup;
    std::int64_t phase_end_ms_    = 0;    // warmup / gap deadline
    std::int64_t window_start_ms_ = 0;    // current idle window start
    double cpu_start_             = 0.0;
    std::uint64_t wakeups_start_  = 0;
    std::uint64_t wakeups_        = 0;    // loop wakeups since the first tick

    std::size_t idle_index_       = 0;    // idle windows completed
    std::size_t latency_index_    = 0;    // valid latency samples collected
    std::size_t latency_attempts_ = 0;

    std::int64_t inject_ms_          = 0; // pending sample injection time
    std::int64_t inject_deadline_ms_ = 0; // pending sample timeout
    bool input_seen_                 = false;
    bool awaiting_                   = false; // a latency sample is in flight

    std::vector<MeasurementSample> samples_;
    bool done_ = false;
};

} // namespace aus::desktop::ui