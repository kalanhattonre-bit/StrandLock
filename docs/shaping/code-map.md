# M8.6 code map (read only, origin/m85-patterns @ 37b0348; line numbers are that commit's)
+2 lanes = drive, pan (10 -> 12). +2 modes = 9, 0 (8 -> 10). +12 params = 50..61 (50 -> 62). "BREAKS" = fails or misbehaves unless changed. UI = Source/ui.

## 0. Traps first (silent, or not obvious from the plan)
- Source/ui/roll/RollPainter.cpp:21,267: kSoundLanes (5) and `std::array<LaneId,6> order`: adding drive/pan ribbons without growing it writes past the array.
- Source/doc/RollState.h:57: `mode >= 8` returns subLane: modes 9/10 would edit the Sample sub-lane. UI/HintBar.cpp:68,81: same test, titles them "SAMPLE (8)".
- Source/state/StateChunks.cpp:394 and StateChunks.h:200: UIST copyMask default 0x3ff and `& 0x3ff`: lanes 10,11 are never copied; a saved 0x3ff leaves drive/pan chips off. Ruling (decision 19): bits 10 and 11 mean "left out", so 0x3ff is all 12 lanes.
- Source/state/StateChunks.cpp:386, Source/doc/ClipDocument.cpp:397, UI/MainView.cpp:475,602,641, UI/roll/RollView.cpp:905: mode clamped to 1..8.
- Source/PluginProcessor.h:81: getTailLengthSeconds() returns 0.0 today; Tests/plugin/test_plugin_type.cpp:39 expects exactly 0.0.
- Source/engine/Biquad.h:47: setLow cache key is f*1000 + q*7 - 99, with no filter type. A type switch (LP/BP/HP) with same f and q would keep old coefficients.
- tools/fixtures/params.js:97-98: fails unless the LAST parameter is bypass. New ones go after bypass (index 49).
- Plan "Files" line says chain source->drive->tone->hollow; code is hollow -> formant -> tone (Source/engine/VoiceRender.cpp:65-71).
- Plan table says smoothing "control"; docs/parameters.json and plan 2.3 only have none / engine / ramp20ms.

## 1. Lanes
### Registry (core)
- Source/core/Lanes.h:12: enum LaneId (10, uint8). Append drive, pan after refresh; the index is also the seed (Source/model/Generators.cpp:72,82; Shapes.cpp:234,283), so never reorder.
- Source/core/Lanes.h:14,33-44: kNumLanes = 10; kLanes rows (code, key char, mode, name, default, group, 3 colours, sub). drive key '9' mode 9 def 0; pan key '0' mode 10 def 0.5.
- Source/core/Lanes.h:47: kSampleLanes[4]; unchanged.
- Source/core/Lanes.h:59-68: `ModeInfo kModes[8]` literal size; needs 10. "mode" and "key" differ for pan (mode 10, key '0').
- Source/core/Lanes.cpp:7,15,23: laneIndex/findLane/laneDef by code; generic.
- Source/core/Snapshot.h:91,98,99: LaneTab/table arrays sized kNumLanes; generic (+2 tables per note).
- Source/core/Inst.h:86,124-125; Inst.cpp:121,150,346,531-532: wheel targets by lane index; generic.
### Model
- Source/model/Clip.h:167,198-199; Clip.cpp:34-40,88,107,122: per-note c/gen/extras arrays and flatDefaults; generic.
- Source/model/Normalize.cpp:179-185,269-274: loops kNumLanes, reads c[code], gen[code]; a JSON without drive/pan gets flat default.
- Source/model/ClipEdit.h:139-144; ClipEdit.cpp:221-229: lane clipboard arrays; generic.
- Source/model/Tools.h:129-136; Tools.cpp:67,456-458: Divide/pieces and humanize loop all lanes; humanize amounts "volume and tone" only.
- Source/model/Tools.cpp:313-342: reverse/flip/scale by LaneId; generic (travel special only).
- Source/model/Generators.cpp:75,229: pitch scale special; reroll loops all lanes.
- Source/model/Shapes.cpp:147-158,285-290: travel/pitch special; other lanes get the common keys.
- Source/model/SnapshotCompiler.cpp:73,95-116,295: tables per lane; default-flat lanes memoised.
- Source/doc/SnapshotPublisher.cpp:59-63: snapshot size estimate counts kNumLanes; +4 floats per flat note.
- Source/model/LaneFormat.cpp:55-70,89-96,144-190: exhaustive switches in mapLane/formatLane with no default: drive (dB, v*24) and pan (L/C/R) cases needed, else NaN text.
- Source/model/Presets.cpp:200-411, Recipes.cpp:85-136: name existing lanes only; new ones stay flat.
### State
- Source/model/ClipCodec.cpp:243-270: a lane record = u32 len, str8 code, u16 count, 25-byte nodes, u8 gen, gen, trailing.
- Source/model/ClipCodec.cpp:272-293: writes all kNumLanes then unknown records, u8 count: each re-encoded note grows about 124 bytes (flat drive + pan).
- Source/model/ClipCodec.cpp:603-612: unknown code (or repeat) is KEPT in extras.unknownLanes and written back. So a 10-lane build keeps drive/pan.
- Source/model/ClipCodec.cpp:684: a lane the record lacks is flat at its default: 10-lane states load with drive 0, pan 0.5.
- Source/model/ClipCodec.cpp:706, ClipCodec.h:43: 64 lanes per note; kMaxUnknownLanes = 64 - kNumLanes (54 -> 52).
- Source/model/ClipCodec.cpp:248: an unedited lane with kept original bytes is written verbatim.
- Source/state/PrototypeImport.cpp:114,229: wheel lanes by code; notes go through Normalize (new lanes default). :80 mode clamp 1..8; :86 tab ids.
- Source/doc/ClipDocument.cpp:21,470-471: wheel target code -> index; generic. :412 sets mode 8 for a sub-lane.
### Record / live
- Source/doc/Recorder.cpp:485-487,494-524: live template loops kLanes; wheel target bounded by kNumLanes; generic. :529 pitch special.
- Source/engine/VoiceTick.cpp:194-224,233-234: reads all lanes, wheels override live, clamps 0..1; generic. :228-232 offsets/macros only for amp, vib, tone, formant, hollow.
### UI
- UI/roll/RollPainter.cpp:149-165: laneToken switch (falls to Tok::acc). :262-290 ribbon order/dim (see trap). RollPainter.h:155-156.
- UI/MainView.cpp:59-72: laneTok switch.
- UI/roll/SelectionBar.cpp:91-104: Walk default range per lane (falls to 0.2..0.8: pan would not centre). :166-171 depthText (% except pitch). :199,289,314 generic.
- UI/roll/Drawers.cpp:819-828,857: Walk combo lists kNumLanes, id 3+i; generic. :650,1245,1343 pitch/travel special (Shapes, Pattern, Random).
- UI/roll/LaneMenu.cpp:28,82,142: menu per LaneId via shapeKeys; generic.
- UI/roll/InspectorText.cpp:642-676 (laneText/readout), :680-745 laneValueFromText switch: new cases for typed dB / L-R values.
- UI/roll/Inspector.cpp:311-430,638-674: uses activeLane(); generic.
- UI/HintBar.cpp:19-40,125-145: exhaustive switches subHint/subTip: need cases (no hint). :94 sample hints.
- UI/tabs/CopyPasteTab.cpp:25-34,41-55: a chip per lane (10 -> 12), "holding: N lanes"; mask from UIST (see trap). CopyPasteTab.h:6.
- UI/roll/RollGestures.h:203, .cpp:181,1390: copyMask array, all true. RollGestures.cpp:146-151 note compare loops lanes.
- UI/tabs/ModWheelsTab.cpp:119-126,177: target combo from kLanes, id = index+2; generic (11 -> 13 entries).
- UI/roll/NoteLayerCache.cpp:42, RollView.cpp:794: lane index in cache key; generic. RollGeometry.h:271 per-lane table cache; generic.
- UI/roll/NoteDecor.cpp:290,295: alpha by mode 8/1; 9 and 10 behave as lane modes.
- UI/tabs/NoteSettingsTab.cpp:568-619, UI/SampleTabRules.cpp:277-307: heads/travel/tone only; unaffected.
- UI/roll/GhostPreview, BoxSelect, DivideBadge (Slice/Repeat :95): no lane list; generic.

## 2. Modes and keys
- UI/KeyRouter.cpp:12-23: modeDigit: '1'..'8' and numberPad1..8 only. Needs '9' -> 9, '0' -> 10, top row only (decision 21). :55-57 Shift+digit ignored; :111-113.
- UI/roll/RollView.cpp:1228-1238: while Divide is open digits 0-9 go to the badge (DivideGesture.cpp:96-104) before modes.
- UI/MainView.cpp:235: toast "1 to 8 change mode".
- UI/MainView.cpp:549-570: `for m = 2..8` builds LaneWraps (key chip = info.key, :133). :555-565 lane arrow; `m == 8` is Sample.
- UI/MainView.cpp:593-603: getModeButton/getLaneArrow return Build above 8 / clamp 2..8.
- UI/MainView.cpp:625-662: paintModes, setMode(jlimit 1..8), showLane (info.mode).
- UI/MainView.cpp:1236-1241: mode bar is a flowLayout that wraps. Items: Build, sep, 7 wraps, 4 Sample chips (always shown), sep, Nodes. Gap 4, row gap 5, height 26.
- UI/MainView.cpp:1420-1427: separators drawn after buildButton and after subChips.back(): new wraps must be pushed before the chips (inside the loop).
- Widths (GDI estimate, Segoe UI Bold 12, not JUCE): today about 1013 px of 1060 usable at 1100 (one row); Drive (~82) + Pan (~73) make ~1176: TWO rows at 1100 (+31 px off the roll). At 900 (860 usable) two rows before and after. Tests/plugin/test_editor.cpp:317-327 checks the roll keeps 150 px.
- Source/state/UserSettings: no lane or mode. UIST mode is u8 (an older build clamps 9/10 to 8).

## 3. Parameters
- Source/params/ParamIds.h:18 kNumParams 50; :21-34 enum P (append after bypass); :72-77 choice label arrays (need driveChar, driveQuality, toneType); :82-133 kParams; :16 version hint 1.
- ParamSpec (ParamIds.h:40-50): id, name, kind, min, max, def, hasSkew, skewCentre, choices, n. A float skew = hasSkew true + centre.
- Source/params/ParameterLayout.cpp:102-108: NormalisableRange interval 0, setSkewForCentre. :115-125 legalPlain (clamp; non-real rounded). :154-197 layout by kind.
- Source/params/ParameterLayout.cpp:30-99: FloatParameter keeps the plain float; getValueForText must reproduce the printed readout.
- Source/params/ParamText.cpp:167-168 isMacro/isOffset ranges; :541-585 format switch, :606-655 parse switch, :671-692 readout half step (all `default:`, so a forgotten case compiles).
- Source/params/ParamBridge.cpp:14-27 refs (generic); :64-129 readInst per field; :160-200 applyPatch putIf per field.
- Source/core/Inst.h:90-129 Inst (must stay trivially copyable, :131); Inst.h:135-200 InstPatch; Inst.cpp:64-133 clampForEngine, :153 mergeInst, :210 normalizeInst, :354 instFromJson, ~:515-539 instToJson (new JSON keys would differ from Tests/fixtures/model/normalize.json).
- Source/engine/InstSmoother.h:28-33 Field list ("in parameter order"), :124-142 field(): ramped new floats (sustain, drive, harm, mix, res) need entries.
- Source/doc/EditHistory.h:32, .cpp:27-59: ParamValues array, differences: generic. PluginProcessor.cpp:604-688 gestures/undo: generic.
- Source/state/StateChunks.cpp:86-106 encodeParm: by id, bypass left out (49 -> 61 entries).
- Source/PluginProcessor.cpp:2702-2722 load: missing id -> default (50-param state is safe); unknown id kept.
- Source/state/PresetFiles.cpp:11-24 soundPresetTouches = macro1..8, engine..drift, tape..loopXfade (+root): new params are NOT held by sound presets, so loading one leaves them as they are. Ruling (decision 18): a Sound preset now holds them, and what a preset does not name goes to its default.
- Source/PluginProcessor.cpp:2130-2152 writeSoundPreset: kit (everyParameter) resets every param missing from the file to default; sound preset only held ones. :2211-2213 save uses the same sets.
- Source/PluginProcessor.cpp:2048-2069 built-in sound presets apply soundFieldsPatch (Source/state/PrototypeImport.cpp:176): new fields not touched.
- Source/model/Presets.cpp:39-105 applySoundPreset: Inst merge; new fields keep current value.
- UI/PresetMenus.cpp:367-502: calls the processor only; no parameter list.
- docs/parameters.json: one row per param: index, id, name, type, min, max, default, unit, instField, smoothing, automatable, step, skewCentre, display, group, touchedBy, note (+choices, defaultLabel for choices).
- tools/fixtures/params.js:10 STATE_FIELDS; :43 required keys; :54-71 instField must exist in SLModel.defaultInst() (only vibSync excused, :59): a plugin-only marker is needed; :95-98 coverage and bypass-last.
- Every parameter needs exactly one tab control (section 6, test_editor).

## 4. Engine: envelope, tail, silence
- Source/engine/EngineConfig.h:59-62: kAttack 0.008, kRelease 0.06, kSteal 0.005, kChaseFade 0.010. :69 kQuietLevel 1e-3.
- Source/engine/Voice.h:71 EnvStage {attack 1, sustain 2, release 3, steal 4}; :287-288 st, aStep, rStep, sStep (no decay stage, no sustain level).
- Source/engine/Voice.cpp:76-80 initCommon sets env 0 and steps from constants; :170-171 aStep = fadeStep(kAttack, attackMax).
- Source/engine/Voice.cpp:315-322 release(): stage only, falls from the current level by rStep. :324-333 letGo (own clock). :335-342 fadeStep(seconds, beats) = max(1/(s*sr), 1/samples). :344-348 steal.
- Source/engine/Voice.cpp:175 initLive: live keys use the same steps.
- Source/engine/VoiceRender.cpp:75-113: the per-sample envelope; g = (g0 + dg*k) * e applied to bufL/bufR; done when e <= 0. Sustain leaves e as is.
- Source/engine/VoiceTick.cpp:144-175: note end (-> release, or bridging for a slide chain); :164-165 rStep = fadeStep(kRelease, releaseMax).
- Source/engine/VoiceChase.cpp:66 chased voice aStep = 1/(0.010*sr), env starts from 0. :30-53 replay does not run the envelope loop.
- Source/engine/EngineSchedule.cpp:404-428 doChase only takes notes with U <= u < U+effLen: a release tail of an ended note is never rebuilt after Play/jump.
- Source/core/Snapshot.h:86-87 attackMax/releaseMax (beats). Source/model/SnapshotCompiler.cpp:129-170 setPieceFades: quarter of a piece.
- Source/engine/Engine.cpp:178-188 releaseClipVoices (Stop/jump); :428 deleted note releases; :437-445 letClipGo; :636-651 retrigger; :654-671 noteOff (legato/sustain); :673-682 allNotesOff = steal.
- Source/engine/EngineSchedule.cpp:76-108 admitVoice: polyphony counts releasing voices; steals released first. :46-74 pool 64 (EngineConfig.h:90): long Release fills both.
- Source/engine/EnginePlan.cpp:54 quiet = level*env < 1e-3; :127 thinning order released, quiet, oldest. Long tails and Sustain 0 voices still cost heads until done.
- Source/engine/VoiceTick.cpp:579-609: filters set per tick (hollow 950 Hz; formant; low-pass 60*2^(v*8.3), Q kSqrt1_2 at :590-592), gT = amp^2*1.3*vel (:597), level = levelSum*gT (:609; knows nothing of drive or pan). :580 skipped during fast-forward.
- Source/engine/VoiceRender.cpp:65-73 filter order and filterResets guard. bufL/bufR are double (Voice.cpp:109-113 cleared).
- Source/engine/Voice.cpp:99-104 filter states reset per voice (hL,hR,fL,fR,lL,lR); any drive/oversampler state needs the same, and the pool forbids allocation.
- Source/engine/Voice.h:314 lpHz: written VoiceTick.cpp:593, read nowhere else.
- Source/engine/DisplayFrame.h:34-45 DisplayVoice: env, released, head levels; no filter, drive, pan. EngineDisplay.cpp:37,61; UI/strip/HeadsOverlay.cpp:58 alpha = level*env.
- Source/engine/EngineRaw.cpp:92-135: raw audition has its own fades; not the voice envelope.
- Silence detection: none in the processor; only kQuietLevel above and the output guard/limiter (Engine.cpp:824-825). Latency reported 0.

## 5. Theme
- UI/Theme.h:23-34 enum Tok, kNumTokens 77; :35 static_assert chipWarnTxt == 76 (insert laneDrive/lanePan before it, or move the assert); :46,74-75 arrays; :51 kDarkenedLight (3).
- UI/Theme.cpp:65-71 lane colour rows {name, dark, light}. There is no ui/theme.json in Source; it is Tests/fixtures/ui/theme.json.
- tools/fixtures/ui.js:9-30 reads tokens from the prototype's shell.html: 77, without drive/pan.
- Tests/plugin/test_theme.cpp:67 expects 77; :79 fixture 77; :115-121 "extra" tokens must be 0 and count equal (BREAKS with 2 plugin-only tokens); :191-206 contrast list names 7 lane tokens + noteLine (new two must be added to be tested; bar 2.5:1, plan says 3:1).

## 6. Tests and tools that fail on adding
Lanes / modes
- Tests/plugin/test_theme.cpp:67,79,119-121: 77 tokens (above).
- Tests/model/test_contract.cpp:498-508: ids.size() (engine/defs.json LANE_IDS, 10) == kNumLanes. :515-528 loops m < 8, names[8] (passes; 9/10 unchecked).
- Tests/model/test_snapshot.cpp:105-116: expects w["lanes"][code] for every kLanes entry from model/snapshots.json: drive/pan missing -> fails. :413-414: floats == 1024*(9*2+1025), becomes 11*2.
- Tests/engine/EngineRender.cpp:269-275: raw-snapshot render case reads o["lanes"][code] for every lane: "lane drive cannot be read". tools/fixtures/engine.js:178 writes SE.LANE_IDS (10).
- Tests/ui/test_keys.cpp:165: '9' and '0' must do nothing (BREAKS). :162-164,193 list modes 1..8.
- Tests/ui/test_copy_paste.cpp:362,393,435-437: "10 lanes" texts; :816 lit == 10; :821-827 copyMask 0x3fe.
- Tests/plugin/test_state.cpp:187: copyMask random in 0..0x3ff (passes, widen).
- Tests/ui/test_mod_wheels.cpp:4,209: 11 targets per wheel (13).
- Tests/ui/test_selection_tools.cpp:1733: menus == 7 lane arrows (check the loop bound).
- Tests/ui/test_ghost.cpp:538: menus == 7 (same).
- tools/fixtures/model.js:269-273: `M.LANE_IDS[k % 10]`: prototype lanes only; no change unless the prototype changes.
- Loop kNumLanes and pass as is (message text may say 10): test_live_template(engine):189, test_rec.cpp:282, test_codec.cpp:148, test_limits.cpp:178, ModelFixture.cpp:346,446, VoiceRig.cpp:35,81, test_format.cpp:79 (fixture's 10), test_copy_paste.cpp:625 (size comment).
- Size-sensitive (+~124 B per note): tests near kMaxClipBytes (test_copy_paste.cpp:625, test_limits.cpp:171-186, test_doc.cpp:335-340).
Parameters
- Tests/plugin/test_params.cpp:51,64: 50/50/50; :140 list[49] is bypass (stays true); :149-199 field table vs defaultInst (add rows); :235-280 round trip of every param at 101 points; :306-345 readouts from prototype.
- Tests/plugin/test_presets.cpp:204-222: doc.size() 50, agree 50, touched 32 (BREAKS at 62).
- Tests/plugin/test_state.cpp:343-350,505-506: PARM = kNumParams - 1 (generic; text says 49).
- Tests/plugin/test_editor.cpp:395-417: every param but bypass bound exactly once on [macros, sample, sound, slides]: a Shape tab must join the list.
- Tests/plugin/test_allocations.cpp:248-253 random param of kNumParams (generic; will sweep Quality, Attack etc. under the no-allocation check).
- Tests/plugin/test_plugin_type.cpp:39: tail 0.0.
- node tools/make-fixtures.js --check (.github/workflows/build.yml:46-48) runs params.js: bypass-last and instField rules.
Old states / parity
- Tests/plugin/test_bank_state.cpp:47-53,304-330: m8_*.bin must load, re-save byte for byte (:327) and render the hashes kM8Hashes (:330): must stay true.
- Tests/plugin/test_audio_path.cpp:105-107: exact silence 0.2 s after Stop (true at default Release only).
- Tests/engine/test_voice_parity.cpp:124-170, engine/renders.json: bit parity of defaults.

## 7. Tabs and controls
- UI/MainView.h:137: enum Tab {sample, macros, note, slides, copy, mods, sound, diag, numTabs}; :274 panels[numTabs]; :187-192 getters.
- UI/MainView.cpp:39 kTabNames[8]; :40 kTabIds[8] (UIST tab string; unknown id -> Sample); :205 TabStrip; :306-381 build each panel and set onLayoutChange; :483-485, :803-805, :868-877 index loops. Order of the enum and both arrays must match.
- Source/state/PrototypeImport.cpp:86 and .h:37 tab ids (prototype only).
- A new tab = subclass UI/tabs/TabPanel (TabPanel.h:32-77): knob(), segments(), choice(), toggle(), caption(), separator(), newRow(), add<C>(); heightFor/rowEnds for MainView::paneHeightFor (MainView.cpp:1150, 1261-1283). CMakeLists.txt finds new files by itself (file(GLOB ... CONFIGURE_DEPENDS)).
- TabPanel metrics: padX 8, padY 6, gap 6, rowGap 6 (TabPanel.h:56); control height 26 (TabPanel.cpp:7); separator 9 wide (:84); caption 18 high (:78).
- Knob: height 72, width 64..96 by name (Controls.h:115, Controls.cpp:225-229). ChoiceBox width = caption + box (Controls.cpp:819-825). SegmentedControl = caption + per segment text+14 (:687-702). Toggle = FlatButton width (:270-283). PillToggle Controls.h:200.
- There is no number-box control in Controls.h (ParamBinding, ParamSynced, FineSlider, Knob, FlatButton, ParamToggle, PillToggle, SegmentedControl, ChoiceBox, TabStrip, Caption, PresetButton, ChevronButton).
- Tab row: UI/Controls.cpp:886-899 tab width = text+16, no wrap or scroll. MainView.cpp:1295-1307: room = width - 56 fold - 8 - 10 - 4*27+6 zoom - 8 - 6 = ~698 px at 900, ~898 at 1100 (from the code's constants). Tabs today ~564 px (GDI estimate); "Shape" adds ~51 (~615): fits both.
- UI/tabs/SoundTab.cpp:92-116: knob examples; VibratoSyncColumn (:15-50) shows a list set into a knob-sized column.

## Added after the reviews (2026-12-23)
- Written at 37b0348. M8.5's fix pass (ca686d4) came after it, so line numbers in the roll, Voice.cpp, EngineSchedule.cpp and the pattern strip have moved a little.
- Where this map asks a question, plan 7.12's decisions 6 to 23 have the answer.
- Three more checks count lanes or bytes: Tests/plugin/test_bank_state.cpp:327-350 (an M8 state saved again is no longer byte for byte: decision 20),
  Tests/engine/test_parity.cpp:112-116 and Tests/engine/test_engine_api.cpp:100-103 (the prototype's LANE_IDS must have exactly kNumLanes entries: decision 20's helper).
- Source/state/PrototypeImport.cpp:207-236 wholeInstPatch names every field by hand: without the 12 new ones an imported prototype save keeps the current envelope, Drive and filter (decision 18; :56 and Tests/plugin/test_import.cpp:73,156 show the pattern for a plugin-only field).
- A slide chain is one voice: "armed" is the OR over all its notes (decision 11).
