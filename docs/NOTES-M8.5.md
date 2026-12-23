# NOTES M8.5: Patterns and Divide

One section per part (P1 to P4, then Fix). Each part keeps its Progress list current.

## P1: Divide, the computer keys, and notes past the clip end

### Progress

- Done: `model::divide` and its test; the short fades of pieces and their test; the fixture budget (8 MB).
- Written, waiting for its first build: the wheel gesture and its badge, the Tools drawer's Divide panel, the computer
  keys, notes past the clip end, and their tests and pictures.
- Next: the first build's findings, the pictures, the figures and the hand-off below.

### Decisions

- **What a piece is for the short fades (7.11 decision 7).** The saved clip has no mark for a piece, so the snapshot
  compiler finds them: a note with Restart sample here that starts where another note ends, at the same pitch, or at any
  pitch when that note has Restart too (a piece moved to another row is still a piece). So Chop's pieces have the short
  fades as well. A Restart note anywhere else plays as before, and the prototype's renders are unchanged.
- **The first piece keeps the engine's own 8 ms attack**, because it is not a restarted piece. Divided very fine, the first
  few milliseconds are softer than the rest.
