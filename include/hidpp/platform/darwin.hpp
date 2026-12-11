// hidpp - darwin backend (macOS, IOKit HID manager).
//
// The namespace holds the entry points the shared endpoint code calls through
// hidpp::platform. It uses the public IOKit HID API (IOHIDManager,
// IOHIDDevice), no third party dependency and no entitlement beyond the usual
// input monitoring permission for keyboards.
//
// Unlike Windows and Linux, IOKit delivers input reports through a run loop
// callback, so read_report() starts a private run loop thread for the endpoint
// the first time it is called and stops it on close().
#ifndef HIDPP_PLATFORM_DARWIN_HPP
#define HIDPP_PLATFORM_DARWIN_HPP

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "hidpp/core.hpp"

namespace hidpp::darwin {

inline constexpr std::string_view backend_name = "darwin";
inline constexpr bool available = true;

// Enumerates the HID collections IOHIDManager reports. IOKit exposes one entry
// per top level collection, so the collections are grouped per physical device
// by vendor id, product id, serial number and location id.
std::vector<hidpp::device> enumerate();

// IOHIDDeviceOpen() on a retained IOHIDDeviceRef. options.exclusive maps to
// kIOHIDOptionsTypeSeizeDevice.
std::intptr_t open(const hidpp::endpoint& endpoint, const hidpp::open_options& options);

// Stops the input run loop (if any) and releases the device. Never throws.
void close(std::intptr_t handle) noexcept;

std::size_t write_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                         std::span<const std::byte> report);

std::vector<std::byte> read_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                   std::chrono::milliseconds timeout);

std::size_t write_feature_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                 std::span<const std::byte> report);

// IOHIDDeviceGetReport() is synchronous, so timeout is not used by this
// backend.
std::vector<std::byte> read_feature_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                           std::uint8_t report_id,
                                           std::chrono::milliseconds timeout);

// Returns the kIOHIDReportDescriptorKey property of the device.
std::vector<std::byte> report_descriptor(std::intptr_t handle, const hidpp::endpoint& endpoint);

} // namespace hidpp::darwin

#endif // HIDPP_PLATFORM_DARWIN_HPP
