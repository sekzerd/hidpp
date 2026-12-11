// hidpp - a small, clean USB HID library for C++20.
//
// This header holds the platform independent API. It mirrors the shape of the
// the reference Go package package: enumerate() returns the present devices, every device
// carries the device level identity (vendor id, product id, string
// descriptors, interface number) plus a list of endpoints, and one endpoint
// stands for one top level collection (a HID interface path) with its report
// lengths and the report read/write operations.
//
// All operating system work lives in a platform namespace (hidpp::win,
// hidpp::linux, hidpp::darwin); this header only declares the shared types and
// forwards the endpoint operations to the active backend through the
// hidpp::platform alias. Include <hidpp/hidpp.hpp> instead of this header
// unless you know what you are doing.
#ifndef HIDPP_CORE_HPP
#define HIDPP_CORE_HPP

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace hidpp {

// ---------------------------------------------------------------------------
// Version
// ---------------------------------------------------------------------------

inline constexpr int version_major = 1;
inline constexpr int version_minor = 0;
inline constexpr int version_patch = 0;
inline constexpr std::string_view version_string = "1.0.0";

// ---------------------------------------------------------------------------
// Error handling
// ---------------------------------------------------------------------------

// Failure codes produced by the library itself. Operating system failures are
// reported with std::system_category() (Windows) or std::generic_category()
// (Linux/macOS) instead, so errc only names conditions the library decides on.
enum class errc : int {
    success = 0,
    not_open,             // the endpoint was not opened, or is already closed
    already_open,         // open() on an open endpoint
    open_failed,          // the OS refused to open the collection
    not_found,            // no matching device or interface is present
    access_denied,        // the collection is held by the OS or another client
    unsupported,          // the backend cannot do this at all
    device_gone,          // the device has been unplugged
    no_output_report,     // the collection declares no output report
    no_input_report,      // the collection declares no input report
    no_feature_report,    // the collection declares no feature report
    empty_report,         // a zero length report was passed in
    report_too_large,     // the report does not fit the collection's length
    timeout,              // the read ran out of time
    cancelled,            // the pending transfer was cancelled
    malformed_descriptor, // the HID report descriptor could not be parsed
    invalid_argument,     // a parameter is out of range
};

const std::error_category& error_category() noexcept;
std::error_code make_error_code(errc code) noexcept;
std::string_view to_string(errc code) noexcept;

// Thrown by every operation that can fail. code() carries either one of the
// errc values above or the operating system error, what() is
// "<context>: <message>" so it reads well in logs.
class error : public std::system_error {
public:
    error(std::error_code code, std::string_view context);
    explicit error(errc code, std::string_view context = {});

    [[nodiscard]] const char* what() const noexcept override;

private:
    std::string message_;
};

[[noreturn]] void throw_error(std::error_code code, std::string_view context);
[[noreturn]] void throw_error(errc code, std::string_view context = {});

// ---------------------------------------------------------------------------
// Common usages (HID usage tables, section 3)
// ---------------------------------------------------------------------------

inline constexpr std::uint16_t usage_page_generic_desktop = 0x01;
inline constexpr std::uint16_t usage_page_simulation = 0x02;
inline constexpr std::uint16_t usage_page_game = 0x05;
inline constexpr std::uint16_t usage_page_led = 0x08;
inline constexpr std::uint16_t usage_page_button = 0x09;
inline constexpr std::uint16_t usage_page_consumer = 0x0C;
inline constexpr std::uint16_t usage_page_vendor = 0xFF00;

inline constexpr std::uint16_t usage_pointer = 0x01;
inline constexpr std::uint16_t usage_mouse = 0x02;
inline constexpr std::uint16_t usage_keyboard = 0x06;
inline constexpr std::uint16_t usage_keypad = 0x07;

// Waits forever. Pass this to read_report/read_feature_report to block until
// the device answers, which is what a plain blocking read does.
inline constexpr std::chrono::milliseconds infinite_timeout{-1};

// ---------------------------------------------------------------------------
// Open options
// ---------------------------------------------------------------------------

struct open_options {
    // Ask for exclusive access to the collection. Windows: the collection is
    // opened with an empty share mode; macOS: kIOHIDOptionsTypeSeizeDevice.
    // Linux hidraw has no such concept and ignores the flag.
    bool exclusive = false;
};

// ---------------------------------------------------------------------------
// Endpoint: one top level collection of a device
// ---------------------------------------------------------------------------

// Every field mirrors the HIDDeviceEndpoint struct of the reference Go package. Report
// lengths are the sizes the operating system expects, in bytes, and include
// the leading report ID byte whenever the collection uses report IDs; this is
// why WriteReport/ReadReport take reports whose first byte is the report ID.
class endpoint {
public:
    endpoint() noexcept = default;
    ~endpoint();

    endpoint(endpoint&& other) noexcept;
    endpoint& operator=(endpoint&& other) noexcept;
    endpoint(const endpoint&) = delete;
    endpoint& operator=(const endpoint&) = delete;

    // Device interface path used to open the collection.
    std::string path;
    std::uint16_t usage_page = 0;
    std::uint16_t usage = 0;
    std::uint16_t input_length = 0;
    std::uint16_t output_length = 0;
    std::uint16_t feature_length = 0;
    // Repeated identity of the owning device, handy when a collection is kept
    // on its own.
    std::uint16_t vendor_id = 0;
    std::uint16_t product_id = 0;

    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] bool has_output_report() const noexcept { return output_length != 0; }
    [[nodiscard]] bool has_input_report() const noexcept { return input_length != 0; }
    [[nodiscard]] bool has_feature_report() const noexcept { return feature_length != 0; }

    // Opens the collection. Opening an already open endpoint throws
    // errc::already_open; collections held by the system (keyboards, mice) or
    // by another client fail with access_denied or a system error.
    void open(const open_options& options = {});
    // Never throws, reports the failure through ec.
    void open(const open_options& options, std::error_code& ec) noexcept;

    // Releases the handle. Closing a closed endpoint is a no-op, so it is
    // safe to call from a destructor, and open() may be called again after.
    void close() noexcept;

    // Writes one output report. report must start with the report ID (pass 0
    // for collections without report IDs) and is zero padded to
    // output_length, because the OS only accepts buffers of exactly that size.
    // Returns the number of bytes the OS reported as written.
    std::size_t write_report(std::span<const std::byte> report);

    // Reads one input report, blocking until the device sends one or timeout
    // expires. The returned vector starts with the report ID and is at most
    // input_length bytes long. With infinite_timeout the call blocks until a
    // report arrives; a finite timeout that expires throws errc::timeout.
    std::vector<std::byte> read_report(std::chrono::milliseconds timeout = infinite_timeout);

    // Writes one feature report. report must start with the report ID and is
    // zero padded to feature_length. Returns the number of bytes written.
    std::size_t write_feature_report(std::span<const std::byte> report);

    // Reads the feature report identified by report_id. The returned vector
    // starts with the report ID and is feature_length bytes long.
    std::vector<std::byte> read_feature_report(std::uint8_t report_id = 0,
                                               std::chrono::milliseconds timeout = infinite_timeout);

    // Raw HID report descriptor of the collection, which is what
    // parse_report_descriptor() consumes. Requires an open endpoint. Empty
    // when the OS does not expose the descriptor.
    std::vector<std::byte> report_descriptor();

    // Native handle (HANDLE, file descriptor or IOHIDDeviceRef cast to an
    // integer), -1 when closed. Provided for diagnostics and for interop with
    // OS APIs; the library owns it.
    [[nodiscard]] std::intptr_t native_handle() const noexcept { return handle_; }

private:
    std::intptr_t handle_ = -1;
};

// ---------------------------------------------------------------------------
// Device: one physical HID device (all of its top level collections)
// ---------------------------------------------------------------------------

struct device {
    std::uint16_t vendor_id = 0;
    std::uint16_t product_id = 0;

    // HID descriptor version (bcdHID). Backends that cannot read it fall back
    // to release_number.
    std::uint16_t version_number = 0;

    // String descriptors, empty when the device does not expose them. They are
    // shared by all collections of the device.
    std::string product;
    std::string manufacturer;
    std::string serial_number;

    // USB interface number (the mi_XX part of an interface path), -1 when the
    // device is not exposed per interface.
    int interface_number = -1;

    // Device release number (bcdDevice).
    std::uint16_t release_number = 0;

    // Stable key the backend uses to group the collections of one device. It
    // is not meant to be parsed; use it to compare devices across calls.
    std::string id;

    // One entry per top level collection, in enumeration order. Only
    // endpoints with output_length > 0 accept write_report().
    std::vector<endpoint> endpoints;

    [[nodiscard]] bool has_output_report() const noexcept;
    [[nodiscard]] endpoint* output_endpoint() noexcept;
    [[nodiscard]] const endpoint* output_endpoint() const noexcept;
    // "1234:4321 Product Name", or "1234:4321" without a product string.
    [[nodiscard]] std::string name() const;
};

// ---------------------------------------------------------------------------
// Enumeration
// ---------------------------------------------------------------------------

// Returns the present HID devices, one entry per physical device, including
// collections that cannot be opened (the system keeps keyboards and mice for
// itself): their metadata still comes from the driver, only open() fails.
//
// Throws hidpp::error on failure.
std::vector<device> enumerate();
// Same, but never throws: on failure the returned vector is empty and ec holds
// the reason.
std::vector<device> enumerate(std::error_code& ec) noexcept;

// Returns the devices with the given vendor and product id. The result points
// into the input vector (endpoints own OS handles and are therefore move only,
// copying a device would duplicate handles).
std::vector<device*> find(std::vector<device>& devices, std::uint16_t vendor_id,
                          std::uint16_t product_id);
std::vector<const device*> find(const std::vector<device>& devices, std::uint16_t vendor_id,
                                std::uint16_t product_id);

// ---------------------------------------------------------------------------
// Detail helpers (public so they can be unit tested, no stability promise)
// ---------------------------------------------------------------------------

namespace detail {

// Pads report with zeros to length, the buffer size the OS requires for one
// report of the given kind ("input", "output", "feature"). Throws
// errc::no_output_report / errc::empty_report / errc::report_too_large.
std::vector<std::byte> pad_report(std::span<const std::byte> report, std::uint16_t length,
                                  std::string_view kind);

} // namespace detail

} // namespace hidpp

// Lets errc be used directly as a std::error_code.
namespace std {
template <> struct is_error_code_enum<hidpp::errc> : true_type {};
} // namespace std

#endif // HIDPP_CORE_HPP
