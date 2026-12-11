# hidpp

面向 Windows、Linux 与 macOS 的现代 C++20 USB HID 库。

`hidpp`直接调用系统HID栈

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
        collection.write_report(report);                       // 填充长度
        collection.read_report(std::chrono::milliseconds{500}); // 超时errc::timeout
        collection.close();                                     // 关闭
    }
}
```

## 平台支持

| 能力                                            | Windows                       | Linux                 | macOS                   |
| ----------------------------------------------- | ----------------------------- | --------------------- | ----------------------- |
| `enumerate()`（VID/PID、字符串、序列号、usage） | 支持                          | 支持                  | 支持                    |
| 打开 / 关闭集合                                 | 支持                          | 支持                  | 支持                    |
| 输出报告                                        | 支持                          | 支持                  | 支持                    |
| 输入报告                                        | 支持                          | 支持                  | 支持                    |
| `read_report` 超时                              | 支持（重叠 I/O）              | 支持（`poll`）        | 支持（run loop + 队列） |
| 特性报告                                        | 支持                          | 支持                  | 支持                    |
| 原始报告描述符                                  | 注册表                        | 支持（sysfs / ioctl） | 支持（IOKit 属性）      |
| 独占打开                                        | 支持                          | 无                    | 支持（`SeizeDevice`）   |
| 使用的系统接口                                  | `setupapi`、`hid`、`cfgmgr32` | `/dev/hidraw`、sysfs  | `IOHIDManager`          |
| 后端命名空间                                    | `hidpp::win`                  | `hidpp::linux`        | `hidpp::darwin`         |

## 环境要求

- 支持 C++20 的编译器：MSVC 19.30+、GCC 11+、Clang 13+（Apple Clang 14+）。
- CMake 3.20+ 或 xmake 2.8+。
- Linux：内核需要 `CONFIG_HIDRAW`；节点必须对当前进程可读（通常是 `root` 或
  `plugdev` 组）。

## 编译

### CMake

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

| 选项                   | 默认值 | 含义                                                                                |
| ---------------------- | ------ | ----------------------------------------------------------------------------------- |
| `HIDPP_BUILD_TESTS`    | 关闭   | 编译 `hidpp_tests`                                                                  |
| `HIDPP_BUILD_EXAMPLES` | 关闭   | 编译 `hidpp_list`、`hidpp_write_report`                                             |
| `HIDPP_WARNINGS`       | 开启   | 追加 `-Wall -Wextra -Wpedantic -Wshadow -Wconversion`（MSVC 为 `/W4 /permissive-`） |
| `BUILD_SHARED_LIBS`    | 关闭   | 编译动态库                                                                          |

使用方式：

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
xmake                                # 静态库，release
xmake f --tests=y --examples=y -m debug
xmake build hidpp_tests
xmake test
xmake f -c --kind=shared             # 动态库
xmake install -o dist                # 安装头文件与库
```

## API

只需要包含 `hidpp/hidpp.hpp`。

一个物理设备通常会暴露多个顶层集合（Top Level Collection）：键盘用不同集合分别
上报按键、多媒体键和厂商数据。`enumerate()` 按设备把集合分组：每个 `device` 带
设备级身份信息（VID/PID、字符串描述符、接口号）以及一组 `endpoint`，每个集合对应
一个 endpoint。只有 `output_length` 不为 0 的 endpoint 才能写入。

report用report_id寻址，report_id为第一个字节。因此传给 `write_report`、
`write_feature_report`、`read_feature_report` 的报告都必须以report_id开头

### `hidpp::enumerate()`

```cpp
std::vector<hidpp::device> enumerate();
std::vector<hidpp::device> enumerate(std::error_code& ec) noexcept;

std::vector<device*>       find(std::vector<device>& devices, std::uint16_t vid, std::uint16_t pid);
std::vector<const device*> find(const std::vector<device>& devices, std::uint16_t vid, std::uint16_t pid);
```

返回当前存在的 HID 设备，一个物理设备一项。只要后端在不拿句柄的情况下能读到元数据，
当前进程无权打开的集合也会列出来。`find()` 返回指向容器内部的指针：endpoint 持有
系统句柄，所以 device 只能移动!

### `hidpp::device`

| 字段                                       | 含义                                              |
| ------------------------------------------ | ------------------------------------------------- |
| `vendor_id`、`product_id`                  | USB 厂商号/产品号                                 |
| `version_number`                           | 能取到 bcdHID 时为其值，否则等于 `release_number` |
| `release_number`                           | bcdDevice                                         |
| `product`、`manufacturer`、`serial_number` | 字符串描述符，设备未提供时为空                    |
| `interface_number`                         | USB 接口号，非按接口暴露的设备为 -1               |
| `id`                                       | 后端用于分组的键，同一物理设备不变                |
| `endpoints`                                | 顶层集合一项                                      |

### `hidpp::endpoint`

| 成员                                                                  | 含义                                                         |
| --------------------------------------------------------------------- | ------------------------------------------------------------ |
| `path`                                                                | 后端用来标识该集合的字符串（见后端说明）                     |
| `usage_page`、`usage`                                                 | 集合的 HID usage                                             |
| `input_length`、`output_length`、`feature_length`                     | 数据长度（字节），使用report_id 时包含 ID 字节               |
| `vendor_id`、`product_id`                                             | 从所属 device 复制                                           |
| `open(options = {})`                                                  | 打开集合；重复调用抛 `errc::already_open`                    |
| `close()`                                                             | 释放句柄，幂等，`noexcept`                                   |
| `is_open()`                                                           | 句柄状态                                                     |
| `has_output_report()` / `has_input_report()` / `has_feature_report()` | 是否存在该类接口                                             |
| `write_report(span)`                                                  | 写一个输出数据，返回实际写入字节数                           |
| `read_report(timeout = infinite_timeout)`                             | 读一个输入数据                                               |
| `write_feature_report(span)`                                          | 写一个特性数据                                               |
| `read_feature_report(id = 0, timeout = infinite_timeout)`             | 读一个特性数据                                               |
| `report_descriptor()`                                                 | 原始描述符，需先 open                                        |
| `native_handle()`                                                     | 原始句柄`HANDLE`、文件描述符或 IOHIDDevice 状态，关闭时为 -1 |

`endpoint` 只能移动：移动即转移句柄，析构时自动关闭已打开的 endpoint。
`open_options::exclusive` 请求独占访问（Windows 上共享模式为空的 `CreateFileW`，
macOS 上 `kIOHIDOptionsTypeSeizeDevice`，Linux 忽略）。

### 注意事项

- 每个报告的第一个字节是report_id；不使用report_id的默认传 `0`。
- `write_report`、`write_feature_report` 会把缓冲区补零到 endpoint 的报告长度：
  超长抛 `errc::report_too_large`，空报告抛 `errc::empty_report`。
- `read_report` 最多返回 `input_length` 字节并以report_id开头；
  `read_feature_report` 固定返回 `feature_length` 字节。
- `read_report` 会一直阻塞直到有报告到达，超时抛 `errc::timeout`
  （`infinite_timeout` 表示永久等待）。

```cpp
try {
    collection.open();
} catch (const hidpp::error& error) {
    if (error.code() == hidpp::errc::access_denied) { /* 被系统占用 */ }
}
```

###

```cpp
const auto layout = hidpp::parse_report_descriptor(descriptor);
layout.uses_report_ids;                        // 是否使用report_id
layout.reports;                                // 每个 ID 的输入/输出/特性位宽
layout.length(hidpp::report_kind::output, 5);  // 字节数，含 ID 字节
layout.collections;                            // 所有应用集合
```

| 平台    | 来源                                                                                | 可用性                        |
| ------- | ----------------------------------------------------------------------------------- | ----------------------------- |
| Linux   | `/sys/class/hidraw/*/device/report_descriptor`（备选 `HIDIOCGRDESC`）               | 总是可用                      |
| macOS   | `kIOHIDReportDescriptorKey`                                                         | 总是可用                      |
| Windows | `HKLM\SYSTEM\CurrentControlSet\Enum\<设备节点>\Device Parameters\Report Descriptor` | 仅当驱动或 INF 写入过，很少见 |

Windows 用户态在当前版本上无法使用 `IOCTL_HID_GET_REPORT_DESCRIPTOR`：HID 的 IOCTL
在 hidport.h 里是 `METHOD_NEITHER`，`hidclass` 会以
`STATUS_INVALID_DEVICE_REQUEST` 拒绝。Windows 上如果需要长度以外的信息（各 usage 的
上下限等），请自己调用 `HidP_GetCaps` / `HidP_GetValueCaps`。

### 三个平台的 endpoint 粒度

| 平台    | 一个 endpoint 对应                           |
| ------- | -------------------------------------------- |
| Windows | 一个顶层集合（`...&col01`、`...&col02` ...） |
| Linux   | 一个 hidraw 节点（一个接口，可能含多个集合） |
| macOS   | 一个 `IOHIDDevice`（每个顶层集合一个）       |

在 Linux 上，Windows 里单独成项的集合会被合并进同一个节点，所以按
`usage_page`/`usage` 过滤只能当作提示，写入始终用report_id 寻址。

## 示例

```sh
hidpp_list                                     # 列出所有设备
hidpp_write_report --vid 0x1234 --pid 0x4321 --data "00 55 65"
hidpp_write_report --vid 0x1234 --pid 0x4321 --list
```

`--data` 支持 `55 65`、`55,65`、`0x55 0x65` 和 `5565` 四种写法，第一个字节是报告
ID。

## 测试

```sh
ctest --test-dir build --output-on-failure
# 或
./hidpp_tests
```

```sh
HIDPP_TEST_VID=0x1234 HIDPP_TEST_PID=0x4321 HIDPP_TEST_DATA="00 55" ./hidpp_tests
```

## 许可证

BSD 3-Clause，见 [LICENSE](LICENSE)。
