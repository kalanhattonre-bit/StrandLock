# Making a release

For the architect. Kalan decides when: **never push a tag before he has said yes in chat.** The tag publishes nothing by itself (it
makes a draft), but it freezes the parameters, the fingerprints and the saved files for ever. Before the tag Kalan and you may still change
them on purpose, as section 1 says; after it nobody may.

What is where:

| Thing | Where |
|---|---|
| The version | `CMakeLists.txt` (`project(StrandLock VERSION ...)`) and `Source/core/Version.h`; configuring fails when they differ |
| The build's kind | `STRANDLOCK_RELEASE`: CI turns it on for a `v*` tag only. The window says "1.0.0" then, else "Test build 1.0.0" |
| The release job | `.github/workflows/build.yml`, job `release`; `tools/release-check.js` checks the tag, the version and the notes |
| The release's text | `docs/release-notes/v1.0.0.md` |
| The frozen parameters | `docs/parameters-v1.json`; `tools/check-params.js` compares. Its list `PINS` holds the hash of the released entries, so nobody can edit the frozen copy by accident |
| The fingerprints | `Tests/Fingerprints.h`; `Tests/FingerprintScript.h` plays and compares |
| The files 1.0 saves | `Tests/fixtures/state/v1_0_*.bin`; `Tests/plugin/ReleaseStates.h` makes them and holds the hashes of what they play |
| The test of the two tools | `node tools/test-release-tools.js` (the Linux job runs it) |

`GH="/c/Program Files/GitHub CLI/gh.exe"` in Git Bash.

## 1. Make the candidate

Everything that changes a sound, a preset or a parameter must be on main first.

1. On the candidate's branch, wait for a run that is green in every job. When a sound preset was changed on purpose, `fingerprintsMatch` is red until the
   new table is in: a run where that is the **only** red check will do, since the artifacts are made all the same. Note its id (`RUN`) and the commit it built.
2. Fetch its two artifacts:
   `"$GH" run download RUN -n StrandLock-Fingerprints -D scratch/fp` and
   `"$GH" run download RUN -n StrandLock-State-Fixtures -D scratch/states`.
3. Copy `scratch/fp/Fingerprints_h.txt` over `Tests/Fingerprints.h`. It is the whole file, with the run and the commit in its
   comment. Change nothing in it. When a table was there before, look at `git diff`: only the presets you changed may have moved.
4. Copy the six `scratch/states/v1_0_*.bin` into `Tests/fixtures/state/`. (They do not use the presets, so a changed preset leaves them, and step 5's hashes, as
   they are. If one does change, find out why first.)
5. Fill `kPlayed` in `Tests/plugin/ReleaseStates.h`: one line per file, Windows first, then Linux. The run's log has them. Look
   for `v1_0_defaults on Windows: "..."` in the Windows job and `on Linux` in the Linux job
   (`"$GH" run view RUN --log | grep 'v1_0_.* on \(Windows\|Linux\): "'`).
6. Copy `docs/parameters.json` to `docs/parameters-v1.json` and run `node tools/check-params.js`. When the entries changed it fails and names the new hash:
   put it into the release's line of `PINS` in `tools/check-params.js`. **Never after the tag:** a pin of a published release is not touched again.
7. Commit all of it as **one** commit. A missing table or file is a red test, and so is a missing, shorter or edited frozen copy.
8. Push and wait for green. This run compares the tables and the files that Windows made on both platforms.

## 2. Rehearse

`"$GH" workflow run build.yml --ref BRANCH -f rehearse_release=true`

It runs both test jobs with the gates of a tag, then the release job without its last step. Only two things are a tag's own: the release label, and that
the commit must be on main (a rehearsal says so when it is not, and goes on). The notes for the version must be there. A rehearsal and a
push run of the same commit cancel each other, so start it when the push run is done.

Then look at the result: `"$GH" run download RUN -n StrandLock-Release-Rehearsal -D scratch/rehearsal`. The zip has the folder
`StrandLock.vst3` at its top. Load it in Cubase. It still says "Test build 1.0.0": only a tag makes the other kind. The release
kind is compiled and tested on every push in the sanitizer build.

The candidate needs one green rehearsal **on the commit that gets the tag**.

## 3. Tag

Only with Kalan's yes. From a clean checkout of main at the rehearsed commit (a tag on a commit that is not on main is
refused):

    git tag -a v1.0.0 COMMIT -m "StrandLock 1.0.0"
    git push origin v1.0.0

The run for the tag does everything again with `STRANDLOCK_RELEASE` on. The release job then makes a **draft** release with
`StrandLock-v1.0.0-Windows-x64.zip`.

## 4. Publish

1. Open the repository's Releases page on GitHub. The draft is at the top; only people with write access see it.
2. Download the zip from the draft, install it, open Cubase. The window says "1.0.0", and the Diagnostics page "1.0.0 (commit)".
3. Publishing is a click on "Publish release" in the draft. It is Kalan's, or yours after his yes.

## When a run goes red

- **A test job on a branch or in a rehearsal:** fix it and push. Nothing was made.
- **"release-check FAILED":** the tag is not "v" and CMake's version, the notes are missing, or the tagged commit is not on main. It says which.
- **"check-params FAILED":** a released parameter changed, or the frozen copy did. Take the change back. After the tag neither the frozen copy nor its pin is ever
  edited to make it pass.
- **pluginval's hash is another one:** the file behind the download address changed. Do not run it. Find out why before you write a new hash into `build.yml`.
- **Fingerprints differ:** the sound changed. Find out why. Make new tables only for a change on purpose, and say so in the commit.
- **A test job on the tag's run:** no draft was made. If it was the runner (a download, a timeout), run the failed jobs again on
  GitHub. If the code is wrong, the tag points at a bad commit. Nothing is published yet, so ask Kalan, then delete the tag
  (`git push origin :refs/tags/v1.0.0` and `git tag -d v1.0.0`), fix, and start again at 1. Never move a tag of a **published**
  release: the fix is 1.0.1.
- **"There is a release or a draft for v1.0.0 already":** the job never replaces one. Delete the draft on GitHub, then run the job
  again.

## What 1.0.1 and 1.1 have to keep

- **Parameters.** Every id, its place, type, range, default, step, scale, knob centre and list of choices. A new option for a list
  is a new parameter. New parameters come after the last one. When they are released, their entries are added to the end of
  `docs/parameters-v1.json` (on a tag `check-params.js` asks for it), and that release gets a line of its own at the end of `PINS`. The older lines stay.
- **Saved files.** `v1_0_*.bin` stay as they are, and load, save again and play as today. A new version adds files of its own
  (`v1_1_*`) if it saves something new. If it adds parameters or lanes, write 1.0's numbers into `kRecipeParams` and
  `kRecipeLanes` in `ReleaseStates.h`: the recipe then stays 1.0's, and the test checks that the new ones load at their defaults.
- **Sound.** The fingerprints of every released preset. A new built-in preset goes after the old ones. Then take the new
  `Fingerprints_h.txt`, and check with `git diff` that only the new presets' tables were added.
- **The starter sounds, the lanes' order and the generators' seeds**: projects name them.
- **The version**: both places, and new notes in `docs/release-notes/`.
