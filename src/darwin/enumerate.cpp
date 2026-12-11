// darwin backend (macOS): enumeration through IOKit: IOHIDManager lists one device per top level
// collection, the device properties carry the identity, and the report
// descriptor gives the report lengths the same way it does on Linux.
#include "internal.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "hidpp/descriptor.hpp"
#include "hidpp/platform/darwin.hpp"

namespace hidpp::darwin {

namespace detail {

// Owns the manager, so every exit path closes it.
class hid_manager {
public:
    hid_manager() : handle_(IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone)) {}
    ~hid_manager() {
        if (handle_ != nullptr) {
            CFRelease(handle_);
        }
    }

    hid_manager(const hid_manager&) = delete;
    hid_manager& operator=(const hid_manager&) = delete;

    [[nodiscard]] IOHIDManagerRef get() const noexcept { return handle_; }

private:
    IOHIDManagerRef handle_ = nullptr;
};

std::string utf8(CFStringRef text) {
    if (text == nullptr) {
        return {};
    }
    const CFIndex length = CFStringGetLength(text);
    const CFIndex size = CFStringGetMaximumSizeForEncoding(length, kCFStringEncodingUTF8) + 1;
    std::string out(static_cast<std::size_t>(size), '\0');
    if (CFStringGetCString(text, out.data(), size, kCFStringEncodingUTF8) == FALSE) {
        return {};
    }
    out.resize(std::char_traits<char>::length(out.c_str()));
    return out;
}

std::uint32_t number_property(IOHIDDeviceRef device, CFStringRef key) {
    CFTypeRef value = IOHIDDeviceGetProperty(device, key);
    if (value == nullptr || CFGetTypeID(value) != CFNumberGetTypeID()) {
        return 0;
    }
    std::int32_t number = 0;
    CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberSInt32Type, &number);
    return static_cast<std::uint32_t>(number);
}

std::string string_property(IOHIDDeviceRef device, CFStringRef key) {
    CFTypeRef value = IOHIDDeviceGetProperty(device, key);
    if (value == nullptr || CFGetTypeID(value) != CFStringGetTypeID()) {
        return {};
    }
    return utf8(static_cast<CFStringRef>(value));
}

std::vector<std::byte> descriptor_property(IOHIDDeviceRef device) {
    CFTypeRef value = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDReportDescriptorKey));
    if (value == nullptr || CFGetTypeID(value) != CFDataGetTypeID()) {
        return {};
    }
    const auto* data = static_cast<CFDataRef>(value);
    const UInt8* bytes = CFDataGetBytePtr(data);
    const CFIndex length = CFDataGetLength(data);
    if (bytes == nullptr || length <= 0) {
        return {};
    }
    std::vector<std::byte> out(static_cast<std::size_t>(length));
    for (CFIndex i = 0; i < length; ++i) {
        out[static_cast<std::size_t>(i)] = static_cast<std::byte>(bytes[i]);
    }
    return out;
}

std::uint64_t registry_entry_id(IOHIDDeviceRef device) {
    const io_service_t service = IOHIDDeviceGetService(device);
    if (service == 0) {
        return 0;
    }
    std::uint64_t identifier = 0;
    if (IORegistryEntryGetRegistryEntryID(service, &identifier) != kIOReturnSuccess) {
        return 0;
    }
    return identifier;
}

std::vector<IOHIDDeviceRef> copy_devices() {
    hid_manager manager;
    if (manager.get() == nullptr) {
        throw_error(errc::unsupported, "hidpp: IOHIDManagerCreate failed");
    }

    IOHIDManagerSetDeviceMatching(manager.get(), nullptr);
    const IOReturn status = IOHIDManagerOpen(manager.get(), kIOHIDOptionsTypeNone);
    if (status != kIOReturnSuccess) {
        throw error(std::error_code(static_cast<int>(status), std::generic_category()),
                    "hidpp: IOHIDManagerOpen");
    }

    CFSetRef found = IOHIDManagerCopyDevices(manager.get());
    if (found == nullptr) {
        return {};
    }

    const CFIndex count = CFSetGetCount(found);
    std::vector<const void*> entries(static_cast<std::size_t>(count));
    CFSetGetValues(found, entries.data());
    CFRelease(found);

    std::vector<IOHIDDeviceRef> devices;
    devices.reserve(entries.size());
    for (const void* entry : entries) {
        if (entry == nullptr) {
            continue;
        }
        auto* device = const_cast<IOHIDDeviceRef>(static_cast<const __IOHIDDevice*>(entry));
        CFRetain(device);
        devices.push_back(device);
    }
    return devices;
}

} // namespace detail

namespace {

// IOKit reports the maximum payload of one report; the report ID byte is not
// part of it. The descriptor is authoritative when it is available.
void fill_report_lengths(IOHIDDeviceRef device, endpoint& collection) {
    const auto descriptor = detail::descriptor_property(device);
    if (!descriptor.empty()) {
        try {
            const report_layout layout = parse_report_descriptor(descriptor);
            collection.usage_page = layout.usage_page();
            collection.usage = layout.usage();
            collection.input_length = layout.max_length(report_kind::input);
            collection.output_length = layout.max_length(report_kind::output);
            collection.feature_length = layout.max_length(report_kind::feature);
            return;
        } catch (const std::system_error&) {
            // Fall through to the IOKit properties below.
        }
    }

    collection.usage_page =
        static_cast<std::uint16_t>(detail::number_property(device, CFSTR(kIOHIDPrimaryUsagePageKey)));
    collection.usage =
        static_cast<std::uint16_t>(detail::number_property(device, CFSTR(kIOHIDPrimaryUsageKey)));

    // Without a descriptor the report ID convention is unknown: count the ID
    // byte, which is what devices with report IDs need and what Windows reports
    // for the same devices.
    const auto with_id = [device](CFStringRef key) {
        const std::uint32_t size = detail::number_property(device, key);
        return static_cast<std::uint16_t>(size == 0 ? 0 : size + 1);
    };
    collection.input_length = with_id(CFSTR(kIOHIDMaxInputReportSizeKey));
    collection.output_length = with_id(CFSTR(kIOHIDMaxOutputReportSizeKey));
    collection.feature_length = with_id(CFSTR(kIOHIDMaxFeatureReportSizeKey));
}

} // namespace

std::vector<device> enumerate() {
    const std::vector<IOHIDDeviceRef> handles = detail::copy_devices();

    std::vector<device> devices;
    std::map<std::string, std::size_t> index;

    for (IOHIDDeviceRef handle : handles) {
        const auto vendor_id =
            static_cast<std::uint16_t>(detail::number_property(handle, CFSTR(kIOHIDVendorIDKey)));
        const auto product_id =
            static_cast<std::uint16_t>(detail::number_property(handle, CFSTR(kIOHIDProductIDKey)));

        endpoint collection;
        collection.path = std::to_string(detail::registry_entry_id(handle));
        collection.vendor_id = vendor_id;
        collection.product_id = product_id;
        fill_report_lengths(handle, collection);

        // IOHIDManager lists one device per top level collection, so group the
        // collections of one physical device by identity and location.
        const std::string key =
            std::to_string(vendor_id) + ":" + std::to_string(product_id) + ":" +
            detail::string_property(handle, CFSTR(kIOHIDSerialNumberKey)) + ":" +
            std::to_string(detail::number_property(handle, CFSTR(kIOHIDLocationIDKey)));

        const auto found = index.find(key);
        if (found != index.end()) {
            devices[found->second].endpoints.push_back(std::move(collection));
            CFRelease(handle);
            continue;
        }

        device info;
        info.vendor_id = vendor_id;
        info.product_id = product_id;
        info.release_number = static_cast<std::uint16_t>(
            detail::number_property(handle, CFSTR(kIOHIDVersionNumberKey)));
        // bcdHID is not exposed by IOKit, so the device version stands in for
        // it, as on Linux and Windows.
        info.version_number = info.release_number;
        info.product = detail::string_property(handle, CFSTR(kIOHIDProductKey));
        info.manufacturer = detail::string_property(handle, CFSTR(kIOHIDManufacturerKey));
        info.serial_number = detail::string_property(handle, CFSTR(kIOHIDSerialNumberKey));
        info.interface_number = -1;
        info.id = key;
        info.endpoints.push_back(std::move(collection));

        index.emplace(key, devices.size());
        devices.push_back(std::move(info));
        CFRelease(handle);
    }

    return devices;
}

} // namespace hidpp::darwin
