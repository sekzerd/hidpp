# hidpp

A modern C++20 USB HID library for Windows, Linux and macOS.

`hidpp` calls the HID stack the operating system ships with:

- Windows: `setupapi`/`hid`/`cfgmgr32`
- Linux: `/dev/hidraw`
- macOS: `IOHIDManager`

```cpp
for (hidpp::device& device : hidpp::enumerate()) {
    for (hidpp::endpoint& collection : device.endpoints) {
        if (collection.vendor_id != 0x1234 || !collection.has_output_report()) {
            continue;
        }
        collection.open();
        const std::byte report[] = {std::byte{0x00}, std::byte{0x55}, std::byte{0x65}};
        collection.write_report(report);                       // pads the length for you
        collection.read_report(std::chrono::milliseconds{500}); // timeout: errc::timeout
        collection.close();                                     // close the handle
    }
}
```

## Platform support

| Feature                                            | Windows                       | Linux                 | macOS                   |
| -------------------------------------------------- | ----------------------------- | --------------------- | ----------------------- |
| `enumerate()` (VID/PID, strings, serial, usages)   | yes                           | yes                   | yes                     |
| open / close a collection                          | yes                           | yes                   | yes                     |
| output reports                                     | yes                           | yes                   | yes                     |
| input reports                                      | yes                           | yes                   | yes                     |
| `read_report` timeout                              | yes (overlapped I/O)          | yes (`poll`)          | yes (run loop + queue)  |
| feature reports                                    | yes                           | yes                   | yes                     |
| raw report descriptor                              | best effort (registry)        | yes (sysfs / ioctl)   | yes (IOKit property)    |
| exclusive open                                     | yes                           | no                    | yes (`SeizeDevice`)     |
| system API used                                    | `setupapi`, `hid`, `cfgmgr32` | `/dev/hidraw`, sysfs  | `IOHIDManager`          |
| backend namespace                                  | `hidpp::win`                  | `hidpp::linux`        | `hidpp::darwin`         |

## Requirements

- A compiler with C++20 support: MSVC 19.30+, GCC 11+, Clang 13+ (Apple Clang 14+).
- CMake 3.20+ or xmake 2.8+.
- Linux: the kernel needs `CONFIG_HIDRAW`, and the node must be readable by the
  process (usually `root` or the `plugdev` group).

## Building

### CMake

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

| Option                 | Default | Meaning                                                                            |
| ---------------------- | ------- | ---------------------------------------------------------------------------------- |
| `HIDPP_BUILD_TESTS`    | OFF     | builds `hidpp_tests`                                                               |
| `HIDPP_BUILD_EXAMPLES` | OFF     | builds `hidpp_list` and `hidpp_write_report`                                       |
| `HIDPP_WARNINGS`       | ON      | adds `-Wall -Wextra -Wpedantic -Wshadow -Wconversion` (`/W4 /permissive-` on MSVC) |
| `BUILD_SHARED_LIBS`    | OFF     | builds a shared library                                                            |

How to consume it:

```cmake
add_subdirectory(third_party/hidpp)
target_link_libraries(my_app PRIVATE hidpp::hidpp)
```

```sh
cmake --install build --prefix /opt/hidpp
```

```cmake
find_package(hidpp 1.0 REQUIRED)
target_link_libraries(my_app PRIVATE hidpp::hidpp)
```

### xmake

```sh
xmake                                # static library, release
xmake f --tests=y --examples=y -m debug
xmake build hidpp_tests
xmake test
xmake f -c --kind=shared             # shared library
xmake install -o dist                # install headers and library
```

## API

All you need to do is include `hidpp/hidpp.hpp`.

A physical device usually exposes several top level collections: a keyboard
reports keys, multimedia keys and vendor data through separate collections.
`enumerate()` groups the collections per device: every `device` carries the
device level identity (VID/PID, string descriptors, interface number) plus a
list of `endpoint`, one per collection. Only endpoints whose `output_length` is
not zero accept writes.

Reports are addressed by a report ID, and the report ID is the first byte of the
report. Reports passed to `write_report`, `write_feature_report` and
`read_feature_report` must therefore start with the report ID.

### `hidpp::enumerate()`

```cpp
std::vector<hidpp::device> enumerate();
std::vector<hidpp::device> enumerate(std::error_code& ec) noexcept;

std::vector<device*>       find(std::vector<device>& devices, std::uint16_t vid, std::uint16_t pid);
std::vector<const device*> find(const std::vector<device>& devices, std::uint16_t vid, std::uint16_t pid);
```

Returns the present HID devices, one entry per physical device. Collections the
current process is not allowed to open are listed as well, as long as the
backend can read their metadata without taking a handle. `find()` returns
pointers into the container: endpoints own system handles, so a `device` is move
only!

### `hidpp::device`

| Field                                      | Meaning                                                        |
| ------------------------------------------ | -------------------------------------------------------------- |
| `vendor_id`, `product_id`                  | USB vendor id / product id                                      |
| `version_number`                           | bcdHID when it can be read, otherwise equal to `release_number` |
| `release_number`                           | bcdDevice                                                       |
| `product`, `manufacturer`, `serial_number` | string descriptors, empty when the device does not provide them |
| `interface_number`                         | USB interface number, -1 for devices not exposed per interface  |
| `id`                                       | backend grouping key, stable for one physical device            |
| `endpoints`                                | one entry per top level collection                              |

### `hidpp::endpoint`

| Member                                                                | Meaning                                                                    |
| --------------------------------------------------------------------- | --------------------------------------------------------------------------- |
| `path`                                                                | string the backend uses to identify the collection (see the backend notes)  |
| `usage_page`, `usage`                                                 | HID usage of the collection                                                |
| `input_length`, `output_length`, `feature_length`                     | data length in bytes, the report ID byte included when report IDs are used  |
| `vendor_id`, `product_id`                                             | copied from the owning device                                               |
| `open(options = {})`                                                  | opens the collection; a second call throws `errc::already_open`             |
| `close()`                                                             | releases the handle, idempotent, `noexcept`                                 |
| `is_open()`                                                           | handle state                                                                |
| `has_output_report()` / `has_input_report()` / `has_feature_report()` | whether a report of that kind exists                                        |
| `write_report(span)`                                                  | writes one output report, returns the number of bytes written               |
| `read_report(timeout = infinite_timeout)`                             | reads one input report                                                     |
| `write_feature_report(span)`                                          | writes one feature report                                                  |
| `read_feature_report(id = 0, timeout = infinite_timeout)`             | reads one feature report                                                   |
| `report_descriptor()`                                                 | raw report descriptor, requires an open endpoint                            |
| `native_handle()`                                                     | raw `HANDLE`, file descriptor or IOHIDDevice state, -1 when closed          |

`endpoint` is move only: moving transfers the handle, and the destructor closes
an endpoint that is still open. `open_options::exclusive` asks for exclusive
access (`CreateFileW` with an empty share mode on Windows,
`kIOHIDOptionsTypeSeizeDevice` on macOS, ignored on Linux).

### Notes

- The first byte of every report is the report ID; pass `0` when report IDs are
  not used.
- `write_report` and `write_feature_report` zero pad the buffer to the
  endpoint's report length: a report that is too long throws
  `errc::report_too_large`, an empty one throws `errc::empty_report`.
- `read_report` returns at most `input_length` bytes starting with the report ID;
  `read_feature_report` returns exactly `feature_length` bytes.
- `read_report` blocks until a report arrives and throws `errc::timeout` when the
  deadline passes (`infinite_timeout` waits forever).

```cpp
try {
    collection.open();
} catch (const hidpp::error& error) {
    if (error.code() == hidpp::errc::access_denied) { /* held by the system */ }
}
```

### Report descriptors

```cpp
const auto layout = hidpp::parse_report_descriptor(descriptor);
layout.uses_report_ids;                        // whether report IDs are used
layout.reports;                                // per ID: input/output/feature bit sizes
layout.length(hidpp::report_kind::output, 5);  // bytes, report ID byte included
layout.collections;                            // all application collections
```

| Platform | Source                                                                            | Availability                                      |
| -------- | ---------------------------------------------------------------------------------- | -------------------------------------------------- |
| Linux    | `/sys/class/hidraw/*/device/report_descriptor` (fallback `HIDIOCGRDESC`)           | always available                                   |
| macOS    | `kIOHIDReportDescriptorKey`                                                        | always available                                   |
| Windows  | `HKLM\SYSTEM\CurrentControlSet\Enum\<devnode>\Device Parameters\Report Descriptor` | only when a driver or INF stored it, which is rare |

Windows user mode cannot use `IOCTL_HID_GET_REPORT_DESCRIPTOR` on current
builds: the HID IOCTLs are `METHOD_NEITHER` in hidport.h and `hidclass` rejects
them with `STATUS_INVALID_DEVICE_REQUEST`. If you need anything beyond the
lengths on Windows (logical and physical minimum/maximum per usage, and so on),
call `HidP_GetCaps` / `HidP_GetValueCaps` yourself.

### Endpoint granularity on the three platforms

| Platform | One endpoint per                                              |
| -------- | ------------------------------------------------------------- |
| Windows  | one top level collection (`...&col01`, `...&col02`, ...)       |
| Linux    | one hidraw node (one interface, possibly several collections)  |
| macOS    | one `IOHIDDevice` (one per top level collection)               |

On Linux a collection that is a separate entry on Windows is folded into the
same node, so filtering by `usage_page`/`usage` is only a hint there, and writes
are always addressed by report ID.

## Examples

```sh
hidpp_list                                     # list every device
hidpp_write_report --vid 0x1234 --pid 0x4321 --data "00 55 65"
hidpp_write_report --vid 0x1234 --pid 0x4321 --list
```

`--data` accepts `55 65`, `55,65`, `0x55 0x65` and `5565`; the first byte is the
report ID.

## Tests

```sh
ctest --test-dir build --output-on-failure
# or
./hidpp_tests
```

```sh
HIDPP_TEST_VID=0x1234 HIDPP_TEST_PID=0x4321 HIDPP_TEST_DATA="00 55" ./hidpp_tests
```

## License

BSD 3-Clause, see [LICENSE](LICENSE).
