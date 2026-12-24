add_rules("mode.debug", "mode.release")

add_repositories("levimc-repo https://github.com/LiteLDev/xmake-repo.git")
add_requires("levibuildscript")

set_project("LeviWineBridge")
set_version("0.1.7")

if is_host("macosx", "linux") then
    set_defaultplat("mingw")
    set_defaultarchs("x86_64")
else
    set_defaultarchs("x64")
end

if is_plat("windows") and not has_config("vs_runtime") then
    set_runtimes("MD")
end

target("LeviWineBridge")
    add_rules("@levibuildscript/modpacker", {
        modName = "LeviClient",
        modFile = "LeviWineBridge.dll",
    })
    set_kind("shared")
    set_filename("LeviWineBridge.dll")
    set_languages("c11")
    add_includedirs("src")
    add_headerfiles("src/**.h")
    add_files("src/**.c")
    add_defines("WIN32_LEAN_AND_MEAN")
    add_syslinks("winhttp", "user32", "ws2_32")

    if is_plat("windows") then
        add_defines("_CRT_SECURE_NO_WARNINGS")
        set_symbols("debug")
        add_cflags("/W4", "/WX", "/utf-8", {tools = {"cl", "clang_cl"}})
    elseif is_plat("mingw") then
        set_warnings("all", "extra", "error")
        if is_mode("release") then
            set_strip("all")
        end
    end

    after_build(function(target)
        local outputdir = path.join(os.projectdir(), "bin", "LeviClient")
        local copying = path.join(os.projectdir(), "COPYING")
        if os.isfile(copying) then
            os.mkdir(outputdir)
            os.cp(copying, path.join(outputdir, "COPYING"))
        end
    end)
target_end()

target("LeviWineBridgeTests")
    set_default(false)
    set_kind("binary")
    set_plat(os.host())
    set_arch(os.arch())
    set_languages("c11")
    add_defines("LEVI_UNIT_TEST")
    add_undefines("NDEBUG")
    add_includedirs("src")
    add_files(
        "tests/unit_test.c",
        "src/common/str_utils.c",
        "src/common/json_utils.c",
        "src/bridge/protocol.c",
        "src/bridge/shell_fix.c",
        "src/graphics/render_scale.c",
        "src/graphics/dlss_quality.c",
        "src/graphics/gptk4_rtx_fix.c",
        "src/compat/heap_guard.c",
        "src/compat/input_fix.c"
    )
    if is_host("windows") then
        add_defines("_CRT_SECURE_NO_WARNINGS")
        add_cflags("/W4", "/WX", "/utf-8", {tools = {"cl", "clang_cl"}})
    else
        set_warnings("all", "extra", "error")
        add_syslinks("m")
    end
    add_tests("unit")
target_end()
