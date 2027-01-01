#include <aus/desktop/ui/event_loop_measurement.hpp>

#include <charconv>
#include <ostream>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <ctime>
#if !defined(__APPLE__) && defined(CLOCK_PROCESS_CPUTIME_ID)
#define AUS_MEASURE_POSIX_CPU_CLOCK 1
#endif
#endif

namespace aus::desktop::ui {

double process_cpu_seconds() {
#if defined(_WIN32)
    FILETIME creation{};
    FILETIME exit{};
    FILETIME kernel{};
    FILETIME user{};
    if (GetProcessTimes(
            GetCurrentProcess(),
            &creation,
            &exit,
            &kernel,
            &user
        )) {
        const auto filetime_to_seconds = [](const FILETIME &time) {
            ULARGE_INTEGER value{};
            value.LowPart  = time.dwLowDateTime;
            value.HighPart = time.dwHighDateTime;
            // FILETIME counts 100ns intervals since 1601.
            return static_cast<double>(value.QuadPart) * 1e-7;
        };
        return filetime_to_seconds(kernel) + filetime_to_seconds(user);
    }
    return static_cast<double>(std::clock()) / CLOCKS_PER_SEC;
#elif defined(AUS_MEASURE_POSIX_CPU_CLOCK)
    timespec time{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &time) == 0) {
        return static_cast<double>(time.tv_sec) +
               static_cast<double>(time.tv_nsec) * 1e-9;
    }
    return static_cast<double>(std::clock()) / CLOCKS_PER_SEC;
#else
    return static_cast<double>(std::clock()) / CLOCKS_PER_SEC;
#endif
}

namespace {

constexpr const char *kIdleCpuMetric = "idle_cpu";
constexpr const char *kWakeupsMetric = "wakeups";
constexpr const char *kLatencyMetric = "input_frame_latency";

void write_double(std::ostream &out, double value) {
    char buffer[40];
    const std::to_chars_result result =
        std::to_chars(buffer, buffer + sizeof(buffer), value);
    out.write(buffer, result.ptr - buffer);
}

} // namespace

EventLoopMeasurement::EventLoopMeasurement(
    Config config,
    Clock clock,
    EventPoster poster,
    CpuSampler cpu
)
    : config_(config)
    , clock_(std::move(clock))
    , poster_(std::move(poster))
    , cpu_(std::move(cpu)) {}

void EventLoopMeasurement::open_idle_window(std::int64_t now_ms) {
    window_start_ms_ = now_ms;
    cpu_start_       = cpu_();
    wakeups_start_   = wakeups_;
    phase_           = Phase::IdleWindow;
}

void EventLoopMeasurement::close_idle_window(std::int64_t now_ms) {
    const double wall_seconds =
        static_cast<double>(now_ms - window_start_ms_) / 1000.0;
    if (wall_seconds <= 0.0) {
        return;
    }
    const double cpu_delta     = cpu_() - cpu_start_;
    const double wakeups_delta = static_cast<double>(wakeups_ - wakeups_start_);
    samples_.push_back(
        {kIdleCpuMetric, idle_index_, cpu_delta / wall_seconds * 100.0}
    );
    samples_.push_back(
        {kWakeupsMetric, idle_index_, wakeups_delta / wall_seconds}
    );
}

void EventLoopMeasurement::inject(std::int64_t now_ms) {
    if (latency_attempts_ >= config_.max_latency_attempts) {
        done_  = true;
        phase_ = Phase::Done;
        return;
    }
    ++latency_attempts_;
    inject_ms_          = now_ms;
    inject_deadline_ms_ = now_ms + config_.latency_timeout_ms;
    input_seen_         = false;
    awaiting_           = true;
    phase_              = Phase::LatencyAwaitFrame;
    if (poster_) {
        poster_();
    }
}

void EventLoopMeasurement::advance_after_latency_sample(std::int64_t now_ms) {
    if (latency_index_ >= config_.sample_count ||
        latency_attempts_ >= config_.max_latency_attempts) {
        done_  = true;
        phase_ = Phase::Done;
        return;
    }
    phase_end_ms_ = now_ms + config_.latency_inject_interval_ms;
    phase_        = Phase::LatencyGap;
}

bool EventLoopMeasurement::tick(std::int64_t now_ms) {
    ++wakeups_;
    if (!started_) {
        started_      = true;
        phase_        = Phase::Warmup;
        phase_end_ms_ = now_ms + config_.warmup_ms;
        return false;
    }
    switch (phase_) {
    case Phase::Warmup:
        if (now_ms >= phase_end_ms_) {
            idle_index_ = 0;
            open_idle_window(now_ms);
        }
        break;
    case Phase::IdleWindow:
        if (now_ms >= window_start_ms_ + config_.idle_window_ms) {
            close_idle_window(now_ms);
            ++idle_index_;
            if (idle_index_ < config_.sample_count) {
                phase_end_ms_ = now_ms + config_.inter_sample_gap_ms;
                phase_        = Phase::IdleGap;
            } else {
                latency_index_ = 0;
                inject(now_ms);
            }
        }
        break;
    case Phase::IdleGap:
        if (now_ms >= phase_end_ms_) {
            open_idle_window(now_ms);
        }
        break;
    case Phase::LatencyAwaitFrame:
        if (awaiting_ && now_ms >= inject_deadline_ms_) {
            // Timed out without a frame: drop the sample and retry.
            awaiting_ = false;
            advance_after_latency_sample(now_ms);
        }
        break;
    case Phase::LatencyGap:
        if (now_ms >= phase_end_ms_) {
            inject(now_ms);
        }
        break;
    case Phase::Done: break;
    }
    return done_;
}

void EventLoopMeasurement::note_input(std::int64_t now_ms) {
    (void)now_ms;
    if (awaiting_) {
        input_seen_ = true;
    }
}

void EventLoopMeasurement::note_frame(std::int64_t now_ms) {
    if (!awaiting_ || !input_seen_) {
        return;
    }
    const double latency_ms = static_cast<double>(now_ms - inject_ms_);
    samples_.push_back({kLatencyMetric, latency_index_, latency_ms});
    ++latency_index_;
    awaiting_ = false;
    advance_after_latency_sample(now_ms);
}

void EventLoopMeasurement::write(std::ostream &out) const {
    out << "{\"record\":\"meta\""
        << ",\"warmup_ms\":" << config_.warmup_ms
        << ",\"idle_window_ms\":" << config_.idle_window_ms
        << ",\"inter_sample_gap_ms\":" << config_.inter_sample_gap_ms
        << ",\"latency_inject_interval_ms\":"
        << config_.latency_inject_interval_ms
        << ",\"latency_timeout_ms\":" << config_.latency_timeout_ms
        << ",\"sample_count\":" << config_.sample_count
        << ",\"latency_attempts\":" << latency_attempts_
        << ",\"complete\":" << (done_ ? "true" : "false") << "}\n";
    for (const MeasurementSample &sample : samples_) {
        out << "{\"record\":\"sample\",\"metric\":\"" << sample.metric
            << "\",\"index\":" << sample.index << ",\"value\":";
        write_double(out, sample.value);
        out << "}\n";
    }
}

} // namespace aus::desktop::ui