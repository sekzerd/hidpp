#include <initializer_list>
#include <vector>

#include "framework.hpp"
#include "hidpp/descriptor.hpp"
#include "hidpp/hidpp.hpp"

namespace {

using hidpp::report_kind;

std::vector<std::byte> bytes(std::initializer_list<unsigned> values) {
    std::vector<std::byte> out;
    out.reserve(values.size());
    for (unsigned value : values) {
        out.push_back(static_cast<std::byte>(value & 0xFF));
    }
    return out;
}

// The boot keyboard descriptor every BIOS understands: one 8 byte input
// report, one 1 byte output report, no report IDs.
const std::vector<std::byte> boot_keyboard = bytes({
    0x05, 0x01,       // Usage Page (Generic Desktop)
    0x09, 0x06,       // Usage (Keyboard)
    0xA1, 0x01,       // Collection (Application)
    0x05, 0x07,       //   Usage Page (Key Codes)
    0x19, 0xE0,       //   Usage Minimum (224)
    0x29, 0xE7,       //   Usage Maximum (231)
    0x15, 0x00,       //   Logical Minimum (0)
    0x25, 0x01,       //   Logical Maximum (1)
    0x75, 0x01,       //   Report Size (1)
    0x95, 0x08,       //   Report Count (8)
    0x81, 0x02,       //   Input (Data, Variable, Absolute)
    0x95, 0x01,       //   Report Count (1)
    0x75, 0x08,       //   Report Size (8)
    0x81, 0x01,       //   Input (Constant)
    0x95, 0x05,       //   Report Count (5)
    0x75, 0x01,       //   Report Size (1)
    0x05, 0x08,       //   Usage Page (LEDs)
    0x19, 0x01,       //   Usage Minimum (1)
    0x29, 0x05,       //   Usage Maximum (5)
    0x91, 0x02,       //   Output (Data, Variable, Absolute)
    0x95, 0x01,       //   Report Count (1)
    0x75, 0x03,       //   Report Size (3)
    0x91, 0x01,       //   Output (Constant)
    0x95, 0x06,       //   Report Count (6)
    0x75, 0x08,       //   Report Size (8)
    0x15, 0x00,       //   Logical Minimum (0)
    0x25, 0x65,       //   Logical Maximum (101)
    0x05, 0x07,       //   Usage Page (Key Codes)
    0x19, 0x00,       //   Usage Minimum (0)
    0x29, 0x65,       //   Usage Maximum (101)
    0x81, 0x00,       //   Input (Data, Array)
    0xC0,             // End Collection
});

// A vendor collection with three report IDs: input 1, output 2, feature 3.
const std::vector<std::byte> vendor_reports = bytes({
    0x06, 0x00, 0xFF, // Usage Page (Vendor Defined 0xFF00)
    0x09, 0x01,       // Usage (1)
    0xA1, 0x01,       // Collection (Application)
    0x85, 0x01,       //   Report ID (1)
    0x09, 0x02,       //   Usage (2)
    0x15, 0x00,       //   Logical Minimum (0)
    0x26, 0xFF, 0x00, //   Logical Maximum (255)
    0x75, 0x08,       //   Report Size (8)
    0x95, 0x08,       //   Report Count (8)
    0x81, 0x02,       //   Input (Data, Variable, Absolute)
    0x85, 0x02,       //   Report ID (2)
    0x09, 0x03,       //   Usage (3)
    0x75, 0x08,       //   Report Size (8)
    0x95, 0x04,       //   Report Count (4)
    0x91, 0x02,       //   Output (Data, Variable, Absolute)
    0x85, 0x03,       //   Report ID (3)
    0x09, 0x04,       //   Usage (4)
    0x75, 0x08,       //   Report Size (8)
    0x95, 0x05,       //   Report Count (5)
    0xB1, 0x02,       //   Feature (Data, Variable, Absolute)
    0xC0,             // End Collection
});

} // namespace

HIDPP_TEST_CASE(descriptor_boot_keyboard) {
    const auto layout = hidpp::parse_report_descriptor(boot_keyboard);

    HIDPP_CHECK(!layout.uses_report_ids);
    HIDPP_CHECK_EQ(layout.collections.size(), static_cast<std::size_t>(1));
    HIDPP_CHECK_EQ(layout.usage_page(), hidpp::usage_page_generic_desktop);
    HIDPP_CHECK_EQ(layout.usage(), hidpp::usage_keyboard);
    HIDPP_CHECK_EQ(layout.length(report_kind::input), static_cast<std::uint16_t>(8));
    HIDPP_CHECK_EQ(layout.length(report_kind::output), static_cast<std::uint16_t>(1));
    HIDPP_CHECK_EQ(layout.length(report_kind::feature), static_cast<std::uint16_t>(0));
    HIDPP_CHECK_EQ(layout.first_report_id(report_kind::input), static_cast<std::uint8_t>(0));
}

HIDPP_TEST_CASE(descriptor_report_ids) {
    const auto layout = hidpp::parse_report_descriptor(vendor_reports);

    HIDPP_CHECK(layout.uses_report_ids);
    HIDPP_CHECK_EQ(layout.usage_page(), hidpp::usage_page_vendor);
    HIDPP_CHECK_EQ(layout.usage(), static_cast<std::uint16_t>(0x01));
    HIDPP_CHECK_EQ(layout.reports.size(), static_cast<std::size_t>(3));

    // Every length includes the report ID byte.
    HIDPP_CHECK_EQ(layout.length(report_kind::input, 1), static_cast<std::uint16_t>(9));
    HIDPP_CHECK_EQ(layout.length(report_kind::output, 2), static_cast<std::uint16_t>(5));
    HIDPP_CHECK_EQ(layout.length(report_kind::feature, 3), static_cast<std::uint16_t>(6));

    // Report 1 declares no output report, report 2 no input report.
    HIDPP_CHECK_EQ(layout.length(report_kind::output, 1), static_cast<std::uint16_t>(0));
    HIDPP_CHECK_EQ(layout.length(report_kind::input, 2), static_cast<std::uint16_t>(0));

    HIDPP_CHECK_EQ(layout.max_length(report_kind::input), static_cast<std::uint16_t>(9));
    HIDPP_CHECK_EQ(layout.max_length(report_kind::output), static_cast<std::uint16_t>(5));
    HIDPP_CHECK_EQ(layout.max_length(report_kind::feature), static_cast<std::uint16_t>(6));

    HIDPP_CHECK_EQ(layout.first_report_id(report_kind::input), static_cast<std::uint8_t>(1));
    HIDPP_CHECK_EQ(layout.first_report_id(report_kind::output), static_cast<std::uint8_t>(2));
    HIDPP_CHECK_EQ(layout.first_report_id(report_kind::feature), static_cast<std::uint8_t>(3));
}

HIDPP_TEST_CASE(descriptor_push_pop_restores_report_id) {
    // Report ID 5 declared inside a Push/Pop pair must not leak out of it.
    const auto layout = hidpp::parse_report_descriptor(bytes({
        0x06, 0x00, 0xFF, // Usage Page (Vendor)
        0x09, 0x01,       // Usage (1)
        0xA1, 0x01,       // Collection (Application)
        0xA4,             //   Push
        0x85, 0x05,       //     Report ID (5)
        0x75, 0x08,       //     Report Size (8)
        0x95, 0x02,       //     Report Count (2)
        0x81, 0x02,       //     Input
        0xB4,             //   Pop
        0x75, 0x08,       //   Report Size (8)
        0x95, 0x03,       //   Report Count (3)
        0x81, 0x02,       //   Input
        0xC0,             // End Collection
    }));

    // The report inside the Push/Pop pair belongs to report ID 5; the report
    // after the Pop goes back to the default ID. Both lengths include the
    // report ID byte, because the descriptor uses report IDs.
    HIDPP_CHECK_EQ(layout.length(report_kind::input, 5), static_cast<std::uint16_t>(3));
    HIDPP_CHECK_EQ(layout.length(report_kind::input, 0), static_cast<std::uint16_t>(4));
}

HIDPP_TEST_CASE(descriptor_nested_collections_are_reported) {
    const auto layout = hidpp::parse_report_descriptor(bytes({
        0x05, 0x0C, // Usage Page (Consumer)
        0x09, 0x01, // Usage (Consumer Control)
        0xA1, 0x01, // Collection (Application)
        0x85, 0x01, //   Report ID (1)
        0x15, 0x00, //   Logical Minimum (0)
        0x26, 0xFF, 0x03, // Logical Maximum (1023)
        0x19, 0x00, //   Usage Minimum (0)
        0x2A, 0xFF, 0x03, // Usage Maximum (1023)
        0x75, 0x10, //   Report Size (16)
        0x95, 0x01, //   Report Count (1)
        0x81, 0x00, //   Input (Data, Array)
        0xC0,       // End Collection
    }));

    HIDPP_CHECK_EQ(layout.collections.size(), static_cast<std::size_t>(1));
    HIDPP_CHECK_EQ(layout.collections.front().usage_page, hidpp::usage_page_consumer);
    HIDPP_CHECK_EQ(layout.length(report_kind::input, 1), static_cast<std::uint16_t>(3));
}

HIDPP_TEST_CASE(descriptor_skips_long_items_and_reads_extended_usages) {
    const auto layout = hidpp::parse_report_descriptor(bytes({
        0xFE, 0x02, 0x0F, 0xAA, 0xBB, // long item: skipped
        0x06, 0x01, 0x00,             // Usage Page (Generic Desktop)
        0x0B, 0x06, 0x00, 0x01, 0x00, // Usage (extended: page 1, usage 6 = Keyboard)
        0xA1, 0x01,                   // Collection (Application)
        0x85, 0x01,                   //   Report ID (1)
        0x19, 0x00,                   //   Usage Minimum (0)
        0x29, 0xFF,                   //   Usage Maximum (255)
        0x16, 0x00, 0x00,             //   Logical Minimum (0)
        0x26, 0xFF, 0x00,             //   Logical Maximum (255)
        0x75, 0x08,                   //   Report Size (8)
        0x95, 0x02,                   //   Report Count (2)
        0x81, 0x00,                   //   Input (Data, Array)
        0xC0,                         // End Collection
    }));

    HIDPP_CHECK_EQ(layout.collections.size(), static_cast<std::size_t>(1));
    HIDPP_CHECK_EQ(layout.usage_page(), hidpp::usage_page_generic_desktop);
    HIDPP_CHECK_EQ(layout.usage(), hidpp::usage_keyboard);
    HIDPP_CHECK_EQ(layout.length(report_kind::input, 1), static_cast<std::uint16_t>(3));
}

HIDPP_TEST_CASE(descriptor_lists_every_application_collection) {
    const auto layout = hidpp::parse_report_descriptor(bytes({
        0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, // Collection (Mouse)
        0x85, 0x01, 0x75, 0x08, 0x95, 0x03, 0x81, 0x02, // Input, report ID 1, 3 bytes
        0xC0,                               // End Collection
        0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, // Collection (Consumer Control)
        0x85, 0x02, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00, // Input, report ID 2, 2 bytes
        0xC0,                               // End Collection
    }));

    HIDPP_CHECK_EQ(layout.collections.size(), static_cast<std::size_t>(2));
    HIDPP_CHECK_EQ(layout.collections[0].usage_page, hidpp::usage_page_generic_desktop);
    HIDPP_CHECK_EQ(layout.collections[0].usage, hidpp::usage_mouse);
    HIDPP_CHECK_EQ(layout.collections[1].usage_page, hidpp::usage_page_consumer);
    HIDPP_CHECK_EQ(layout.max_length(report_kind::input), static_cast<std::uint16_t>(4));
}

HIDPP_TEST_CASE(descriptor_rejects_truncated_item) {
    HIDPP_CHECK_THROWS_CODE(hidpp::parse_report_descriptor(bytes({0x05})),
                            hidpp::errc::malformed_descriptor);
    HIDPP_CHECK_THROWS_CODE(hidpp::parse_report_descriptor(bytes({0x26, 0xFF})),
                            hidpp::errc::malformed_descriptor);
}

HIDPP_TEST_CASE(descriptor_rejects_unbalanced_collections) {
    HIDPP_CHECK_THROWS_CODE(hidpp::parse_report_descriptor(bytes({0xC0})),
                            hidpp::errc::malformed_descriptor);
    HIDPP_CHECK_THROWS_CODE(hidpp::parse_report_descriptor(bytes({0x05, 0x01, 0x09, 0x06, 0xA1, 0x01})),
                            hidpp::errc::malformed_descriptor);
}

HIDPP_TEST_CASE(descriptor_empty_is_empty_layout) {
    const auto layout = hidpp::parse_report_descriptor({});
    HIDPP_CHECK(layout.collections.empty());
    HIDPP_CHECK_EQ(layout.max_length(report_kind::input), static_cast<std::uint16_t>(0));
}
