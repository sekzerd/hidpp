#include <string>

#include "hidpp/core.hpp"

namespace hidpp {

namespace {

class category_impl final : public std::error_category {
public:
    [[nodiscard]] const char* name() const noexcept override { return "hidpp"; }

    [[nodiscard]] std::string message(int value) const override {
        return std::string(to_string(static_cast<errc>(value)));
    }
};

} // namespace

const std::error_category& error_category() noexcept {
    static const category_impl instance;
    return instance;
}

std::error_code make_error_code(errc code) noexcept {
    return std::error_code(static_cast<int>(code), error_category());
}

std::string_view to_string(errc code) noexcept {
    switch (code) {
    case errc::success:
        return "success";
    case errc::not_open:
        return "endpoint is not open";
    case errc::already_open:
        return "endpoint is already open";
    case errc::open_failed:
        return "open failed";
    case errc::not_found:
        return "device not found";
    case errc::access_denied:
        return "access denied, the collection is held by the system or another client";
    case errc::unsupported:
        return "operation is not supported by this backend";
    case errc::device_gone:
        return "the device has been removed";
    case errc::no_output_report:
        return "endpoint has no output report";
    case errc::no_input_report:
        return "endpoint has no input report";
    case errc::no_feature_report:
        return "endpoint has no feature report";
    case errc::empty_report:
        return "report is empty";
    case errc::report_too_large:
        return "report does not fit the endpoint's report length";
    case errc::timeout:
        return "timed out waiting for the device";
    case errc::cancelled:
        return "the transfer was cancelled";
    case errc::malformed_descriptor:
        return "malformed HID report descriptor";
    case errc::invalid_argument:
        return "invalid argument";
    }
    return "unknown hidpp error";
}

error::error(std::error_code code, std::string_view context)
    : std::system_error(code),
      message_(context.empty() ? code.message()
                               : std::string(context) + ": " + code.message()) {}

error::error(errc code, std::string_view context)
    : error(make_error_code(code), context) {}

const char* error::what() const noexcept { return message_.c_str(); }

void throw_error(std::error_code code, std::string_view context) {
    throw error(code, context);
}

void throw_error(errc code, std::string_view context) {
    throw error(code, context);
}

} // namespace hidpp
