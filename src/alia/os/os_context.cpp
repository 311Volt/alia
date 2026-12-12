#include "os_context.hpp"
#include <algorithm>
#include <mutex>
#include <thread>
#include <utility>

#ifdef ALIA_COMPILE_PLATFORM_BACKEND_WIN32
namespace alia {
    void register_win32_os_backend();
}
#endif
#ifdef ALIA_COMPILE_PLATFORM_BACKEND_X11
namespace alia {
    void register_x11_os_backend();
}
#endif

namespace alia {
    namespace {
        std::mutex &registry_mutex() {
            static std::mutex value;
            return value;
        }

        std::vector<os_backend_factory> &registry() {
            static std::vector<os_backend_factory> value;
            return value;
        }

        struct live_entry {
            std::thread::id thread;
            detail::live_os_context context;
        };

        // Never destroyed: contexts with static storage duration unregister during program teardown.
        std::vector<live_entry> &live_contexts() {
            static auto &value = *new std::vector<live_entry>;
            return value;
        }

        std::mutex &live_contexts_mutex() {
            static auto &value = *new std::mutex;
            return value;
        }

        void ensure_backends() {
            static const bool initialized = [] {
#ifdef ALIA_COMPILE_PLATFORM_BACKEND_WIN32
                register_win32_os_backend();
#endif
#ifdef ALIA_COMPILE_PLATFORM_BACKEND_X11
                register_x11_os_backend();
#endif
                return true;
            }();
            (void)initialized;
        }
    } // namespace

    void register_os_backend(os_backend_factory factory) {
        if (factory.id == os_backend::auto_ || factory.id == os_backend::null || !factory.create)
            throw std::invalid_argument("invalid OS backend factory");
        std::lock_guard lock(registry_mutex());
        for (auto &entry : registry())
            if (entry.id == factory.id) {
                entry = factory;
                return;
            }
        registry().push_back(factory);
    }

    os_context os_context::create(os_backend pref) {
        ensure_backends();
        std::vector<os_backend_factory> snapshot;
        {
            std::lock_guard lock(registry_mutex());
            snapshot = registry();
        }
        auto attempt = [&](os_backend id) -> os_context {
            for (const auto &factory : snapshot)
                if (factory.id == id) {
                    auto created = factory.create();
                    if (!created.handle)
                        continue;
                    os_context result;
                    try {
                        result.backend_ = std::make_unique<os_backend_interface>(std::move(created.iface));
                    } catch (...) {
                        created.iface.destroy_context(created.handle);
                        throw;
                    }
                    result.handle_ = created.handle;
                    std::lock_guard lock(live_contexts_mutex());
                    live_contexts().push_back({std::this_thread::get_id(), {result.handle_, result.backend_.get()}});
                    return result;
                }
            return {};
        };
        if (pref == os_backend::auto_) {
            for (auto id : {os_backend::win32, os_backend::x11})
                if (auto result = attempt(id))
                    return result;
        } else if (auto result = attempt(pref))
            return result;
        throw std::runtime_error("os_context::create: no usable OS backend");
    }

    void os_context::destroy() noexcept {
        if (!handle_)
            return;
        {
            std::lock_guard lock(live_contexts_mutex());
            std::erase_if(live_contexts(), [&](const live_entry &entry) { return entry.context.handle == handle_; });
        }
        backend_->destroy_context(handle_);
        handle_ = nullptr;
    }

    os_context::~os_context() {
        destroy();
    }

    os_context::os_context(os_context &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)), backend_(std::move(other.backend_)) {
    }

    os_context &os_context::operator=(os_context &&other) noexcept {
        if (this != &other) {
            destroy();
            handle_ = std::exchange(other.handle_, nullptr);
            backend_ = std::move(other.backend_);
        }
        return *this;
    }

    void os_context::require_valid() const {
        if (!handle_)
            throw std::logic_error("OS context is not valid");
    }

    void os_context::poll() {
        require_valid();
        backend_->poll(handle_);
    }

    void *os_context::native_display() const {
        require_valid();
        return backend_->native_display(handle_);
    }

    std::vector<monitor_info> os_context::monitors() const {
        require_valid();
        return backend_->monitors(handle_);
    }

    std::vector<display_mode> os_context::display_modes(int index) const {
        require_valid();
        return backend_->display_modes(handle_, index);
    }

    display_mode os_context::desktop_mode(int index) const {
        require_valid();
        return backend_->desktop_mode(handle_, index);
    }

    detail::live_os_context detail::find_live_os_context() {
        std::lock_guard lock(live_contexts_mutex());
        const auto &entries = live_contexts();
        const auto found = std::ranges::find(entries.rbegin(), entries.rend(), std::this_thread::get_id(), &live_entry::thread);
        return found != entries.rend() ? found->context : live_os_context{};
    }

    os_context &get_os_context() {
        thread_local auto value = os_context::create();
        return value;
    }
} // namespace alia
