#!/usr/bin/env node
'use strict';

// The frozen parameters (PLUGIN-PLAN 7.13 decision 4). Cubase projects find StrandLock's parameters by their ids and store
// automation as 0..1 values, so nothing about a released parameter may change. docs/parameters-v1.json is a copy of
// docs/parameters.json made for the first release; docs/parameters.json is compared with the code by the tests.
//
//   node tools/check-params.js              compares; says "nothing frozen yet" and passes while there is no frozen copy
//   node tools/check-params.js --release    a missing copy, or a parameter that is not in it, fails (also when CI builds a v* tag)
//
// Exit code 0 when nothing released changed, 1 when something did. Its own test: tools/test-release-tools.js.

const fs = require('fs');
const path = require('path');

const ROOT = path.join(__dirname, '..');
const FROZEN = path.join(ROOT, 'docs', 'parameters-v1.json');
const CURRENT = path.join(ROOT, 'docs', 'parameters.json');

// What a project or its automation depends on. The names, the texts and the notes may change.
const FIELDS = ['id', 'type', 'min', 'max', 'default', 'step', 'scale', 'skewCentre', 'automatable'];

const shown = (v) => (v === undefined ? 'nothing' : JSON.stringify(v));

// A missing field and null say the same ("no knob centre").
const same = (a, b) => (a === undefined ? null : a) === (b === undefined ? null : b);

function choiceProblems(id, was, now) {
  const a = was.choices, b = now.choices;
  if (!Array.isArray(a) && !Array.isArray(b)) return [];
  if (!Array.isArray(a) || !Array.isArray(b)) return [`${id}: its list of choices ${Array.isArray(a) ? 'is gone' : 'is new'}`];
  const out = [];
  if (a.length !== b.length) out.push(`${id}: ${a.length} choices were released and there are ${b.length} (a new option is a new parameter)`);
  for (let i = 0; i < Math.min(a.length, b.length); i++)
    if (a[i] !== b[i]) out.push(`${id}: choice ${i + 1} was ${shown(a[i])} and is ${shown(b[i])}`);
  return out;
}

/** What changed that must not: an empty list when nothing did. frozen and current are parameters.json's arrays. */
function compare(frozen, current, { release = false } = {}) {
  if (!Array.isArray(frozen) || frozen.length === 0) return ['the frozen list is empty or no list'];
  if (!Array.isArray(current) || current.length === 0) return ['the current list is empty or no list'];
  const out = [];
  frozen.forEach((was, i) => {
    const at = current.findIndex((p) => p && p.id === was.id);
    if (at < 0) {
      out.push(`${was.id}: it was released and is missing (or its id changed)`);
      return;
    }
    const now = current[at];
    if (at !== i || now.index !== was.index) out.push(`${was.id}: it was number ${was.index} (place ${i}) and is number ${now.index} (place ${at})`);
    for (const f of FIELDS)
      if (!same(was[f], now[f])) out.push(`${was.id}: ${f} was ${shown(was[f])} and is ${shown(now[f])}`);
    out.push(...choiceProblems(was.id, was, now));
  });
  const ids = current.map((p) => p && p.id);
  ids.forEach((id, i) => {
    if (ids.indexOf(id) !== i) out.push(`${id}: it is there twice`);
    if (current[i].index !== i) out.push(`${id}: its index says ${current[i].index} and its place is ${i}`);
  });
  if (release && current.length > frozen.length)
    out.push(`${current.length - frozen.length} parameters would be released without being frozen: ${ids.slice(frozen.length).join(', ')} (add them to docs/parameters-v1.json)`);
  return out;
}

function main(argv, env, { frozenPath = FROZEN, currentPath = CURRENT, say = console.log } = {}) {
  const release = argv.includes('--release') || String(env.GITHUB_REF || '').startsWith('refs/tags/v');
  let current, frozen;
  try {
    current = JSON.parse(fs.readFileSync(currentPath, 'utf8'));
  } catch (e) {
    say(`check-params FAILED: ${currentPath} cannot be read: ${e.message}`);
    return 1;
  }
  if (!fs.existsSync(frozenPath)) {
    if (release) {
      say('check-params FAILED: a release needs docs/parameters-v1.json, the frozen copy of docs/parameters.json');
      return 1;
    }
    say(`check-params: nothing frozen yet (${current.length} parameters; docs/parameters-v1.json comes with the release candidate)`);
    return 0;
  }
  try {
    frozen = JSON.parse(fs.readFileSync(frozenPath, 'utf8'));
  } catch (e) {
    say(`check-params FAILED: ${frozenPath} cannot be read: ${e.message}`);
    return 1;
  }
  const problems = compare(frozen, current, { release });
  if (problems.length) {
    say(`check-params FAILED: ${problems.length} change(s) to released parameters. Old projects would load or play wrong.`);
    problems.forEach((p) => say('  ' + p));
    return 1;
  }
  say(`check-params: ${frozen.length} frozen parameters are unchanged, ${current.length - frozen.length} new after them`);
  return 0;
}

module.exports = { compare, main, FIELDS };
if (require.main === module) process.exitCode = main(process.argv.slice(2), process.env);
