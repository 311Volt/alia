#ifndef ALIA_OS_TERMINATE_HPP
#define ALIA_OS_TERMINATE_HPP

namespace alia {

// A std::terminate_handler: install with std::set_terminate(alia::terminate).
// Reports the active exception in a message box if the calling thread has an OS
// context, otherwise on stderr, then exits with EXIT_FAILURE. No destructors run.
// The MSVC runtime keeps a separate terminate handler per thread.
[[noreturn]] void terminate() noexcept;

} // namespace alia

#endif // ALIA_OS_TERMINATE_HPP
