// The version and the build's kind (PLUGIN-PLAN 7.13 decision 1).
//   - buildNames (state): the words for a release and for a test build, and that this build is the kind CI's own
//     environment says it must be: a v* tag gives a release, everything else a test build, both with the commit. (The
//     sanitizer build is compiled as a release on purpose, so both kinds are built and tested on every push.)
//   - buildLabelFits (ui): the label in the top bar is there, whole, and clear of everything else at 900 and 1100 px, at
//     100 % and at 200 %, in both words.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "core/Version.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "ui/Controls.h"
#include "ui/Theme.h"

#include <string>

namespace
{
    using namespace sl;
    using namespace sl::test;

    juce::String environment (const char* name) { return juce::SystemStats::getEnvironmentVariable (name, {}); }

    /** The caption in the view that shows exactly these words. */
    ui::Caption* captionSaying (juce::Component& view, const juce::String& words)
    {
        for (auto* child : view.getChildren())
            if (auto* caption = dynamic_cast<ui::Caption*> (child))
                if (caption->getText() == words)
                    return caption;
        return nullptr;
    }
}

SL_TEST ("state", buildNames)
{
    section ("The build's name: \"1.0.0\" for a release, \"Test build 1.0.0\" for every other build, with the commit in reports");

    const std::string version = core::kPluginVersion;
    check (core::buildName (true) == version && core::buildName (false) == "Test build " + version,
           fmt ("a release is \"%s\", a test build \"%s\"", core::buildName (true).c_str(), core::buildName (false).c_str()));
    check (core::buildNameWithCommit (true, "abc1234") == version + " (abc1234)" && core::buildNameWithCommit (false, "local") == "Test build " + version + " (local)",
           fmt ("in a report: \"%s\"", core::buildNameWithCommit (false, "local").c_str()));
    check (core::buildName() == core::buildName (core::isReleaseBuild()) && core::buildNameWithCommit() == core::buildName() + " (" + core::buildCommit() + ")",
           fmt ("this build is \"%s\"", core::buildNameWithCommit().c_str()));

    // What CI built it from. Elsewhere there is no commit to compare with.
    const auto sha = environment ("GITHUB_SHA");
    const auto wanted = sha.isEmpty() ? juce::String ("local") : sha.substring (0, 7);
    check (juce::String (core::buildCommit()) == wanted, fmt ("its commit is %s (%s)", wanted.toRawUTF8(), core::buildCommit()));

    const bool tag = environment ("GITHUB_REF").startsWith ("refs/tags/v");
   #if defined (STRANDLOCK_SANITIZE)
    check (core::isReleaseBuild(), "the sanitizer build is compiled as a release, so that kind is tested on every push");
    juce::ignoreUnused (tag);
   #else
    check (core::isReleaseBuild() == tag, fmt ("%s, so it is %s", tag ? "CI builds a v* tag" : "no v* tag is built", tag ? "a release" : "a test build"));
   #endif
}

SL_TEST ("ui", buildLabelFits)
{
    section ("The build's label is whole in the top bar at every size: at the right end, or in a 900 px window under the wordmark; at 100 % and at 200 %");

    const ui::Theme theme;
    StrandLockProcessor proc;
    {
        StrandLockEditor editor (proc);
        auto& view = editor.getView();
        for (const int percent : { 100, 200 })
            for (const int width : { 900, 1100 })
            {
                editor.setUiScalePercent (percent);
                editor.setSize (width * percent / 100, 560 * percent / 100);
                auto* label = captionSaying (view, juce::String (core::buildName()));
                check (editor.getLogicalSize() == juce::Point<int> (width, 560) && label != nullptr && label->isVisible(),
                       fmt ("%d px at %d %%: the window has the label \"%s\"", width, percent, core::buildName().c_str()));
                if (label == nullptr)
                    continue;

                const auto at = label->getBounds();
                int covered = 0;
                for (const auto* child : view.getChildren())
                    covered += child != label && child->isVisible() && child->getBounds().intersects (at) ? 1 : 0;
                const bool underWordmark = at.getX() == view.getWordmarkArea().getX() && at.getCentreY() > view.getWordmarkArea().getCentreY() + 10;
                const bool atRightEnd = at.getX() >= view.getUiScaleBox().getRight();
                check (covered == 0 && view.getLocalBounds().contains (at) && (width == 900 ? underWordmark : atRightEnd),
                       fmt ("%d px at %d %%: it stands %s (%s) and nothing covers it (%d)", width, percent, width == 900 ? "under the wordmark" : "at the right end",
                            at.toString().toRawUTF8(), covered));

                // This kind's words, and the other's: a test build is not the one that ships.
                for (const bool release : { false, true })
                {
                    const ui::Caption words (theme, juce::String (core::buildName (release)), width == 900 ? ui::Caption::Style::fine : ui::Caption::Style::sub);
                    const int room = width == 900 ? at.getWidth() : at.getRight() - view.getUiScaleBox().getRight();
                    check (words.preferredWidth() > 0 && words.preferredWidth() <= room,
                           fmt ("%d px at %d %%: \"%s\" is %d wide and has %d", width, percent, core::buildName (release).c_str(), words.preferredWidth(), room));
                }
            }
    }
    proc.getUserSettings().setUiScalePercent (100);
}
