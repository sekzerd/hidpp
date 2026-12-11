#include <algorithm>
#include <cctype>
#include <limits>

#include "hidpp/core.hpp"
#include "internal.hpp"

namespace hidpp::win::detail {

std::string win32_message(DWORD code) {
    LPSTR buffer = nullptr;
    const DWORD length = FormatMessageA(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPSTR>(&buffer), 0, nullptr);

    std::string text;
    if (length != 0 && buffer != nullptr) {
        text.assign(buffer, length);
        while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ')) {
            text.pop_back();
        }
    }
    if (buffer != nullptr) {
        LocalFree(buffer);
    }
    if (text.empty()) {
        text = "Win32 error " + std::to_string(code);
    }
    return text;
}

std::error_code make_error(DWORD code) {
    // Only the conditions callers branch on get a portable code; everything
    // else keeps the Win32 value so it can be looked up.
    switch (code) {
    case ERROR_SUCCESS:
        return {};
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
        return make_error_code(errc::access_denied);
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_DEV_NOT_EXIST:
    case ERROR_INVALID_NAME:
        return make_error_code(errc::not_found);
    case ERROR_DEVICE_REMOVED:
    case ERROR_NO_SUCH_DEVICE:
        return make_error_code(errc::device_gone);
    case ERROR_OPERATION_ABORTED:
        return make_error_code(errc::cancelled);
    case ERROR_INVALID_HANDLE:
        return make_error_code(errc::not_open);
    case ERROR_TIMEOUT:
    case WAIT_TIMEOUT:
        return make_error_code(errc::timeout);
    case ERROR_NOT_SUPPORTED:
    case ERROR_INVALID_FUNCTION:
        return make_error_code(errc::unsupported);
    default:
        return std::error_code(static_cast<int>(code), std::system_category());
    }
}

void throw_win32(DWORD code, std::string_view context) {
    throw error(make_error(code), context);
}

void throw_last_error(std::string_view context) { throw_win32(GetLastError(), context); }

std::wstring widen(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

std::string narrow(std::wstring_view text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string utf8(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(), size,
                        nullptr, nullptr);
    return utf8;
}

int interface_number_from_path(std::string_view path) {
    auto lowered = std::string(path);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });

    const auto position = lowered.find("&mi_");
    if (position == std::string::npos || position + 6 > lowered.size()) {
        return -1;
    }
    const auto digits = lowered.substr(position + 4, 2);
    if (!std::isxdigit(static_cast<unsigned char>(digits[0])) ||
        !std::isxdigit(static_cast<unsigned char>(digits[1]))) {
        return -1;
    }
    return static_cast<int>(std::stoul(digits, nullptr, 16));
}

overlapped_transfer::overlapped_transfer() {
    // Manual reset: the reader waits for it once per transfer and resets it
    // explicitly, which keeps the sequence obvious.
    event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (event_ == nullptr) {
        throw_last_error("hidpp: CreateEvent");
    }
    overlapped_.hEvent = event_;
}

overlapped_transfer::~overlapped_transfer() {
    if (event_ != nullptr) {
        CloseHandle(event_);
    }
}

void overlapped_transfer::reset() noexcept {
    ResetEvent(event_);
    overlapped_.Internal = 0;
    overlapped_.InternalHigh = 0;
    overlapped_.Offset = 0;
    overlapped_.OffsetHigh = 0;
    overlapped_.Pointer = nullptr;
}

DWORD timeout_to_ms(std::int64_t milliseconds) {
    if (milliseconds < 0) {
        return INFINITE;
    }
    constexpr auto max_timeout = static_cast<std::int64_t>(std::numeric_limits<DWORD>::max() - 1);
    return static_cast<DWORD>(std::min(milliseconds, max_timeout));
}

DWORD await(HANDLE handle, overlapped_transfer& transfer, std::string_view context,
            std::int64_t timeout_ms) {
    const DWORD wait = WaitForSingleObject(transfer.event(), timeout_to_ms(timeout_ms));
    if (wait == WAIT_TIMEOUT) {
        // Ask the driver to drop the request, then reap it: the OVERLAPPED
        // block must not be released while the driver still owns it.
        CancelIoEx(handle, transfer.get());
        WaitForSingleObject(transfer.event(), INFINITE);
        DWORD ignored = 0;
        GetOverlappedResult(handle, transfer.get(), &ignored, FALSE);
        throw_error(errc::timeout, context);
    }
    if (wait != WAIT_OBJECT_0) {
        throw_last_error(context);
    }

    DWORD transferred = 0;
    if (GetOverlappedResult(handle, transfer.get(), &transferred, FALSE) == FALSE) {
        throw_last_error(context);
    }
    return transferred;
}

DWORD device_io_control(HANDLE handle, DWORD ioctl, void* in_buffer, DWORD in_size,
                        void* out_buffer, DWORD out_size, std::string_view context) {
    overlapped_transfer transfer;
    transfer.reset();

    DWORD returned = 0;
    if (DeviceIoControl(handle, ioctl, in_buffer, in_size, out_buffer, out_size, &returned,
                        transfer.get()) == FALSE) {
        const DWORD code = GetLastError();
        if (code != ERROR_IO_PENDING) {
            throw_win32(code, context);
        }
        returned = await(handle, transfer, context, -1);
    }
    return returned;
}

std::vector<std::byte> report_descriptor_from_registry(std::string_view device_path) {
    // \\?\hid#vid_373b&pid_1085&mi_01&col05#7&21d22251&0&0004#{guid}
    // becomes
    // HID\VID_373B&PID_1085&MI_01&COL05\7&21d22251&0&0004\Device Parameters
    // (registry keys are case insensitive).
    std::string path(device_path);
    if (path.rfind("\\\\?\\", 0) == 0) {
        path.erase(0, 4);
    }
    const auto guid = path.find("#{");
    if (guid != std::string::npos) {
        path.erase(guid);
    }
    for (char& value : path) {
        if (value == '#') {
            value = '\\';
        }
    }
    if (path.empty()) {
        return {};
    }

    const std::wstring key =
        L"SYSTEM\\CurrentControlSet\\Enum\\" + widen(path) + L"\\Device Parameters";

    HKEY handle = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key.c_str(), 0, KEY_READ, &handle) != ERROR_SUCCESS) {
        return {};
    }

    std::vector<std::byte> descriptor;
    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExW(handle, L"Report Descriptor", nullptr, &type, nullptr, &size) ==
            ERROR_SUCCESS &&
        type == REG_BINARY && size > 0) {
        descriptor.resize(size);
        if (RegQueryValueExW(handle, L"Report Descriptor", nullptr, &type,
                             reinterpret_cast<LPBYTE>(descriptor.data()), &size) != ERROR_SUCCESS) {
            descriptor.clear();
        } else {
            descriptor.resize(size);
        }
    }

    RegCloseKey(handle);
    return descriptor;
}

} // namespace hidpp::win::detail
