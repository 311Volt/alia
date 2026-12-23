#ifdef ALIA_COMPILE_PLATFORM_BACKEND_X11
#ifdef ALIA_COMPILE_GFX_BACKEND_OPENGL

#include "ogl_platform.hpp"
#include "../../os/backend_x11/error_scope.hpp"

#include <GL/glx.h>
#include <X11/Xutil.h>

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace alia {
    namespace {
        using swap_interval_ext_fn = void (*)(Display *, GLXDrawable, int);
        using swap_interval_mesa_fn = int (*)(unsigned int);
        using get_swap_interval_mesa_fn = int (*)();

        // The drawable used for one application window. It is the window itself
        // when the chosen config has the window's visual, and otherwise a child
        // window with the config's visual. The child selects no events, so input
        // propagates to the application window. Expose events do not: a window
        // covered by a child receives none.
        struct x11_ogl_target {
            ::Window drawable = None;
            Colormap colormap = None;
            GLXFBConfig config = nullptr;
            int surfaces = 0;
        };

        // The GLX backend has its own connection: the device exists before, and
        // independently of, any OS context.
        struct x11_ogl_ctx {
            Display *display = nullptr;
            GLXPbuffer pbuffer = None;
            GLXContext context = nullptr;
            std::unordered_map<::Window, x11_ogl_target> targets;
        };

        struct x11_ogl_surface {
            x11_ogl_ctx *root = nullptr;
            ::Window window = None;
            ::Window drawable = None;
            GLXContext context = nullptr;
            framebuffer_properties props;
        };

        int attribute(Display *display, GLXFBConfig config, int name) {
            int value = 0;
            return glXGetFBConfigAttrib(display, config, name, &value) == Success ? value : 0;
        }

        bool has_glx_extension(Display *display, const char *name) {
            const char *extensions = glXQueryExtensionsString(display, DefaultScreen(display));
            if (!extensions)
                return false;
            const std::size_t length = std::strlen(name);
            for (const char *p = extensions; (p = std::strstr(p, name)) != nullptr; p += length) {
                if ((p == extensions || p[-1] == ' ') && (p[length] == ' ' || p[length] == '\0'))
                    return true;
            }
            return false;
        }

        template <class T>
        T load_glx_proc(const char *name) {
            return reinterpret_cast<T>(glXGetProcAddressARB(reinterpret_cast<const GLubyte *>(name)));
        }

        // Returns null if the context cannot be created, including when it cannot
        // share objects with `share`.
        GLXContext create_context(Display *display, GLXFBConfig config, GLXContext share) {
            const int type = attribute(display, config, GLX_RENDER_TYPE) & GLX_RGBA_FLOAT_BIT_ARB
                                 ? GLX_RGBA_FLOAT_TYPE_ARB
                                 : GLX_RGBA_TYPE;
            x11_error_scope errors(display);
            GLXContext context = glXCreateNewContext(display, config, type, share, True);
            if (errors.sync() && context) {
                glXDestroyContext(display, context);
                context = nullptr;
            }
            return context;
        }

        void destroy_root(x11_ogl_ctx *root) {
            glXMakeContextCurrent(root->display, None, None, nullptr);
            if (root->context)
                glXDestroyContext(root->display, root->context);
            if (root->pbuffer)
                glXDestroyPbuffer(root->display, root->pbuffer);
            XCloseDisplay(root->display);
            delete root;
        }

        void *x11_ogl_create_context() {
            static const bool initialized = XInitThreads() != 0;
            if (!initialized)
                return nullptr;
            Display *display = XOpenDisplay(nullptr);
            if (!display)
                return nullptr;
            x11_install_error_handler();
            auto root = std::make_unique<x11_ogl_ctx>();
            root->display = display;

            int major = 0, minor = 0;
            if (!glXQueryVersion(display, &major, &minor) || major < 1 || (major == 1 && minor < 3)) {
                destroy_root(root.release());
                return nullptr;
            }
            const int config_attributes[]{
                GLX_DRAWABLE_TYPE, GLX_PBUFFER_BIT, GLX_RENDER_TYPE, GLX_RGBA_BIT,
                GLX_RED_SIZE,      8,               GLX_GREEN_SIZE,  8,
                GLX_BLUE_SIZE,     8,               None,
            };
            int count = 0;
            GLXFBConfig *configs = glXChooseFBConfig(display, DefaultScreen(display), config_attributes, &count);
            if (configs && count > 0) {
                const int pbuffer_attributes[]{GLX_PBUFFER_WIDTH, 1, GLX_PBUFFER_HEIGHT, 1, None};
                root->pbuffer = glXCreatePbuffer(display, configs[0], pbuffer_attributes);
                root->context = create_context(display, configs[0], nullptr);
            }
            if (configs)
                XFree(configs);
            if (!root->pbuffer || !root->context ||
                !glXMakeContextCurrent(display, root->pbuffer, root->pbuffer, root->context)) {
                destroy_root(root.release());
                return nullptr;
            }
            return root.release();
        }

        void x11_ogl_destroy_context(void *value) {
            if (value)
                destroy_root(static_cast<x11_ogl_ctx *>(value));
        }

        framebuffer_properties read_properties(Display *display, GLXFBConfig config) {
            const auto get = [&](int name) { return attribute(display, config, name); };
            framebuffer_properties props;
            props.red_bits = get(GLX_RED_SIZE);
            props.green_bits = get(GLX_GREEN_SIZE);
            props.blue_bits = get(GLX_BLUE_SIZE);
            props.alpha_bits = get(GLX_ALPHA_SIZE);
            props.color_bits = get(GLX_BUFFER_SIZE);
            props.depth_bits = get(GLX_DEPTH_SIZE);
            props.stencil_bits = get(GLX_STENCIL_SIZE);
            props.sample_buffers = get(GLX_SAMPLE_BUFFERS);
            props.samples = props.sample_buffers ? get(GLX_SAMPLES) : 0;
            props.aux_buffers = get(GLX_AUX_BUFFERS);
            props.accum_red_bits = get(GLX_ACCUM_RED_SIZE);
            props.accum_green_bits = get(GLX_ACCUM_GREEN_SIZE);
            props.accum_blue_bits = get(GLX_ACCUM_BLUE_SIZE);
            props.accum_alpha_bits = get(GLX_ACCUM_ALPHA_SIZE);
            props.float_color = (get(GLX_RENDER_TYPE) & GLX_RGBA_FLOAT_BIT_ARB) != 0;
            props.single_buffer = !get(GLX_DOUBLEBUFFER);
            // GLX reports no swap method without GLX_OML_swap_method.
            props.swap = swap_method::undefined;

            if (XVisualInfo *visual = glXGetVisualFromFBConfig(display, config)) {
                const auto shift = [](unsigned long mask) { return mask ? std::countr_zero(mask) : 0; };
                if (!props.float_color) {
                    props.red_shift = shift(visual->red_mask);
                    props.green_shift = shift(visual->green_mask);
                    props.blue_shift = shift(visual->blue_mask);
                    // Alpha occupies the bits the visual's color masks leave.
                    if (props.alpha_bits)
                        props.alpha_shift = props.red_bits + props.green_bits + props.blue_bits;
                }
                XFree(visual);
            }

            if (props.float_color)
                props.color_format = pixel_format::rgba_f32;
            else if (props.red_bits == 5 && props.green_bits == 6 && props.blue_bits == 5)
                props.color_format = pixel_format::rgb565;
            else
                props.color_format = pixel_format::bgra8888;
            return props;
        }

        // Ranks a config against the request; lower is better. Returns false if a
        // required option is not met exactly.
        struct config_rank {
            long suggested = 0; // distance from the suggested options
            long defaults = 0;  // distance from alia's defaults for the others
            bool foreign_visual = false;
        };

        bool rank_config(const framebuffer_config &wanted, const framebuffer_properties &actual, config_rank &rank) {
            bool usable = true;
            const auto distance = [](int a, int b) { return static_cast<long>(std::abs(a - b)); };
            const auto option = [&](const auto &requested, const auto &value) {
                if (!requested.requested() || requested.value == value)
                    return;
                if (requested.required())
                    usable = false;
                else if constexpr (std::is_same_v<std::decay_t<decltype(value)>, int>)
                    rank.suggested += distance(requested.value, value);
                else
                    rank.suggested += 1000;
            };
            option(wanted.color_bits, actual.color_bits);
            option(wanted.red_bits, actual.red_bits);
            option(wanted.green_bits, actual.green_bits);
            option(wanted.blue_bits, actual.blue_bits);
            option(wanted.alpha_bits, actual.alpha_bits);
            option(wanted.red_shift, actual.red_shift);
            option(wanted.green_shift, actual.green_shift);
            option(wanted.blue_shift, actual.blue_shift);
            option(wanted.alpha_shift, actual.alpha_shift);
            option(wanted.depth_bits, actual.depth_bits);
            option(wanted.stencil_bits, actual.stencil_bits);
            option(wanted.samples, actual.samples);
            option(wanted.aux_buffers, actual.aux_buffers);
            option(wanted.accum_red_bits, actual.accum_red_bits);
            option(wanted.accum_green_bits, actual.accum_green_bits);
            option(wanted.accum_blue_bits, actual.accum_blue_bits);
            option(wanted.accum_alpha_bits, actual.accum_alpha_bits);
            option(wanted.float_color, actual.float_color);
            option(wanted.float_depth, actual.float_depth);
            option(wanted.single_buffer, actual.single_buffer);
            option(wanted.update_display_region, actual.update_display_region);
            option(wanted.swap, actual.swap);

            // Whatever the request leaves unspecified keeps alia's default of
            // 8-bit color channels, 24/8 depth-stencil and double buffering.
            const auto fallback = [&](const auto &requested, int value, int preferred) {
                if (!requested.requested())
                    rank.defaults += distance(value, preferred);
            };
            if (!wanted.color_bits.requested()) {
                fallback(wanted.red_bits, actual.red_bits, 8);
                fallback(wanted.green_bits, actual.green_bits, 8);
                fallback(wanted.blue_bits, actual.blue_bits, 8);
                fallback(wanted.alpha_bits, actual.alpha_bits, 0);
            }
            fallback(wanted.depth_bits, actual.depth_bits, 24);
            fallback(wanted.stencil_bits, actual.stencil_bits, 8);
            fallback(wanted.samples, actual.samples, 0);
            fallback(wanted.aux_buffers, actual.aux_buffers, 0);
            fallback(wanted.accum_red_bits, actual.accum_red_bits, 0);
            fallback(wanted.accum_green_bits, actual.accum_green_bits, 0);
            fallback(wanted.accum_blue_bits, actual.accum_blue_bits, 0);
            fallback(wanted.accum_alpha_bits, actual.accum_alpha_bits, 0);
            if (!wanted.float_color.requested() && actual.float_color)
                rank.defaults += 1000;
            if (!wanted.single_buffer.requested() && actual.single_buffer)
                rank.defaults += 1000;
            return usable;
        }

        std::vector<GLXFBConfig>
        ranked_configs(Display *display, int screen, const framebuffer_config &wanted, VisualID window_visual) {
            int count = 0;
            GLXFBConfig *configs = glXGetFBConfigs(display, screen, &count);
            std::vector<std::pair<config_rank, GLXFBConfig>> ranked;
            for (int i = 0; configs && i < count; ++i) {
                const auto config = configs[i];
                const int visual = attribute(display, config, GLX_VISUAL_ID);
                if (!visual || !(attribute(display, config, GLX_DRAWABLE_TYPE) & GLX_WINDOW_BIT) ||
                    !(attribute(display, config, GLX_RENDER_TYPE) & (GLX_RGBA_BIT | GLX_RGBA_FLOAT_BIT_ARB)) ||
                    attribute(display, config, GLX_STEREO))
                    continue;
                config_rank rank;
                if (!rank_config(wanted, read_properties(display, config), rank))
                    continue;
                if (attribute(display, config, GLX_CONFIG_CAVEAT) != GLX_NONE)
                    rank.defaults += 10000;
                rank.foreign_visual = static_cast<VisualID>(visual) != window_visual;
                ranked.emplace_back(rank, config);
            }
            if (configs)
                XFree(configs);
            std::stable_sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) {
                return std::tie(a.first.suggested, a.first.defaults, a.first.foreign_visual) <
                       std::tie(b.first.suggested, b.first.defaults, b.first.foreign_visual);
            });
            std::vector<GLXFBConfig> result;
            for (const auto &entry : ranked)
                result.push_back(entry.second);
            return result;
        }

        bool make_target(
            Display *display, ::Window window, const XWindowAttributes &attributes, GLXFBConfig config,
            x11_ogl_target &target
        ) {
            XVisualInfo *visual = glXGetVisualFromFBConfig(display, config);
            if (!visual)
                return false;
            target.config = config;
            target.drawable = window;
            if (visual->visualid != XVisualIDFromVisual(attributes.visual)) {
                x11_error_scope errors(display);
                target.colormap = XCreateColormap(display, attributes.root, visual->visual, AllocNone);
                XSetWindowAttributes child{};
                child.colormap = target.colormap;
                child.border_pixel = 0; // required when the depth differs from the parent's
                target.drawable = XCreateWindow(
                    display, window, 0, 0, static_cast<unsigned>((std::max)(1, attributes.width)),
                    static_cast<unsigned>((std::max)(1, attributes.height)), 0, visual->depth, InputOutput,
                    visual->visual, CWColormap | CWBorderPixel, &child
                );
                XMapWindow(display, target.drawable);
                if (errors.sync()) {
                    XDestroyWindow(display, target.drawable);
                    XFreeColormap(display, target.colormap);
                    XFree(visual);
                    return false;
                }
            }
            XFree(visual);
            return true;
        }

        // Drops one reference to the window's drawable, destroying a child window
        // with its last one.
        void release_target(x11_ogl_ctx *root, ::Window window) {
            const auto found = root->targets.find(window);
            if (found == root->targets.end() || --found->second.surfaces > 0)
                return;
            const auto &target = found->second;
            if (target.drawable != window) {
                // The application window, and the child with it, may already be gone.
                x11_error_scope errors(root->display);
                XDestroyWindow(root->display, target.drawable);
                XFreeColormap(root->display, target.colormap);
            }
            root->targets.erase(found);
        }

        bool apply_swap_interval(Display *display, ::Window drawable, vsync_mode mode, bool &actual) {
            const int requested = mode == vsync_mode::disable ? 0 : 1;
            x11_error_scope errors(display);
            if (has_glx_extension(display, "GLX_EXT_swap_control")) {
                load_glx_proc<swap_interval_ext_fn>("glXSwapIntervalEXT")(display, drawable, requested);
                unsigned value = 0;
                glXQueryDrawable(display, drawable, GLX_SWAP_INTERVAL_EXT, &value);
                actual = value != 0;
            } else if (has_glx_extension(display, "GLX_MESA_swap_control")) {
                load_glx_proc<swap_interval_mesa_fn>("glXSwapIntervalMESA")(static_cast<unsigned>(requested));
                actual = load_glx_proc<get_swap_interval_mesa_fn>("glXGetSwapIntervalMESA")() != 0;
            } else {
                actual = false;
                return mode == vsync_mode::suggest;
            }
            return mode == vsync_mode::suggest || (!errors.sync() && actual == (requested != 0));
        }

        // Each swapchain gets its own context sharing objects with the root
        // pbuffer context. A window's first swapchain fixes its config; later
        // swapchains for the same window reuse it.
        void *x11_ogl_create_surface(
            void *native_handle, void *root_ctx, const swapchain_desc &desc, framebuffer_properties &out
        ) {
            auto *root = static_cast<x11_ogl_ctx *>(root_ctx);
            Display *display = root->display;
            const auto window = static_cast<::Window>(reinterpret_cast<std::uintptr_t>(native_handle));
            XWindowAttributes attributes{};
            {
                x11_error_scope errors(display);
                if (!XGetWindowAttributes(display, window, &attributes) || errors.sync())
                    return nullptr;
            }

            GLXContext context = nullptr;
            auto found = root->targets.find(window);
            if (found != root->targets.end()) {
                context = create_context(display, found->second.config, root->context);
                if (!context)
                    return nullptr;
            } else {
                const int screen = XScreenNumberOfScreen(attributes.screen);
                const VisualID visual = XVisualIDFromVisual(attributes.visual);
                for (GLXFBConfig config : ranked_configs(display, screen, desc.framebuffer, visual)) {
                    context = create_context(display, config, root->context);
                    if (!context)
                        continue;
                    x11_ogl_target target;
                    if (make_target(display, window, attributes, config, target)) {
                        found = root->targets.emplace(window, target).first;
                        break;
                    }
                    glXDestroyContext(display, context);
                    context = nullptr;
                }
                if (!context)
                    return nullptr;
            }
            ++found->second.surfaces;

            auto surface = std::make_unique<x11_ogl_surface>();
            surface->root = root;
            surface->window = window;
            surface->drawable = found->second.drawable;
            surface->context = context;
            surface->props = read_properties(display, found->second.config);

            bool ok = false;
            {
                x11_error_scope errors(display);
                ok = glXMakeContextCurrent(display, surface->drawable, surface->drawable, context) && !errors.sync();
            }
            if (!ok || !apply_swap_interval(display, surface->drawable, desc.vsync, surface->props.vsync)) {
                glXMakeContextCurrent(display, root->pbuffer, root->pbuffer, root->context);
                glXDestroyContext(display, context);
                release_target(root, window);
                return nullptr;
            }
            out = surface->props;
            return surface.release();
        }

        void x11_ogl_make_root_current(void *value) {
            auto *root = static_cast<x11_ogl_ctx *>(value);
            glXMakeContextCurrent(root->display, root->pbuffer, root->pbuffer, root->context);
        }

        void x11_ogl_destroy_surface(void *value, void *) {
            if (!value)
                return;
            std::unique_ptr<x11_ogl_surface> surface(static_cast<x11_ogl_surface *>(value));
            auto *root = surface->root;
            if (glXGetCurrentContext() == surface->context)
                x11_ogl_make_root_current(root);
            glXDestroyContext(root->display, surface->context);
            release_target(root, surface->window);
        }

        void x11_ogl_make_current(void *value) {
            auto *surface = static_cast<x11_ogl_surface *>(value);
            glXMakeContextCurrent(surface->root->display, surface->drawable, surface->drawable, surface->context);
        }

        void x11_ogl_swap_buffers(void *value) {
            auto *surface = static_cast<x11_ogl_surface *>(value);
            if (surface->props.single_buffer)
                glFlush();
            else
                glXSwapBuffers(surface->root->display, surface->drawable);
        }

        void x11_ogl_make_none_current() {
            if (Display *display = glXGetCurrentDisplay())
                glXMakeContextCurrent(display, None, None, nullptr);
        }

        // A child window does not follow its parent's size by itself.
        void x11_ogl_resize_surface(void *value, vec2i size) {
            auto *surface = static_cast<x11_ogl_surface *>(value);
            if (surface->drawable == surface->window)
                return;
            x11_error_scope errors(surface->root->display);
            XResizeWindow(
                surface->root->display, surface->drawable, static_cast<unsigned>(size.x), static_cast<unsigned>(size.y)
            );
        }

        void *x11_ogl_get_proc_address(const char *name) {
            return load_glx_proc<void *>(name);
        }
    } // namespace

    void register_x11_ogl_platform() {
        register_ogl_platform({
            x11_ogl_create_context,
            x11_ogl_destroy_context,
            x11_ogl_create_surface,
            x11_ogl_destroy_surface,
            x11_ogl_make_current,
            x11_ogl_make_root_current,
            x11_ogl_swap_buffers,
            x11_ogl_make_none_current,
            x11_ogl_resize_surface,
            x11_ogl_get_proc_address,
        });
    }
} // namespace alia

#endif // ALIA_COMPILE_GFX_BACKEND_OPENGL
#endif // ALIA_COMPILE_PLATFORM_BACKEND_X11
