-- xmake build script for hidpp.
--
--   xmake                 build the static library
--   xmake build -a        build every target: library, tests, examples
--   xmake build hidpp_tests build only the test suite
--   xmake test            run the test suite
--   xmake build hidpp_list hidpp_write_report  build the examples
--   xmake f -c --kind=shared --tests=y --examples=y
set_project("hidpp")
set_version("1.0.0", {build = "%Y%m%d"})
set_xmakever("2.8.0")
set_encodings("utf-8")
set_languages("c++20")
set_license("BSD-3-Clause")
set_description("Small, modern C++20 USB HID library for Windows, Linux and macOS")
add_rules("mode.debug", "mode.release")

-- The language is ISO C++20 (not gnu++20) on purpose: the Linux backend
-- declares the namespace hidpp::linux, and GCC's GNU dialect predefines the
-- macro `linux`, which would break it.

option("tests")
    set_default(true)
    set_showmenu(true)
    set_description("Build the test suite")
option_end()

option("examples")
    set_default(true)
    set_showmenu(true)
    set_description("Build the examples")
option_end()

option("warnings")
    set_default(true)
    set_showmenu(true)
    set_description("Add the project's warning flags")
option_end()

target("hidpp")
    set_kind("$(kind)")
    add_files("src/core.cpp", "src/common/*.cpp")
    if is_os("windows") then
        add_files("src/win/*.cpp")
        -- The Windows HID stack: setupapi for enumeration, hid for the HID API,
        -- cfgmgr32 to group the collections of one physical device, advapi32 for
        -- the report descriptor some drivers leave in the registry (MSVC needs
        -- it explicitly, MinGW links it through its default libraries).
        add_syslinks("setupapi", "hid", "cfgmgr32", "advapi32")
        add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX", "UNICODE", "_UNICODE")
    elseif is_os("macosx") then
        add_files("src/darwin/*.cpp")
        add_frameworks("IOKit", "CoreFoundation")
    elseif is_os("linux") then
        add_files("src/linux/*.cpp")
        add_syslinks("pthread")
    else
        raise("hidpp: no backend for this platform")
    end
    add_includedirs("include", {public = true})
    add_headerfiles("include/(hidpp/**.hpp)")
    set_languages("c++20")
    if has_config("warnings") then
        add_cxflags("-Wall", "-Wextra", "-Wpedantic", "-Wshadow", {tools = {"gcc", "clang"}})
        add_cxflags("/W4", "/permissive-", "/utf-8", "/EHsc", {tools = "msvc"})
    end
    if get_config("kind") == "shared" then
        add_rules("utils.symbols.export_all", {export_classes = true})
    end

if has_config("tests") then
    target("hidpp_tests")
        set_kind("binary")
        set_default(false)
        add_files("tests/*.cpp")
        add_deps("hidpp")
        add_includedirs("include")
        add_cxflags("-Wall", "-Wextra", "-Wpedantic", {tools = {"gcc", "clang"}})
        add_cxflags("/W4", "/utf-8", {tools = "msvc"})
        -- Also reachable as `xmake test`.
        add_tests("default")
end

if has_config("examples") then
    target("hidpp_list")
        set_kind("binary")
        set_default(false)
        add_files("examples/list_devices.cpp")
        add_deps("hidpp")
        add_includedirs("include")
    target_end()

    target("hidpp_write_report")
        set_kind("binary")
        set_default(false)
        add_files("examples/write_report.cpp")
        add_deps("hidpp")
        add_includedirs("include")
end
