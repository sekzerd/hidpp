#include <algorithm>
#include <limits>

#include "hidpp/descriptor.hpp"

// Parses the HID report descriptor item stream (HID 1.11 section 6.2.2). The
// parser only needs the information the backends consume: which report IDs
// exist, how many bits each report type uses per ID, and the application
// collections. Everything else (usages, logical ranges, units) is tracked just
// far enough to keep the state machine correct.
namespace hidpp {

namespace {

enum item_type : std::uint8_t { main = 0, global = 1, local = 2 };

enum main_tag : std::uint8_t {
    tag_input = 0x8,
    tag_output = 0x9,
    tag_collection = 0xA,
    tag_feature = 0xB,
    tag_end_collection = 0xC,
};

enum global_tag : std::uint8_t {
    tag_usage_page = 0x0,
    tag_logical_minimum = 0x1,
    tag_logical_maximum = 0x2,
    tag_report_size = 0x7,
    tag_report_id = 0x8,
    tag_report_count = 0x9,
    tag_push = 0xA,
    tag_pop = 0xB,
};

enum local_tag : std::uint8_t { tag_usage = 0x0 };

enum collection_type : std::uint8_t { collection_application = 0x01 };

struct global_state {
    std::uint32_t usage_page = 0;
    std::uint32_t report_size = 0;
    std::uint32_t report_count = 0;
    std::uint8_t report_id = 0;
};

std::uint32_t read_unsigned(std::span<const std::byte> data) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < data.size(); ++i) {
        value |= static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data[i])) << (8 * i);
    }
    return value;
}

// Clamps to 16 bits: the report lengths handed out are uint16_t, and a
// descriptor claiming more than 65535 bytes per report is broken.
std::uint32_t saturate_bits(std::uint64_t bits) {
    constexpr std::uint64_t limit = std::numeric_limits<std::uint32_t>::max();
    return static_cast<std::uint32_t>(bits < limit ? bits : limit);
}

} // namespace

std::uint32_t report_sizes::bits(report_kind kind) const noexcept {
    switch (kind) {
    case report_kind::input:
        return input_bits;
    case report_kind::output:
        return output_bits;
    case report_kind::feature:
        return feature_bits;
    }
    return 0;
}

std::uint16_t report_layout::length(report_kind kind, std::uint8_t report_id) const noexcept {
    const auto it = reports.find(report_id);
    if (it == reports.end()) {
        return 0;
    }
    const std::uint32_t bits = it->second.bits(kind);
    if (bits == 0) {
        return 0;
    }
    // The report ID byte is part of every transfer once the descriptor uses
    // report IDs, which is what Windows reports through HidP_GetCaps.
    const std::uint64_t bytes = (bits + 7u) / 8u + (uses_report_ids ? 1u : 0u);
    return static_cast<std::uint16_t>(std::min<std::uint64_t>(bytes, 0xFFFFu));
}

std::uint16_t report_layout::max_length(report_kind kind) const noexcept {
    std::uint16_t result = 0;
    for (const auto& entry : reports) {
        result = std::max(result, length(kind, entry.first));
    }
    return result;
}

std::uint8_t report_layout::first_report_id(report_kind kind) const noexcept {
    for (const auto& entry : reports) {
        if (entry.second.bits(kind) != 0) {
            return entry.first;
        }
    }
    return 0;
}

std::uint16_t report_layout::usage_page() const noexcept {
    return collections.empty() ? 0 : collections.front().usage_page;
}

std::uint16_t report_layout::usage() const noexcept {
    return collections.empty() ? 0 : collections.front().usage;
}

report_layout parse_report_descriptor(std::span<const std::byte> descriptor) {
    report_layout layout;

    global_state state;
    std::vector<global_state> stack;
    // Usages declared since the last main item.
    std::vector<std::uint32_t> usages;
    // One entry per open collection: its type and usage.
    struct open_collection {
        std::uint8_t type;
        collection usage;
    };
    std::vector<open_collection> collections;
    std::uint32_t depth = 0;

    std::size_t offset = 0;
    while (offset < descriptor.size()) {
        const auto prefix = std::to_integer<std::uint8_t>(descriptor[offset]);
        ++offset;

        if (prefix == 0xFE) { // long item: bDataSize, bLongItemTag, data
            if (offset + 2 > descriptor.size()) {
                throw_error(errc::malformed_descriptor, "hidpp: report descriptor: truncated long item");
            }
            const std::size_t size = std::to_integer<std::uint8_t>(descriptor[offset]);
            offset += 2 + size;
            if (offset > descriptor.size()) {
                throw_error(errc::malformed_descriptor, "hidpp: report descriptor: truncated long item");
            }
            continue;
        }

        std::size_t size = prefix & 0x03;
        if (size == 3) {
            size = 4;
        }
        const auto type = static_cast<std::uint8_t>((prefix >> 2) & 0x03);
        const auto tag = static_cast<std::uint8_t>(prefix >> 4);

        if (offset + size > descriptor.size()) {
            throw_error(errc::malformed_descriptor,
                        "hidpp: report descriptor: item overruns the descriptor");
        }
        const auto data = descriptor.subspan(offset, size);
        offset += size;

        switch (type) {
        case main:
            switch (tag) {
            case tag_input:
            case tag_output:
            case tag_feature: {
                const std::uint64_t bits =
                    static_cast<std::uint64_t>(state.report_size) * state.report_count;
                report_sizes& sizes = layout.reports[state.report_id];
                if (tag == tag_input) {
                    sizes.input_bits = saturate_bits(sizes.input_bits + bits);
                } else if (tag == tag_output) {
                    sizes.output_bits = saturate_bits(sizes.output_bits + bits);
                } else {
                    sizes.feature_bits = saturate_bits(sizes.feature_bits + bits);
                }
                break;
            }
            case tag_collection: {
                const std::uint32_t type_value = data.empty() ? 0 : read_unsigned(data);
                collection usage;
                if (!usages.empty()) {
                    usage.usage_page = static_cast<std::uint16_t>(usages.front() >> 16);
                    usage.usage = static_cast<std::uint16_t>(usages.front() & 0xFFFF);
                }
                if (usage.usage_page == 0) {
                    usage.usage_page = static_cast<std::uint16_t>(state.usage_page);
                }
                collections.push_back({static_cast<std::uint8_t>(type_value), usage});
                if (type_value == collection_application) {
                    layout.collections.push_back(usage);
                }
                ++depth;
                break;
            }
            case tag_end_collection:
                if (collections.empty()) {
                    throw_error(errc::malformed_descriptor,
                                "hidpp: report descriptor: End Collection without a Collection");
                }
                collections.pop_back();
                if (depth > 0) {
                    --depth;
                }
                break;
            default:
                break;
            }
            // Every main item closes the local scope.
            usages.clear();
            break;

        case global:
            switch (tag) {
            case tag_usage_page:
                state.usage_page = read_unsigned(data);
                break;
            case tag_report_size:
                state.report_size = read_unsigned(data);
                break;
            case tag_report_count:
                state.report_count = read_unsigned(data);
                break;
            case tag_report_id:
                state.report_id = static_cast<std::uint8_t>(read_unsigned(data));
                layout.uses_report_ids = true;
                break;
            case tag_push:
                stack.push_back(state);
                break;
            case tag_pop:
                if (stack.empty()) {
                    throw_error(errc::malformed_descriptor,
                                "hidpp: report descriptor: Pop without a Push");
                }
                state = stack.back();
                stack.pop_back();
                break;
            case tag_logical_minimum:
            case tag_logical_maximum:
                break; // tracked by neither the layout nor the backends
            default:
                break;
            }
            break;

        case local:
            if (tag == tag_usage) {
                const std::uint32_t value = read_unsigned(data);
                if (size == 4) {
                    // Extended usage: upper 16 bits are the usage page.
                    usages.push_back(value);
                } else {
                    usages.push_back((static_cast<std::uint32_t>(state.usage_page) << 16) |
                                     (value & 0xFFFF));
                }
            }
            break;

        default:
            break;
        }
    }

    // A descriptor without any report is legal but useless; a descriptor that
    // ends inside a collection is not.
    if (!collections.empty()) {
        throw_error(errc::malformed_descriptor,
                    "hidpp: report descriptor: missing End Collection item");
    }
    if (layout.reports.empty()) {
        layout.reports[0] = report_sizes{};
    }
    return layout;
}

} // namespace hidpp
