# undo

Undo and redo of what the user edits: the picks, and the clip the player
has (its ends, and so which pick it is).

## State

- `UND_Undo` (undo.h), one, made in `_EntryPoint` (main.c) and kept in
  `App_State.undo`: what there was when it was last shown (`now`), up to
  `UND_CAP` states before it (`undo`) and the ones stepped back from
  (`redo`).
- `UND_State`: all that is edited at one moment, whole and flat: every
  pick, the path of the video the player has, its clip's start, end and
  best moment. A step back is a copy of one of these, not an edit run
  backwards. Its strings are on the undo's arena, each kept once
  (`_UND_Keep`), so a state is copied as it is.

## Functions

- `UND_Alloc()`.
- `UND_Track(undo, picks, path, start_s, end_s, best_s, busy)`: once a
  frame, after the UI is built. When what there is differs from `now`,
  `now` goes on the undo states, the redo ones are forgotten, and what
  there is becomes `now`. While `busy` (a drag) nothing is done, so a
  drag is one step. With `moved_on` set (by whoever opened another clip,
  or closed the player) and the picks as they were, what differs is not
  an edit and no step is made.
- `UND_Step(undo, by)`: a step back (-1) or on again (1): `now` goes on
  the other side's states and the state stepped to is `now`, returned for
  the caller to put back (0: none). The caller sets `moved_on` if what it
  put back may not be all of the state.

## Used by

- `frame.c`: `UND_Track` at the end of `FR_Frame`'s UI build;
  `_FR_Undo` (Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z) puts a state back with
  `PCK_Set` and, when the player has the same video, the clip.
