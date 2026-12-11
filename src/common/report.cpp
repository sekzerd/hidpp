#include <algorithm>
#include <string>

#include "hidpp/core.hpp"

namespace hidpp::detail {

std::vector<std::byte> pad_report(std::span<const std::byte> report, std::uint16_t length,
                                  std::string_view kind) {
    std::string context = "hidpp: " + std::string(kind) + " report";

    if (length == 0) {
        throw_error(errc::no_output_report, context);
    }
    if (report.empty()) {
        throw_error(errc::empty_report, context);
    }
    if (report.size() > length) {
        throw error(errc::report_too_large,
                    context + ": " + std::to_string(report.size()) +
                        " bytes passed in, the endpoint accepts " + std::to_string(length));
    }

    // The OS rejects buffers that are not exactly the report length, so the
    // caller only supplies the bytes it cares about.
    std::vector<std::byte> buffer(length, std::byte{0});
    std::copy(report.begin(), report.end(), buffer.begin());
    return buffer;
}

} // namespace hidpp::detail
