#include "core/Version.h"

// CMakeLists.txt gives both to this file alone, so a new commit compiles one file again and not all of them.
#ifndef STRANDLOCK_RELEASE
 #define STRANDLOCK_RELEASE 0
#endif
#ifndef STRANDLOCK_COMMIT
 #define STRANDLOCK_COMMIT "local"
#endif

namespace sl::core
{
    bool isReleaseBuild() noexcept { return STRANDLOCK_RELEASE != 0; }

    const char* buildCommit() noexcept { return STRANDLOCK_COMMIT; }

    std::string buildName (bool release)
    {
        return release ? std::string (kPluginVersion) : std::string ("Test build ") + kPluginVersion;
    }

    std::string buildName() { return buildName (isReleaseBuild()); }

    std::string buildNameWithCommit (bool release, const std::string& commit)
    {
        return buildName (release) + " (" + commit + ")";
    }

    std::string buildNameWithCommit() { return buildNameWithCommit (isReleaseBuild(), buildCommit()); }
}
