add_rules("mode.debug", "mode.release")

add_repositories("levimc-repo https://github.com/LiteLDev/xmake-repo.git")
add_repositories("shulker-repo https://github.com/Shulker-Studio/xmake-repo.git")

option("target_type")
    set_default("server")
    set_showmenu(true)
    set_values("server", "client")
option_end()

add_requires("levilamina 26.60.*", {configs = {target_type = get_config("target_type")}})
add_requires("sks-core 0.1.0", {configs = {target_type = get_config("target_type")}})
add_requires("sks-ranks-api 0.1.0")
-- Note: sks-lands-api will be added in stage U2.2 once G1 is ready.
add_requires("parallel-hashmap")
add_requires("nlohmann_json")

add_requires("levibuildscript")

if not has_config("vs_runtime") then
    set_runtimes("MD")
end

target("SKS-Ultimine")
    add_rules("@levibuildscript/linkrule")
    add_rules("@levibuildscript/modpacker")
    if is_plat("windows") then
        add_defines("NOMINMAX", "UNICODE", "_HAS_CXX23=1")
        set_exceptions("none") -- To avoid conflicts with /EHa.
        add_cxflags("/EHa", "/utf-8", "/W4", "/w44265", "/w44289", "/w44296", "/w45263", "/w44738", "/w45204")
        add_cxflags(
            "/EHs",
            "-Wno-microsoft-cast",
            "-Wno-invalid-offsetof",
            "-Wno-c++2b-extensions",
            "-Wno-microsoft-include",
            "-Wno-overloaded-virtual",
            "-Wno-ignored-qualifiers",
            "-Wno-missing-field-initializers",
            "-Wno-potentially-evaluated-expression",
            "-Wno-pragma-system-header-outside-header",
            {tools = {"clang_cl"}}
        )
        set_toolchains("clang-cl")
    end
    add_packages("levilamina", "sks-core", "sks-ranks-api", "parallel-hashmap", "nlohmann_json")
    set_kind("shared")
    set_languages("c++20")
    set_symbols("debug")
    add_headerfiles("include/(sks/ultimine/**.h)")
    add_files("src/**.cpp")
    add_includedirs("src", "include")
    after_build(function(target)
        local langdir = path.join(os.projectdir(), "lang")
        if os.isdir(langdir) then
            local outputdir = path.join(os.projectdir(), "bin", target:name(), "lang")
            os.mkdir(outputdir)
            os.cp(path.join(langdir, "*"), outputdir)
        end
    end)

target("block_rule_registry_test")
    set_kind("binary")
    set_default(false)
    set_languages("c++20")
    set_symbols("debug")
    set_runtimes("MD")
    if is_plat("windows") then
        add_defines("NOMINMAX", "UNICODE")
        add_cxflags("/EHsc", "/utf-8", "/W4", "/w44265", "/w44289", "/w44296", "/w45263", "/w44738", "/w45204")
        set_toolchains("clang-cl")
    end
    add_includedirs("src", "include")
    add_packages("nlohmann_json")
    add_files("src/config/BlockRuleRegistry.cpp", "tests/BlockRuleRegistryTest.cpp")

target("ultimine_engine_test")
    set_kind("binary")
    set_default(false)
    set_languages("c++20")
    set_symbols("debug")
    set_runtimes("MD")
    if is_plat("windows") then
        add_defines("NOMINMAX", "UNICODE")
        add_cxflags("/EHsc", "/utf-8", "/W4", "/w44265", "/w44289", "/w44296", "/w45263", "/w44738", "/w45204")
        set_toolchains("clang-cl")
    end
    add_includedirs("src", "include")
    add_packages("parallel-hashmap")
    add_files("src/engine/ShapeGenerator.cpp", "tests/UltimineEngineTest.cpp")
