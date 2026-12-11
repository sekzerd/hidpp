// Hardware tests: they run against whatever HID devices the machine has. They
// never write to a device unless HIDPP_TEST_VID/HIDPP_TEST_PID name one, so a
// plain test run cannot disturb a keyboard or a mouse.
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "framework.hpp"
#include "hidpp/hidpp.hpp"

namespace {

std::string env(const char* name) {
    const char* value = std::getenv(name);
    return value == nullptr ? std::string() : std::string(value);
}

bool has_env(const char* name) { return std::getenv(name) != nullptr; }

// Accepts "55 65", "55,65", "0x55 0x65" and "5565".
std::vector<std::byte> parse_hex(std::string text) {
    std::vector<std::byte> out;
    std::string cleaned;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '0' && i + 1 < text.size() && (text[i + 1] == 'x' || text[i + 1] == 'X')) {
            ++i;
            continue;
        }
        if (c == ',' || c == ' ' || c == '\t' || c == '\n') {
            continue;
        }
        cleaned.push_back(c);
    }
    if (cleaned.size() % 2 != 0) {
        throw hidpp_test::failure("odd number of hex digits");
    }
    for (std::size_t i = 0; i < cleaned.size(); i += 2) {
        const auto pair = cleaned.substr(i, 2);
        out.push_back(static_cast<std::byte>(std::stoul(pair, nullptr, 16)));
    }
    return out;
}

} // namespace

HIDPP_TEST_CASE(enumerate_returns_well_formed_devices) {
    std::error_code code;
    const std::vector<hidpp::device> devices = hidpp::enumerate(code);
    if (code) {
        throw hidpp_test::failure(std::string("enumerate failed: ") + code.message());
    }
    if (devices.empty()) {
        HIDPP_SKIP("no HID device present on this machine");
    }

    std::map<std::string, std::size_t> ids;
    for (const hidpp::device& entry : devices) {
        HIDPP_CHECK(!entry.endpoints.empty());
        HIDPP_CHECK(!entry.id.empty());
        ++ids[entry.id];

        for (const hidpp::endpoint& collection : entry.endpoints) {
            HIDPP_CHECK(!collection.path.empty());
            HIDPP_CHECK_EQ(collection.vendor_id, entry.vendor_id);
            HIDPP_CHECK_EQ(collection.product_id, entry.product_id);
            // A collection that reports nothing at all would be useless, but a
            // write-only or read-only one is normal.
            HIDPP_CHECK(collection.input_length != 0 || collection.output_length != 0 ||
                        collection.feature_length != 0);
            // Report lengths are bounded by the USB packet sizes in practice;
            // this catches a parser that walks off the descriptor.
            HIDPP_CHECK(collection.input_length < 4096);
            HIDPP_CHECK(collection.output_length < 4096);
            HIDPP_CHECK(collection.feature_length < 4096);
            HIDPP_CHECK(!collection.is_open());
        }
    }

    // The enumeration must not report one device twice.
    for (const auto& entry : ids) {
        HIDPP_CHECK_EQ(entry.second, static_cast<std::size_t>(1));
    }
}

HIDPP_TEST_CASE(backend_is_reported) {
    const std::string name(hidpp::backend);
    HIDPP_CHECK(!name.empty());
}

HIDPP_TEST_CASE(enumerate_agrees_with_find) {
    const std::vector<hidpp::device> devices = hidpp::enumerate();
    if (devices.empty()) {
        HIDPP_SKIP("no HID device present on this machine");
    }

    const hidpp::device& first = devices.front();
    const auto matched =
        hidpp::find(devices, first.vendor_id, first.product_id);
    HIDPP_CHECK(!matched.empty());
    for (const hidpp::device* entry : matched) {
        HIDPP_CHECK_EQ(entry->vendor_id, first.vendor_id);
        HIDPP_CHECK_EQ(entry->product_id, first.product_id);
    }
}

HIDPP_TEST_CASE(open_and_close_a_collection) {
    std::vector<hidpp::device> devices = hidpp::enumerate();
    if (devices.empty()) {
        HIDPP_SKIP("no HID device present on this machine");
    }

    // Only vendor defined collections are touched: opening a keyboard or mouse
    // collection is harmless, but a vendor collection is the kind of interface
    // this library exists for.
    hidpp::endpoint* candidate = nullptr;
    for (hidpp::device& entry : devices) {
        for (hidpp::endpoint& collection : entry.endpoints) {
            if (collection.usage_page >= hidpp::usage_page_vendor) {
                candidate = &collection;
                break;
            }
        }
        if (candidate != nullptr) {
            break;
        }
    }
    if (candidate == nullptr) {
        HIDPP_SKIP("no vendor defined HID collection present");
    }

    std::error_code code;
    candidate->open({}, code);
    if (code) {
        HIDPP_SKIP(std::string("cannot open the vendor collection: ") + code.message());
    }
    HIDPP_CHECK(candidate->is_open());
    HIDPP_CHECK(candidate->native_handle() != -1);

    // Opening twice is a programming error, and must be reported as such.
    HIDPP_CHECK_THROWS_CODE(candidate->open(), hidpp::errc::already_open);

    candidate->close();
    HIDPP_CHECK(!candidate->is_open());
    candidate->close();
    HIDPP_CHECK(!candidate->is_open());

    // The endpoint can be opened again after close().
    candidate->open({}, code);
    if (!code) {
        HIDPP_CHECK(candidate->is_open());
        candidate->close();
    }
}

HIDPP_TEST_CASE(write_report_to_the_device_named_by_the_environment) {
    if (!has_env("HIDPP_TEST_VID") || !has_env("HIDPP_TEST_PID")) {
        HIDPP_SKIP("set HIDPP_TEST_VID/HIDPP_TEST_PID to exercise a real write");
    }

    const auto vendor_id = static_cast<std::uint16_t>(std::stoul(env("HIDPP_TEST_VID"), nullptr, 0));
    const auto product_id =
        static_cast<std::uint16_t>(std::stoul(env("HIDPP_TEST_PID"), nullptr, 0));

    const auto payload = parse_hex(has_env("HIDPP_TEST_DATA") ? env("HIDPP_TEST_DATA") : "0");
    if (payload.empty()) {
        throw hidpp_test::failure("HIDPP_TEST_DATA is empty");
    }

    std::vector<hidpp::device> devices = hidpp::enumerate();
    const auto matched = hidpp::find(devices, vendor_id, product_id);
    if (matched.empty()) {
        HIDPP_SKIP("the device named by the environment is not present");
    }

    bool wrote = false;
    for (hidpp::device* entry : matched) {
        for (hidpp::endpoint& collection : entry->endpoints) {
            if (!collection.has_output_report()) {
                continue;
            }
            std::error_code code;
            collection.open({}, code);
            if (code) {
                continue;
            }
            try {
                const std::size_t written = collection.write_report(payload);
                HIDPP_CHECK(written == payload.size() ||
                            written == collection.output_length);
                wrote = true;
            } catch (const std::system_error& error) {
                collection.close();
                continue;
            }
            collection.close();
            break;
        }
        if (wrote) {
            break;
        }
    }
    HIDPP_CHECK(wrote);
}

HIDPP_TEST_CASE(read_feature_report_from_the_device_named_by_the_environment) {
    if (!has_env("HIDPP_TEST_VID") || !has_env("HIDPP_TEST_PID")) {
        HIDPP_SKIP("set HIDPP_TEST_VID/HIDPP_TEST_PID to exercise a real feature read");
    }

    const auto vendor_id = static_cast<std::uint16_t>(std::stoul(env("HIDPP_TEST_VID"), nullptr, 0));
    const auto product_id =
        static_cast<std::uint16_t>(std::stoul(env("HIDPP_TEST_PID"), nullptr, 0));
    const auto report_id =
        static_cast<std::uint8_t>(has_env("HIDPP_TEST_FEATURE_ID")
                                      ? std::stoul(env("HIDPP_TEST_FEATURE_ID"), nullptr, 0)
                                      : 0);

    std::vector<hidpp::device> devices = hidpp::enumerate();
    const auto matched = hidpp::find(devices, vendor_id, product_id);
    if (matched.empty()) {
        HIDPP_SKIP("the device named by the environment is not present");
    }

    bool read_one = false;
    for (hidpp::device* entry : matched) {
        for (hidpp::endpoint& collection : entry->endpoints) {
            if (!collection.has_feature_report()) {
                continue;
            }
            std::error_code code;
            collection.open({}, code);
            if (code) {
                continue;
            }
            try {
                const std::vector<std::byte> report = collection.read_feature_report(report_id);
                // The buffer always matches the declared feature report length
                // and starts with the report ID.
                HIDPP_CHECK_EQ(report.size(), static_cast<std::size_t>(collection.feature_length));
                HIDPP_CHECK_EQ(std::to_integer<unsigned>(report.front()),
                               static_cast<unsigned>(report_id));
                read_one = true;
            } catch (const std::system_error&) {
                collection.close();
                continue;
            }
            collection.close();
            if (read_one) {
                break;
            }
        }
        if (read_one) {
            break;
        }
    }
    HIDPP_CHECK(read_one);
}

HIDPP_TEST_CASE(report_descriptor_matches_the_os_report_lengths) {
    std::vector<hidpp::device> devices = hidpp::enumerate();
    if (devices.empty()) {
        HIDPP_SKIP("no HID device present on this machine");
    }

    // The parser in src/common/descriptor.cpp must agree with what the OS
    // says about the same descriptor, otherwise the Linux and macOS backends
    // (which rely on it) would report wrong lengths.
    std::size_t checked = 0;
    std::string mismatches;
    for (hidpp::device& entry : devices) {
        for (hidpp::endpoint& collection : entry.endpoints) {
            std::error_code code;
            collection.open({}, code);
            if (code) {
                continue;
            }
            try {
                const auto descriptor = collection.report_descriptor();
                if (descriptor.empty()) {
                    collection.close();
                    continue;
                }
                const auto layout = hidpp::parse_report_descriptor(descriptor);
                const std::uint16_t input = layout.max_length(hidpp::report_kind::input);
                const std::uint16_t output = layout.max_length(hidpp::report_kind::output);
                const std::uint16_t feature = layout.max_length(hidpp::report_kind::feature);
                ++checked;
                if (input != collection.input_length || output != collection.output_length ||
                    feature != collection.feature_length) {
                    mismatches += "\n  " + collection.path + ": os " +
                                  std::to_string(collection.input_length) + "/" +
                                  std::to_string(collection.output_length) + "/" +
                                  std::to_string(collection.feature_length) + ", parser " +
                                  std::to_string(input) + "/" + std::to_string(output) + "/" +
                                  std::to_string(feature);
                }
            } catch (const std::system_error&) {
                // A few collections do not answer the descriptor ioctl.
            }
            collection.close();
        }
    }

    if (checked == 0) {
        HIDPP_SKIP("no collection exposed its report descriptor");
    }
    if (!mismatches.empty()) {
        throw hidpp_test::failure("descriptor parser disagrees with the OS:" + mismatches);
    }
}

HIDPP_TEST_CASE(read_report_times_out_quickly) {
    std::vector<hidpp::device> devices = hidpp::enumerate();
    if (devices.empty()) {
        HIDPP_SKIP("no HID device present on this machine");
    }

    hidpp::endpoint* candidate = nullptr;
    for (hidpp::device& entry : devices) {
        for (hidpp::endpoint& collection : entry.endpoints) {
            if (collection.usage_page >= hidpp::usage_page_vendor &&
                collection.has_input_report() && collection.has_output_report()) {
                candidate = &collection;
                break;
            }
        }
        if (candidate != nullptr) {
            break;
        }
    }
    if (candidate == nullptr) {
        HIDPP_SKIP("no vendor defined collection with an input report");
    }

    std::error_code code;
    candidate->open({}, code);
    if (code) {
        HIDPP_SKIP(std::string("cannot open the vendor collection: ") + code.message());
    }

    // A device that never sends anything must still return, and the reported
    // reason must be the timeout, not a spurious failure.
    try {
        (void)candidate->read_report(std::chrono::milliseconds{50});
        // A report arriving within 50 ms is a pass too.
    } catch (const hidpp::error& error) {
        HIDPP_CHECK(error.code() == hidpp::errc::timeout);
    }
    candidate->close();
}
