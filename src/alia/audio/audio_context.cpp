#include "audio_context.hpp"
#include <array>
#include <initializer_list>
#include <mutex>
#include <unordered_map>
#include <utility>

#ifdef ALIA_COMPILE_AUDIO_BACKEND_WASAPI
namespace alia {
    audio_backend_factory wasapi_audio_backend_factory();
}
#endif
#ifdef ALIA_COMPILE_AUDIO_BACKEND_MME
namespace alia {
    audio_backend_factory mme_audio_backend_factory();
}
#endif
#ifdef ALIA_COMPILE_AUDIO_BACKEND_ALSA
namespace alia {
    audio_backend_factory alsa_audio_backend_factory();
}
#endif

namespace alia {
    namespace {
        using create_context_fn = decltype(audio_backend_factory::create);
        constexpr std::array auto_order{audio_backend::wasapi, audio_backend::mme, audio_backend::alsa};

        struct backend_registry {
            std::mutex mutex;
            std::unordered_map<audio_backend, create_context_fn> factories;

            backend_registry() {
                for (auto factory : std::initializer_list<audio_backend_factory>{
#ifdef ALIA_COMPILE_AUDIO_BACKEND_WASAPI
                         wasapi_audio_backend_factory(),
#endif
#ifdef ALIA_COMPILE_AUDIO_BACKEND_MME
                         mme_audio_backend_factory(),
#endif
#ifdef ALIA_COMPILE_AUDIO_BACKEND_ALSA
                         alsa_audio_backend_factory(),
#endif
                     })
                    factories.emplace(factory.id, factory.create);
            }

            create_context_fn find(audio_backend id) const {
                const auto it = factories.find(id);
                return it == factories.end() ? nullptr : it->second;
            }
        };

        backend_registry &registry() {
            static backend_registry instance;
            return instance;
        }

        template <class Device>
        Device take_device(audio_device_info &info) {
            return {std::move(info.id), std::move(info.name), info.is_default, info.preferred};
        }

        template <class Device>
        std::optional<Device> default_device(const audio_context &context, audio_direction direction) {
            (void)context.caps();
            auto devices = context.backend()->enumerate_devices(
                context.handle(), direction, audio_device_scope::default_only
            );
            if (devices.empty())
                return std::nullopt;
            return take_device<Device>(devices.front());
        }
    } // namespace

    void register_audio_backend(audio_backend_factory factory) {
        if (factory.id == audio_backend::auto_ || !factory.create)
            throw std::invalid_argument("invalid audio backend factory");
        auto &r = registry();
        std::lock_guard lock(r.mutex);
        r.factories.insert_or_assign(factory.id, factory.create);
    }

    audio_context audio_context::create(audio_backend pref) {
        std::array<create_context_fn, auto_order.size()> candidates{};
        {
            auto &r = registry();
            std::lock_guard lock(r.mutex);
            if (pref == audio_backend::auto_) {
                for (std::size_t i = 0; i < auto_order.size(); ++i)
                    candidates[i] = r.find(auto_order[i]);
            } else {
                candidates[0] = r.find(pref);
            }
        }
        for (auto create : candidates) {
            if (!create)
                continue;
            auto created = create();
            if (!created.handle)
                continue;
            if (!created.iface.create_output_stream.is_supported() &&
                !created.iface.create_input_stream.is_supported()) {
                created.iface.destroy_context(created.handle);
                continue;
            }
            audio_context result;
            try {
                result.backend_ = std::make_unique<audio_backend_interface>(std::move(created.iface));
            } catch (...) {
                created.iface.destroy_context(created.handle);
                throw;
            }
            result.handle_ = created.handle;
            return result;
        }
        throw std::runtime_error("audio_context::create: no usable audio backend");
    }

    audio_context::~audio_context() {
        if (handle_)
            backend_->destroy_context(handle_);
    }

    audio_context::audio_context(audio_context &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)), backend_(std::move(other.backend_)) {
    }

    audio_context &audio_context::operator=(audio_context &&other) noexcept {
        if (this != &other) {
            if (handle_)
                backend_->destroy_context(handle_);
            handle_ = std::exchange(other.handle_, nullptr);
            backend_ = std::move(other.backend_);
        }
        return *this;
    }

    const audio_caps &audio_context::caps() const {
        if (!handle_)
            throw std::logic_error("audio context is not valid");
        return backend_->caps;
    }

    std::vector<audio_output_device> audio_context::output_devices() const {
        (void)caps();
        std::vector<audio_output_device> result;
        for (auto &d : backend_->enumerate_devices(handle_, audio_direction::output, audio_device_scope::all))
            result.push_back(take_device<audio_output_device>(d));
        return result;
    }

    std::vector<audio_input_device> audio_context::input_devices() const {
        (void)caps();
        std::vector<audio_input_device> result;
        for (auto &d : backend_->enumerate_devices(handle_, audio_direction::input, audio_device_scope::all))
            result.push_back(take_device<audio_input_device>(d));
        return result;
    }

    std::optional<audio_output_device> audio_context::default_output_device() const {
        return default_device<audio_output_device>(*this, audio_direction::output);
    }

    std::optional<audio_input_device> audio_context::default_input_device() const {
        return default_device<audio_input_device>(*this, audio_direction::input);
    }
} // namespace alia
