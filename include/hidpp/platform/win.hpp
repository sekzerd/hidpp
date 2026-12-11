// hidpp - Windows backend (setupapi.dll, hid.dll, cfgmgr32.dll).
//
// The namespace holds the entry points the shared endpoint code calls
// through hidpp::platform; they are not meant to be used directly (use the
// types in hidpp/core.hpp instead), but they are public so tests can exercise
// the backend without going through the dispatch layer.
//
// Nothing here needs a driver, a C toolchain at run time or a third party
// library: it is the same Windows HID stack hidapi talks to.
#ifndef HIDPP_PLATFORM_WIN_HPP
#define HIDPP_PLATFORM_WIN_HPP

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "hidpp/core.hpp"

namespace hidpp::win {

inline constexpr std::string_view backend_name = "win";
inline constexpr bool available = true;

// Enumerates the present HID devices, grouping the collections per physical
// device by their shared parent devnode.
std::vector<hidpp::device> enumerate();

// Opens one collection with CreateFileW (and FILE_FLAG_OVERLAPPED, which is
// what makes read_report() timeouts possible).
std::intptr_t open(const hidpp::endpoint& endpoint, const hidpp::open_options& options);

// Cancels pending transfers and releases the handle. Never throws.
void close(std::intptr_t handle) noexcept;

std::size_t write_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                         std::span<const std::byte> report);

std::vector<std::byte> read_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                   std::chrono::milliseconds timeout);

std::size_t write_feature_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                 std::span<const std::byte> report);

std::vector<std::byte> read_feature_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                           std::uint8_t report_id,
                                           std::chrono::milliseconds timeout);

// Reads the raw HID report descriptor through IOCTL_HID_GET_REPORT_DESCRIPTOR.
std::vector<std::byte> report_descriptor(std::intptr_t handle, const hidpp::endpoint& endpoint);

} // namespace hidpp::win

#endif // HIDPP_PLATFORM_WIN_HPP
