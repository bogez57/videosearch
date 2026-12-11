////////////////////////////////
//~ bgz: undo
//
// See undo.h.

internal UND_Undo*
UND_Alloc(void) {
   Arena*    arena = ArenaAlloc();
   UND_Undo* undo = PushArray(arena, UND_Undo, 1);
   undo->arena = arena;
   undo->undo = PushArray(arena, UND_State, UND_CAP);
   undo->redo = PushArray(arena, UND_State, UND_CAP);
   return undo;
}

internal String8
_UND_Keep(UND_Undo* undo, String8 string) {
   for (U64 i = 0; i < undo->kept_count; i += 1) {
      if (Str8Match(undo->kept[i], string, 0)) {
         return undo->kept[i];
      }
   }
   String8 result = PushStr8Copy(undo->arena, string);
   if (undo->kept_count < ArrayCount(undo->kept)) {
      undo->kept[undo->kept_count++] = result;
   }
   return result;
}

internal B32
_UND_IsNow(UND_Undo* undo, PCK_Picks* picks, String8 path, F64 start_s, F64 end_s, B32* picks_same) {
   UND_State* now = &undo->now;
   B32        same = (now->count == picks->count);
   for (U64 i = 0; same && i < picks->count; i += 1) {
      PCK_Pick* a = &now->picks[i];
      PCK_Pick* b = &picks->v[i];
      same = (a->start_s == b->start_s && a->end_s == b->end_s && a->best_s == b->best_s && Str8Match(a->path, b->path, 0));
   }
   *picks_same = same;
   return same && now->start_s == start_s && now->end_s == end_s && Str8Match(now->path, path, 0);
}

internal void
_UND_Push(UND_State* states, U64* count, UND_State* state) {
   if (*count == UND_CAP) {
      MemoryCopy(&states[0], &states[1], (UND_CAP - 1) * sizeof(UND_State));
      *count -= 1;
   }
   MemoryCopy(&states[*count], state, sizeof(UND_State));
   *count += 1;
}

internal void
UND_Track(UND_Undo* undo, PCK_Picks* picks, String8 path, F64 start_s, F64 end_s, F64 best_s, B32 busy) {
   B32 picks_same = 0;
   B32 is_now = undo->has_now && _UND_IsNow(undo, picks, path, start_s, end_s, &picks_same);
   if (!is_now && !busy) {
      if (undo->has_now && !(undo->moved_on && picks_same)) {
         _UND_Push(undo->undo, &undo->undo_count, &undo->now);
         undo->redo_count = 0;
      }
      UND_State* now = &undo->now;
      now->count = picks->count;
      for (U64 i = 0; i < picks->count; i += 1) {
         now->picks[i] = picks->v[i];
         now->picks[i].path = _UND_Keep(undo, picks->v[i].path);
         now->picks[i].query = _UND_Keep(undo, picks->v[i].query);
      }
      now->path = _UND_Keep(undo, path);
      now->start_s = start_s;
      now->end_s = end_s;
      now->best_s = best_s;
      undo->has_now = 1;
   }
   if (!busy) {
      undo->moved_on = 0;
   }
}

internal UND_State*
UND_Step(UND_Undo* undo, S64 by) {
   UND_State* from = (by < 0) ? undo->undo : undo->redo;
   U64*       from_count = (by < 0) ? &undo->undo_count : &undo->redo_count;
   UND_State* result = 0;
   if (undo->has_now && *from_count != 0) {
      _UND_Push((by < 0) ? undo->redo : undo->undo, (by < 0) ? &undo->redo_count : &undo->undo_count, &undo->now);
      *from_count -= 1;
      MemoryCopy(&undo->now, &from[*from_count], sizeof(UND_State));
      result = &undo->now;
   }
   return result;
}
