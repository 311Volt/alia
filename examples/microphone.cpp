#include "alia/audio/audio.hpp"
#include "alia/events/event_queue.hpp"
#include "alia/gfx/frame.hpp"
#include "alia/gfx/primitive_renderer.hpp"
#include "alia/gfx/text/font.hpp"
#include "alia/os/window.hpp"
#include "alia/os/terminate.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <format>
#include <thread>
#include <vector>

int main() {
    std::set_terminate(alia::terminate);

    auto audio = alia::audio_context::create();
    alia::window win({640, 240}, {.title = "ALIA microphone: numpad +/- gain, Escape quits (use headphones)"});
    auto graphics = alia::gfx_device::create();
    auto swapchain = graphics.create_swapchain({.target = win});
    alia::event_queue events;
    events.register_source(&win.get_event_source());
    auto font = alia::load_ttf_font("./resources/roboto.ttf", 16);
    alia::hardware_glyph_buffer glyphs(graphics, font);
    alia::immediate_primitive_renderer renderer;
    constexpr std::size_t capacity = 32768;
    std::vector<alia::vec2f> frames(capacity);
    std::atomic<std::size_t> read_index{0}, write_index{0};
    std::atomic<float> left_peak{0}, right_peak{0}, gain{0.5f};
    static_assert(std::atomic<std::size_t>::is_always_lock_free && std::atomic<float>::is_always_lock_free);
    // Capture publishes writes and playback publishes reads. A full buffer
    // drops new capture frames and an empty buffer leaves output silent.
    alia::output_stream<alia::vec2f> monitor(audio, {}, [&](std::span<alia::vec2f> output) {
        const auto read = read_index.load(std::memory_order_relaxed);
        const auto written = write_index.load(std::memory_order_acquire);
        const auto count = (std::min)(output.size(), written - read);
        const float level = gain.load(std::memory_order_relaxed);
        for (std::size_t i = 0; i < count; ++i)
            output[i] = frames[(read + i) % capacity] * level;
        read_index.store(read + count, std::memory_order_release);
    });
    alia::input_stream<alia::vec2f> microphone(
        audio,
        {.sample_rate = monitor.sample_rate()},
        [&](std::span<const alia::vec2f> input) {
            float left = 0, right = 0;
            for (auto frame : input) {
                left = (std::max)(left, std::abs(frame.x));
                right = (std::max)(right, std::abs(frame.y));
            }
            left_peak.store(left, std::memory_order_relaxed);
            right_peak.store(right, std::memory_order_relaxed);
            const auto written = write_index.load(std::memory_order_relaxed);
            const auto read = read_index.load(std::memory_order_acquire);
            const auto count = (std::min)(input.size(), capacity - (written - read));
            for (std::size_t i = 0; i < count; ++i)
                frames[(written + i) % capacity] = input[i];
            write_index.store(written + count, std::memory_order_release);
        }
    );
    microphone.start();
    monitor.start();
    bool running = true;
    while (running) {
        win.poll();
        while (!events.empty()) {
            auto event = events.pop();
            if (event.get_if<alia::window_close_event>())
                running = false;
            else if (auto *resize = event.get_if<alia::window_resize_event>())
                swapchain.on_resize(resize->new_size);
            else if (auto *key = event.get_if<alia::window_key_down_event>()) {
                if (key->key == alia::key::escape)
                    running = false;
                else if (key->key == alia::key::numpad_add)
                    gain.store((std::min)(4.0f, gain.load() * 1.1f));
                else if (key->key == alia::key::numpad_subtract)
                    gain.store(gain.load() / 1.1f);
            }
        }
        if (microphone.state() == alia::audio_stream_state::failed ||
            monitor.state() == alia::audio_stream_state::failed)
            throw std::runtime_error("microphone/monitor stream failed (device lost or callback error)");
        const float left = left_peak.load(std::memory_order_relaxed),
                    right = right_peak.load(std::memory_order_relaxed);
        auto frame = swapchain.begin_frame();
        frame.clear(alia::black);
        frame.set_projection(graphics.ortho_ui(win.size()));
        const auto left_meter = alia::rect_f::pos_size({20, 100}, {600, 32});
        const auto right_meter = left_meter.translated({0, 40});
        renderer.fill_rect(frame, left_meter, alia::color::from_rgb_u32(0x141414));
        renderer.fill_rect(frame, right_meter, alia::color::from_rgb_u32(0x141414));
        renderer.fill_rect(frame, left_meter.scaled({(std::min)(left, 1.0f), 1}, left_meter.p1), alia::green);
        renderer.fill_rect(frame, right_meter.scaled({(std::min)(right, 1.0f), 1}, right_meter.p1), alia::green);
        alia::draw_text(
            {.target = frame,
             .glyphs = glyphs,
             .text = std::format(
                 "L {:.1f} dB | R {:.1f} dB | monitor gain {:.2f}",
                 20 * std::log10((std::max)(left, 1e-9f)),
                 20 * std::log10((std::max)(right, 1e-9f)),
                 gain.load()
             ),
             .texture_slot = 0,
             .position = {20, 40}}
        );
        frame.present();
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    microphone.stop();
    monitor.stop();
}
