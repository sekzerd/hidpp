// hidpp - HID report descriptor parsing.
//
// Windows hands the report lengths to callers through HidP_GetCaps; Linux
// hidraw and macOS IOKit do not, so the library parses the report descriptor
// itself. The parser is platform independent, it is also useful on its own:
// hidpp::parse_report_descriptor() reports the report IDs, their bit sizes and
// the top level (application) collections of a device.
#ifndef HIDPP_DESCRIPTOR_HPP
#define HIDPP_DESCRIPTOR_HPP

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <utility>
#include <vector>

#include "hidpp/core.hpp"

namespace hidpp {

enum class report_kind { input, output, feature };

// Bit sizes of one report, as declared by its Input/Output/Feature main items.
struct report_sizes {
    std::uint32_t input_bits = 0;
    std::uint32_t output_bits = 0;
    std::uint32_t feature_bits = 0;

    [[nodiscard]] std::uint32_t bits(report_kind kind) const noexcept;
};

// A top level collection: usage page and usage of an Application collection.
struct collection {
    std::uint16_t usage_page = 0;
    std::uint16_t usage = 0;

    friend bool operator==(const collection& a, const collection& b) noexcept {
        return a.usage_page == b.usage_page && a.usage == b.usage;
    }
};

// Result of parsing one HID report descriptor.
struct report_layout {
    // True when the descriptor declares any Report ID item. In that case every
    // report starts with its report ID byte and the lengths below count it.
    bool uses_report_ids = false;

    // Bit sizes per report ID, in declaration order. Report ID 0 is the only
    // key when the device does not use report IDs.
    std::map<std::uint8_t, report_sizes> reports;

    // Application collections, in declaration order.
    std::vector<collection> collections;

    // Length in bytes of the report with the given ID, the report ID byte
    // included when uses_report_ids is true. Zero when the descriptor declares
    // no such report.
    [[nodiscard]] std::uint16_t length(report_kind kind, std::uint8_t report_id = 0) const noexcept;
    // Largest length over all report IDs. This is what the platform backends
    // use as input_length/output_length/feature_length.
    [[nodiscard]] std::uint16_t max_length(report_kind kind) const noexcept;
    // Lowest report ID that declares a report of the given kind, 0 when none.
    [[nodiscard]] std::uint8_t first_report_id(report_kind kind) const noexcept;
    // Usage page of the first application collection, 0 when there is none.
    [[nodiscard]] std::uint16_t usage_page() const noexcept;
    // Usage of the first application collection, 0 when there is none.
    [[nodiscard]] std::uint16_t usage() const noexcept;
};

// Parses one HID report descriptor (the raw bytes the device reports for
// HID_DT_REPORT, not the USB HID descriptor around them). Throws hidpp::error
// with errc::malformed_descriptor when the descriptor is truncated or uses
// unknown item tags in a way that changes the layout.
report_layout parse_report_descriptor(std::span<const std::byte> descriptor);

} // namespace hidpp

#endif // HIDPP_DESCRIPTOR_HPP
