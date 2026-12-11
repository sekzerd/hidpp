#include <string>
#include <vector>

#include "framework.hpp"
#include "hidpp/hidpp.hpp"

namespace {

std::vector<std::byte> bytes(std::initializer_list<unsigned> values) {
    std::vector<std::byte> out;
    for (unsigned value : values) {
        out.push_back(static_cast<std::byte>(value & 0xFF));
    }
    return out;
}

} // namespace

HIDPP_TEST_CASE(pad_report_fills_to_length) {
    const auto report = bytes({0x02, 0xAA});
    const auto padded = hidpp::detail::pad_report(report, 8, "output");

    HIDPP_CHECK_EQ(padded.size(), static_cast<std::size_t>(8));
    HIDPP_CHECK_EQ(std::to_integer<unsigned>(padded[0]), 0x02u);
    HIDPP_CHECK_EQ(std::to_integer<unsigned>(padded[1]), 0xAAu);
    HIDPP_CHECK_EQ(std::to_integer<unsigned>(padded[7]), 0x00u);
}

HIDPP_TEST_CASE(pad_report_keeps_exact_length) {
    const auto report = bytes({0x00, 0x01, 0x02, 0x03});
    const auto padded = hidpp::detail::pad_report(report, 4, "output");
    HIDPP_CHECK_EQ(padded.size(), report.size());
    HIDPP_CHECK(padded == report);
}

HIDPP_TEST_CASE(pad_report_rejects_empty) {
    HIDPP_CHECK_THROWS_CODE(hidpp::detail::pad_report({}, 8, "output"), hidpp::errc::empty_report);
}

HIDPP_TEST_CASE(pad_report_rejects_zero_length_endpoint) {
    const auto report = bytes({0x01});
    HIDPP_CHECK_THROWS_CODE(hidpp::detail::pad_report(report, 0, "output"),
                            hidpp::errc::no_output_report);
}

HIDPP_TEST_CASE(pad_report_rejects_oversized) {
    const auto report = bytes({0x01, 0x02, 0x03, 0x04, 0x05});
    HIDPP_CHECK_THROWS_CODE(hidpp::detail::pad_report(report, 4, "output"),
                            hidpp::errc::report_too_large);
}
