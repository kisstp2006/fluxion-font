// SPDX-License-Identifier: MIT OR Apache-2.0

const std = @import("std");

/// Where the C core is: the header, the sources beside it, and what they
/// take from <string.h> where there is no C library.
const fonts = "Code/RendererCore/Fonts";
const sources: []const []const u8 = &.{ "tables.c", "outlines.c", "raster.c", "layout.c", "color.c" };
const tests_dir = "UnitTests/RendererCoreTest/Fonts";

// No multiply and add fused into one: the core's floating point is the same
// bits on every target and from every language only if it is done exactly as
// written.
// -O3 for what Zig's own ReleaseFast does; it changes no result.
const c_flags: []const []const u8 = &.{ "-std=c11", "-Wall", "-Wextra", "-Werror", "-ffp-contract=off", "-O3" };
const c_shared_flags: []const []const u8 = c_flags ++ &[_][]const u8{ "-DFX_FONT_SHARED", "-DFX_FONT_BUILD" };

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{ .default_target = oldestProcessor(b) });
    const optimize = b.standardOptimizeOption(.{});

    // The C core, always optimised: it is every glyph's hot loop, and a
    // Debug build of a program that draws text should not pay -O0 for every
    // pixel. Small stays small.
    const core_optimize: std.lang.Optimize = if (optimize == .small) .small else .fast;
    const core = coreLibrary(b, target, core_optimize, "fluxion_font_static", .static);

    // The importable module. Consumers do:
    //   const font = @import("fluxion_font");
    //
    // No dependencies. See build.zig.zon.
    const mod = b.addModule("fluxion_font", .{
        .root_source_file = b.path("src/root.zig"),
        .target = target,
        .optimize = optimize,
        .imports = &.{.{ .name = "c_api", .module = cApi(b, target, optimize) }},
    });
    mod.linkLibrary(core);

    // zig build test
    const tests = b.addTest(.{
        .name = "fluxion-font-tests",
        .root_module = mod,
    });
    const run_tests = b.addRunArtifact(tests);
    const test_step = b.step("test", "Run the library test suite");
    test_step.dependOn(&run_tests.step);

    // zig build docs -> zig-out/docs
    const docs_lib = b.addLibrary(.{
        .name = "fluxion-font",
        .root_module = mod,
    });
    const install_docs = b.addInstallDirectory(.{
        .source_dir = docs_lib.getEmittedDocs(),
        .install_dir = .prefix,
        .install_subdir = "docs",
    });
    const docs_step = b.step("docs", "Generate API documentation into zig-out/docs");
    docs_step.dependOn(&install_docs.step);

    // zig build bench [-- --out font.json]: opening, rasterising, atlas
    // filling and kerned measuring, timed, on the system's fonts read as it
    // runs. Always optimised, the library too: a debug build's timings say
    // nothing.
    const bench_optimize: std.lang.Optimize = if (optimize == .debug) .fast else optimize;
    const bench_lib = b.createModule(.{
        .root_source_file = b.path("src/root.zig"),
        .target = target,
        .optimize = bench_optimize,
        .imports = &.{.{ .name = "c_api", .module = cApi(b, target, bench_optimize) }},
    });
    bench_lib.linkLibrary(core);
    const bench_mod = b.createModule(.{
        .root_source_file = b.path("Tools/Bench/bench.zig"),
        .target = target,
        .optimize = bench_optimize,
        .imports = &.{.{ .name = "fluxion_font", .module = bench_lib }},
    });
    const bench = b.addExecutable(.{ .name = "fluxion-font-bench", .root_module = bench_mod });
    const run_bench = b.addRunArtifact(bench);
    run_bench.addPassthruArgs();
    b.step("bench", "Time rasterising, atlas filling and kerned measuring").dependOn(&run_bench.step);
    b.step("bench-exe", "Build the bench program into zig-out/bin").dependOn(&b.addInstallArtifact(bench, .{}).step);

    // -------------------------------------------------------------------
    // Examples
    // -------------------------------------------------------------------

    // Nothing here opens a window, so nothing is lazy and nothing is skipped
    // when cross-compiling: an example that prints a glyph as text runs
    // wherever the tests do.
    const examples = [_]struct {
        name: []const u8,
        step: []const u8,
        about: []const u8,
    }{
        .{
            .name = "inspect",
            .step = "example",
            .about = "Open a font, say what is in it, and draw a line of text as characters",
        },
    };

    for (examples) |example| {
        const example_mod = b.createModule(.{
            .root_source_file = b.path(b.fmt("Data/Samples/{s}.zig", .{example.name})),
            .target = target,
            .optimize = optimize,
            .imports = &.{.{ .name = "fluxion_font", .module = mod }},
        });

        const exe = b.addExecutable(.{
            .name = b.fmt("fluxion-font-{s}", .{example.name}),
            .root_module = example_mod,
        });
        b.installArtifact(exe);

        const run = b.addRunArtifact(exe);
        run.step.dependOn(b.getInstallStep());
        run.addPassthruArgs();
        b.step(example.step, example.about).dependOn(&run.step);

        // The examples carry their own tests, and they run with the
        // library's: these are the ones that open a font somebody else made
        // and check the pixels come out where a letter's pixels should be.
        const example_tests = b.addTest(.{
            .name = b.fmt("fluxion-font-{s}-tests", .{example.name}),
            .root_module = example_mod,
        });
        test_step.dependOn(&b.addRunArtifact(example_tests).step);
    }

    addNative(b, target, optimize, core_optimize, core, test_step);
}

/// The C core as a library of its own, so it keeps its optimisation
/// whatever the module that links it is built as.
fn coreLibrary(
    b: *std.Build,
    target: std.Build.ResolvedTarget,
    optimize: std.lang.Optimize,
    name: []const u8,
    linkage: std.builtin.LinkMode,
) *std.Build.Step.Compile {
    // The static core needs nothing from the C library but memcpy, memmove,
    // memset and memcmp, and the few float functions the compiler's own
    // runtime has, all of which the program it is linked into supplies. So
    // it is built without one: a consumer's C library settings (the Android
    // NDK's libc file) do not reach a dependency's own library, and with no
    // C library to find there is nothing for them to miss.
    const static = linkage == .static;
    const m = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = !static and target.result.os.tag != .freestanding,
        .pic = true,
        .omit_frame_pointer = optimize != .debug,
    });
    m.addIncludePath(b.path(fonts));
    useFoundation(b, m);
    if (static or target.result.os.tag == .freestanding) m.addIncludePath(b.dependency("fluxion_foundation", .{}).path("Code/Foundation/Basics/freestanding"));
    m.addCSourceFiles(.{
        .root = b.path(fonts ++ "/Implementation"),
        .files = sources,
        .flags = if (linkage == .dynamic) c_shared_flags else c_flags,
    });
    const lib = b.addLibrary(.{ .name = name, .linkage = linkage, .root_module = m });
    lib.installHeader(b.path(fonts ++ "/fluxion_font.h"), "fluxion_font.h");
    lib.installHeader(b.dependency("fluxion_foundation", .{}).path("Code/Foundation/Basics/fluxion_basics.h"), "fluxion_basics.h");
    return lib;
}

/// The library's C API as Zig sees it: its header translated. Without a C
/// library: the header needs only <stddef.h> and <stdint.h>, which the
/// compiler has, and a module that links one changes what the program it is
/// in links - down to which allocator `std.process.Init` hands `main`.
fn cApi(b: *std.Build, target: std.Build.ResolvedTarget, optimize: std.lang.Optimize) *std.Build.Module {
    const translate = b.addTranslateC(.{
        .root_source_file = b.path(fonts ++ "/fluxion_font.h"),
        .target = target,
        .optimize = optimize,
        .link_libc = false,
    });
    useFoundation(b, translate);
    return translate.createModule();
}

/// The C core for everything that is not Zig: a shared library (C#, C3,
/// anything with a C ABI), a static one, and the tests that use them.
fn addNative(
    b: *std.Build,
    target: std.Build.ResolvedTarget,
    optimize: std.lang.Optimize,
    core_optimize: std.lang.Optimize,
    static: *std.Build.Step.Compile,
    test_step: *std.Build.Step,
) void {
    const shared = coreLibrary(b, target, core_optimize, "fluxion_font", .dynamic);
    const install_static = b.addInstallArtifact(static, .{});
    const install_shared = b.addInstallArtifact(shared, .{});
    const native = b.step("native", "Build the C core as a shared and a static library, with its header");
    native.dependOn(&install_static.step);
    native.dependOn(&install_shared.step);
    b.getInstallStep().dependOn(native);

    // zig build test-native: the C API from C.
    const c_test_mod = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true });
    c_test_mod.addIncludePath(b.path(fonts));
    useFoundation(b, c_test_mod);
    c_test_mod.addCSourceFile(.{ .file = b.path(tests_dir ++ "/fonts_test.c"), .flags = c_flags });
    c_test_mod.linkLibrary(static);
    const c_test = b.addExecutable(.{ .name = "fluxion-font-c-tests", .root_module = c_test_mod });
    const run_c_test = b.addRunArtifact(c_test);
    run_c_test.expectExitCode(0);
    const native_tests = b.step("test-native", "Run the C API tests");
    native_tests.dependOn(&run_c_test.step);
    test_step.dependOn(native_tests);

    // zig build test-managed: the C# binding against the shared library.
    const dotnet = b.option([]const u8, "dotnet", "Path to the .NET SDK's dotnet") orelse "dotnet";
    const managed = b.addSystemCommand(&.{ dotnet, "run", "--project" });
    managed.addFileArg(b.path(tests_dir ++ "/Fluxion.Font.Tests/Fluxion.Font.Tests.csproj"));
    managed.addArgs(&.{ "--configuration", "Release" });
    // The directory the shared library was built into, wherever that is.
    managed.addDirectoryArg2(shared.getEmittedBin().dirname(), .{ .prefix = "--property:FluxionFontNativeDir=", .make_absolute = true });
    b.step("test-managed", "Run the C# binding's tests (.NET 10)").dependOn(&managed.step);

    // zig build test-c3: the C3 module's tests, linked against the static
    // library. c3c is looked for on PATH unless -Dc3c says where.
    const c3c = b.option([]const u8, "c3c", "Path to the C3 compiler (c3c)") orelse "c3c";
    const c3 = b.addSystemCommand(&.{ c3c, "compile-test", "--test-quiet" });
    c3.addFileArg2(b.path(fonts ++ "/C3/fluxion_font.c3"), .{ .make_absolute = true });
    c3.addFileArg2(b.path(tests_dir ++ "/fonts_test.c3"), .{ .make_absolute = true });
    c3.addArg("-l");
    c3.addFileArg2(static.getEmittedBin(), .{ .make_absolute = true });
    c3.addArg("--obj-out");
    _ = c3.addOutputDirectoryArg2("c3-obj", .{ .make_absolute = true });
    c3.addArg("-o");
    _ = c3.addOutputFileArg2("fluxion-font-c3-tests", .{ .make_absolute = true });
    // c3c leaves a build/ directory wherever it runs; somewhere that is not
    // the source tree.
    const c3_scratch = b.addWriteFiles();
    _ = c3_scratch.add("README", "c3c working directory");
    c3.setCwd(c3_scratch.getDirectory());
    b.step("test-c3", "Run the C3 module's tests").dependOn(&c3.step);
}

/// The Fluxion Foundation's headers: fluxion_basics.h, which the C header
/// includes, and fluxion_test.h, which the C tests do.
fn useFoundation(b: *std.Build, m: anytype) void {
    const foundation = b.dependency("fluxion_foundation", .{});
    m.addIncludePath(foundation.path("Code/Foundation/Basics"));
    m.addIncludePath(foundation.path("Code/Foundation/Testing"));
}

/// The oldest processor the library runs on, stated so that it does not depend
/// on the building computer's own: x86-64-v3 (AVX2 and FMA), as the games
/// compiled ahead of time are for. `-Dcpu` names another. A computer of another
/// kind builds for itself.
fn oldestProcessor(b: *std.Build) std.Target.Query {
    if (b.graph.host.result.cpu.arch != .x86_64) return .{};
    return .{ .cpu_model = .{ .explicit = &std.Target.x86.cpu.x86_64_v3 } };
}
