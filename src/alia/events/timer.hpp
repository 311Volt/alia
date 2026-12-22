#ifndef ALIA_EVENTS_TIMER_HPP
#define ALIA_EVENTS_TIMER_HPP

#include "event_source.hpp"

#include <cstdint>
#include <memory>

namespace alia {

/// Emitted by a timer on each tick.
struct timer_event {
    /// Fixed event type ID.
    static constexpr event_type_id_t alia_event_type_id = 0x0300;
    /// The timer's tick count, including this tick.
    std::int64_t count;
};

/// Emits a timer_event at a fixed period, from a background thread shared by
/// all timers.
///
/// Durations are in seconds. Controls and queries are thread-safe; synchronize
/// moving or destroying a timer with its other users. Moving a timer keeps the
/// address of its event source and its registrations. A moved-from timer may
/// only be destroyed or assigned to.
class timer {
public:
    /// Creates a stopped timer with a count of zero.
    ///
    /// Throws std::invalid_argument unless the period is finite, at least one
    /// steady_clock tick and representable by that clock.
    explicit timer(double period_seconds);
    /// Stops emitting and destroys the timer.
    ~timer();

    timer(timer&&) noexcept;
    timer& operator=(timer&&) noexcept;
    timer(const timer&) = delete;
    timer& operator=(const timer&) = delete;

    /// Starts with a full interval. Keeps the count; no effect while running.
    void start();
    /// Emits any ticks already due, then stops. Queued events remain.
    void stop();
    /// Starts with the time that was left when stop() was called. Keeps the
    /// count; no effect while running.
    void resume();
    /// Returns whether the timer is running.
    [[nodiscard]] bool is_running() const;

    /// Returns the period in seconds.
    [[nodiscard]] double period() const;
    /// Changes the period. A running timer emits any ticks already due and
    /// begins a new interval; a stopped one drops the time left for resume().
    /// Throws like the constructor.
    void set_period(double seconds);

    /// Returns the number of ticks so far, counted even with no queue
    /// registered.
    [[nodiscard]] std::int64_t count() const;
    /// Sets the tick count.
    void set_count(std::int64_t value);

    /// The source to register with an event_queue.
    event_source& get_event_source();

    // A moved-from timer supports destruction and move assignment only.
private:
    struct impl;
    std::unique_ptr<impl> impl_;
};

} // namespace alia

#endif // ALIA_EVENTS_TIMER_HPP
