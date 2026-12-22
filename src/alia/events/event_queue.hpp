#ifndef EVENT_QUEUE_FDC8A835_A095_46D3_9AAF_9D408FBD5C3B
#define EVENT_QUEUE_FDC8A835_A095_46D3_9AAF_9D408FBD5C3B

#include "event.hpp"
#include "../util/any_deque.hpp"
#include "../util/soo_any.hpp"
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <unordered_set>
#include <memory>

namespace alia {

/* TODO optimize storage
 */

class event_source;
class event_queue;
struct source_identity; // defined in event_source.hpp

// ── any_event_handle ──────────────────────────────────────────────────
//

/// Non-owning view of the front event of a queue, returned by
/// event_queue::peek().
///
/// It is valid until that event is removed by pop(), discard() or clear().
struct any_event_handle {
    /// Timestamp, source and type ID of the event.
    event_metadata meta;
    /// The payload inside the queue, or null if the queue was empty.
    void*          event;

    /// Returns the payload if it is an EventT, otherwise null.
    template<alia::event EventT>
    const EventT* get_if() const noexcept {
        if (meta.event_type_id != get_event_type_id<EventT>()) return nullptr;
        return static_cast<const EventT*>(event);
    }
};

// ── any_event_owner ───────────────────────────────────────────────────
//

/// An event removed from a queue, returned by event_queue::pop().
///
/// It owns the payload, so it stays valid whatever happens to the queue.
struct any_event_owner {
    /// Timestamp, source and type ID of the event.
    event_metadata meta;
    /// The payload.
    soo_any<80>    event;

    /// Returns the payload if it is an EventT, otherwise null.
    template<alia::event EventT>
    EventT* get_if() noexcept {
        if (meta.event_type_id != get_event_type_id<EventT>()) return nullptr;
        return static_cast<EventT*>(event.get_ptr_unchecked());
    }

    /// Returns the payload if it is an EventT, otherwise null.
    template<alia::event EventT>
    const EventT* get_if() const noexcept {
        if (meta.event_type_id != get_event_type_id<EventT>()) return nullptr;
        return static_cast<const EventT*>(event.get_ptr_unchecked());
    }
};

// ── Queue Receiver ────────────────────────────────────────────────────

// Stable heap-allocated identity for event_queue. Its address remains valid
// across moves of the owning event_queue, so event sources can hold
// queue_receiver* without being invalidated by a move.
struct queue_receiver {
    event_queue* owner;
    mutable std::mutex mutex;
    std::condition_variable cv;
    any_deque events;
    std::unordered_set<source_identity*> sources;

    explicit queue_receiver(event_queue* owner) : owner(owner) {}

    // Removes this receiver from all registered source identities.
    ~queue_receiver();

    // Called by source_identity::~source_identity() so we drop the dangling ptr.
    void notify_source_end_of_lifetime(source_identity* sid);

    template<alia::event TEvent>
    void push_event(const event_slot<TEvent>& slot_data) {
        std::lock_guard<std::mutex> lock(mutex);
        events.push_back(slot_data);
        cv.notify_one();
    }

    template<alia::event TEvent>
    void push_event(event_slot<TEvent>&& slot_data) {
        std::lock_guard<std::mutex> lock(mutex);
        events.push_back(std::move(slot_data));
        cv.notify_one();
    }
};

// ── Event Queue ───────────────────────────────────────────────────────

/// First-in, first-out queue of events of any type.
///
/// A queue receives what its registered sources emit. Sources may emit from
/// other threads while the queue is read. Destroying a queue or a source removes
/// the registration, but do not destroy or move either while another thread is
/// using it.
///
/// A queue can be moved but not copied. A moved-from queue may only be destroyed
/// or assigned to.
class event_queue {
private:
    std::unique_ptr<queue_receiver> receiver_;

    friend class event_source;
    friend struct source_identity;
    friend struct queue_receiver;

public:
    /// Creates an empty queue with no sources.
    event_queue() : receiver_(std::make_unique<queue_receiver>(this)) {}

    // queue_receiver destructor notifies all sources automatically.
    ~event_queue() = default;

    event_queue(event_queue&& other) noexcept
        : receiver_(std::move(other.receiver_))
    {
        if (receiver_) receiver_->owner = this;
    }

    event_queue& operator=(event_queue&& other) noexcept {
        if (this != &other) {
            receiver_.reset(); // notifies sources via queue_receiver destructor
            receiver_ = std::move(other.receiver_);
            if (receiver_) receiver_->owner = this;
        }
        return *this;
    }

    event_queue(const event_queue&) = delete;
    event_queue& operator=(const event_queue&) = delete;

    // ── Event Source Registration ─────────────────────────────────────

    /// Starts receiving events that `source` emits from now on. The source must
    /// not be null. Registering it again has no effect.
    void register_source(event_source* source);
    /// Stops receiving from `source`. Events already queued remain.
    void unregister_source(event_source* source);

    // ── Query ─────────────────────────────────────────────────────────

    /// Returns whether no events are queued.
    [[nodiscard]] bool empty() const noexcept {
        std::lock_guard<std::mutex> lock(receiver_->mutex);
        return receiver_->events.empty();
    }

    /// Returns the number of queued events.
    [[nodiscard]] std::size_t size() const noexcept {
        std::lock_guard<std::mutex> lock(receiver_->mutex);
        return receiver_->events.size();
    }

    // ── Peek ──────────────────────────────────────────────────────────

    /// Returns a view of the front event without removing it. If the queue is
    /// empty, the view's `event` is null and get_if() must not be called.
    [[nodiscard]] any_event_handle peek() const noexcept {
        std::lock_guard<std::mutex> lock(receiver_->mutex);
        if (receiver_->events.empty()) return {};
        auto* slot = static_cast<event_slot_base*>(receiver_->events.front());
        return { slot->meta, slot->event_vt->get_event_ptr(slot) };
    }

    // ── Pop ───────────────────────────────────────────────────────────

    /// Removes the front event and returns it. The queue must not be empty.
    [[nodiscard]] any_event_owner pop() {
        std::lock_guard<std::mutex> lock(receiver_->mutex);
        auto* slot = static_cast<event_slot_base*>(receiver_->events.front());
        event_metadata meta = slot->meta;
        void* event_ptr = slot->event_vt->get_event_ptr(slot);
        const type_erasure_vtable_t* evt_vt = slot->event_vt->event_type_erasure_vt;
        soo_any<80> owned(move_construct_tag, evt_vt, event_ptr);
        receiver_->events.pop_front();
        return { meta, std::move(owned) };
    }

    /// Removes the front event, if any.
    void discard() {
        std::lock_guard<std::mutex> lock(receiver_->mutex);
        if (!receiver_->events.empty())
            receiver_->events.pop_front();
    }

    // ── Wait for Event ────────────────────────────────────────────────

    /// Blocks until an event is queued or the timeout passes, and returns
    /// whether one is queued. A negative `max_seconds` waits forever and zero
    /// does not wait.
    ///
    /// This does not pump native window messages: with a window, keep calling
    /// window::poll().
    [[nodiscard]] bool wait_for_event(double max_seconds = -1.0) {
        auto* rec = receiver_.get();
        std::unique_lock<std::mutex> lock(rec->mutex);
        if (!rec->events.empty()) return true;
        if (max_seconds == 0.0) return false;
        if (max_seconds < 0.0) {
            rec->cv.wait(lock, [rec] { return !rec->events.empty(); });
            return true;
        }
        auto duration = std::chrono::duration<double>(max_seconds);
        return rec->cv.wait_for(lock, duration, [rec] { return !rec->events.empty(); });
    }

    // ── Clear ─────────────────────────────────────────────────────────

    /// Removes all queued events.
    void clear() {
        std::lock_guard<std::mutex> lock(receiver_->mutex);
        receiver_->events.clear();
    }
};

} // namespace alia

#endif /* EVENT_QUEUE_FDC8A835_A095_46D3_9AAF_9D408FBD5C3B */
