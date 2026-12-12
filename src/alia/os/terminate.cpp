#include "terminate.hpp"
#include "os_context.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <utility>

namespace alia {
    namespace {
        void report(const char *message) noexcept {
            try {
                if (const auto [handle, backend] = detail::find_live_os_context(); handle) {
                    // A grabbed cursor might not be able to reach the message box.
                    backend->ungrab_mouse(handle);
                    backend->message_box(
                        handle, "Fatal error", message, message_box_buttons::ok, message_box_icon::error, nullptr
                    );
                    return;
                }
            } catch (...) {
                // Fall back to stderr.
            }
            std::fprintf(stderr, "Fatal error: %s\n", message);
        }
    } // namespace

    void terminate() noexcept {
        // The message box dispatches window events, which could terminate again.
        thread_local bool entered = false;
        if (!std::exchange(entered, true)) {
            if (const auto error = std::current_exception()) {
                try {
                    std::rethrow_exception(error);
                } catch (const std::exception &exception) {
                    report(exception.what());
                } catch (...) {
                    report("unknown exception type");
                }
            } else {
                report("std::terminate called without an active exception");
            }
        }
        std::fflush(nullptr);
        std::_Exit(EXIT_FAILURE);
    }
} // namespace alia
