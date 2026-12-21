#ifndef ALIA_AUDIO_WINDOWS_AUDIO_WORKER_HPP
#define ALIA_AUDIO_WINDOWS_AUDIO_WORKER_HPP

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <exception>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace alia::detail {
    struct windows_audio_event {
        HANDLE value = CreateEventW(nullptr, FALSE, FALSE, nullptr);

        windows_audio_event() = default;
        ~windows_audio_event() {
            if (value)
                CloseHandle(value);
        }

        windows_audio_event(const windows_audio_event &) = delete;
        windows_audio_event &operator=(const windows_audio_event &) = delete;
    };

    enum class windows_audio_command { none, start, stop, quit };

    struct windows_audio_worker {
        windows_audio_event command_event, audio_event;
        std::atomic<windows_audio_command> command{windows_audio_command::none};
        std::atomic<unsigned> acknowledgement{0};
        std::atomic<bool> exited{false};
        bool started = false; // Published through acknowledgement.
        std::thread thread;

        void acknowledge() noexcept {
            acknowledgement.fetch_add(1, std::memory_order_release);
            acknowledgement.notify_all();
        }

        struct signal_exit {
            windows_audio_worker &worker;

            ~signal_exit() {
                worker.exited.store(true, std::memory_order_release);
                worker.acknowledge();
            }
        };

        void wait_for_acknowledgement(unsigned previous) const noexcept {
            while (acknowledgement.load(std::memory_order_acquire) == previous)
                acknowledgement.wait(previous, std::memory_order_acquire);
        }

        bool send(windows_audio_command next, std::string_view backend) {
            if (thread.get_id() == std::this_thread::get_id())
                throw std::logic_error("audio stream start/stop/destroy is forbidden from its callback");
            const auto previous = acknowledgement.load(std::memory_order_acquire);
            if (exited.load(std::memory_order_acquire))
                return false;
            command.store(next, std::memory_order_release);
            if (!SetEvent(command_event.value)) {
                command.compare_exchange_strong(next, windows_audio_command::none, std::memory_order_relaxed);
                throw std::runtime_error(std::string(backend) + " worker command failed");
            }
            wait_for_acknowledgement(previous);
            return !exited.load(std::memory_order_acquire) && started;
        }

        void shutdown() noexcept {
            if (!thread.joinable())
                return;
            if (thread.get_id() == std::this_thread::get_id())
                std::terminate();
            command.store(windows_audio_command::quit, std::memory_order_release);
            // The worker checks quit on every wake and after a timed wait.
            if (!SetEvent(command_event.value))
                SetEvent(audio_event.value);
            thread.join();
        }

        bool command_pending(DWORD wake) const noexcept {
            return wake == WAIT_OBJECT_0 || command.load(std::memory_order_acquire) == windows_audio_command::quit;
        }
    };
} // namespace alia::detail
#endif
#endif
