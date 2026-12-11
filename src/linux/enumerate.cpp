// Linux enumeration through sysfs: /sys/class/hidraw exposes one node per HID
// device instance, its uevent and attributes describe the device, and
// report_descriptor holds the raw HID report descriptor that the shared parser
// turns into report lengths.
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <system_error>
#include <vector>

#include "hidpp/descriptor.hpp"
#include "hidpp/platform/linux.hpp"

namespace hidpp::linux {

namespace {

namespace fs = std::filesystem;

constexpr const char* hidraw_class = "/sys/class/hidraw";

std::string trim(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
        text.pop_back();
    }
    return text;
}

std::string read_text(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return {};
    }
    std::string line;
    std::getline(stream, line);
    return trim(line);
}

std::vector<std::byte> read_binary(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) {
        return {};
    }
    const auto size = stream.tellg();
    if (size <= 0) {
        return {};
    }
    std::vector<std::byte> data(static_cast<std::size_t>(size));
    stream.seekg(0);
    stream.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size));
    if (!stream) {
        return {};
    }
    return data;
}

// Parses the value part of a uevent line such as
//   HID_ID=0003:0000045E:0000C548
// where the vendor and product ids are 32 bit values that carry a 16 bit id.
bool parse_hid_id(const std::string& value, std::uint16_t& vendor_id, std::uint16_t& product_id) {
    const auto first = value.find(':');
    if (first == std::string::npos) {
        return false;
    }
    const auto second = value.find(':', first + 1);
    if (second == std::string::npos) {
        return false;
    }
    try {
        const auto vendor = std::stoul(value.substr(first + 1, second - first - 1), nullptr, 16);
        const auto product = std::stoul(value.substr(second + 1), nullptr, 16);
        vendor_id = static_cast<std::uint16_t>(vendor & 0xFFFF);
        product_id = static_cast<std::uint16_t>(product & 0xFFFF);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::map<std::string, std::string> read_uevent(const fs::path& hid_device) {
    std::map<std::string, std::string> values;
    std::ifstream stream(hid_device / "uevent");
    if (!stream) {
        return values;
    }
    std::string line;
    while (std::getline(stream, line)) {
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        values.emplace(trim(line.substr(0, separator)), trim(line.substr(separator + 1)));
    }
    return values;
}

// The hid device directory is named 0003:046D:C52B.0007 for USB devices.
bool parse_directory_name(const fs::path& hid_device, std::uint16_t& vendor_id,
                          std::uint16_t& product_id) {
    const std::string name = hid_device.filename().string();
    const auto first = name.find(':');
    const auto second = name.find(':', first == std::string::npos ? 0 : first + 1);
    if (first == std::string::npos || second == std::string::npos) {
        return false;
    }
    try {
        vendor_id = static_cast<std::uint16_t>(std::stoul(name.substr(first + 1, second - first - 1),
                                                         nullptr, 16));
        product_id = static_cast<std::uint16_t>(std::stoul(name.substr(second + 1), nullptr, 16));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// The parent of the hid device directory is the USB interface directory,
// named 1-1.4:1.0; all hidraw nodes of one physical device share it.
std::string interface_directory(const fs::path& hid_device, int& interface_number) {
    std::error_code code;
    const fs::path parent = fs::canonical(hid_device / "..", code);
    if (code) {
        return {};
    }

    const std::string name = parent.filename().string();
    const auto colon = name.rfind(':');
    if (colon != std::string::npos) {
        const auto dot = name.find('.', colon);
        const std::string number = name.substr(colon + 1, dot == std::string::npos
                                                              ? std::string::npos
                                                              : dot - colon - 1);
        try {
            interface_number = std::stoi(number);
        } catch (const std::exception&) {
            interface_number = -1;
        }
    }
    return parent.string();
}

std::uint16_t read_bcd_device(const fs::path& hid_device) {
    // .../1-1:1.0/0003:VID:PID.0001 -> .../1-1/bcdDevice
    const std::string text = read_text(hid_device / ".." / ".." / "bcdDevice");
    if (text.empty()) {
        return 0;
    }
    try {
        return static_cast<std::uint16_t>(std::stoul(text, nullptr, 16));
    } catch (const std::exception&) {
        return 0;
    }
}

} // namespace

std::vector<device> enumerate() {
    std::error_code code;
    fs::directory_iterator iterator(hidraw_class, code);
    if (code) {
        throw error(std::error_code(code.value(), std::generic_category()),
                    std::string("hidpp: cannot read ") + hidraw_class);
    }

    std::vector<fs::path> nodes;
    for (const fs::directory_entry& entry : iterator) {
        const std::string name = entry.path().filename().string();
        if (name.rfind("hidraw", 0) == 0) {
            nodes.push_back(entry.path());
        }
    }
    // readdir order is arbitrary; keep the enumeration stable.
    std::sort(nodes.begin(), nodes.end());

    std::vector<device> devices;
    std::map<std::string, std::size_t> index;

    for (const fs::path& node : nodes) {
        const fs::path hid_device = node / "device";

        std::uint16_t vendor_id = 0;
        std::uint16_t product_id = 0;
        const auto uevent = read_uevent(hid_device);
        const auto id = uevent.find("HID_ID");
        if (id != uevent.end()) {
            parse_hid_id(id->second, vendor_id, product_id);
        }
        if (vendor_id == 0 && product_id == 0) {
            parse_directory_name(hid_device, vendor_id, product_id);
        }

        int interface_number = -1;
        std::string group = interface_directory(hid_device, interface_number);

        std::string product = read_text(hid_device / "product");
        if (product.empty()) {
            const auto name = uevent.find("HID_NAME");
            if (name != uevent.end()) {
                product = name->second;
            }
        }
        std::string serial_number = read_text(hid_device / "serial");
        if (serial_number.empty()) {
            const auto uniq = uevent.find("HID_UNIQ");
            if (uniq != uevent.end()) {
                serial_number = uniq->second;
            }
        }

        endpoint collection;
        collection.path = "/dev/" + node.filename().string();
        collection.vendor_id = vendor_id;
        collection.product_id = product_id;

        // hidraw does not expose report capabilities, so the descriptor the
        // kernel hands out is the source of truth. A node may hold several top
        // level collections; the endpoint reports the first one's usage and the
        // longest report of each kind, because the node is opened as a whole.
        const auto descriptor = read_binary(hid_device / "report_descriptor");
        if (!descriptor.empty()) {
            try {
                const report_layout layout = parse_report_descriptor(descriptor);
                collection.usage_page = layout.usage_page();
                collection.usage = layout.usage();
                collection.input_length = layout.max_length(report_kind::input);
                collection.output_length = layout.max_length(report_kind::output);
                collection.feature_length = layout.max_length(report_kind::feature);
            } catch (const std::system_error&) {
                // A descriptor the parser rejects must not hide the node: the
                // device is still there, it just cannot be used for reports.
            }
        }

        if (group.empty()) {
            // Without sysfs grouping fall back to the identity of the device.
            group = std::to_string(vendor_id) + ":" + std::to_string(product_id) + ":" +
                    serial_number;
        }

        const auto found = index.find(group);
        if (found != index.end()) {
            devices[found->second].endpoints.push_back(std::move(collection));
            continue;
        }

        const std::uint16_t release = read_bcd_device(hid_device);

        device info;
        info.vendor_id = vendor_id;
        info.product_id = product_id;
        info.release_number = release;
        // bcdHID lives in the USB HID descriptor, which sysfs does not expose,
        // so the device release number stands in for it.
        info.version_number = release;
        info.product = std::move(product);
        info.manufacturer = read_text(hid_device / "manufacturer");
        info.serial_number = std::move(serial_number);
        info.interface_number = interface_number;
        info.id = group;
        info.endpoints.push_back(std::move(collection));

        index.emplace(group, devices.size());
        devices.push_back(std::move(info));
    }

    return devices;
}

} // namespace hidpp::linux
