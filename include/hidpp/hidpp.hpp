// hidpp - umbrella header.
//
// Include this and nothing else. It pulls in the shared API plus the backend
// of the platform being built and exposes it as hidpp::platform, which is what
// the endpoint methods dispatch to.
#ifndef HIDPP_HIDPP_HPP
#define HIDPP_HIDPP_HPP

#include "hidpp/core.hpp"
#include "hidpp/descriptor.hpp"

#if defined(_WIN32)
#include "hidpp/platform/win.hpp"
namespace hidpp {
namespace platform = win;
} // namespace hidpp
#elif defined(__APPLE__)
#include "hidpp/platform/darwin.hpp"
namespace hidpp {
namespace platform = darwin;
} // namespace hidpp
#elif defined(__linux__)
#include "hidpp/platform/linux.hpp"
namespace hidpp {
namespace platform = linux;
} // namespace hidpp
#else
#error "hidpp: unsupported platform. Backends exist for Windows, Linux and macOS (darwin)."
#endif

namespace hidpp {

// Name of the backend in use, "win", "linux" or "darwin".
inline constexpr std::string_view backend = platform::backend_name;

} // namespace hidpp

#endif // HIDPP_HIDPP_HPP
