// Linux endpoint operations on /dev/hidrawN: read/write for reports, ioctls for
// feature reports and the report descriptor, poll() for read timeouts.
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdint>
#include <string>

#include <fcntl.h>
#include <linux/hidraw.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "hidpp/platform/linux.hpp"

namespace hidpp::linux {

namespace {

int to_fd(std::intptr_t value) noexcept { return static_cast<int>(value); }

std::error_code make_error(int code) {
    switch (code) {
    case EACCES:
    case EPERM:
        return make_error_code(errc::access_denied);
    case ENOENT:
    case ENXIO:
        return make_error_code(errc::not_found);
    case ENODEV:
    case ESHUTDOWN:
        return make_error_code(errc::device_gone);
    case ETIMEDOUT:
    case EAGAIN:
        return make_error_code(errc::timeout);
    case EINTR:
        return make_error_code(errc::cancelled);
    case ENOTTY:
    case EINVAL:
        return make_error_code(errc::unsupported);
    default:
        return std::error_code(code, std::generic_category());
    }
}

[[noreturn]] void throw_errno(int code, std::string_view context) {
    throw error(make_error(code), context);
}

// Milliseconds to hand to poll(), -1 for "forever".
int poll_timeout(std::chrono::milliseconds timeout) noexcept {
    if (timeout.count() < 0) {
        return -1;
    }
    return static_cast<int>(std::min<std::int64_t>(timeout.count(), INT_MAX));
}

void wait_for_input(int fd, std::chrono::milliseconds timeout, std::string_view context) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        auto remaining = poll_timeout(timeout);
        if (timeout.count() >= 0) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
            remaining = poll_timeout(left);
        }

        pollfd descriptor{};
        descriptor.fd = fd;
        descriptor.events = POLLIN;

        const int ready = ::poll(&descriptor, 1, remaining);
        if (ready > 0) {
            if ((descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                throw_error(errc::device_gone, context);
            }
            return;
        }
        if (ready == 0) {
            throw_error(errc::timeout, context);
        }
        if (errno != EINTR) {
            throw_errno(errno, context);
        }
        if (timeout.count() >= 0 && std::chrono::steady_clock::now() >= deadline) {
            throw_error(errc::timeout, context);
        }
    }
}

} // namespace

std::intptr_t open(const hidpp::endpoint& endpoint, const hidpp::open_options& /*options*/) {
    // hidraw has no exclusive mode; the node is shared like any character
    // device. O_CLOEXEC keeps the descriptor out of child processes.
    int fd = ::open(endpoint.path.c_str(), O_RDWR | O_CLOEXEC);

    // A node the process may only read (for example a keyboard node with a
    // restrictive udev rule) is still useful for input reports.
    if (fd < 0 && errno == EACCES) {
        fd = ::open(endpoint.path.c_str(), O_RDONLY | O_CLOEXEC);
    }
    if (fd < 0) {
        throw_errno(errno, "hidpp: open " + endpoint.path);
    }
    return fd;
}

void close(std::intptr_t handle) noexcept {
    if (handle < 0) {
        return;
    }
    ::close(to_fd(handle));
}

std::size_t write_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                         std::span<const std::byte> report) {
    const auto buffer = hidpp::detail::pad_report(report, endpoint.output_length, "output");

    ssize_t written = 0;
    do {
        written = ::write(to_fd(handle), buffer.data(), buffer.size());
    } while (written < 0 && errno == EINTR);
    if (written < 0) {
        throw_errno(errno, "hidpp: write " + endpoint.path);
    }
    return static_cast<std::size_t>(written);
}

std::vector<std::byte> read_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                   std::chrono::milliseconds timeout) {
    if (endpoint.input_length == 0) {
        throw_error(errc::no_input_report, "hidpp: read_report " + endpoint.path);
    }

    const std::string context = "hidpp: read " + endpoint.path;
    wait_for_input(to_fd(handle), timeout, context);

    std::vector<std::byte> buffer(endpoint.input_length);
    ssize_t read = 0;
    do {
        read = ::read(to_fd(handle), buffer.data(), buffer.size());
    } while (read < 0 && errno == EINTR);
    if (read < 0) {
        throw_errno(errno, context);
    }
    buffer.resize(static_cast<std::size_t>(read));
    return buffer;
}

std::size_t write_feature_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                 std::span<const std::byte> report) {
    auto buffer = hidpp::detail::pad_report(report, endpoint.feature_length, "feature");

    if (::ioctl(to_fd(handle), HIDIOCSFEATURE(buffer.size()), buffer.data()) < 0) {
        throw_errno(errno, "hidpp: HIDIOCSFEATURE " + endpoint.path);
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

    if (::ioctl(to_fd(handle), HIDIOCGFEATURE(buffer.size()), buffer.data()) < 0) {
        throw_errno(errno, "hidpp: HIDIOCGFEATURE " + endpoint.path);
    }
    return buffer;
}

std::vector<std::byte> report_descriptor(std::intptr_t handle, const hidpp::endpoint& endpoint) {
    int size = 0;
    if (::ioctl(to_fd(handle), HIDIOCGRDESCSIZE, &size) < 0) {
        throw_errno(errno, "hidpp: HIDIOCGRDESCSIZE " + endpoint.path);
    }
    if (size <= 0) {
        return {};
    }

    hidraw_report_descriptor descriptor{};
    descriptor.size = static_cast<unsigned int>(size);
    if (::ioctl(to_fd(handle), HIDIOCGRDESC, &descriptor) < 0) {
        throw_errno(errno, "hidpp: HIDIOCGRDESC " + endpoint.path);
    }
    if (descriptor.size > HID_MAX_DESCRIPTOR_SIZE) {
        descriptor.size = HID_MAX_DESCRIPTOR_SIZE;
    }
    std::vector<std::byte> result(descriptor.size);
    for (std::size_t i = 0; i < result.size(); ++i) {
        result[i] = static_cast<std::byte>(descriptor.value[i]);
    }
    return result;
}

} // namespace hidpp::linux
