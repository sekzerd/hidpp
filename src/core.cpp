// Platform independent endpoint and device behaviour, plus the dispatch to the
// active backend. Everything here is a thin forwarder: all OS work lives in
// src/win, src/linux or src/darwin.
#include <new>
#include <utility>

#include "hidpp/hidpp.hpp"

namespace hidpp {

namespace {

constexpr std::intptr_t invalid_handle = -1;

// Zero padded uppercase hex, e.g. 0x00A4 -> "00A4". Avoids std::format so the
// library builds on toolchains whose standard library ships it late.
std::string hex4(std::uint16_t value) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string text(4, '0');
    for (int i = 3; i >= 0; --i) {
        text[static_cast<std::size_t>(i)] = digits[value & 0xF];
        value = static_cast<std::uint16_t>(value >> 4);
    }
    return text;
}

} // namespace

// ---------------------------------------------------------------------------
// endpoint
// ---------------------------------------------------------------------------

endpoint::~endpoint() {
    if (handle_ != invalid_handle) {
        platform::close(handle_);
    }
}

endpoint::endpoint(endpoint&& other) noexcept
    : path(std::move(other.path)), usage_page(other.usage_page), usage(other.usage),
      input_length(other.input_length), output_length(other.output_length),
      feature_length(other.feature_length), vendor_id(other.vendor_id),
      product_id(other.product_id), handle_(std::exchange(other.handle_, invalid_handle)) {}

endpoint& endpoint::operator=(endpoint&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    if (handle_ != invalid_handle) {
        platform::close(handle_);
    }
    path = std::move(other.path);
    usage_page = other.usage_page;
    usage = other.usage;
    input_length = other.input_length;
    output_length = other.output_length;
    feature_length = other.feature_length;
    vendor_id = other.vendor_id;
    product_id = other.product_id;
    handle_ = std::exchange(other.handle_, invalid_handle);
    return *this;
}

bool endpoint::is_open() const noexcept { return handle_ != invalid_handle; }

void endpoint::open(const open_options& options) {
    if (is_open()) {
        throw error(errc::already_open, "hidpp: open " + path);
    }
    if (path.empty()) {
        throw error(errc::invalid_argument, "hidpp: open: endpoint has no path");
    }
    handle_ = platform::open(*this, options);
}

void endpoint::open(const open_options& options, std::error_code& ec) noexcept {
    try {
        open(options);
        ec.clear();
    } catch (const std::system_error& e) {
        ec = e.code();
    } catch (const std::bad_alloc&) {
        ec = std::make_error_code(std::errc::not_enough_memory);
    } catch (...) {
        ec = make_error_code(errc::unsupported);
    }
}

void endpoint::close() noexcept {
    if (handle_ == invalid_handle) {
        return;
    }
    platform::close(handle_);
    handle_ = invalid_handle;
}

std::size_t endpoint::write_report(std::span<const std::byte> report) {
    if (!is_open()) {
        throw error(errc::not_open, "hidpp: write_report " + path);
    }
    return platform::write_report(handle_, *this, report);
}

std::vector<std::byte> endpoint::read_report(std::chrono::milliseconds timeout) {
    if (!is_open()) {
        throw error(errc::not_open, "hidpp: read_report " + path);
    }
    return platform::read_report(handle_, *this, timeout);
}

std::size_t endpoint::write_feature_report(std::span<const std::byte> report) {
    if (!is_open()) {
        throw error(errc::not_open, "hidpp: write_feature_report " + path);
    }
    return platform::write_feature_report(handle_, *this, report);
}

std::vector<std::byte> endpoint::read_feature_report(std::uint8_t report_id,
                                                     std::chrono::milliseconds timeout) {
    if (!is_open()) {
        throw error(errc::not_open, "hidpp: read_feature_report " + path);
    }
    return platform::read_feature_report(handle_, *this, report_id, timeout);
}

std::vector<std::byte> endpoint::report_descriptor() {
    if (!is_open()) {
        throw error(errc::not_open, "hidpp: report_descriptor " + path);
    }
    return platform::report_descriptor(handle_, *this);
}

// ---------------------------------------------------------------------------
// device
// ---------------------------------------------------------------------------

bool device::has_output_report() const noexcept { return output_endpoint() != nullptr; }

endpoint* device::output_endpoint() noexcept {
    for (endpoint& entry : endpoints) {
        if (entry.has_output_report()) {
            return &entry;
        }
    }
    return nullptr;
}

const endpoint* device::output_endpoint() const noexcept {
    for (const endpoint& entry : endpoints) {
        if (entry.has_output_report()) {
            return &entry;
        }
    }
    return nullptr;
}

std::string device::name() const {
    std::string text = hex4(vendor_id) + ":" + hex4(product_id);
    if (!product.empty()) {
        text += " ";
        text += product;
    }
    return text;
}

// ---------------------------------------------------------------------------
// Enumeration
// ---------------------------------------------------------------------------

std::vector<device> enumerate() { return platform::enumerate(); }

std::vector<device> enumerate(std::error_code& ec) noexcept {
    try {
        std::vector<device> devices = platform::enumerate();
        ec.clear();
        return devices;
    } catch (const std::system_error& e) {
        ec = e.code();
    } catch (const std::bad_alloc&) {
        ec = std::make_error_code(std::errc::not_enough_memory);
    } catch (...) {
        ec = make_error_code(errc::unsupported);
    }
    return {};
}

std::vector<device*> find(std::vector<device>& devices, std::uint16_t vendor_id,
                          std::uint16_t product_id) {
    std::vector<device*> matched;
    for (device& entry : devices) {
        if (entry.vendor_id == vendor_id && entry.product_id == product_id) {
            matched.push_back(&entry);
        }
    }
    return matched;
}

std::vector<const device*> find(const std::vector<device>& devices, std::uint16_t vendor_id,
                                std::uint16_t product_id) {
    std::vector<const device*> matched;
    for (const device& entry : devices) {
        if (entry.vendor_id == vendor_id && entry.product_id == product_id) {
            matched.push_back(&entry);
        }
    }
    return matched;
}

} // namespace hidpp
