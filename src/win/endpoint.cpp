// Windows endpoint operations: CreateFileW for the handle, overlapped ReadFile
// and WriteFile for reports, HidD_SetFeature/HidD_GetFeature for feature
// reports.
#include <algorithm>
#include <string>

#include "internal.hpp"

#include <hidsdi.h>

#include "hidpp/platform/win.hpp"

namespace hidpp::win {

namespace {

HANDLE to_handle(std::intptr_t value) noexcept { return reinterpret_cast<HANDLE>(value); }

std::int64_t to_ms(std::chrono::milliseconds timeout) noexcept { return timeout.count(); }

} // namespace

std::intptr_t open(const hidpp::endpoint& endpoint, const hidpp::open_options& options) {
    const auto wide = detail::widen(endpoint.path);
    const DWORD share = options.exclusive ? 0u : (FILE_SHARE_READ | FILE_SHARE_WRITE);

    HANDLE handle = CreateFileW(wide.c_str(), GENERIC_READ | GENERIC_WRITE, share, nullptr,
                               OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);

    // Keyboards and mice are held by the system: they open read only, and a
    // later write_report() then fails with the driver's access error. Refusing
    // to open them at all would make input reports unreachable.
    if (handle == INVALID_HANDLE_VALUE && !options.exclusive) {
        handle = CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    }
    if (handle == INVALID_HANDLE_VALUE) {
        detail::throw_win32(GetLastError(), "hidpp: CreateFile " + endpoint.path);
    }

    // Best effort: a deeper input queue makes read_report() lose fewer reports
    // between two calls. The device may refuse, which is not an error.
    HidD_SetNumInputBuffers(handle, 64);

    return reinterpret_cast<std::intptr_t>(handle);
}

void close(std::intptr_t handle) noexcept {
    if (handle == -1) {
        return;
    }
    HANDLE native = to_handle(handle);
    // Drop any transfer still in flight; otherwise the driver keeps writing
    // into the caller's buffer after the handle is gone.
    CancelIoEx(native, nullptr);
    CloseHandle(native);
}

std::size_t write_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                         std::span<const std::byte> report) {
    const auto buffer = hidpp::detail::pad_report(report, endpoint.output_length, "output");

    detail::overlapped_transfer transfer;
    transfer.reset();
    DWORD written = 0;
    if (WriteFile(to_handle(handle), buffer.data(), static_cast<DWORD>(buffer.size()), &written,
                  transfer.get()) == FALSE) {
        const DWORD code = GetLastError();
        if (code != ERROR_IO_PENDING) {
            detail::throw_win32(code, "hidpp: WriteFile " + endpoint.path);
        }
        written = detail::await(to_handle(handle), transfer, "hidpp: WriteFile " + endpoint.path, -1);
    }
    return written;
}

std::vector<std::byte> read_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                   std::chrono::milliseconds timeout) {
    if (endpoint.input_length == 0) {
        throw_error(errc::no_input_report, "hidpp: read_report " + endpoint.path);
    }

    // Windows only completes a HID read for a buffer of exactly the input
    // report length.
    std::vector<std::byte> buffer(endpoint.input_length);

    detail::overlapped_transfer transfer;
    transfer.reset();
    DWORD read = 0;
    if (ReadFile(to_handle(handle), buffer.data(), static_cast<DWORD>(buffer.size()), &read,
                 transfer.get()) == FALSE) {
        const DWORD code = GetLastError();
        if (code != ERROR_IO_PENDING) {
            detail::throw_win32(code, "hidpp: ReadFile " + endpoint.path);
        }
        read = detail::await(to_handle(handle), transfer, "hidpp: ReadFile " + endpoint.path,
                             to_ms(timeout));
    }
    buffer.resize(read);
    return buffer;
}

std::size_t write_feature_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                 std::span<const std::byte> report) {
    auto buffer = hidpp::detail::pad_report(report, endpoint.feature_length, "feature");

    if (HidD_SetFeature(to_handle(handle), buffer.data(), static_cast<ULONG>(buffer.size())) ==
        FALSE) {
        detail::throw_last_error("hidpp: HidD_SetFeature " + endpoint.path);
    }
    return buffer.size();
}

std::vector<std::byte> read_feature_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                           std::uint8_t report_id,
                                           std::chrono::milliseconds /*timeout*/) {
    if (endpoint.feature_length == 0) {
        throw_error(errc::no_feature_report, "hidpp: read_feature_report " + endpoint.path);
    }

    std::vector<std::byte> buffer(endpoint.feature_length);
    buffer[0] = static_cast<std::byte>(report_id);

    if (HidD_GetFeature(to_handle(handle), buffer.data(), static_cast<ULONG>(buffer.size())) ==
        FALSE) {
        detail::throw_last_error("hidpp: HidD_GetFeature " + endpoint.path);
    }
    return buffer;
}

std::vector<std::byte> report_descriptor(std::intptr_t handle, const hidpp::endpoint& endpoint) {
    (void)handle;
    // Windows keeps no accessible copy for most devices: the descriptor ioctl
    // is kernel only, and the registry value only exists when a driver or an
    // INF file overrode it. An empty vector means "not available".
    return detail::report_descriptor_from_registry(endpoint.path);
}

} // namespace hidpp::win
