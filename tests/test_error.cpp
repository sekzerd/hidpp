#include <string>
#include <system_error>

#include "framework.hpp"
#include "hidpp/hidpp.hpp"

HIDPP_TEST_CASE(error_code_category_is_registered) {
    const std::error_code code = hidpp::make_error_code(hidpp::errc::timeout);
    HIDPP_CHECK_EQ(std::string(code.category().name()), std::string("hidpp"));
    HIDPP_CHECK(!code.message().empty());
}

HIDPP_TEST_CASE(error_code_messages_are_distinct) {
    HIDPP_CHECK(std::string(hidpp::to_string(hidpp::errc::not_open)) !=
                std::string(hidpp::to_string(hidpp::errc::timeout)));
    HIDPP_CHECK_EQ(std::string(hidpp::to_string(hidpp::errc::success)), std::string("success"));
}

// errc must be usable where a std::error_code is expected, which is what the
// std::is_error_code_enum specialization is for.
HIDPP_TEST_CASE(errc_converts_implicitly) {
    const std::error_code code = hidpp::errc::access_denied;
    HIDPP_CHECK(code == hidpp::make_error_code(hidpp::errc::access_denied));
    HIDPP_CHECK(code != hidpp::errc::not_found);
}

HIDPP_TEST_CASE(error_what_contains_context_and_message) {
    try {
        hidpp::throw_error(hidpp::errc::device_gone, "hidpp: ReadFile");
        HIDPP_CHECK(false);
    } catch (const hidpp::error& error) {
        const std::string text = error.what();
        HIDPP_CHECK(text.find("hidpp: ReadFile") != std::string::npos);
        HIDPP_CHECK(text.find(std::string(hidpp::to_string(hidpp::errc::device_gone))) !=
                    std::string::npos);
        HIDPP_CHECK(error.code() == hidpp::errc::device_gone);
    }
}

HIDPP_TEST_CASE(error_without_context_is_just_the_message) {
    const hidpp::error error(hidpp::errc::timeout);
    HIDPP_CHECK_EQ(std::string(error.what()),
                   std::string(hidpp::to_string(hidpp::errc::timeout)));
}

HIDPP_TEST_CASE(error_keeps_os_code) {
    const hidpp::error error(std::make_error_code(std::errc::permission_denied), "hidpp: open");
    HIDPP_CHECK(error.code().category() == std::generic_category());
    HIDPP_CHECK(std::string(error.what()).find("hidpp: open") != std::string::npos);
}
