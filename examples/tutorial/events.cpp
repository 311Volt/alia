// The program built up in docs/tutorials/events.md.

//! [includes]
#include "alia/events/event_queue.hpp"
#include "alia/events/event_source_impl.hpp" // needed to call emit()
#include "alia/events/timer.hpp"

#include <iostream>
//! [includes]

//! [source]
struct countdown_event {
    int remaining;
};

class countdown : public alia::event_source {
public:
    explicit countdown(int from) : remaining_(from) {
    }

    void step() {
        if (remaining_ > 0)
            emit(countdown_event{--remaining_});
    }

private:
    int remaining_;
};
//! [source]

int main() {
    //! [setup]
    alia::timer timer(0.5);
    countdown launch(3);

    alia::event_queue events;
    events.register_source(&timer.get_event_source());
    events.register_source(&launch);
    timer.start();
    //! [setup]

    //! [loop]
    for (;;) {
        if (!events.wait_for_event(2.0)) {
            std::cerr << "no events for two seconds\n";
            return 1;
        }
        const auto event = events.pop();

        if (event.get_if<alia::timer_event>()) {
            launch.step();
        } else if (const auto *count = event.get_if<countdown_event>()) {
            std::cout << count->remaining << '\n';
            if (count->remaining == 0)
                break;
        }
    }
    std::cout << "liftoff\n";
    //! [loop]
}
