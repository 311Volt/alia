# Events and timers

In this tutorial you write a console program that counts down to liftoff. A
timer sets the pace, and an event source of your own reports each step.

Three types are involved:

- an **event** is a plain struct;
- an **event source** emits events;
- an **event queue** collects what its registered sources emit, in order.

## Include the headers

<!-- snippet: examples/tutorial/events.cpp#includes -->
```cpp
#include "alia/events/event_queue.hpp"
#include "alia/events/event_source_impl.hpp" // needed to call emit()
#include "alia/events/timer.hpp"

#include <iostream>
```
<!-- /snippet -->

`event_source_impl.hpp` holds the definition of `emit()`, so include it wherever
you emit events yourself.

## Define an event and a source

Any aggregate can be an event; there is nothing to inherit from or register. A
source derives from `alia::event_source` and calls `emit()`.

<!-- snippet: examples/tutorial/events.cpp#source -->
```cpp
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
```
<!-- /snippet -->

## Connect them to a queue

`alia::timer` is a ready-made source that emits `alia::timer_event`. A queue
receives only from the sources registered with it, and a new timer is stopped,
so register first and then start it.

<!-- snippet: examples/tutorial/events.cpp#setup -->
```cpp
alia::timer timer(0.5);
countdown launch(3);

alia::event_queue events;
events.register_source(&timer.get_event_source());
events.register_source(&launch);
timer.start();
```
<!-- /snippet -->

## Handle events

`wait_for_event()` sleeps until something arrives, and `pop()` takes it off the
queue. `get_if<T>()` returns a pointer if the event is a `T`, and null otherwise.

<!-- snippet: examples/tutorial/events.cpp#loop -->
```cpp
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
```
<!-- /snippet -->

## Run it

```sh
cmake --build build --target alia_example_tutorial_events
```

Run `alia_example_tutorial_events` from `build/examples`. It prints a line every
half second:

```text
2
1
0
liftoff
```

## With a window

A window is an event source too: register `win.get_event_source()` with the same
queue. Waiting on a queue does not pump native window messages, so call
`win.poll()` every iteration and drain the queue with `empty()` and `pop()`
instead of blocking in `wait_for_event()`.
