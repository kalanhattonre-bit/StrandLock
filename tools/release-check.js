#!/usr/bin/env node
'use strict';

// What the release job asks before it makes anything (PLUGIN-PLAN 7.13 decisions 2 and 3): the tag is "v" and the version of
// CMakeLists.txt, and docs/release-notes/<tag>.md is written. In a rehearsal there is no tag, so the tag it will have is used.
//
//   node tools/release-check.js            reads GITHUB_REF; tells the job its names through GITHUB_OUTPUT
//
// Exit code 0 when a release can be made, else 1. Its own test: tools/test-release-tools.js.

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

function main(env, { root = ROOT, say = console.log } = {}) {
  const r = check(root, env.GITHUB_REF);
  if (r.problems.length) {
    say('release-check FAILED:');
    r.problems.forEach((p) => say('  ' + p));
    return 1;
  }
  say(`release-check: ${r.rehearsal ? 'a rehearsal of ' : ''}${r.tag}, ${r.zip}, ${r.notes}`);
  if (env.GITHUB_OUTPUT) fs.appendFileSync(env.GITHUB_OUTPUT, `tag=${r.tag}\nzip=${r.zip}\nnotes=${r.notes}\n`);
  return 0;
}

module.exports = { check, versionOf, main };
if (require.main === module) process.exitCode = main(process.env);
