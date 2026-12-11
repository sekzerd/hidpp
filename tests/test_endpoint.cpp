#include "framework.hpp"
#include "hidpp/hidpp.hpp"

// Contract of the endpoint type without touching hardware: closed endpoints
// reject every report operation, a placeholder cannot be opened, and moving
// passes ownership on.
HIDPP_TEST_CASE(endpoint_default_is_closed) {
    hidpp::endpoint collection;

    HIDPP_CHECK(!collection.is_open());
    HIDPP_CHECK(!collection.has_input_report());
    HIDPP_CHECK(!collection.has_output_report());
    HIDPP_CHECK(!collection.has_feature_report());
    HIDPP_CHECK_EQ(collection.native_handle(), static_cast<std::intptr_t>(-1));
}

HIDPP_TEST_CASE(endpoint_closed_rejects_reports) {
    hidpp::endpoint collection;

    const std::byte report[] = {std::byte{0x01}};
    HIDPP_CHECK_THROWS_CODE(collection.write_report(report), hidpp::errc::not_open);
    HIDPP_CHECK_THROWS_CODE(collection.read_report(), hidpp::errc::not_open);
    HIDPP_CHECK_THROWS_CODE(collection.write_feature_report(report), hidpp::errc::not_open);
    HIDPP_CHECK_THROWS_CODE(collection.read_feature_report(), hidpp::errc::not_open);

    // Closing a closed endpoint is a no-op, never an error.
    collection.close();
    HIDPP_CHECK(!collection.is_open());
}

HIDPP_TEST_CASE(endpoint_without_path_cannot_be_opened) {
    hidpp::endpoint collection;
    HIDPP_CHECK_THROWS_CODE(collection.open(), hidpp::errc::invalid_argument);
}

HIDPP_TEST_CASE(endpoint_move_transfers_ownership) {
    hidpp::endpoint collection;
    collection.path = "\\\\?\\hid#vid_1234&pid_5678#test";

    hidpp::endpoint other(std::move(collection));
    HIDPP_CHECK_EQ(other.path, std::string("\\\\?\\hid#vid_1234&pid_5678#test"));
    // The moved-from endpoint is empty, so it can be destroyed and reassigned.
    HIDPP_CHECK(collection.path.empty());
    HIDPP_CHECK(!collection.is_open());

    hidpp::endpoint assigned;
    assigned = std::move(other);
    HIDPP_CHECK_EQ(assigned.path, std::string("\\\\?\\hid#vid_1234&pid_5678#test"));
    HIDPP_CHECK(other.path.empty());
}

HIDPP_TEST_CASE(endpoint_open_reports_errors_through_error_code) {
    hidpp::endpoint collection;
    std::error_code code;
    collection.open({}, code);

    HIDPP_CHECK(static_cast<bool>(code));
    HIDPP_CHECK(code == hidpp::errc::invalid_argument);
    HIDPP_CHECK(!collection.is_open());
}

HIDPP_TEST_CASE(device_helpers_pick_the_output_collection) {
    hidpp::device info;
    info.vendor_id = 0x1234;
    info.product_id = 0x5678;
    info.product = "Test Board";
    info.endpoints.resize(2);
    info.endpoints[0].path = "input-only";
    info.endpoints[0].input_length = 8;
    info.endpoints[1].path = "with-output";
    info.endpoints[1].input_length = 8;
    info.endpoints[1].output_length = 9;

    HIDPP_CHECK(info.has_output_report());
    HIDPP_CHECK(info.output_endpoint() != nullptr);
    HIDPP_CHECK_EQ(info.output_endpoint()->path, std::string("with-output"));
    HIDPP_CHECK_EQ(info.name(), std::string("1234:5678 Test Board"));

    info.endpoints[1].output_length = 0;
    HIDPP_CHECK(!info.has_output_report());
    HIDPP_CHECK(info.output_endpoint() == nullptr);
}
