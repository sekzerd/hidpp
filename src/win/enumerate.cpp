// Windows enumeration: SetupAPI for the interface list, hid.dll for the
// device level attributes and report capabilities, cfgmgr32 to group the
// collections of one physical device.
#include "internal.hpp"

#include <cfgmgr32.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>

#include <array>
#include <map>
#include <string>

#include "hidpp/descriptor.hpp"
#include "hidpp/platform/win.hpp"

namespace hidpp::win {

// Grouping helpers, defined below the enumeration helpers that use them.
std::string parent_device_id(const SP_DEVINFO_DATA& info);
std::string instance_id(HDEVINFO set, SP_DEVINFO_DATA& info);

namespace {

struct interface_entry {
    std::string path;
    // Identifies the physical device: the parent devnode id, which every
    // collection of that device shares.
    std::string device_id;
};

// One top level collection, queried through a temporary handle.
struct collection_query {
    HIDD_ATTRIBUTES attributes{};
    HIDP_CAPS caps{};
    std::uint16_t hid_version = 0;
    std::string manufacturer;
    std::string product;
    std::string serial_number;
};

// Opens a collection for the metadata queries. Write access is preferred
// because it is what a later write_report() needs, but keyboards and mice are
// reserved by the system: those open read only, and writes then fail.
HANDLE open_for_query(const std::string& path) {
    const auto wide = detail::widen(path);
    HANDLE handle = CreateFileW(wide.c_str(), GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                FILE_FLAG_OVERLAPPED, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        return handle;
    }
    return CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                       OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
}

// Cuts a wide string at its first NUL, which is what the HidD_*String getters
// fill in.
void trim_at_nul(std::wstring& text) {
    const auto end = text.find(L'\0');
    if (end != std::wstring::npos) {
        text.resize(end);
    }
}

std::string device_string(HANDLE handle, BOOLEAN(WINAPI* getter)(HANDLE, PVOID, ULONG)) {
    std::wstring buffer(128, L'\0');
    if (getter(handle, buffer.data(), static_cast<ULONG>(buffer.size() * sizeof(wchar_t))) == FALSE) {
        return {};
    }
    const auto end = buffer.find(L'\0');
    if (end != std::wstring::npos) {
        buffer.resize(end);
    }
    return detail::narrow(buffer);
}

// bcdHID is not reachable from Windows user mode: IOCTL_HID_GET_DEVICE_DESCRIPTOR
// is a METHOD_NEITHER kernel request that hidclass rejects from user mode, so
// version_number falls back to bcdDevice like the reference Go package does.

bool query_caps(HANDLE handle, HIDP_CAPS& caps) {
    PHIDP_PREPARSED_DATA preparsed = nullptr;
    if (HidD_GetPreparsedData(handle, &preparsed) == FALSE || preparsed == nullptr) {
        return false;
    }
    const NTSTATUS status = HidP_GetCaps(preparsed, &caps);
    HidD_FreePreparsedData(preparsed);
    return status >= 0;
}

bool query_collection(const std::string& path, collection_query& query) {
    HANDLE handle = open_for_query(path);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }

    query.attributes.Size = static_cast<ULONG>(sizeof(query.attributes));
    const BOOLEAN has_attributes = HidD_GetAttributes(handle, &query.attributes);
    const bool has_caps = query_caps(handle, query.caps);
    if (has_attributes) {
        query.manufacturer = device_string(handle, HidD_GetManufacturerString);
        query.product = device_string(handle, HidD_GetProductString);
        query.serial_number = device_string(handle, HidD_GetSerialNumberString);
    }

    CloseHandle(handle);
    return has_attributes && has_caps;
}

std::vector<interface_entry> enumerate_interfaces() {
    const GUID guid = detail::device_interface_hid;
    HDEVINFO set = SetupDiGetClassDevsW(&guid, nullptr, nullptr,
                                        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) {
        detail::throw_last_error("hidpp: SetupDiGetClassDevs");
    }

    std::vector<interface_entry> interfaces;
    for (DWORD index = 0;; ++index) {
        SP_DEVICE_INTERFACE_DATA interface_data{};
        interface_data.cbSize = static_cast<DWORD>(sizeof(interface_data));
        if (SetupDiEnumDeviceInterfaces(set, nullptr, &guid, index, &interface_data) == FALSE) {
            const DWORD code = GetLastError();
            if (code == ERROR_NO_MORE_ITEMS) {
                break;
            }
            SetupDiDestroyDeviceInfoList(set);
            detail::throw_win32(code, "hidpp: SetupDiEnumDeviceInterfaces");
        }

        // Two calls: the first sizes the buffer, the second fills it.
        DWORD required = 0;
        SP_DEVINFO_DATA info{};
        info.cbSize = static_cast<DWORD>(sizeof(info));
        SetupDiGetDeviceInterfaceDetailW(set, &interface_data, nullptr, 0, &required, &info);
        if (required == 0) {
            continue;
        }

        std::vector<std::byte> buffer(required);
        auto* detail_data = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA_W>(buffer.data());
        // cbSize is the size of the fixed part of the structure: 8 on 64 bit
        // builds, 6 on 32 bit ones. The structure is padded to its pointer
        // alignment, so sizeof() is exactly what Windows expects.
        detail_data->cbSize = static_cast<DWORD>(sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W));

        if (SetupDiGetDeviceInterfaceDetailW(set, &interface_data, detail_data, required, &required,
                                             &info) == FALSE) {
            continue;
        }

        interface_entry entry;
        entry.path = detail::narrow(detail_data->DevicePath);
        entry.device_id = parent_device_id(info);
        if (entry.device_id.empty()) {
            entry.device_id = instance_id(set, info);
        }
        if (!entry.path.empty()) {
            interfaces.push_back(std::move(entry));
        }
    }

    SetupDiDestroyDeviceInfoList(set);
    return interfaces;
}

} // namespace

std::string parent_device_id(const SP_DEVINFO_DATA& info) {
    if (info.DevInst == 0) {
        return {};
    }
    DEVINST parent = 0;
    if (CM_Get_Parent(&parent, info.DevInst, 0) != CR_SUCCESS) {
        return {};
    }
    std::wstring buffer(256, L'\0');
    if (CM_Get_Device_IDW(parent, buffer.data(), static_cast<ULONG>(buffer.size()), 0) !=
        CR_SUCCESS) {
        return {};
    }
    trim_at_nul(buffer);
    return detail::narrow(buffer);
}

std::string instance_id(HDEVINFO set, SP_DEVINFO_DATA& info) {
    std::wstring buffer(256, L'\0');
    DWORD required = 0;
    if (SetupDiGetDeviceInstanceIdW(set, &info, buffer.data(), static_cast<DWORD>(buffer.size()),
                                    &required) == FALSE) {
        return {};
    }
    trim_at_nul(buffer);
    return detail::narrow(buffer);
}

std::vector<device> enumerate() {
    const auto interfaces = enumerate_interfaces();

    std::vector<device> devices;
    std::map<std::string, std::size_t> index;

    for (const interface_entry& entry : interfaces) {
        collection_query query;
        if (!query_collection(entry.path, query)) {
            // The system keeps some collections (keyboards, mice) for itself;
            // without a handle there are no report lengths, and an endpoint
            // with no lengths would be useless.
            continue;
        }

        endpoint collection;
        collection.path = entry.path;
        collection.usage_page = query.caps.UsagePage;
        collection.usage = query.caps.Usage;
        collection.input_length = static_cast<std::uint16_t>(query.caps.InputReportByteLength);
        collection.output_length = static_cast<std::uint16_t>(query.caps.OutputReportByteLength);
        collection.feature_length = static_cast<std::uint16_t>(query.caps.FeatureReportByteLength);
        collection.vendor_id = query.attributes.VendorID;
        collection.product_id = query.attributes.ProductID;

        std::string key = entry.device_id;
        if (key.empty()) {
            key = std::to_string(query.attributes.VendorID) + ":" +
                  std::to_string(query.attributes.ProductID) + ":" +
                  std::to_string(detail::interface_number_from_path(entry.path));
        }

        const auto found = index.find(key);
        if (found != index.end()) {
            devices[found->second].endpoints.push_back(std::move(collection));
            continue;
        }

        device info;
        info.vendor_id = query.attributes.VendorID;
        info.product_id = query.attributes.ProductID;
        info.release_number = query.attributes.VersionNumber;
        // bcdHID is not reachable from user mode, so the release number stands
        // in for the version, exactly as in the reference Go package.
        info.version_number = query.attributes.VersionNumber;
        info.product = std::move(query.product);
        info.manufacturer = std::move(query.manufacturer);
        info.serial_number = std::move(query.serial_number);
        info.interface_number = detail::interface_number_from_path(entry.path);
        info.id = key;
        info.endpoints.push_back(std::move(collection));

        index.emplace(key, devices.size());
        devices.push_back(std::move(info));
    }

    return devices;
}

} // namespace hidpp::win
