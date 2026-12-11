// hidpp - Linux backend (/dev/hidraw, sysfs, ioctl).
//
// The namespace holds the entry points the shared endpoint code calls through
// hidpp::platform. There is no third party dependency: the backend reads the
// device metadata from sysfs, the report descriptor from the kernel and talks
// to /dev/hidrawN directly.
//
// Note: in GNU dialect mode (-std=gnu++NN) GCC and Clang predefine the macro
// `linux`, which would collide with the namespace name below, so it is dropped
// here. Build with -std=c++20 (as the CMake and xmake files do) to avoid it
// altogether.
#ifndef HIDPP_PLATFORM_LINUX_HPP
#define HIDPP_PLATFORM_LINUX_HPP

#if defined(linux)
#undef linux
#endif

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "hidpp/core.hpp"

namespace hidpp::linux {

inline constexpr std::string_view backend_name = "linux";
inline constexpr bool available = true;

// Enumerates /dev/hidraw*, one endpoint per node. Collections the process may
// not open are still listed: their metadata comes from sysfs, only open()
// fails with access_denied.
std::vector<hidpp::device> enumerate();

// Opens one node with O_RDWR | O_CLOEXEC.
std::intptr_t open(const hidpp::endpoint& endpoint, const hidpp::open_options& options);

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

// Reads the raw HID report descriptor through the HIDIOCGRDESC ioctl, falling
// back to the sysfs attribute.
std::vector<std::byte> report_descriptor(std::intptr_t handle, const hidpp::endpoint& endpoint);

} // namespace hidpp::linux

#endif // HIDPP_PLATFORM_LINUX_HPP
