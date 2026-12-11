// Internal helpers shared by the darwin backend translation units.
#ifndef HIDPP_SRC_DARWIN_INTERNAL_HPP
#define HIDPP_SRC_DARWIN_INTERNAL_HPP

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hid/IOHIDKeys.h>
#include <IOKit/hid/IOHIDLib.h>

#include <cstdint>
#include <string>
#include <vector>

namespace hidpp::darwin::detail {

// All HID collections IORegistry currently reports, retained for the caller
// (CFRelease each entry). The IOHIDManager behind it is released again, so the
// devices stay valid on their own.
std::vector<IOHIDDeviceRef> copy_devices();

// IORegistry entry id of a device: the stable identity the backend stores in
// endpoint::path, so a later open() can find the device again.
std::uint64_t registry_entry_id(IOHIDDeviceRef device);

std::string utf8(CFStringRef text);

std::uint32_t number_property(IOHIDDeviceRef device, CFStringRef key);
std::string string_property(IOHIDDeviceRef device, CFStringRef key);
std::vector<std::byte> descriptor_property(IOHIDDeviceRef device);

} // namespace hidpp::darwin::detail

#endif // HIDPP_SRC_DARWIN_INTERNAL_HPP
