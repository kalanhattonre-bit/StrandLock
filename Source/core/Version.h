#pragma once

// Version numbers shared by the plugin, the model and the engine (PLUGIN-PLAN 1.1), and what the window calls this build
// (7.13 decision 1). CMakeLists.txt checks at configure time that kPluginVersion equals project(VERSION).

#include <string>

namespace sl::core
{
    inline constexpr const char* kPluginVersion = "1.0.0";

    /** Layout version of core::Snapshot (the compiled clip the audio thread reads). */
    inline constexpr int kSnapshotVersion = 1;

    /** formatVersion in the plugin state's 16-byte header (PLUGIN-PLAN 3). */
    inline constexpr int kStateFormatVersion = 1;

    /** True in the build of a v* tag only (CMake's STRANDLOCK_RELEASE, which CI sets). */
    bool isReleaseBuild() noexcept;

    /** The first 7 characters of the commit CI built, "local" for a build made anywhere else. */
    const char* buildCommit() noexcept;

    /** "1.0.0" for a release, "Test build 1.0.0" for every other build. */
    std::string buildName (bool release);
    std::string buildName();

    /** The same words with the commit, for the diagnostics page and the copied report: "Test build 1.0.0 (abc1234)". */
    std::string buildNameWithCommit (bool release, const std::string& commit);
    std::string buildNameWithCommit();
}
