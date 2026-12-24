#!/usr/bin/env node
'use strict';

// The test of tools/check-params.js and tools/release-check.js (PLUGIN-PLAN 7.13 decisions 2 to 4): every kind of change to a
// released parameter must fail, a new parameter after the frozen ones must pass, and a wrong tag or missing notes must stop a
// release. It works on copies of docs/parameters.json in a temporary folder.   node tools/test-release-tools.js

const fs = require('fs');
const os = require('os');
const path = require('path');
const params = require('./check-params.js');
const release = require('./release-check.js');

let checks = 0, failed = 0;
function check(ok, what) {
  checks++;
  if (!ok) failed++;
  console.log(`[${ok ? 'PASS' : 'FAIL'}] ${what}`);
}

const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'strandlock-release-tools-'));
const original = JSON.parse(fs.readFileSync(path.join(__dirname, '..', 'docs', 'parameters.json'), 'utf8'));
const copy = () => JSON.parse(JSON.stringify(original));
const byId = (list, id) => list.find((p) => p.id === id);
const renumber = (list) => (list.forEach((p, i) => (p.index = i)), list);

/** Runs the tool on two lists as files: { code, text }. */
function run(frozen, current, argv = [], env = {}) {
  const frozenPath = path.join(dir, 'frozen.json'), currentPath = path.join(dir, 'current.json');
  fs.rmSync(frozenPath, { force: true });
  if (frozen !== null) fs.writeFileSync(frozenPath, typeof frozen === 'string' ? frozen : JSON.stringify(frozen));
  fs.writeFileSync(currentPath, JSON.stringify(current));
  const lines = [];
  const code = params.main(argv, env, { frozenPath, currentPath, say: (s) => lines.push(s) });
  return { code, text: lines.join('\n') };
}

// Nothing changed, and what may change.
let r = run(original, copy());
check(original.length >= 56 && r.code === 0 && r.text.includes(`${original.length} frozen parameters are unchanged, 0 new`), `an unchanged copy passes (${original.length} parameters)`);
const added = copy();
added.push({ ...byId(original, 'pitch'), index: added.length, id: 'brandNew', name: 'Brand New' });
r = run(original, added);
check(r.code === 0 && r.text.includes('1 new after them'), 'a new parameter after the frozen ones passes');
r = run(original, added, ['--release']);
check(r.code === 1 && r.text.includes('brandNew'), 'but not in a release that does not freeze it too');
const worded = copy();
byId(worded, 'pitch').name = 'Tune';
byId(worded, 'pitch').note = 'Another note.';
check(run(original, worded).code === 0, 'another name or note passes');

// Every kind of change fails, and the message names the parameter.
const kinds = {
  'the last parameter gone': [(l) => l.pop(), original[original.length - 1].id],
  'one in the middle gone': [(l) => renumber((l.splice(20, 1), l)), original[20].id],
  'two that changed places': [(l) => renumber(([l[3], l[4]] = [l[4], l[3]], l)), original[3].id],
  'a new one in the middle': [(l) => renumber((l.splice(10, 0, { ...l[0], id: 'brandNew' }), l)), original[10].id],
  'another index': [(l) => (l[5].index = 99), original[5].id],
  'the same id twice': [(l) => l.push({ ...l[7], index: l.length }), original[7].id],
  'another id': [(l) => (byId(l, 'pitch').id = 'tune'), 'pitch'],
  'another id in capitals only': [(l) => (byId(l, 'pitch').id = 'Pitch'), 'pitch'],
  'another type': [(l) => (byId(l, 'polyphony').type = 'float'), 'polyphony'],
  'another minimum': [(l) => (byId(l, 'pitch').min = -24), 'pitch'],
  'another maximum': [(l) => (byId(l, 'speed').max = 8), 'speed'],
  'another default': [(l) => (byId(l, 'velSens').default = 0.71), 'velSens'],
  'another step': [(l) => (byId(l, 'bendRange').step = 2), 'bendRange'],
  'a scale gone': [(l) => delete byId(l, 'ampAttack').scale, 'ampAttack'],
  'a scale come': [(l) => (byId(l, 'grainLock').scale = 'log'), 'grainLock'],
  'another knob centre': [(l) => (byId(l, 'outGain').skewCentre = -10), 'outGain'],
  'a knob centre gone': [(l) => (byId(l, 'outGain').skewCentre = null), 'outGain'],
  'no automation any more': [(l) => (byId(l, 'pitch').automatable = false), 'pitch'],
  "another choice's text": [(l) => (byId(l, 'motion').choices[2] = 'Ping-pong'), 'motion'],
  'two choices that changed places': [(l) => byId(l, 'engine').choices.reverse(), 'engine'],
  'a choice added at the end': [(l) => (byId(l, 'engine').choices.push('Spectral'), (byId(l, 'engine').max = 3)), 'engine'],
  'a choice added and the maximum left': [(l) => byId(l, 'toneType').choices.push('Notch'), 'toneType'],
  'a choice taken away': [(l) => byId(l, 'refreshRate').choices.pop(), 'refreshRate'],
  'the list of choices gone': [(l) => delete byId(l, 'atEnd').choices, 'atEnd'],
};
for (const [what, [change, id]] of Object.entries(kinds)) {
  const list = copy();
  change(list);
  const res = run(original, list);
  check(res.code === 1 && res.text.includes(`  ${id}: `), `${what} fails: ${(res.text.split('\n')[1] || 'NOTHING SAID').trim()}`);
}
// Every compared field, on every parameter: none is looked at in name only.
let seen = 0, wanted = 0;
for (let i = 0; i < original.length; i++)
  for (const field of params.FIELDS) {
    const list = copy();
    const v = list[i][field];
    list[i][field] = typeof v === 'number' ? v + 0.001 : typeof v === 'boolean' ? !v : 'changed';
    wanted++;
    seen += params.compare(original, list).length > 0 ? 1 : 0;
  }
check(seen === wanted && wanted === original.length * 9, `each of the ${params.FIELDS.length} fields of each parameter changed alone is found (${seen} of ${wanted})`);

// No frozen copy, and broken ones.
r = run(null, copy());
check(r.code === 0 && r.text.includes('nothing frozen yet'), 'without a frozen copy it says "nothing frozen yet" and passes');
check(run(null, copy(), ['--release']).code === 1 && run(null, copy(), [], { GITHUB_REF: 'refs/tags/v1.0.0' }).code === 1, 'but on a tag, or with --release, a missing copy fails');
check(run(null, copy(), [], { GITHUB_REF: 'refs/heads/main' }).code === 0, 'a branch is no tag');
check(run('[', copy()).code === 1 && run([], copy()).code === 1 && run({}, copy()).code === 1, 'a damaged or empty frozen copy fails');

// release-check: the tag, the version, the notes.
const root = path.join(dir, 'tree');
fs.mkdirSync(path.join(root, 'docs', 'release-notes'), { recursive: true });
const cmake = (v) => fs.writeFileSync(path.join(root, 'CMakeLists.txt'), `cmake_minimum_required(VERSION 3.22)\n\nproject(StrandLock VERSION ${v} LANGUAGES C CXX)\n`);
const notes = path.join(root, 'docs', 'release-notes', 'v1.0.0.md');
const ask = (ref) => release.check(root, ref);
cmake('1.0.0');
check(ask('refs/tags/v1.0.0').problems.length === 1 && ask('refs/tags/v1.0.0').problems[0].includes('v1.0.0.md is missing'), 'a tag without release notes stops');
check(ask('refs/heads/main').problems.length === 1, 'and so does a rehearsal without them');
fs.writeFileSync(notes, '\n \n');
check(ask('refs/tags/v1.0.0').problems.length === 1, 'empty notes stop it');
fs.writeFileSync(notes, '# StrandLock 1.0.0\n\nThe first release. Unzip it into the VST3 folder and rescan.\n');
r = ask('refs/tags/v1.0.0');
check(r.problems.length === 0 && r.tag === 'v1.0.0' && r.zip === 'StrandLock-v1.0.0-Windows-x64.zip' && !r.rehearsal, 'the tag, the version and the notes agree: it goes on');
r = ask('refs/heads/m9-candidate');
check(r.problems.length === 0 && r.tag === 'v1.0.0' && r.rehearsal, 'on a branch it is a rehearsal of the tag the version will have');
check(ask('refs/tags/v1.0.1').problems.length === 2 && ask('refs/tags/v1.0').problems.length === 2 && ask('refs/tags/v1.0.0-rc1').problems.length === 2, 'v1.0.1, v1.0 and v1.0.0-rc1 are not version 1.0.0');
cmake('1.1.0');
check(ask('refs/tags/v1.0.0').problems.length === 1 && ask('refs/heads/main').problems.length === 1, 'nor is v1.0.0 once CMake says 1.1.0, and 1.1.0 has no notes yet');
check(release.versionOf('project(Other VERSION 1.0.0)') === null, 'a CMakeLists.txt without the version is found');
const output = path.join(dir, 'output.txt');
cmake('1.0.0');
const quiet = { root, say: () => {} };
check(release.main({ GITHUB_REF: 'refs/tags/v1.0.0', GITHUB_OUTPUT: output }, quiet) === 0
  && fs.readFileSync(output, 'utf8') === 'tag=v1.0.0\nzip=StrandLock-v1.0.0-Windows-x64.zip\nnotes=docs/release-notes/v1.0.0.md\n'
  && release.main({ GITHUB_REF: 'refs/tags/v9.9.9' }, quiet) === 1, 'the job gets its names from it, and exit code 1 on a wrong tag');

fs.rmSync(dir, { recursive: true, force: true });
console.log(`\n${failed ? 'FAILED' : 'ALL PASSED'}: ${checks} checks, ${failed} failure(s)`);
process.exitCode = failed || checks < 40 ? 1 : 0;
