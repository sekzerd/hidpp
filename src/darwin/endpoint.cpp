// darwin backend (macOS): endpoint operations on IOHIDDevice objects.
//
// Output and feature reports are synchronous. Input reports are not: IOKit
// delivers them to a run loop callback, so the first read_report() starts a
// private run loop thread that queues reports and wakes the waiting reader.
#include "internal.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "hidpp/platform/darwin.hpp"

namespace hidpp::darwin {

namespace {

struct handle_state {
    IOHIDDeviceRef device = nullptr;
    std::uint16_t input_length = 0;

    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::vector<std::byte>> reports;
    // An input report nobody reads must not grow the queue without bound.
    std::size_t capacity = 64;
    std::vector<std::uint8_t> input_buffer;

    std::thread thread;
    CFRunLoopRef run_loop = nullptr;
    CFRunLoopSourceRef stop_source = nullptr;
    bool reader_started = false;
    bool reader_ready = false;
};

handle_state* to_state(std::intptr_t handle) noexcept {
    return reinterpret_cast<handle_state*>(handle);
}

std::error_code make_error(IOReturn status) {
    switch (status) {
    case kIOReturnNotPermitted:
    case kIOReturnNotPrivileged:
    case kIOReturnExclusiveAccess:
        return make_error_code(errc::access_denied);
    case kIOReturnNoDevice:
    case kIOReturnNotAttached:
        return make_error_code(errc::not_found);
    case kIOReturnNotOpen:
    case kIOReturnOffline:
        return make_error_code(errc::device_gone);
    case kIOReturnUnsupported:
        return make_error_code(errc::unsupported);
    case kIOReturnBadArgument:
        return make_error_code(errc::invalid_argument);
    case kIOReturnTimeout:
        return make_error_code(errc::timeout);
    case kIOReturnAborted:
        return make_error_code(errc::cancelled);
    default:
        return std::error_code(static_cast<int>(status), std::generic_category());
    }
}

[[noreturn]] void throw_status(IOReturn status, std::string_view context) {
    throw error(make_error(status), context);
}

// The run loop callback: copies the report so the buffer the OS owns can be
// reused as soon as this returns.
void input_report_callback(void* context, IOReturn /*result*/, void* /*sender*/,
                           IOHIDReportType /*type*/, std::uint32_t report_id, std::uint8_t* report,
                           CFIndex length) {
    auto* state = static_cast<handle_state*>(context);
    if (state == nullptr || report == nullptr || length <= 0) {
        return;
    }

    // IOKit hands over the payload only; devices with report IDs expect the ID
    // as the first byte of the report, which is what the other backends return.
    const std::size_t prefix = report_id > 0 ? 1 : 0;
    std::vector<std::byte> copy(static_cast<std::size_t>(length) + prefix);
    if (prefix != 0) {
        copy[0] = static_cast<std::byte>(report_id);
    }
    std::memcpy(copy.data() + prefix, report, static_cast<std::size_t>(length));

    std::lock_guard<std::mutex> lock(state->mutex);
    if (state->reports.size() >= state->capacity) {
        state->reports.pop_front();
    }
    state->reports.push_back(std::move(copy));
    state->cv.notify_one();
}

void stop_source_performed(void* info) {
    auto* state = static_cast<handle_state*>(info);
    if (state != nullptr && state->run_loop != nullptr) {
        CFRunLoopStop(state->run_loop);
    }
}

void read_loop(handle_state* state) {
    CFRunLoopRef loop = CFRunLoopGetCurrent();
    CFRetain(loop);
    state->run_loop = loop;

    CFRunLoopAddSource(loop, state->stop_source, kCFRunLoopDefaultMode);
    IOHIDDeviceRegisterInputReportCallback(state->device, state->input_buffer.data(),
                                           static_cast<CFIndex>(state->input_buffer.size()),
                                           input_report_callback, state);
    IOHIDDeviceScheduleWithRunLoop(state->device, loop, kCFRunLoopDefaultMode);

    {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->reader_ready = true;
    }
    state->cv.notify_all();

    // Blocks until the stop source runs, which is the only way out.
    CFRunLoopRun();

    IOHIDDeviceUnscheduleFromRunLoop(state->device, loop, kCFRunLoopDefaultMode);
    CFRunLoopRemoveSource(loop, state->stop_source, kCFRunLoopDefaultMode);
    CFRelease(loop);
}

void start_reader(handle_state* state) {
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (state->reader_started) {
            return;
        }
        state->reader_started = true;
    }

    CFRunLoopSourceContext context{};
    context.info = state;
    context.perform = &stop_source_performed;
    state->stop_source = CFRunLoopSourceCreate(kCFAllocatorDefault, 0, &context);
    if (state->stop_source == nullptr) {
        throw_error(errc::unsupported, "hidpp: CFRunLoopSourceCreate failed");
    }

    state->input_buffer.assign(static_cast<std::size_t>(std::max<std::uint16_t>(state->input_length, 64)), 0);
    state->thread = std::thread(read_loop, state);

    std::unique_lock<std::mutex> lock(state->mutex);
    const bool ready = state->cv.wait_for(lock, std::chrono::seconds(5), [state] {
        return state->reader_ready;
    });
    lock.unlock();
    if (!ready) {
        throw_error(errc::unsupported, "hidpp: the input run loop did not start");
    }
}

void stop_reader(handle_state* state) noexcept {
    if (!state->reader_started) {
        return;
    }
    // Signalling the source works even before the loop runs: the signal is
    // remembered and delivered on the first iteration, which is why a reader
    // that has not reached CFRunLoopRun() yet cannot hang the join.
    if (state->stop_source != nullptr) {
        CFRunLoopSourceSignal(state->stop_source);
    }
    CFRunLoopRef loop = nullptr;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        loop = state->run_loop;
    }
    if (loop != nullptr) {
        CFRunLoopWakeUp(loop);
    }
    if (state->thread.joinable()) {
        state->thread.join();
    }
    if (state->stop_source != nullptr) {
        CFRelease(state->stop_source);
        state->stop_source = nullptr;
    }
}

} // namespace

std::intptr_t open(const hidpp::endpoint& endpoint, const hidpp::open_options& options) {
    std::uint64_t wanted = 0;
    try {
        wanted = std::stoull(endpoint.path);
    } catch (const std::exception&) {
        throw error(errc::invalid_argument, "hidpp: open: not an IOKit entry id: " + endpoint.path);
    }

    // The path is the registry entry id, so the device is looked up again
    // instead of keeping IOKit objects alive between enumerate() and open().
    std::vector<IOHIDDeviceRef> devices = detail::copy_devices();
    IOHIDDeviceRef match = nullptr;
    for (IOHIDDeviceRef device : devices) {
        if (match == nullptr && detail::registry_entry_id(device) == wanted) {
            match = device;
        } else {
            CFRelease(device);
        }
    }
    if (match == nullptr) {
        throw error(errc::not_found, "hidpp: open: device " + endpoint.path + " is gone");
    }

    const IOReturn status = IOHIDDeviceOpen(
        match, options.exclusive ? kIOHIDOptionsTypeSeizeDevice : kIOHIDOptionsTypeNone);
    if (status != kIOReturnSuccess) {
        CFRelease(match);
        throw_status(status, "hidpp: IOHIDDeviceOpen " + endpoint.path);
    }

    auto* state = new handle_state;
    state->device = match;
    state->input_length = endpoint.input_length;
    return reinterpret_cast<std::intptr_t>(state);
}

void close(std::intptr_t handle) noexcept {
    handle_state* state = to_state(handle);
    if (state == nullptr) {
        return;
    }
    stop_reader(state);
    IOHIDDeviceClose(state->device, kIOHIDOptionsTypeNone);
    CFRelease(state->device);
    delete state;
}

std::size_t write_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                         std::span<const std::byte> report) {
    handle_state* state = to_state(handle);
    const auto buffer = hidpp::detail::pad_report(report, endpoint.output_length, "output");

    // IOKit passes the report ID separately, so the buffer starts after the ID
    // byte the caller supplied.
    const IOReturn status = IOHIDDeviceSetReport(
        state->device, kIOHIDReportTypeOutput, std::to_integer<CFIndex>(buffer[0]),
        reinterpret_cast<const std::uint8_t*>(buffer.data()) + 1,
        static_cast<CFIndex>(buffer.size() - 1));
    if (status != kIOReturnSuccess) {
        throw_status(status, "hidpp: IOHIDDeviceSetReport " + endpoint.path);
    }
    return buffer.size();
}

std::vector<std::byte> read_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                   std::chrono::milliseconds timeout) {
    if (endpoint.input_length == 0) {
        throw_error(errc::no_input_report, "hidpp: read_report " + endpoint.path);
    }

    handle_state* state = to_state(handle);
    start_reader(state);

    std::unique_lock<std::mutex> lock(state->mutex);
    const auto available = [state] { return !state->reports.empty(); };

    const bool received = timeout.count() < 0
                              ? (state->cv.wait(lock, available), true)
                              : state->cv.wait_for(lock, timeout, available);
    if (!received) {
        throw_error(errc::timeout, "hidpp: read_report " + endpoint.path);
    }

    std::vector<std::byte> report = std::move(state->reports.front());
    state->reports.pop_front();
    return report;
}

std::size_t write_feature_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                 std::span<const std::byte> report) {
    handle_state* state = to_state(handle);
    const auto buffer = hidpp::detail::pad_report(report, endpoint.feature_length, "feature");

    const IOReturn status = IOHIDDeviceSetReport(
        state->device, kIOHIDReportTypeFeature, std::to_integer<CFIndex>(buffer[0]),
        reinterpret_cast<const std::uint8_t*>(buffer.data()) + 1,
        static_cast<CFIndex>(buffer.size() - 1));
    if (status != kIOReturnSuccess) {
        throw_status(status, "hidpp: IOHIDDeviceSetReport (feature) " + endpoint.path);
    }
    return buffer.size();
}

std::vector<std::byte> read_feature_report(std::intptr_t handle, const hidpp::endpoint& endpoint,
                                           std::uint8_t report_id,
                                           std::chrono::milliseconds /*timeout*/) {
    if (endpoint.feature_length == 0) {
        throw_error(errc::no_feature_report, "hidpp: read_feature_report " + endpoint.path);
    }

    handle_state* state = to_state(handle);

    // IOKit is not consistent about whether the ID returned by GetReport is part
    // of the buffer, so ask for the whole feature report and normalise.
    std::vector<std::uint8_t> scratch(endpoint.feature_length, 0);
    CFIndex length = static_cast<CFIndex>(scratch.size());
    const IOReturn status = IOHIDDeviceGetReport(state->device, kIOHIDReportTypeFeature, report_id,
                                                scratch.data(), &length);
    if (status != kIOReturnSuccess) {
        throw_status(status, "hidpp: IOHIDDeviceGetReport " + endpoint.path);
    }

    const bool includes_id = length == static_cast<CFIndex>(scratch.size()) &&
                             static_cast<std::uint8_t>(scratch[0]) == report_id;
    std::vector<std::byte> result;
    if (includes_id) {
        result.resize(scratch.size());
        for (std::size_t i = 0; i < scratch.size(); ++i) {
            result[i] = static_cast<std::byte>(scratch[i]);
        }
    } else {
        const std::size_t payload = std::min<std::size_t>(static_cast<std::size_t>(length),
                                                          scratch.size() - 1);
        result.resize(payload + 1);
        result[0] = static_cast<std::byte>(report_id);
        for (std::size_t i = 0; i < payload; ++i) {
            result[i + 1] = static_cast<std::byte>(scratch[i]);
        }
    }
    return result;
}

std::vector<std::byte> report_descriptor(std::intptr_t handle, const hidpp::endpoint& /*endpoint*/) {
    return detail::descriptor_property(to_state(handle)->device);
}

} // namespace hidpp::darwin
