// Port of the the reference Go package write_report example: find the device with the given
// vendor and product id, write one output report to the first collection that
// accepts it, then read the answer back.
//
//   hidpp_write_report --vid 0x1234 --pid 0x4321 --data "55 65 01"
//
// The first byte of --data is the report ID, exactly like in the reference Go package.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "hidpp/hidpp.hpp"

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::fprintf(stderr, "error: %s\n", message.c_str());
    std::exit(1);
}

std::uint16_t parse_u16(const std::string& text, const char* name) {
    try {
        const unsigned long value = std::stoul(text, nullptr, 0);
        if (value > 0xFFFF) {
            fail(std::string(name) + " must fit in 16 bits");
        }
        return static_cast<std::uint16_t>(value);
    } catch (const std::exception&) {
        fail(std::string("invalid ") + name + ": " + text);
    }
}

// Accepts "55 65", "55,65", "0x55 0x65" and "5565".
std::vector<std::byte> parse_hex(std::string text) {
    std::string cleaned;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '0' && i + 1 < text.size() && (text[i + 1] == 'x' || text[i + 1] == 'X')) {
            ++i;
            continue;
        }
        if (c == ',' || c == ' ' || c == '\t') {
            continue;
        }
        cleaned.push_back(c);
    }
    if (cleaned.empty()) {
        fail("no bytes in --data");
    }
    if (cleaned.size() % 2 != 0) {
        fail("odd number of hex digits in --data");
    }

    std::vector<std::byte> out;
    for (std::size_t i = 0; i < cleaned.size(); i += 2) {
        out.push_back(static_cast<std::byte>(std::stoul(cleaned.substr(i, 2), nullptr, 16)));
    }
    return out;
}

void print_hex(const char* label, const std::vector<std::byte>& data) {
    std::printf("%s", label);
    for (const std::byte value : data) {
        std::printf(" %02X", std::to_integer<unsigned>(value));
    }
    std::printf("\n");
}

} // namespace

int main(int argc, char** argv) {
    std::string vendor = "0x1234";
    std::string product = "0x4321";
    std::string data = "55 65 01";
    bool list_only = false;

    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if ((argument == "--vid" || argument == "-vid") && i + 1 < argc) {
            vendor = argv[++i];
        } else if ((argument == "--pid" || argument == "-pid") && i + 1 < argc) {
            product = argv[++i];
        } else if ((argument == "--data" || argument == "-data") && i + 1 < argc) {
            data = argv[++i];
        } else if (argument == "--list" || argument == "-list") {
            list_only = true;
        } else if (argument == "--help" || argument == "-h") {
            std::printf("usage: %s [--vid VENDOR] [--pid PRODUCT] [--data HEX] [--list]\n",
                        argv[0]);
            return 0;
        } else {
            fail("unknown argument: " + argument);
        }
    }

    const std::uint16_t vendor_id = parse_u16(vendor, "--vid");
    const std::uint16_t product_id = parse_u16(product, "--pid");
    const std::vector<std::byte> payload = parse_hex(data);

    try {
        std::vector<hidpp::device> devices = hidpp::enumerate();
        const auto matched = hidpp::find(devices, vendor_id, product_id);
        if (matched.empty()) {
            fail("no HID device " + vendor + ":" + product + " found (" +
                 std::to_string(devices.size()) + " HID devices scanned)");
        }

        for (const hidpp::device* entry : matched) {
            std::printf("%04X:%04X version %04X release %04X interface %d\n", entry->vendor_id,
                        entry->product_id, entry->version_number, entry->release_number,
                        entry->interface_number);
            std::printf("  product      : \"%s\"\n", entry->product.c_str());
            std::printf("  manufacturer : \"%s\"\n", entry->manufacturer.c_str());
            std::printf("  serial       : \"%s\"\n", entry->serial_number.c_str());
            for (const hidpp::endpoint& collection : entry->endpoints) {
                std::printf("  endpoint     : %s\n", collection.path.c_str());
                std::printf("                 usage page %04X usage %04X, in/out/feature = "
                            "%u/%u/%u\n",
                            collection.usage_page, collection.usage, collection.input_length,
                            collection.output_length, collection.feature_length);
            }
        }
        if (list_only) {
            return 0;
        }

        // Input only collections reject writes, so try every collection that
        // declares an output report until one accepts it.
        std::vector<std::string> skipped;
        for (hidpp::device* entry : matched) {
            for (hidpp::endpoint& collection : entry->endpoints) {
                if (!collection.has_output_report()) {
                    skipped.push_back(collection.path + ": no output report");
                    continue;
                }
                std::error_code code;
                collection.open({}, code);
                if (code) {
                    skipped.push_back(collection.path + ": " + code.message());
                    continue;
                }
                try {
                    const std::size_t written = collection.write_report(payload);
                    std::printf("data         :");
                    for (const std::byte value : payload) {
                        std::printf(" %02X", std::to_integer<unsigned>(value));
                    }
                    std::printf("\n");
                    std::printf("report       : %u bytes, written %zu, report ID 0x%02X\n",
                                collection.output_length, written,
                                std::to_integer<unsigned>(payload.front()));

                    if (collection.has_input_report()) {
                        std::this_thread::sleep_for(std::chrono::milliseconds{1});
                        const auto answer =
                            collection.read_report(std::chrono::milliseconds{2000});
                        print_hex("read data    :", answer);
                    }
                } catch (const std::system_error& error) {
                    collection.close();
                    skipped.push_back(collection.path + ": " + error.what());
                    continue;
                }
                collection.close();
                return 0;
            }
        }

        for (const std::string& reason : skipped) {
            std::fprintf(stderr, "skip         : %s\n", reason.c_str());
        }
        fail("no collection accepted the report");
    } catch (const std::system_error& error) {
        fail(error.what());
    }
}
