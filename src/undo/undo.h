////////////////////////////////
//~ bgz: undo
//
// Undo and redo of what the user edits: the picks, and the clip the player
// has (its ends, which pick it is). Nothing that edits knows of this layer:
// once a frame it is shown what there is (UND_Track), and when that is not
// what it was, what it was is kept whole to go back to. So an edit added
// later is undone without a line written for it.
//
// All of it is called from the main thread.

#ifndef UNDO_H
#define UNDO_H

// How many steps back are kept; the oldest is forgotten.
#define UND_CAP 64

// All that is edited, at one moment. Its strings are on the undo's arena.
typedef struct UND_State UND_State;
struct UND_State {
   PCK_Pick picks[PCK_CAP];
   U64      count;
   String8  path;    // the video the player has; empty: none
   F64      start_s; // its clip
   F64      end_s;
   F64      best_s;
};

typedef struct UND_Undo UND_Undo;
struct UND_Undo {
   Arena*     arena;
   String8    kept[4096]; // the states' strings, each once
   U64        kept_count;
   B32        has_now;
   UND_State  now;  // what there was when last shown
   UND_State* undo; // UND_CAP of each, the latest last
   U64        undo_count;
   UND_State* redo;
   U64        redo_count;
   B32        moved_on; // what differs this frame is no edit (another clip opened): not a step to undo
};

internal UND_Undo* UND_Alloc(void);

// Once a frame, with what there is now (path empty and the times 0 without
// a player). busy: an edit is under way (a drag), and is one step when it
// is over.
internal void UND_Track(UND_Undo* undo, PCK_Picks* picks, String8 path, F64 start_s, F64 end_s, F64 best_s, B32 busy);

// A step back (by -1) or on again (by 1): the state to put back, which the
// caller does, or 0 when there is none.
internal UND_State* UND_Step(UND_Undo* undo, S64 by);

#endif // UNDO_H
