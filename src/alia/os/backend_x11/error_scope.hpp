#ifndef ALIA_OS_X11_ERROR_SCOPE_HPP
#define ALIA_OS_X11_ERROR_SCOPE_HPP
#ifdef ALIA_COMPILE_PLATFORM_BACKEND_X11
#include <X11/Xlib.h>

namespace alia {
    // Expected X errors (e.g. a clipboard peer closing mid-transfer) are contained
    // within an operation. Unrelated errors retain the application's Xlib handler.
    class x11_error_scope {
    public:
        explicit x11_error_scope(Display *);
        x11_error_scope(const x11_error_scope &) = delete;
        x11_error_scope &operator=(const x11_error_scope &) = delete;
        ~x11_error_scope();
        int sync();
        Display *display;
        unsigned long first_request;
        int error = 0;
        x11_error_scope *previous;
    };

    void x11_install_error_handler();
} // namespace alia
#endif
#endif
