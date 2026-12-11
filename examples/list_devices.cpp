// Lists every HID device with its collections: the C++ counterpart of the
// first step in the the reference Go package README.
#include <cstdio>

#include "hidpp/hidpp.hpp"

int main() {
    try {
        const std::vector<hidpp::device> devices = hidpp::enumerate();
        std::printf("backend: %s\n", std::string(hidpp::backend).c_str());
        std::printf("%zu HID device(s)\n\n", devices.size());

        for (const hidpp::device& entry : devices) {
            std::printf("%04X:%04X version %04X release %04X interface %d\n", entry.vendor_id,
                        entry.product_id, entry.version_number, entry.release_number,
                        entry.interface_number);
            std::printf("  product      : %s\n", entry.product.c_str());
            std::printf("  manufacturer : %s\n", entry.manufacturer.c_str());
            std::printf("  serial       : %s\n", entry.serial_number.c_str());
            for (const hidpp::endpoint& collection : entry.endpoints) {
                std::printf("  endpoint     : %s\n", collection.path.c_str());
                std::printf("                 usage page %04X usage %04X, in/out/feature = %u/%u/%u\n",
                            collection.usage_page, collection.usage, collection.input_length,
                            collection.output_length, collection.feature_length);
            }
            std::printf("\n");
        }
    } catch (const std::system_error& error) {
        std::fprintf(stderr, "error: %s\n", error.what());
        return 1;
    }
    return 0;
}
