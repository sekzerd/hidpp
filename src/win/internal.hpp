// Internal helpers shared by the Windows backend translation units.
#ifndef HIDPP_SRC_WIN_INTERNAL_HPP
#define HIDPP_SRC_WIN_INTERNAL_HPP

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace hidpp::win::detail {

// GUID_DEVINTERFACE_HID, spelled out so the library does not need to link
// against initguid/uuid helpers for it.
inline constexpr GUID device_interface_hid{
    0x4D1E55B2, 0xF16F, 0x11CF, {0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30}};

// Windows user mode cannot read the report descriptor through
// IOCTL_HID_GET_REPORT_DESCRIPTOR: the HID IOCTLs are declared METHOD_NEITHER
// in hidport.h and hidclass rejects them from user mode with
// STATUS_INVALID_DEVICE_REQUEST on current builds (verified on Windows 11
// 26300 for both USB and I2C HID stacks). The descriptor is instead read from
// the devnode's "Device Parameters" registry key, which only some drivers
// populate, so the operation stays a best effort.

// Message text of a Win32 error code, trimmed of the trailing line break.
std::string win32_message(DWORD code);

// Maps the Win32 codes the HID stack returns onto hidpp::errc where a portable
// check exists, and returns a system_category error otherwise.
std::error_code make_error(DWORD code);

// Throws hidpp::error for the given Win32 code, prefixed with context.
[[noreturn]] void throw_win32(DWORD code, std::string_view context);
[[noreturn]] void throw_last_error(std::string_view context);

// UTF-8 <-> UTF-16.
std::wstring widen(std::string_view text);
std::string narrow(std::wstring_view text);

// Extracts the USB interface number from a device interface path such as
// \\?\hid#vid_1234&pid_4321&mi_00&col03#...#{...}; -1 when the path has no
// mi_XX component.
int interface_number_from_path(std::string_view path);

// One overlapped transfer: an event plus the OVERLAPPED block that has to stay
// alive until the request completes.
class overlapped_transfer {
public:
    overlapped_transfer();
    ~overlapped_transfer();

    overlapped_transfer(const overlapped_transfer&) = delete;
    overlapped_transfer& operator=(const overlapped_transfer&) = delete;

    [[nodiscard]] OVERLAPPED* get() noexcept { return &overlapped_; }
    [[nodiscard]] HANDLE event() const noexcept { return event_; }

    // Prepares the block for a new transfer.
    void reset() noexcept;

private:
    OVERLAPPED overlapped_{};
    HANDLE event_ = nullptr;
};

// Waits for an overlapped request started with the given OVERLAPPED block.
// Cancels the request and throws errc::timeout when the deadline passes.
// Returns the number of bytes transferred.
DWORD await(HANDLE handle, overlapped_transfer& transfer, std::string_view context,
            std::int64_t timeout_ms);

// Milliseconds a chrono duration maps to, INFINITE for negative durations.
DWORD timeout_to_ms(std::int64_t milliseconds);

// DeviceIoControl through the overlapped block: Windows rejects a NULL
// OVERLAPPED for handles opened with FILE_FLAG_OVERLAPPED. Returns the number
// of bytes the driver wrote to out_buffer.
DWORD device_io_control(HANDLE handle, DWORD ioctl, void* in_buffer, DWORD in_size,
                        void* out_buffer, DWORD out_size, std::string_view context);

// Reads the report descriptor of a collection from the registry key
// HKLM\SYSTEM\CurrentControlSet\Enum\<devnode>\Device Parameters, where
// <devnode> is derived from the device interface path. Returns an empty vector
// when the driver stored no descriptor (the common case).
std::vector<std::byte> report_descriptor_from_registry(std::string_view device_path);

} // namespace hidpp::win::detail

#endif // HIDPP_SRC_WIN_INTERNAL_HPP
