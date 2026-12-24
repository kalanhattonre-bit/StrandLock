#!/usr/bin/env node
'use strict';

// What the release job asks before it makes anything (PLUGIN-PLAN 7.13 decisions 2 and 3): the tag is "v" and the version of
// CMakeLists.txt, docs/release-notes/<tag>.md is written, and the commit is on main (decision 12 (h)). In a rehearsal there is no tag, so
// the tag it will have is used; it may run on a branch, and then it says that a tag on that commit would be refused.
//
//   node tools/release-check.js            reads GITHUB_REF; tells the job its names through GITHUB_OUTPUT
//
// Exit code 0 when a release can be made, else 1. Its own test: tools/test-release-tools.js.

const { spawnSync } = require('child_process');
const fs = require('fs');
const path = require('path');

const ROOT = path.join(__dirname, '..');

/** "1.0.0" from CMakeLists.txt's project (StrandLock VERSION ...), or null. */
function versionOf(cmake) {
  const m = /^project\(StrandLock VERSION (\d+\.\d+\.\d+)[ )]/m.exec(cmake);
  return m ? m[1] : null;
}

/** ref: GITHUB_REF. Returns { problems, tag, version, zip, notes, rehearsal }. */
function check(root, ref) {
  const problems = [];
  const version = versionOf(fs.readFileSync(path.join(root, 'CMakeLists.txt'), 'utf8'));
  if (!version) return { problems: ['CMakeLists.txt has no project(StrandLock VERSION x.y.z)'] };
  const onTag = String(ref || '').startsWith('refs/tags/');
  const tag = onTag ? ref.slice('refs/tags/'.length) : `v${version}`;
  if (tag !== `v${version}`) problems.push(`the tag is ${tag} and CMakeLists.txt says ${version}: the tag has to be v${version}`);
  const notes = `docs/release-notes/${tag}.md`;
  const file = path.join(root, notes);
  if (!fs.existsSync(file)) problems.push(`${notes} is missing: the release has no text`);
  else if (fs.readFileSync(file, 'utf8').trim().length < 40) problems.push(`${notes} is empty`);
  return { problems, tag, version, zip: `StrandLock-${tag}-Windows-x64.zip`, notes, rehearsal: !onTag };
}

/** Is the checked-out commit on origin/main? Throws when git cannot tell (no history, no origin/main). */
function onMain(root) {
  const r = spawnSync('git', ['-C', root, 'merge-base', '--is-ancestor', 'HEAD', 'origin/main'], { encoding: 'utf8' });
  if (r.status === 0 || r.status === 1) return r.status === 0;
  throw new Error((r.stderr || (r.error && r.error.message) || 'git did not run').trim());
}

function main(env, { root = ROOT, say = console.log, isOnMain = onMain } = {}) {
  const r = check(root, env.GITHUB_REF);
  let refused = '';
  try {
    if (!isOnMain(root)) refused = 'the commit is not on main';
  } catch (e) {
    refused = `git cannot tell whether the commit is on main: ${e.message}`;
  }
  if (refused && !r.rehearsal) r.problems.push(refused);
  if (r.problems.length) {
    say('release-check FAILED:');
    r.problems.forEach((p) => say('  ' + p));
    return 1;
  }
  say(`release-check: ${r.rehearsal ? 'a rehearsal of ' : ''}${r.tag}, ${r.zip}, ${r.notes}`);
  if (refused) say(`release-check: a tag on this commit would be refused: ${refused}`);
  if (env.GITHUB_OUTPUT) fs.appendFileSync(env.GITHUB_OUTPUT, `tag=${r.tag}\nzip=${r.zip}\nnotes=${r.notes}\n`);
  return 0;
}

module.exports = { check, versionOf, onMain, main };
if (require.main === module) process.exitCode = main(process.env);
