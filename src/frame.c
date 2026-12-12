////////////////////////////////
//~ bgz: one frame's work
//
// FrameWork is everything between the renderer's begin and end of a frame
// (main.c): read this frame's input, search again if what was typed or the
// videos changed, build the UI layer's tree - the search bar, the status
// line, the list of hits - and draw it. It also runs with no events at all,
// when Windows asks for a repaint during a resize - see _Main_RepaintFrame in
// main.c.
//
//    +--------------------------------------------------------+
//    |  [ a car driving down a highway|                    ]  |
//    |  3 hits. 120 videos in 2 folders.                      |
//    |  [] highway_trip.mp4  1:22 to 1:31  match 87  D:\videos\2024 |
//    |    ...                                                 |
//    |  Type to search. Drop a folder of videos to add it.    |
//    +--------------------------------------------------------+
//
// The UI parts are ported from the slideshow's frame.c (_FR_UIEventsFromEvents,
// _FR_BeginUI, _FR_DrawUITree), which has them from the editor's.

internal void
FR_Notice(App_State* app_state, String8 notice) {
   // Kept a copy of: a notice may have been made on a scratch arena.
   U64 size = Min(notice.size, sizeof(app_state->notice_text));
   MemoryCopy(app_state->notice_text, notice.str, size);
   app_state->notice = Str8(app_state->notice_text, size);
   app_state->notice_us = NowTimeUS();
}

internal String8
FR_CurrentNotice(App_State* app_state) {
   String8 result = {0};
   U64     notice_us = (U64)(FR_NOTICE_SECONDS * 1000000.0f);
   if (app_state->notice.size != 0 && NowTimeUS() - app_state->notice_us < notice_us) {
      result = app_state->notice;
   }
   return result;
}

internal String8
FR_WholePath(Arena* arena, String8 path) {
   B32 is_whole = ((path.size >= 2 && path.str[1] == ':') ||
                   (path.size >= 1 && (path.str[0] == '\\' || path.str[0] == '/')));

   String8 result = {0};
   if (is_whole) {
      result = PushStr8Copy(arena, path);
   } else {
      Temp    scratch = ScratchBegin(&arena, 1);
      String8 start = GetCurrentPath(scratch.arena);
      while (start.size > 0 && (start.str[start.size - 1] == '\\' || start.str[start.size - 1] == '/')) {
         start.size -= 1;
      }
      // "." and ".\\name" are the folder itself and name in it.
      while (path.size >= 1 && path.str[0] == '.' &&
             (path.size == 1 || path.str[1] == '\\' || path.str[1] == '/')) {
         path = Str8Skip(path, Min(path.size, 2));
      }
      result = (path.size != 0) ? PushStr8F(arena, "%S\\%S", start, path) : PushStr8Copy(arena, start);
      ScratchEnd(scratch);
   }

   for (U64 i = 0; i < result.size; i += 1) {
      if (result.str[i] == '/') {
         result.str[i] = '\\';
      }
   }
   // No \ at the end - but a drive's own folder keeps its one: C:\ .
   while (result.size > 3 && result.str[result.size - 1] == '\\') {
      result.size -= 1;
   }

   return result;
}

////////////////////////////////
//~ bgz: the log

internal String8
FR_LocalFolder(Arena* arena) {
   String8 result = PushStr8F(arena, "%S\\local", GetProcessInfo()->binary_path);
   if (!FilePathExists(result)) {
      MakeDirectory(result);
   }
   return result;
}

internal void
FR_OpenLogFile(App_State* app_state) {
   Temp    scratch = ScratchBegin(0, 0);
   String8 folder = PushStr8F(scratch.arena, "%S\\logs", FR_LocalFolder(scratch.arena));
   if (!FilePathExists(folder)) {
      MakeDirectory(folder);
   }

   // The last run's log is kept, one back: it is the one wanted after a run
   // that went wrong.
   String8 path = PushStr8F(scratch.arena, "%S\\videosearch_log.txt", folder);
   if (FilePathExists(path)) {
      CopyFilePath(PushStr8F(scratch.arena, "%S\\videosearch_log_previous.txt", folder), path);
   }

   // ShareRead: it can be read while the program runs.
   app_state->log_file = FileOpen(AccessFlag_Write | AccessFlag_ShareRead, path);
   app_state->log_file_off = 0;

   ScratchEnd(scratch);
}

internal void
FR_WriteLogs(App_State* app_state, LogScopeResult logs) {
   Temp scratch = ScratchBegin(0, 0);

   char* prefixes[LogMsgKind_COUNT] = {0};
   prefixes[LogMsgKind_Info] = ">>> ";
   prefixes[LogMsgKind_UserError] = "!!! ";
   prefixes[LogMsgKind_UserWarning] = "??? ";

   for (U64 kind = 0; kind < LogMsgKind_COUNT; kind += 1) {
      // A line at a time, each with what kind it is in front.
      String8 text = logs.strings[kind];
      U64     pos = 0;
      while (pos < text.size) {
         U64 line_start = pos;
         while (pos < text.size && text.str[pos] != '\n') pos += 1;
         String8 line = Str8SkipChopWhitespace(Str8Substr(text, R1U64(line_start, pos)));
         pos += 1;
         if (line.size == 0) {
            continue;
         }

         String8 out = PushStr8F(scratch.arena, "%s%S\n", prefixes[kind], line);
         if (!FileMatch(app_state->log_file, FileZero())) {
            app_state->log_file_off +=
                FileWrite(app_state->log_file, R1U64(app_state->log_file_off, app_state->log_file_off + out.size), out.str);
         }
         // And to the console, for a run started from one.
         printf("%.*s", Str8VArg(out));
      }
   }

   ScratchEnd(scratch);
}

////////////////////////////////
//~ bgz: the folders of videos

// In the program's local folder, beside it, so that it goes where the
// program goes and is found wherever the program is started from. A folder
// a line.
internal String8
_FR_FoldersFilePath(Arena* arena) {
   Temp    scratch = ScratchBegin(&arena, 1);
   String8 result = PushStr8F(arena, "%S\\folders.txt", FR_LocalFolder(scratch.arena));
   ScratchEnd(scratch);
   return result;
}

internal void
_FR_SaveFolders(App_State* app_state) {
   Temp        scratch = ScratchBegin(0, 0);
   String8List lines = {0};
   for (String8Node* node = app_state->library->folders.first; node != 0; node = node->next) {
      Str8ListPush(scratch.arena, &lines, node->string);
      Str8ListPush(scratch.arena, &lines, Str8Lit("\n"));
   }
   // Not being able to write it loses only the list.
   WriteDataToFilePath(_FR_FoldersFilePath(scratch.arena), Str8ListJoin(scratch.arena, &lines, 0));
   ScratchEnd(scratch);
}

internal void
FR_LoadFolders(App_State* app_state) {
   Temp    scratch = ScratchBegin(0, 0);
   String8 data = DataFromFilePath(scratch.arena, _FR_FoldersFilePath(scratch.arena));

   // Ones that are no longer there are left out: LIB_AddFolder takes only a
   // folder that is.
   U64 pos = 0;
   while (pos < data.size) {
      U64 line_start = pos;
      while (pos < data.size && data.str[pos] != '\n') pos += 1;
      String8 line = Str8SkipChopWhitespace(Str8Substr(data, R1U64(line_start, pos)));
      pos += 1;
      if (line.size != 0) {
         LIB_AddFolder(app_state->library, line);
      }
   }

   ScratchEnd(scratch);
}

internal void
FR_RemoveFolder(App_State* app_state, String8 folder) {
   // The folder is a piece of the library's own, which taking it out lets go of.
   Temp    scratch = ScratchBegin(0, 0);
   String8 copy = PushStr8Copy(scratch.arena, folder);
   if (LIB_RemoveFolder(app_state->library, copy)) {
      _FR_SaveFolders(app_state);
      LogInfoF("Folder taken out: %S\n", copy);
      FR_Notice(app_state, Str8Lit("Folder taken out. Its videos are no longer searched."));
   }
   ScratchEnd(scratch);
}

internal void
FR_AddFolder(App_State* app_state, String8 path) {
   Temp    scratch = ScratchBegin(0, 0);
   String8 folder = FR_WholePath(scratch.arena, path);

   // A file stands for the folder it is in.
   FileProperties props = PropertiesFromFilePath(folder);
   if (folder.size != 0 && !(props.flags & FilePropertyFlag_IsFolder) && FilePathExists(folder)) {
      folder = Str8ChopLastSlash(folder);
   }

   if (LIB_AddFolder(app_state->library, folder)) {
      _FR_SaveFolders(app_state);
      LogInfoF("Folder added: %S\n", folder);
      FR_Notice(app_state, Str8Lit("Folder added."));
   } else if (PropertiesFromFilePath(folder).flags & FilePropertyFlag_IsFolder) {
      FR_Notice(app_state, Str8Lit("That folder is already being searched."));
   } else {
      LogUserErrorF("Not a folder: %S\n", folder);
      FR_Notice(app_state, Str8Lit("Not a folder, so not added."));
   }

   ScratchEnd(scratch);
}

////////////////////////////////
//~ bgz: input

// The search bar takes what is typed: there is nothing else on the screen to
// type into. Backspace takes off the last character, Esc empties it.
////////////////////////////////
//~ bgz: playing a hit

internal void
_FR_StopPlaying(App_State* app_state) {
   if (app_state->play_video != 0) {
      VID_SetPlaying(app_state->play_video, 0);
      U64 last = ArrayCount(app_state->play_parked) - 1;
      VID_Close(app_state->play_parked[last]);
      MemoryCopy(&app_state->play_parked[1], &app_state->play_parked[0], last * sizeof(VID_Video*));
      app_state->play_parked[0] = app_state->play_video;
   }
   app_state->play_video = 0;
   app_state->undo->moved_on = 1;
}

// Opens the video at path in place of the list, and plays it from the
// clip's start: a hit's, or the pick_idx'th pick's (-1: not a pick's).
internal void
_FR_PlayClip(App_State* app_state, String8 path, SRCH_Hit* hit, S64 pick_idx) {
   // The video that is open already stays open: only the place changes.
   B32 same_video = (app_state->play_video != 0 && Str8Match(app_state->play_path, path, 0));
   B32 was_parked = 0;
   if (!same_video) {
      _FR_StopPlaying(app_state);
      U64 count = ArrayCount(app_state->play_parked);
      for (U64 i = 0; i < count && !was_parked; i += 1) {
         VID_Video* parked = app_state->play_parked[i];
         if (parked != 0 && Str8Match(VID_Path(parked), path, 0)) {
            MemoryCopy(&app_state->play_parked[i], &app_state->play_parked[i + 1], (count - 1 - i) * sizeof(VID_Video*));
            app_state->play_parked[count - 1] = 0;
            app_state->play_video = parked;
            was_parked = 1;
         }
      }
      if (!was_parked) {
         app_state->play_video = VID_Open(path, app_state->use_gpu);
      }
   }
   app_state->search_focused = 0;
   if (app_state->play_video == 0) {
      FR_Notice(app_state, Str8Lit("That video could not be opened."));
   } else {
      if (!same_video) {
         ArenaClear(app_state->play_arena);
         app_state->play_path = PushStr8Copy(app_state->play_arena, path);
         app_state->play_name = Str8SkipLastSlash(app_state->play_path);
      }
      app_state->play_hit = *hit;
      app_state->undo->moved_on = 1;
      app_state->play_from = *hit;
      app_state->play_trim_drag = 0;
      app_state->play_to_end = (hit->end_s > hit->start_s);
      app_state->play_pick = (U64)(pick_idx + 1);
      F64 fps = VID_FramesPerSecond(app_state->play_video);
      app_state->play_fps = (fps > 0) ? fps : 25.0;
      app_state->play_last_s = hit->start_s;
      app_state->play_shuttle = 1;
      app_state->play_scrub_resume = 0;
      app_state->play_auto = 0;
      app_state->play_zoom = 1; // the line shows the whole video
      app_state->play_zoom_to = 1;
      VID_SetSpeed(app_state->play_video, 1.0);
      if (same_video || was_parked || hit->start_s > 0) {
         VID_Seek(app_state->play_video, hit->start_s);
      }
      VID_SetPlaying(app_state->play_video, 1);
   }
}

// A step back in what was edited (by -1), or on again (by 1): the picks
// as they were, and the clip if the player still has that video.
internal void
_FR_Undo(App_State* app_state, S64 by) {
   UND_State* state = (app_state->play_trim_drag || app_state->play_select_drag) ? 0 : UND_Step(app_state->undo, by);
   if (state == 0) {
      FR_Notice(app_state, (by < 0) ? Str8Lit("Nothing to undo.") : Str8Lit("Nothing to redo."));
   } else {
      PCK_Set(app_state->picks, state->picks, state->count);
      if (app_state->play_video != 0) {
         SRCH_Hit* clip = &app_state->play_hit;
         if (Str8Match(state->path, app_state->play_path, 0)) {
            clip->start_s = state->start_s;
            clip->end_s = state->end_s;
            clip->best_s = state->best_s;
         }
         app_state->play_pick = (U64)(PCK_Find(app_state->picks, app_state->play_path, clip->start_s, clip->end_s) + 1);
         app_state->play_to_end = 0;
      }
      app_state->undo->moved_on = 1;
      FR_Notice(app_state, (by < 0) ? Str8Lit("Undone. Ctrl+Y puts it back.") : Str8Lit("Redone."));
   }
}

// The clip as it is goes into the picks: a section the user marked is a
// pick at once.
internal void
_FR_PickSection(App_State* app_state) {
   SRCH_Hit* clip = &app_state->play_hit;
   app_state->play_pick = 0;
   if (PCK_Add(app_state->picks, app_state->play_path, app_state->results_query, clip->start_s, clip->end_s, clip->best_s)) {
      app_state->play_pick = app_state->picks->count;
      FR_Notice(app_state, Str8Lit("A new section, in the picks. Drag its ends, or I and O, to change it."));
   } else {
      FR_Notice(app_state, Str8Lit("Not picked: it is among the picks already, or they are full."));
   }
}

// A new section of the video that is open, from where it is now: the
// clip is no longer the pick or the hit it was, which stay as they are,
// and is a pick of its own.
internal void
_FR_NewSection(App_State* app_state) {
   SRCH_Hit* clip = &app_state->play_hit;
   F64       duration_s = VID_Duration(app_state->play_video);
   clip->start_s = VID_Position(app_state->play_video);
   clip->end_s = clip->start_s + 5.0;
   if (duration_s > 0 && clip->end_s > duration_s) {
      clip->end_s = duration_s;
      clip->start_s = Max(Min(clip->start_s, duration_s - 1.0), 0.0);
   }
   clip->best_s = clip->start_s;
   app_state->play_to_end = 0;
   _FR_PickSection(app_state);
}

// J K L: 0 stops, 1 plays, more plays that many times as fast, less than 0
// goes backwards that many times as fast (_FR_UpdatePlaying), paused: the
// player only plays forwards.
internal void
_FR_Shuttle(App_State* app_state, F64 shuttle) {
   VID_Video* video = app_state->play_video;
   app_state->play_shuttle = shuttle;
   app_state->play_back_us = NowTimeUS();
   VID_SetSpeed(video, (shuttle > 1) ? shuttle : 1.0);
   VID_SetPlaying(video, shuttle > 0);
}

// The reel: clips played and scrubbed as if they were one video. With a
// pick folder open in the list, its picks, in their order; else a page of
// the search's hits that are clips, in the order they were found: the
// _FR_REEL_HITS the open clip is among, or the first.
#define _FR_REEL_CAP 200
#define _FR_REEL_HITS 50

typedef struct _FR_Reel _FR_Reel;
struct _FR_Reel {
   B32      of_picks;
   U64      first;  // of hits: the page's first in the results,
   S64      before; // the last clip of the page before, -1 none,
   S64      after;  // and the first of the page after
   U64      count;
   SRCH_Hit v[_FR_REEL_CAP];
   String8  paths[_FR_REEL_CAP];
   U64      picks[_FR_REEL_CAP]; // of picks: which one, +1
};

internal _FR_Reel*
_FR_ReelGet(App_State* app_state, Arena* arena) {
   _FR_Reel*  reel = PushArray(arena, _FR_Reel, 1);
   PCK_Picks* picks = app_state->picks;
   reel->of_picks = (app_state->picks_open && app_state->picks_folder_open);
   if (reel->of_picks) {
      String8 folder = Str8(app_state->picks_folder, app_state->picks_folder_size);
      for (U64 i = 0; i < picks->count && reel->count < _FR_REEL_CAP; i += 1) {
         PCK_Pick* pick = &picks->v[i];
         if (Str8Match(pick->query, folder, 0) && pick->end_s > pick->start_s) {
            SRCH_Hit* hit = &reel->v[reel->count];
            hit->start_s = pick->start_s;
            hit->end_s = pick->end_s;
            hit->best_s = pick->best_s;
            reel->paths[reel->count] = pick->path;
            reel->picks[reel->count] = i + 1;
            reel->count += 1;
         }
      }
   } else if (app_state->results_library_gen == app_state->library->generation) {
      SRCH_Results* results = &app_state->results;
      for (U64 i = 0; app_state->play_video != 0 && i < results->count; i += 1) {
         if (results->v[i].start_s == app_state->play_from.start_s && results->v[i].end_s == app_state->play_from.end_s &&
             Str8Match(app_state->library->videos[results->v[i].video_idx].path, app_state->play_path, 0)) {
            reel->first = (i / _FR_REEL_HITS) * _FR_REEL_HITS;
            break;
         }
      }
      reel->before = -1;
      reel->after = -1;
      for (U64 i = reel->first; i > 0 && reel->before < 0; i -= 1) {
         reel->before = (results->v[i - 1].end_s > results->v[i - 1].start_s) ? (S64)(i - 1) : -1;
      }
      for (U64 i = reel->first + _FR_REEL_HITS; i < results->count && reel->after < 0; i += 1) {
         reel->after = (results->v[i].end_s > results->v[i].start_s) ? (S64)i : -1;
      }
      for (U64 i = reel->first; i < Min(results->count, reel->first + _FR_REEL_HITS); i += 1) {
         if (results->v[i].end_s > results->v[i].start_s) {
            reel->v[reel->count] = results->v[i];
            reel->paths[reel->count] = app_state->library->videos[results->v[i].video_idx].path;
            reel->count += 1;
         }
      }
   }
   return reel;
}

// Which of the reel's clips the one that is open is. -1: none.
internal S64
_FR_ReelIdx(App_State* app_state, _FR_Reel* reel) {
   S64 result = -1;
   for (U64 i = 0; app_state->play_video != 0 && i < reel->count && result < 0; i += 1) {
      // A pick stays itself when its ends are dragged.
      B32 same = reel->of_picks ? (reel->picks[i] == app_state->play_pick)
                                : (reel->v[i].start_s == app_state->play_from.start_s && reel->v[i].end_s == app_state->play_from.end_s &&
                                   Str8Match(reel->paths[i], app_state->play_path, 0));
      if (same) {
         result = (S64)i;
      }
   }
   return result;
}

// Opens the reel's idx'th clip at time_s of its video, playing at shuttle
// or stopped (0). What is typed goes where it went.
internal void
_FR_ReelOpen(App_State* app_state, U64 idx, F64 time_s, F64 shuttle) {
   Temp      scratch = ScratchBegin(0, 0);
   _FR_Reel* reel = _FR_ReelGet(app_state, scratch.arena);
   if (idx < reel->count) {
      SRCH_Hit* hit = &reel->v[idx];
      String8   path = reel->paths[idx];
      B32       search_focused = app_state->search_focused;
      F64       resume = app_state->play_scrub_resume;
      B32       was_auto = app_state->play_auto;
      _FR_PlayClip(app_state, path, hit,
                   reel->of_picks ? (S64)reel->picks[idx] - 1 : PCK_Find(app_state->picks, path, hit->start_s, hit->end_s));
      app_state->list_show_open = 1;
      app_state->search_focused = search_focused;
      app_state->play_auto = was_auto;
      if (app_state->play_video != 0) {
         app_state->play_scrub_resume = resume;
         if (time_s != hit->start_s) {
            VID_Scrub(app_state->play_video, time_s);
         }
         app_state->play_scrub_s = time_s;
         _FR_Shuttle(app_state, shuttle);
      }
   }
   ScratchEnd(scratch);
}

// Opens the search's idx'th hit, as the reel opens one of its own: for
// going on into the page of the reel before or after.
internal void
_FR_OpenResult(App_State* app_state, U64 idx, F64 shuttle) {
   if (idx < app_state->results.count) {
      SRCH_Hit hit = app_state->results.v[idx];
      String8  path = app_state->library->videos[hit.video_idx].path;
      B32      search_focused = app_state->search_focused;
      _FR_PlayClip(app_state, path, &hit, PCK_Find(app_state->picks, path, hit.start_s, hit.end_s));
      app_state->search_focused = search_focused;
      app_state->list_show_open = 1;
      if (app_state->play_video != 0) {
         _FR_Shuttle(app_state, shuttle);
      }
   }
}

// Once a frame: the frame that is due into the player's texture, and the
// clip stopped at its end - once: played again, it goes on past it. Looping,
// a clip played into its end starts again instead.
internal void
_FR_UpdatePlaying(App_State* app_state) {
   // A hit of the reel asked for in the last frame, by the mouse or a key.
   if (app_state->play_reel_go != 0) {
      U64 idx = app_state->play_reel_go - 1;
      app_state->play_reel_go = 0;
      _FR_ReelOpen(app_state, idx, app_state->play_reel_go_s, app_state->play_reel_go_play);
      app_state->play_reel_go_play = 0;
   }
   if (app_state->play_result_go != 0) {
      U64 idx = app_state->play_result_go - 1;
      app_state->play_result_go = 0;
      _FR_OpenResult(app_state, idx, app_state->play_reel_go_play);
      app_state->play_reel_go_play = 0;
   }
   VID_Video* video = app_state->play_video;
   if (video != 0) {
      VID_Update(video);
      SRCH_Hit* clip = &app_state->play_hit;
      F64       at_s = VID_Position(video);
      // Played into, not sought past: a frame's step is never as much as half a second.
      B32 played_past = (VID_IsPlaying(video) && clip->end_s > clip->start_s && app_state->play_last_s < clip->end_s &&
                         at_s >= clip->end_s && at_s - app_state->play_last_s < 0.5);
      if (app_state->play_loop && played_past) {
         VID_Seek(video, clip->start_s);
      } else if (app_state->play_to_end && VID_IsPlaying(video) && at_s >= clip->end_s) {
         // On to the reel's next clip, if this is one of them and not the last.
         Temp      scratch = ScratchBegin(0, 0);
         _FR_Reel* reel = _FR_ReelGet(app_state, scratch.arena);
         S64       reel_idx = app_state->play_reel ? _FR_ReelIdx(app_state, reel) : -1;
         B32       on = (reel_idx >= 0 && (U64)reel_idx + 1 < reel->count);
         F64       next_s = on ? reel->v[reel_idx + 1].start_s : 0;
         S64       after = (reel_idx >= 0 && (U64)reel_idx + 1 == reel->count) ? reel->after : -1; // into the next page
         ScratchEnd(scratch);
         if (on) {
            _FR_ReelOpen(app_state, (U64)reel_idx + 1, next_s, Max(app_state->play_shuttle, 1.0));
            return;
         }
         if (after >= 0) {
            _FR_OpenResult(app_state, (U64)after, Max(app_state->play_shuttle, 1.0));
            return;
         }
         _FR_Shuttle(app_state, 0);
         app_state->play_to_end = 0;
      }
      // Backwards: a jump back every tenth of a second, each one the time
      // since the last times the shuttle. A seek decodes from the key frame
      // before it, so not more often.
      U64 now_us = NowTimeUS();
      if (app_state->play_shuttle < 0 && now_us - app_state->play_back_us >= 100000) {
         F64 since_s = Min((F64)(now_us - app_state->play_back_us) / 1000000.0, 0.25);
         app_state->play_back_us = now_us;
         VID_Scrub(video, Max(at_s + since_s * app_state->play_shuttle, 0.0));
         app_state->play_to_end = 0;
         if (at_s <= 0) {
            app_state->play_shuttle = 0;
         }
      }
      app_state->play_last_s = VID_Position(video);
   }
}

// 00:01:23:12 - hours, minutes, seconds, and the frame in that second.
internal String8
_FR_Timecode(Arena* arena, F64 seconds, F64 fps) {
   seconds = Max(seconds, 0.0);
   U64 s = (U64)seconds;
   U64 f = (U64)((seconds - (F64)s) * fps + 0.01);
   return PushStr8F(arena, "%02llu:%02llu:%02llu:%02llu", (unsigned long long)(s / 3600), (unsigned long long)(s / 60 % 60),
                    (unsigned long long)(s % 60), (unsigned long long)f);
}

internal String8
_FR_Clock(Arena* arena, F64 seconds) {
   U64 s = (U64)Max(seconds, 0.0);
   return PushStr8F(arena, "%llu:%02llu", (unsigned long long)(s / 60), (unsigned long long)(s % 60));
}

////////////////////////////////
//~ bgz: the search bar's text
//
// query_cursor is where what is typed goes, query_mark the other end of
// what is selected: the same place when nothing is. Both count bytes, and
// are never inside a character: the bytes after a character's first are
// 10xxxxxx in UTF-8.

// The place one character, or one word, before or after at.
internal U64
_FR_QueryStep(App_State* app_state, U64 at, S32 dir, B32 word) {
   U8* q = app_state->query;
   U64 size = app_state->query_size;
   if (dir < 0) {
      while (word && at > 0 && q[at - 1] == ' ') at -= 1;
      do {
         if (at > 0) at -= 1;
         while (at > 0 && (q[at] & 0xC0) == 0x80) at -= 1;
      } while (word && at > 0 && q[at - 1] != ' ');
   } else {
      while (word && at < size && q[at] == ' ') at += 1;
      do {
         if (at < size) at += 1;
         while (at < size && (q[at] & 0xC0) == 0x80) at += 1;
      } while (word && at < size && q[at] != ' ');
   }
   return at;
}

// Puts text in place of what is selected - or, with nothing selected, in at
// the cursor - and the cursor after it. As much of it as there is room for.
internal void
_FR_QueryReplace(App_State* app_state, String8 text) {
   U64 lo = Min(app_state->query_cursor, app_state->query_mark);
   U64 hi = Max(app_state->query_cursor, app_state->query_mark);
   U64 room = APP_QUERY_CAP - (app_state->query_size - (hi - lo));
   if (text.size > room) {
      text.size = room;
      while (text.size > 0 && (text.str[text.size] & 0xC0) == 0x80) text.size -= 1;
   }
   MemoryCopy(app_state->query + lo + text.size, app_state->query + hi, app_state->query_size - hi);
   MemoryCopy(app_state->query + lo, text.str, text.size);
   app_state->query_size = app_state->query_size - (hi - lo) + text.size;
   app_state->query_cursor = lo + text.size;
   app_state->query_mark = app_state->query_cursor;
   app_state->search_focused = 1;
   app_state->search_caret_us = NowTimeUS();
}

internal void
_FR_Input(App_State* app_state) {
   WM_EventList* events = &app_state->events;
   WM_Window     window = app_state->window;
   if (app_state->play_close) {
      app_state->play_close = 0;
      _FR_StopPlaying(app_state);
   }
   B32           player_keys = (app_state->play_video != 0 && !app_state->search_focused);

   if (Core_WM_KeyPress(events, window, WM_Modifier_Ctrl, WM_Key_Z)) {
      _FR_Undo(app_state, -1);
   }
   if (Core_WM_KeyPress(events, window, WM_Modifier_Ctrl, WM_Key_Y) ||
       Core_WM_KeyPress(events, window, WM_Modifier_Ctrl | WM_Modifier_Shift, WM_Key_Z)) {
      _FR_Undo(app_state, 1);
   }

   app_state->query_cursor = Min(app_state->query_cursor, app_state->query_size);
   app_state->query_mark = Min(app_state->query_mark, app_state->query_size);

   // Enter searches afresh, also when the results shown are ones kept.
   if (Core_WM_KeyPress(events, window, 0, WM_Key_Return)) {
      app_state->results_query = Str8Zero();
      app_state->results_kept = 0;
   }

   // The search bar's keys, with Shift to select and Ctrl a word at a time.
   // Backspace always: it is no key of the player's, and the search bar
   // has the keys after it. The rest not while the keys are the player's.
   for (U32 m = 0; m < 4; m += 1) {
      B32          shift = (m & 1) != 0;
      B32          ctrl = (m & 2) != 0;
      WM_Modifiers mods = (shift ? WM_Modifier_Shift : 0) | (ctrl ? WM_Modifier_Ctrl : 0);
      while (Core_WM_KeyPress(events, window, mods, WM_Key_Backspace)) {
         if (app_state->query_cursor == app_state->query_mark) {
            app_state->query_mark = _FR_QueryStep(app_state, app_state->query_cursor, -1, ctrl);
         }
         _FR_QueryReplace(app_state, Str8Zero());
         player_keys = 0;
      }
      if (player_keys) {
         continue;
      }
      while (Core_WM_KeyPress(events, window, mods, WM_Key_Delete)) {
         if (app_state->query_cursor == app_state->query_mark) {
            app_state->query_mark = _FR_QueryStep(app_state, app_state->query_cursor, 1, ctrl);
         }
         _FR_QueryReplace(app_state, Str8Zero());
      }
      // Left and Right with something selected and no Shift go to its end.
      for (S32 dir = -1; dir <= 1; dir += 2) {
         while (Core_WM_KeyPress(events, window, mods, (dir < 0) ? WM_Key_Left : WM_Key_Right)) {
            U64 lo = Min(app_state->query_cursor, app_state->query_mark);
            U64 hi = Max(app_state->query_cursor, app_state->query_mark);
            app_state->query_cursor = (!shift && lo != hi) ? ((dir < 0) ? lo : hi)
                                                           : _FR_QueryStep(app_state, app_state->query_cursor, dir, ctrl);
            if (!shift) {
               app_state->query_mark = app_state->query_cursor;
            }
            app_state->search_caret_us = NowTimeUS();
         }
      }
      B32 home = Core_WM_KeyPress(events, window, mods, WM_Key_Home);
      B32 end = Core_WM_KeyPress(events, window, mods, WM_Key_End);
      if (home || end) {
         app_state->query_cursor = end ? app_state->query_size : 0;
         if (!shift) {
            app_state->query_mark = app_state->query_cursor;
         }
         app_state->search_caret_us = NowTimeUS();
      }
   }
   if (!player_keys) {
      // Ctrl+A selects it all; Ctrl+C copies what is selected, Ctrl+X takes
      // it out as well, Ctrl+V puts in what was copied, on one line.
      Temp    scratch = ScratchBegin(0, 0);
      U64     lo = Min(app_state->query_cursor, app_state->query_mark);
      U64     hi = Max(app_state->query_cursor, app_state->query_mark);
      String8 selected = Str8(app_state->query + lo, hi - lo);
      if (Core_WM_KeyPress(events, window, WM_Modifier_Ctrl, WM_Key_A)) {
         app_state->query_mark = 0;
         app_state->query_cursor = app_state->query_size;
      }
      if (Core_WM_KeyPress(events, window, WM_Modifier_Ctrl, WM_Key_C) && selected.size != 0) {
         Core_WM_SetClipboardText(selected);
      }
      if (Core_WM_KeyPress(events, window, WM_Modifier_Ctrl, WM_Key_X) && selected.size != 0) {
         Core_WM_SetClipboardText(selected);
         _FR_QueryReplace(app_state, Str8Zero());
      }
      if (Core_WM_KeyPress(events, window, WM_Modifier_Ctrl, WM_Key_V)) {
         String8 pasted = PushStr8Copy(scratch.arena, Str8SkipChopWhitespace(Core_WM_GetClipboardText(scratch.arena)));
         for (U64 i = 0; i < pasted.size; i += 1) {
            if (pasted.str[i] < 32 || pasted.str[i] == 127) {
               pasted.str[i] = ' ';
            }
         }
         if (pasted.size != 0) {
            _FR_QueryReplace(app_state, pasted);
            app_state->folders_open = 0;
            app_state->picks_open = 0;
         }
      }
      ScratchEnd(scratch);
   }

   for (WM_Event* event = events->first; event != 0; event = event->next) {
      if (event->kind == WM_EventKind_WindowClose) {
         app_state->quit = 1;
      }
      // Of several things dropped at once, each is added.
      if (event->kind == WM_EventKind_FileDrop) {
         for (String8Node* node = event->strings.first; node != 0; node = node->next) {
            FR_AddFolder(app_state, node->string);
         }
      }
      // A character typed, not a key that only moves or edits: in at the
      // cursor, in place of what is selected. Not while a clip plays and
      // the search bar was not clicked: the keys are the player's then.
      if (event->kind == WM_EventKind_Text && event->character >= 32 && event->character != 127 && !player_keys) {
         Temp scratch = ScratchBegin(0, 0);
         _FR_QueryReplace(app_state, Str8From32(scratch.arena, Str32(&event->character, 1)));
         app_state->folders_open = 0; // typing is searching: back to the hits
         app_state->picks_open = 0;
         ScratchEnd(scratch);
      }
   }

   if (player_keys) {
      VID_Video* video = app_state->play_video;
      SRCH_Hit* clip = &app_state->play_hit;
      B32 is_stopped = (app_state->play_shuttle == 0 || (app_state->play_shuttle > 0 && !VID_IsPlaying(video)));
      if (Core_WM_KeyPress(events, window, 0, WM_Key_Space)) {
         _FR_Shuttle(app_state, is_stopped ? 1 : 0);
      }
      // J, K and L as in an editor: L plays, and again twice as fast, up to
      // 8 times; J the same backwards; K stops. J or L with K held, or comma
      // and period, step a frame.
      B32 k_held = Core_WM_KeyIsDown(WM_Key_K);
      if (Core_WM_KeyPress(events, window, 0, WM_Key_K)) {
         _FR_Shuttle(app_state, 0);
      }
      S64 frames = 0;
      while (Core_WM_KeyPress(events, window, 0, WM_Key_Comma)) frames -= 1;
      while (Core_WM_KeyPress(events, window, 0, WM_Key_Period)) frames += 1;
      // Sought by hand, it plays on from there, past the clip's end.
      F64 seek_s = 0;
      while (Core_WM_KeyPress(events, window, 0, WM_Key_J)) {
         if (k_held) {
            frames -= 1;
         } else {
            F64 shuttle = app_state->play_shuttle;
            _FR_Shuttle(app_state, (shuttle < 0) ? Max(shuttle * 2, -8.0) : -1.0);
         }
      }
      while (Core_WM_KeyPress(events, window, 0, WM_Key_L)) {
         if (k_held) {
            frames += 1;
         } else {
            F64 shuttle = app_state->play_shuttle;
            _FR_Shuttle(app_state, (shuttle > 0 && !is_stopped) ? Min(shuttle * 2, 8.0) : 1.0);
         }
      }
      while (Core_WM_KeyPress(events, window, 0, WM_Key_Left)) seek_s -= 5.0;
      while (Core_WM_KeyPress(events, window, 0, WM_Key_Right)) seek_s += 5.0;
      while (Core_WM_KeyPress(events, window, WM_Modifier_Shift, WM_Key_Left)) seek_s -= 1.0;
      while (Core_WM_KeyPress(events, window, WM_Modifier_Shift, WM_Key_Right)) seek_s += 1.0;
      if (frames == 1 && seek_s == 0) {
         _FR_Shuttle(app_state, 0);
         VID_StepFrame(video);
         app_state->play_to_end = 0;
      } else if (frames != 0) {
         _FR_Shuttle(app_state, 0);
         seek_s += (F64)frames / app_state->play_fps;
      }
      if (seek_s != 0) {
         VID_Seek(video, Max(VID_Position(video) + seek_s, 0.0));
         app_state->play_to_end = 0;
      }
      // Page Down and Page Up: the reel's next hit and the one before.
      S32 reel_step = 0;
      while (Core_WM_KeyPress(events, window, 0, WM_Key_PageDown)) reel_step += 1;
      while (Core_WM_KeyPress(events, window, 0, WM_Key_PageUp)) reel_step -= 1;
      if (reel_step != 0) {
         Temp      scratch = ScratchBegin(0, 0);
         _FR_Reel* reel = _FR_ReelGet(app_state, scratch.arena);
         S64       from = _FR_ReelIdx(app_state, reel);
         S64       to = from + reel_step;
         S64       page_to = (from < 0) ? -1 : (to < 0) ? reel->before : (to >= (S64)reel->count) ? reel->after : -1;
         if (from >= 0 && to >= 0 && to < (S64)reel->count) {
            app_state->play_reel_go = (U64)to + 1;
            app_state->play_reel_go_s = reel->v[to].start_s;
            app_state->play_reel_go_play = Max(app_state->play_shuttle, 0.0);
         }
         ScratchEnd(scratch);
         // Past either end of the page: into the one before or after.
         if (page_to >= 0) {
            app_state->play_result_go = (U64)page_to + 1;
            app_state->play_reel_go_play = Max(app_state->play_shuttle, 0.0);
         }
      }
      // Home and End: the clip's start and end, or the video's without one.
      B32 has_clip = (clip->end_s > clip->start_s);
      if (Core_WM_KeyPress(events, window, 0, WM_Key_Home)) {
         VID_Seek(video, has_clip ? clip->start_s : 0);
         app_state->play_to_end = 0;
      }
      if (Core_WM_KeyPress(events, window, 0, WM_Key_End)) {
         _FR_Shuttle(app_state, 0);
         VID_Seek(video, has_clip ? clip->end_s : VID_Duration(video));
         app_state->play_to_end = 0;
      }
      // Ctrl+/ loops the clip, as in Resolve. M mutes, everything.
      if (Core_WM_KeyPress(events, window, WM_Modifier_Ctrl, WM_Key_Slash)) {
         app_state->play_loop = !app_state->play_loop;
         FR_Notice(app_state, app_state->play_loop ? Str8Lit("Loop on: the clip plays over and over.") : Str8Lit("Loop off."));
      }
      if (Core_WM_KeyPress(events, window, 0, WM_Key_M)) {
         AUD_SetMuted(!AUD_IsMuted());
      }
      // Up and Down: the volume, a tenth at a time. Changed, it is heard.
      F32 volume = AUD_Volume();
      while (Core_WM_KeyPress(events, window, 0, WM_Key_Up)) volume += 0.1f;
      while (Core_WM_KeyPress(events, window, 0, WM_Key_Down)) volume -= 0.1f;
      if (volume != AUD_Volume()) {
         AUD_SetVolume((F32)(S32)(volume * 10.0f + 0.5f) / 10.0f);
         AUD_SetMuted(0);
      }
      // I and O: the clip starts, or ends, where the video is now. P puts
      // it among the picks; one that is there already is changed with it.
      B32       trimmed = 0;
      if (Core_WM_KeyPress(events, window, 0, WM_Key_I)) {
         clip->start_s = VID_Position(video);
         if (clip->end_s <= clip->start_s) {
            clip->end_s = Max(VID_Duration(video), clip->start_s + 1.0);
         }
         trimmed = 1;
      }
      if (Core_WM_KeyPress(events, window, 0, WM_Key_O)) {
         clip->end_s = VID_Position(video);
         if (clip->end_s <= clip->start_s) {
            clip->start_s = 0;
         }
         trimmed = 1;
      }
      if (trimmed) {
         app_state->play_to_end = 0;
         clip->best_s = Clamp(clip->start_s, clip->best_s, clip->end_s);
         if (app_state->play_pick != 0) {
            PCK_SetRange(app_state->picks, app_state->play_pick - 1, clip->start_s, clip->end_s);
         }
      }
      // N: another section of this video, beside the ones picked.
      if (Core_WM_KeyPress(events, window, 0, WM_Key_N)) {
         _FR_NewSection(app_state);
      }
      if (Core_WM_KeyPress(events, window, 0, WM_Key_P) && app_state->play_pick == 0) {
         if (PCK_Add(app_state->picks, app_state->play_path, app_state->results_query, clip->start_s, clip->end_s, clip->best_s)) {
            app_state->play_pick = app_state->picks->count;
            FR_Notice(app_state, Str8Lit("Picked. N starts another section of this video."));
         } else {
            FR_Notice(app_state, Str8Lit("Not picked: it is among the picks already, or they are full."));
         }
      }
      if (Core_WM_KeyPress(events, window, 0, WM_Key_Esc)) {
         _FR_StopPlaying(app_state);
      }
      return;
   }

   // Esc while a clip plays and the search bar was clicked: the keys are
   // the player's again.
   if (app_state->play_video != 0) {
      if (Core_WM_KeyPress(events, window, 0, WM_Key_Esc)) {
         app_state->search_focused = 0;
      }
      return;
   }
   // Esc closes the Folders panel or the picks if one is up, else empties
   // the search.
   if (Core_WM_KeyPress(events, window, 0, WM_Key_Esc)) {
      if (app_state->folders_open || app_state->picks_open) {
         app_state->folders_open = 0;
         app_state->picks_open = 0;
      } else {
         app_state->query_size = 0;
         app_state->query_cursor = 0;
         app_state->query_mark = 0;
      }
   }
}

// How long what is typed has to stay as it is before it is searched for: a
// search holds the window up for as long as it takes, which with many
// videos is longer than the time between two keys.
#define _FR_SEARCH_PAUSE_US 150000

internal String8
_FR_ResultsFile(Arena* arena, String8 query) {
   String8 folder = PushStr8F(arena, "%S\\results", FR_LocalFolder(arena));
   if (!FilePathExists(folder)) {
      MakeDirectory(folder);
   }
   return PushStr8F(arena, "%S\\%016llx.txt", folder, (unsigned long long)U64HashFromStr8(query));
}

internal U64
_FR_PicksOf(App_State* app_state, String8 query) {
   U64 result = 0;
   for (U64 i = 0; i < app_state->picks->count; i += 1) {
      result += Str8Match(app_state->picks->v[i].query, query, 0) ? 1 : 0;
   }
   return result;
}

// Searches again if what was typed, or the videos, are not what the results
// are for.
internal void
_FR_UpdateResults(App_State* app_state) {
   String8 query = Str8SkipChopWhitespace(Str8(app_state->query, app_state->query_size));
   B32     same_query = Str8Match(query, app_state->results_query, 0);
   U64     query_hash = U64HashFromStr8(query);
   if (query_hash != app_state->query_hash) {
      app_state->query_hash = query_hash;
      app_state->query_changed_us = NowTimeUS();
   }
   // Still being typed: the results stay as they are until it stops. An
   // emptied bar empties the list at once.
   if (!same_query && query.size != 0 && NowTimeUS() - app_state->query_changed_us < _FR_SEARCH_PAUSE_US) {
      return;
   }
   B32     same_library = (app_state->results_library_gen == app_state->library->generation);
   // Kept results stay; another library has its videos elsewhere in it.
   if (same_query && app_state->results_kept) {
      if (same_library) {
         return;
      }
      app_state->results_from_file = 1;
   }
   B32     same_search = (app_state->results_search_gen == SRCH_Generation(app_state->search));

   if (!same_query || !same_library || !same_search) {
      ArenaClear(app_state->results_arena);
      app_state->results_query = PushStr8Copy(app_state->results_arena, query);
      app_state->results_library_gen = app_state->library->generation;
      app_state->results_search_gen = SRCH_Generation(app_state->search);
      app_state->results_picks = _FR_PicksOf(app_state, query);
      app_state->results_kept = 0;
      if (app_state->results_from_file && query.size != 0) {
         Temp scratch = ScratchBegin(&app_state->results_arena, 1);
         app_state->results_kept = SRCH_LoadResults(app_state->results_arena, app_state->library, query,
                                                     _FR_ResultsFile(scratch.arena, query), &app_state->results);
         ScratchEnd(scratch);
      }
      app_state->results_from_file = 0;
      U64 begin_us = NowTimeUS();
      if (!app_state->results_kept) {
         app_state->results =
             SRCH_Run(app_state->results_arena, app_state->search, app_state->library, app_state->results_query);
      }

      // Each search by the frames, with its best three, for seeing from the
      // log how well and how quickly it finds things.
      SRCH_Results* results = &app_state->results;
      if (app_state->results_kept) {
         LogInfoF("Brought back the %llu results kept for \"%S\"\n", (unsigned long long)results->count, query);
      } else if (!same_query && query.size != 0 && !results->by_name) {
         Temp        scratch = ScratchBegin(0, 0);
         String8List best = {0};
         for (U64 i = 0; i < Min(results->count, 3); i += 1) {
            SRCH_Hit* hit = &results->v[i];
            Str8ListPushF(scratch.arena, &best, "%S %.0f-%.0f s (%s%.2f)", app_state->library->videos[hit->video_idx].name,
                          hit->start_s, hit->end_s, hit->by_both ? "picture and sound " : hit->by_sound ? "sound " : "", hit->score);
         }
         StringJoin join = {0};
         join.sep = Str8Lit(", ");
         LogInfoF("Searched \"%S\" in %.1f ms, %.1f of them reading the words (about sound %+.2f): %S\n", query,
                  (F64)(NowTimeUS() - begin_us) / 1000.0, results->words_ms, results->about_sound,
                  Str8ListJoin(scratch.arena, &best, &join));
         ScratchEnd(scratch);
      }
      // A new search shows its first hit, stopped, with the reel under it -
      // unless a clip that was picked is open.
      if (!same_query && query.size != 0 && (app_state->play_video == 0 || app_state->play_auto)) {
         Temp      scratch = ScratchBegin(0, 0);
         _FR_Reel* reel = _FR_ReelGet(app_state, scratch.arena);
         if (reel->count != 0) {
            _FR_ReelOpen(app_state, 0, reel->v[0].start_s, 0);
            app_state->play_auto = (app_state->play_video != 0);
         }
         ScratchEnd(scratch);
      }
      // More frames found while the query stays the same keep the list where
      // it was scrolled to.
      if (!same_query || !same_library) {
         MemoryZeroStruct(&app_state->results_scroll);
      }
   }
}

////////////////////////////////
//~ bgz: the UI layer

// This frame's window events as the UI's. Selects the UI's state first: the
// list is on UI_BuildArena, which is the selected state's, and lasts until
// the next UI_EndBuild.
internal UI_EventList
_FR_UIEventsFromEvents(App_State* app_state) {
   UI_SelectState(app_state->ui_state);

   UI_EventList ui_events = {0};
   for (WM_Event* event = app_state->events.first; event != 0; event = event->next) {
      UI_EventKind kind = UI_EventKind_Null;
      switch (event->kind) {
         default: {
         } break;
         case WM_EventKind_Press: {
            kind = UI_EventKind_Press;
         } break;
         case WM_EventKind_Release: {
            kind = UI_EventKind_Release;
         } break;
         case WM_EventKind_MouseMove: {
            kind = UI_EventKind_MouseMove;
         } break;
         case WM_EventKind_Text: {
            kind = UI_EventKind_Text;
         } break;
         case WM_EventKind_Scroll: {
            // Not a sideways wheel: with Shift held the UI turns one into an
            // up and down one, and a touchpad sends a steady trickle of them
            // (the editor's frame.c).
            if (event->delta.y != 0) {
               kind = UI_EventKind_Scroll;
            }         } break;
      }

      UI_Event ui_event = zero_struct;
      ui_event.kind = kind;
      ui_event.key = event->key;
      ui_event.modifiers = event->modifiers;
      ui_event.string = event->character ? Str8From32(UI_BuildArena(), Str32(&event->character, 1)) : Str8Zero();
      ui_event.pos = event->pos;
      ui_event.timestamp_us = event->timestamp_us;
      ui_event.delta_2f32 = event->delta;
      UI_EventListPush(UI_BuildArena(), &ui_events, &ui_event);
   }

   return ui_events;
}

internal F32
FR_UIScale(Vec2F32 window_dim) {
   return Clamp(1.0f, window_dim.y / 900.0f, 2.0f);
}

internal F32
FR_UIFontSize(F32 px) {
   // As text.c's _TXT_PointsFromPx: the UI hands its size to the same font
   // cache, which takes points, 72 to an inch where pixels are 96.
   return Max((F32)(S32)(px * 0.75f), 1.0f);
}

// Starts the frame's UI build: the theme, the icons, and the fonts every box
// starts from.
internal void
_FR_BeginUI(App_State* app_state, UI_EventList* ui_events, Vec2F32 window_dim) {
   // The colours, by tag. A box asks under the tags pushed with UI_ColorTag,
   // and the pattern with the most of them wins; a pattern counts only if
   // the box has all of its tags. The first part is the editor's palette
   // (ui_colors.h), for what the basic widgets ask for; the rest are the
   // program's own.
   static UI_ThemePattern theme_patterns[] = {
       //  tags          slot                      colour
       {"", UI_ColorSlot_Text, {{0.84f, 0.86f, 0.90f, 1.00f}}},
       {"", UI_ColorSlot_Background, UI_BG_1},
       {"", UI_ColorSlot_Border, UI_TRANSPARENT},
       {"", UI_ColorSlot_Selection, UI_ACCENT_BG},
       {"", UI_ColorSlot_Cursor, UI_FG},
       {"selected", UI_ColorSlot_Background, UI_ACCENT_BG},
       {"weak", UI_ColorSlot_Text, UI_FG_WEAK},
       {"soft", UI_ColorSlot_Text, UI_FG_SOFT},
       {"error", UI_ColorSlot_Text, UI_ERROR},
       {"warning", UI_ColorSlot_Text, UI_WARNING},
       {"highlight", UI_ColorSlot_Text, UI_HIGHLIGHT},
       {"button", UI_ColorSlot_Background, UI_BG_4},
       {"button", UI_ColorSlot_Text, UI_FG},
       {"popup", UI_ColorSlot_Background, UI_BG_3},
       {"popup", UI_ColorSlot_Border, UI_LINE},
       {"menu", UI_ColorSlot_Background, UI_TRANSPARENT},
       {"scroll track", UI_ColorSlot_Background, UI_TRANSPARENT},
       {"scroll thumb", UI_ColorSlot_Background, {{1.00f, 1.00f, 1.00f, 0.18f}}},

       //- bgz: the program's own: the search bar, the status line, the list
       {"panel", UI_ColorSlot_Background, {{0.11f, 0.115f, 0.135f, 1.00f}}},
       {"panel_bar", UI_ColorSlot_Background, {{0.16f, 0.17f, 0.20f, 1.00f}}}, // status line, foot
       {"search", UI_ColorSlot_Background, {{0.07f, 0.075f, 0.09f, 1.00f}}},   // the search bar's field
       {"search", UI_ColorSlot_Border, {{0.35f, 0.45f, 0.65f, 1.00f}}},
       {"row", UI_ColorSlot_Background, UI_TRANSPARENT},                       // a list's row: the panel shows through
       {"row hot", UI_ColorSlot_Background, {{1.00f, 1.00f, 1.00f, 0.07f}}},   // under the mouse
       {"picks panel", UI_ColorSlot_Background, {{0.10f, 0.135f, 0.115f, 1.00f}}}, // the list, while it is a pick folder
       {"picks title", UI_ColorSlot_Background, {{0.17f, 0.33f, 0.22f, 1.00f}}},   // over a pick folder
       {"results title", UI_ColorSlot_Background, {{0.17f, 0.24f, 0.40f, 1.00f}}}, // over the hits
       {"edge", UI_ColorSlot_Background, {{1.00f, 1.00f, 1.00f, 0.08f}}},      // between two columns
       {"edge hot", UI_ColorSlot_Background, {{0.35f, 0.55f, 0.95f, 0.60f}}},  // one to drag, under the mouse
       {"dim", UI_ColorSlot_Text, {{0.84f, 0.86f, 0.90f, 0.55f}}},             // hints, folders, times
       {"notice", UI_ColorSlot_Text, {{1.00f, 0.85f, 0.50f, 1.00f}}},          // FR_Notice's
       {"button", UI_ColorSlot_Border, {{1.00f, 1.00f, 1.00f, 0.16f}}},
       {"button hot", UI_ColorSlot_Background, {{0.30f, 0.38f, 0.55f, 1.00f}}},
       {"caret", UI_ColorSlot_Background, {{1.00f, 1.00f, 1.00f, 0.90f}}},         // the search bar's
       {"selection", UI_ColorSlot_Background, {{0.30f, 0.50f, 0.95f, 0.55f}}},
       {"button on", UI_ColorSlot_Background, {{0.24f, 0.40f, 0.78f, 1.00f}}},     // lit: on, or the one that matters most
       {"row playing", UI_ColorSlot_Background, {{0.35f, 0.55f, 0.95f, 0.22f}}},   // the row whose clip is open
       {"player", UI_ColorSlot_Background, {{0.075f, 0.08f, 0.095f, 1.00f}}},      // behind the picture and its bars
       {"trim_handle", UI_ColorSlot_Background, {{1.00f, 1.00f, 1.00f, 0.85f}}},   // the clip's ends, to drag
       {"trim_handle hot", UI_ColorSlot_Background, {{1.00f, 0.85f, 0.50f, 1.00f}}},
       {"video", UI_ColorSlot_Text, {{1.00f, 0.80f, 0.40f, 1.00f}}},           // a hit's file name
       {"timeline", UI_ColorSlot_Background, {{1.00f, 1.00f, 1.00f, 0.14f}}},  // the player's: the whole video
       {"timeline_clip", UI_ColorSlot_Background, {{0.35f, 0.55f, 0.95f, 1.00f}}}, // the clip played
       {"timeline_other", UI_ColorSlot_Background, {{1.00f, 0.80f, 0.40f, 0.70f}}}, // the search's other clips in it
       {"timeline_pick", UI_ColorSlot_Background, {{0.35f, 0.85f, 0.50f, 0.90f}}}, // the picks in it
       {"timeline_view", UI_ColorSlot_Background, {{1.00f, 1.00f, 1.00f, 0.45f}}}, // the part of it the line shows
       {"timeline_now", UI_ColorSlot_Background, {{1.00f, 1.00f, 1.00f, 1.00f}}},  // where it is
   };
   static UI_Theme theme = {theme_patterns, ArrayCount(theme_patterns)};

   // The UI's icons - scroll arrows, carets, check boxes - are single
   // characters of raddebugger's icon font, the ones raddbg uses.
   UI_IconInfo icon_info = {0};
   icon_info.icon_font = app_state->ui_icon_font;
   icon_info.icon_kind_text_map[UI_IconKind_RightArrow] = Str8Lit("8");
   icon_info.icon_kind_text_map[UI_IconKind_DownArrow] = Str8Lit("0");
   icon_info.icon_kind_text_map[UI_IconKind_LeftArrow] = Str8Lit("7");
   icon_info.icon_kind_text_map[UI_IconKind_UpArrow] = Str8Lit("9");
   icon_info.icon_kind_text_map[UI_IconKind_RightCaret] = Str8Lit(">");
   icon_info.icon_kind_text_map[UI_IconKind_DownCaret] = Str8Lit("v");
   icon_info.icon_kind_text_map[UI_IconKind_LeftCaret] = Str8Lit("<");
   icon_info.icon_kind_text_map[UI_IconKind_UpCaret] = Str8Lit("^");
   icon_info.icon_kind_text_map[UI_IconKind_CheckHollow] = Str8Lit("!");
   icon_info.icon_kind_text_map[UI_IconKind_CheckFilled] = Str8Lit("1");
   icon_info.icon_kind_text_map[UI_IconKind_WindowMinimize] = Str8Lit(")");
   icon_info.icon_kind_text_map[UI_IconKind_WindowMaximize] = Str8Lit("n");
   icon_info.icon_kind_text_map[UI_IconKind_WindowRestore] = Str8Lit("(");
   icon_info.icon_kind_text_map[UI_IconKind_WindowClose] = Str8Lit("x");
   icon_info.icon_kind_text_map[UI_IconKind_FolderClosed] = Str8Lit("C");
   icon_info.icon_kind_text_map[UI_IconKind_FolderOpen] = Str8Lit("B");
   icon_info.icon_kind_text_map[UI_IconKind_File] = Str8Lit("f");

   // The time since the last build, for hover fades and scroll glides. A
   // long gap - the first frame, or a wait inside a drag of the window -
   // counts as one frame at 60 a second, so nothing jumps.
   U64 now_us = NowTimeUS();
   F32 dt = 1.0f / 60.0f;
   if (app_state->ui_last_frame_us != 0 && now_us - app_state->ui_last_frame_us < 250000) {
      dt = (F32)(now_us - app_state->ui_last_frame_us) / 1000000.0f;
   }
   app_state->ui_last_frame_us = now_us;

   // Hover and press come in fast, as raddebugger's do: the scroll bar's thumb
   // widens under the mouse by them (_UI_DrawScrollThumb). The rest is not
   // used here.
   UI_AnimationInfo animation_info = {0};
   animation_info.hot_animation_rate = 1.0f - PowF32(2.0f, -60.0f * dt);
   animation_info.active_animation_rate = animation_info.hot_animation_rate;
   UI_BeginBuild(app_state->window, ui_events, &icon_info, &theme, &animation_info, dt, dt);

   // The regular font, 15 pixels at FR_UIScale 1, drawn as text.c draws it
   // (_TXT_RASTER_FLAGS). Parts push their own sizes and fonts where they
   // differ.
   FNT_Tag font = app_state->fonts.regular;
   UI_PushFont(font);
   UI_PushFontSize(FR_UIFontSize((F32)(S32)(15.0f * FR_UIScale(window_dim))));
   UI_PushTextRasterFlags(_TXT_RASTER_FLAGS);
   UI_SetLabelFont(font, _TXT_RASTER_FLAGS);

   // A ctx menu builds with the stack's bottom value, which is whatever was
   // last pushed on the empty stack. Pinned here, or a UI_PrefWidth(UI_Pct(..))
   // anywhere earlier in the frame makes the menu's root as wide as the window
   // (the editor's frame.c).
   UI_PushPrefWidth(UI_TopPrefWidth());
   UI_PushPrefHeight(UI_TopPrefHeight());
}

// Draws the UI's box tree into the draw bucket that is open, over whatever
// is already in it. The one place a box becomes draw commands, so a new
// UI_BoxFlag is handled once, here. The slideshow's _FR_DrawUITree, which is
// the editor's less its own Core_D_BeginFrame and bucket: the frame has one
// bucket for everything (FrameWork).
internal void
_FR_DrawUITree(App_State* app_state) {
   for (UI_Box* box = UI_RootFromState(app_state->ui_state); !UI_BoxIsNil(box);) {
      UI_BoxRec rec = UI_BoxRecDfPost(box, &ui_nil_box);

      // Under the box, down and right of it, soft. raddebugger's sizes. Not
      // for an empty box: the UI's own ctx menu root always has the flag.
      if ((box->flags & UI_BoxFlag_DrawDropShadow) && box->rect.x1 > box->rect.x0 && box->rect.y1 > box->rect.y0) {
         Vec4F32 shadow_color = {{0, 0, 0, 0.40f}};

         // A box that is fading takes its shadow with it.
         if (box->flags & UI_BoxFlag_DrawBackground) {
            shadow_color.w *= Min(1.0f, box->background_color.w);
         }
         Rng2F32       shadow_rect = R2F32P(box->rect.x0 - 6, box->rect.y0 - 2, box->rect.x1 + 6, box->rect.y1 + 10);
         R_Rect2DInst* inst = Core_D_Rect(shadow_rect, R2F32(V2F32(0, 0), V2F32(1, 1)), shadow_color);
         inst->edge_softness = 12.0f;
         for EachEnumVal(Corner, corner) {
            inst->corner_radii[corner] = box->corner_radii[corner] + 6.0f;
         }
      }

      if (box->flags & UI_BoxFlag_DrawBackground) {
         R_Rect2DInst* inst = Core_D_Rect(box->rect, R2F32(V2F32(0, 0), V2F32(1, 1)), box->background_color);
         MemoryCopyArray(inst->corner_radii, box->corner_radii);
      }

      // A pixel outside the rect, so a rounded corner's is that much wider.
      if (box->flags & UI_BoxFlag_DrawBorder) {
         R_Rect2DInst* inst = Core_D_Rect(Pad2F32(box->rect, 1.0f), R2F32(V2F32(0, 0), V2F32(1, 1)), box->border_color);
         inst->border_thickness = 1.0f;
         for EachEnumVal(Corner, corner) {
            inst->corner_radii[corner] = box->corner_radii[corner] > 0 ? box->corner_radii[corner] + 1.0f : 0;
         }
      }

      if (box->flags & UI_BoxFlag_DrawText) {
         Vec2F32 text_pos = UI_BoxTextPosition(box);
         F32     max_x = box->rect.x1 - text_pos.x;
         FNT_Run ellipses_run = {0};
         Core_D_TruncatedFancyRunList(text_pos, &box->display_fruns, max_x, ellipses_run);
      }

      if (box->custom_draw != 0) {
         box->custom_draw(box, box->custom_draw_user_data);
      }

      // A UI_BoxFlag_Clip box keeps everything under it inside its rect, and
      // inside any clip above it. Pushed here, on the way down to its
      // children, and popped below once the walk has left them.
      if (box->flags & UI_BoxFlag_Clip) {
         Rng2F32 top_clip = Core_D_TopClip();
         Rng2F32 new_clip = box->rect;

         // A zero clip is "none", not a rect at the origin to intersect with.
         if (top_clip.x1 != 0 || top_clip.y1 != 0) {
            new_clip = Intersect2F32(new_clip, top_clip);
         }
         Core_D_PushClip(new_clip);
      }

      // Pop the clip of every box this step finishes: this one, unless it has
      // children still to draw (the last of them pops it), and each ancestor
      // the walk climbs out of - rec.pop_count of them.
      {
         S32 pop_idx = 0;
         for (UI_Box* b = box; !UI_BoxIsNil(b) && pop_idx <= rec.pop_count; b = b->parent) {
            pop_idx += 1;
            if (b == box && rec.push_count != 0) {
               continue;
            }
            if (b->flags & UI_BoxFlag_Clip) {
               Core_D_PopClip();
            }
         }
      }

      box = rec.next;
   }
}

////////////////////////////////
//~ bgz: the screen

// A bar the width of rect, its one line of text pad in from the left.
// A button: a box with its words in the middle, lighter under the mouse.
// Whether it was clicked. The key is the box's own, not what it shows.
// _fr_button_on, set before it, makes the next one lit: something that is
// on, or the button that matters most. _fr_button_icon, set before it, is a
// character of the icon font shown before the next one's words, or alone.
global B32     _fr_button_on = 0;
global String8 _fr_button_icon = {0};

internal B32
_FR_Button(String8 text, F32 width, F32 height, char* key_fmt, ...) {
   Temp    scratch = ScratchBegin(0, 0);
   va_list args;
   va_start(args, key_fmt);
   String8 key = PushStr8FV(scratch.arena, key_fmt, args);
   va_end(args);

   UI_SetNextPrefWidth(UI_Px(width, 1));
   UI_SetNextPrefHeight(UI_Px(height, 1));
   UI_SetNextChildLayoutAxis(Axis2_X);
   UI_SetNextColorTag(Str8Lit("button"));
   UI_Box* box = UI_BuildBoxFromString(UI_BoxFlag_Clickable | UI_BoxFlag_DrawBackground | UI_BoxFlag_DrawBorder, key);
   UI_Parent(box) UI_PrefHeight(UI_Pct(1, 1)) {
      UI_Spacer(UI_Pct(1, 0));
      if (_fr_button_icon.size != 0) {
         UI_SetNextFont(UI_IconFont());
         UI_SetNextPrefWidth(UI_TextDim(1, 1));
         UI_Label(_fr_button_icon);
         if (text.size != 0) {
            UI_Spacer(UI_Px((F32)(S32)(height * 0.2f), 1));
         }
      }
      if (text.size != 0) {
         UI_SetNextPrefWidth(UI_TextDim(1, 1));
         UI_Label(text);
      }
      UI_Spacer(UI_Pct(1, 0));
   }
   _fr_button_icon = Str8Zero();
   UI_Signal signal = UI_SignalFromBox(box);
   for EachEnumVal(Corner, corner) {
      box->corner_radii[corner] = (F32)(S32)(height * 0.18f);
   }
   if (_fr_button_on) {
      box->background_color = UI_ThemeColor(Str8Lit("button on"), UI_ColorSlot_Background);
   }
   _fr_button_on = 0;
   if (UI_Hovering(signal)) {
      box->background_color = UI_ThemeColor(Str8Lit("button hot"), UI_ColorSlot_Background);
   }
   ScratchEnd(scratch);
   return UI_Clicked(signal);
}

internal void
_FR_BuildBar(Rng2F32 rect, F32 pad, String8 color_tag, String8 text, char* key) {
   UI_SetNextPrefWidth(UI_Px(Dim2F32(rect).x, 1));
   UI_SetNextPrefHeight(UI_Px(Dim2F32(rect).y, 1));
   UI_SetNextChildLayoutAxis(Axis2_X);
   UI_SetNextColorTag(Str8Lit("panel_bar"));
   UI_Box* bar = UI_BuildBoxFromStringf(UI_BoxFlag_DrawBackground | UI_BoxFlag_Clip, "###%s", key);
   UI_Parent(bar) UI_PrefHeight(UI_Pct(1, 1)) {
      UI_Spacer(UI_Px(pad, 1));
      UI_SetNextPrefWidth(UI_Pct(1, 0));
      UI_SetNextColorTag(color_tag);
      UI_Label(text);
   }
}

internal void
_FR_BuildScreen(App_State* app_state, Vec2F32 window_dim) {
   F32  ui = FR_UIScale(window_dim);
   F32  pad = 18.0f * ui;
   F32  row_h = (F32)(S32)(56.0f * ui);
   F32  search_h = (F32)(S32)(64.0f * ui);
   F32  bar_h = (F32)(S32)(32.0f * ui);
   Temp scratch = ScratchBegin(0, 0);

   LIB_Library*  library = app_state->library;
   SRCH_Results* results = &app_state->results;

   UI_SetNextRect(R2F32P(0, 0, window_dim.x, window_dim.y));
   UI_SetNextChildLayoutAxis(Axis2_Y);
   UI_SetNextColorTag(Str8Lit("panel"));
   UI_Box* panel = UI_BuildBoxFromStringf(UI_BoxFlag_DrawBackground | UI_BoxFlag_Clip, "###screen");

   UI_Parent(panel) {
      //- bgz: the search bar: what is typed, then a caret that blinks while
      // the bar is where the user is, then - with nothing typed - what can
      // be. A click on it puts the user there.
      UI_SetNextPrefWidth(UI_Px(window_dim.x, 1));
      UI_SetNextPrefHeight(UI_Px(search_h, 1));
      UI_SetNextChildLayoutAxis(Axis2_X);
      UI_Box* search_row = UI_BuildBoxFromStringf(0, "###search row");
      UI_Parent(search_row) {
         UI_Spacer(UI_Px(pad, 1));
         F32 folders_w = (F32)(S32)(120.0f * ui);
         F32 results_w = (F32)(S32)(150.0f * ui);
         F32 tab_gap = (F32)(S32)(6.0f * ui);
         UI_SetNextPrefWidth(UI_Px(Max(window_dim.x - pad * 3.0f - tab_gap - folders_w - results_w, 0), 1));
         UI_SetNextPrefHeight(UI_Px(search_h - pad, 1));
         UI_SetNextChildLayoutAxis(Axis2_X);
         UI_SetNextColorTag(Str8Lit("search"));
         UI_SetNextHoverCursor(WM_Cursor_IBar);
         UI_Box* field = UI_BuildBoxFromStringf(UI_BoxFlag_Clickable | UI_BoxFlag_DrawBackground | UI_BoxFlag_DrawBorder |
                                                    UI_BoxFlag_Clip,
                                                "###search field");
         UI_Signal field_signal = {0};
         UI_Parent(field) UI_PrefHeight(UI_Pct(1, 1)) UI_FontSize(FR_UIFontSize((F32)(S32)(20.0f * ui))) {
            String8 query = Str8(app_state->query, app_state->query_size);
            F32     field_h = search_h - pad;
            F32     text_x = (F32)(S32)(12.0f * ui);
            F32     cursor_x = text_x + Core_FNT_DimFromTagSizeString(UI_TopFont(), UI_TopFontSize(), 0, UI_TopTabSize(),
                                                                      Str8Prefix(query, app_state->query_cursor)).x;
            F32     mark_x = text_x + Core_FNT_DimFromTagSizeString(UI_TopFont(), UI_TopFontSize(), 0, UI_TopTabSize(),
                                                                    Str8Prefix(query, app_state->query_mark)).x;

            // The last built is drawn first (_FR_DrawUITree): the caret,
            // on top, then the text, then what is selected, under it. The
            // caret is half a second on, half a second off.
            B32 caret_on = (app_state->search_focused && ((NowTimeUS() - app_state->search_caret_us) / 500000) % 2 == 0);
            if (caret_on) {
               UI_SetNextRect(R2F32P(cursor_x, field_h * 0.2f, cursor_x + Max((F32)(S32)(2.0f * ui), 1.0f), field_h * 0.8f));
               UI_SetNextColorTag(Str8Lit("caret"));
               UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###search caret");
            }
            UI_Spacer(UI_Px(text_x, 1));
            if (query.size != 0) {
               UI_SetNextPrefWidth(UI_TextDim(0, 1));
               UI_Label(query);
            } else {
               UI_Spacer(UI_Px((F32)(S32)(8.0f * ui), 1));
               UI_SetNextPrefWidth(UI_Pct(1, 0));
               UI_SetNextColorTag(Str8Lit("dim"));
               UI_Label(Str8Lit("Search your videos: a man screaming, a car driving down a highway..."));
            }
            if (cursor_x != mark_x) {
               UI_SetNextRect(R2F32P(Min(cursor_x, mark_x), field_h * 0.15f, Max(cursor_x, mark_x), field_h * 0.85f));
               UI_SetNextColorTag(Str8Lit("selection"));
               UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###search selection");
            }

            // The mouse: a press puts the cursor at the nearest place
            // between two characters (with Shift what is selected reaches
            // there), a drag selects to where it is, a double click
            // selects the word.
            field_signal = UI_SignalFromBox(field);
            if (UI_Pressed(field_signal) || UI_Dragging(field_signal)) {
               F32 mouse_x = UI_Mouse().x - field->rect.x0 - text_x;
               U64 at = 0;
               F32 at_x = 0;
               for (U64 next = 0; next < query.size;) {
                  next = _FR_QueryStep(app_state, next, 1, 0);
                  F32 next_x = Core_FNT_DimFromTagSizeString(UI_TopFont(), UI_TopFontSize(), 0, UI_TopTabSize(),
                                                             Str8Prefix(query, next)).x;
                  if (mouse_x < (at_x + next_x) * 0.5f) {
                     break;
                  }
                  at = next;
                  at_x = next_x;
               }
               if (UI_DoubleClicked(field_signal)) {
                  app_state->query_mark = (at > 0 && query.str[at - 1] != ' ') ? _FR_QueryStep(app_state, at, -1, 1) : at;
                  app_state->query_cursor = (at < query.size && query.str[at] != ' ') ? _FR_QueryStep(app_state, at, 1, 1) : at;
               } else if (UI_Pressed(field_signal)) {
                  app_state->query_cursor = at;
                  if (!(Core_WM_GetModifiers() & WM_Modifier_Shift)) {
                     app_state->query_mark = at;
                  }
               } else if (fabsf(UI_DragDelta().x) > 3.0f) {
                  app_state->query_cursor = at;
               }
               app_state->search_focused = 1;
               app_state->search_caret_us = NowTimeUS();
            }
         }
         // The list's hits and the Folders panel, as tabs: the one it is in
         // is lit, and a click on another goes there. A pick folder open
         // there lights neither.
         B32 on_folders = (app_state->play_video == 0 && (app_state->folders_open || library->folders.node_count == 0));
         B32 on_picks = (!on_folders && app_state->picks_open && app_state->picks_folder_open);
         UI_Spacer(UI_Px(pad, 1));
         _fr_button_on = (!on_folders && !on_picks);
         _fr_button_icon = Str8Lit("N");
         if (_FR_Button((app_state->results_query.size != 0)
                            ? PushStr8F(scratch.arena, "Results (%llu)", (unsigned long long)results->count)
                            : Str8Lit("Results"),
                        results_w, search_h - pad, "###results button")) {
            app_state->picks_open = 0;
            app_state->folders_open = 0;
         }
         UI_Spacer(UI_Px(tab_gap, 1));
         _fr_button_on = on_folders;
         _fr_button_icon = Str8Lit("C");
         if (_FR_Button(Str8Lit("Folders"), folders_w, search_h - pad, "###folders button")) {
            app_state->search_focused = 0;
            app_state->folders_open = 1;
            app_state->picks_open = 0;
            _FR_StopPlaying(app_state);
         }
      }

      //- bgz: the status line: a notice if one is up, else what there is
      String8 notice = FR_CurrentNotice(app_state);
      String8 status = {0};
      if (notice.size != 0) {
         status = notice;
      } else if (app_state->play_video != 0) {
         VID_Video* video = app_state->play_video;
         SRCH_Hit* clip = &app_state->play_hit;
         F64       fps = app_state->play_fps;
         String8   clip_is = (clip->end_s > clip->start_s)
                                 ? PushStr8F(scratch.arena, "   %s %S to %S (%.1f s)", (app_state->play_pick != 0) ? "pick" : "clip",
                                             _FR_Timecode(scratch.arena, clip->start_s, fps),
                                             _FR_Timecode(scratch.arena, clip->end_s, fps), clip->end_s - clip->start_s)
                                 : Str8Lit("");
         F64     shuttle = app_state->play_shuttle;
         String8 going = (shuttle < 0)                            ? PushStr8F(scratch.arena, "Backwards %.0fx  ", -shuttle)
                         : (!VID_IsPlaying(video))                ? Str8Lit("Paused  ")
                         : (shuttle > 1)                          ? PushStr8F(scratch.arena, "%.0fx  ", shuttle)
                                                                  : Str8Lit("");
         String8 heard = AUD_IsMuted() ? Str8Lit("Muted")
                         : (AUD_Volume() < 1.0f) ? PushStr8F(scratch.arena, "Volume %.0f%%", AUD_Volume() * 100.0f)
                                                 : Str8Lit("");
         status = PushStr8F(scratch.arena, "%S   %S / %S%S   %S%s%S", app_state->play_name,
                            _FR_Timecode(scratch.arena, VID_Position(video), fps), _FR_Clock(scratch.arena, VID_Duration(video)),
                            clip_is, going, app_state->play_loop ? "Loop  " : "", heard);
      } else if (library->folders.node_count == 0) {
         status = Str8Lit("No videos yet.");
      } else {
         String8 hits = (app_state->results_query.size == 0)
                            ? Str8Lit("")
                            : PushStr8F(scratch.arena, "%llu hits. ", (unsigned long long)results->count);
         // How far the indexer has got: the video under way, or all done.
         IDX_Status idx = IDX_GetStatus(app_state->indexer);
         String8    reading = {0};
         if (idx.no_model) {
            reading = Str8Lit(" No image model, so nothing is indexed: see data\\models\\README.md.");
         } else if (idx.video_count != 0) {
            U64     s = (U64)idx.seconds;
            String8 took = PushStr8F(scratch.arena, "%llu:%02llu:%02llu", (unsigned long long)(s / 3600),
                                     (unsigned long long)(s / 60 % 60), (unsigned long long)(s % 60));
            F64     mb = (F64)idx.bytes / 1000000.0;
            if (idx.videos_done < idx.video_count) {
               String8 in_all = (idx.bytes_in_all == 0)
                                    ? Str8Lit("")
                                    : PushStr8F(scratch.arena, " of about %.0f", (F64)idx.bytes_in_all / 1000000.0);
               reading = PushStr8F(scratch.arena, " Indexing: %llu of %llu videos, %llu frames, %.1f MB%S (%S). %S so far.",
                                   (unsigned long long)idx.videos_done, (unsigned long long)idx.video_count,
                                   (unsigned long long)idx.frames, mb, in_all, idx.current, took);
            } else {
               reading = PushStr8F(scratch.arena, " %llu frames indexed in %S, %.1f MB.", (unsigned long long)idx.frames, took, mb);
            }
         }
         String8 failed = {0};
         if (idx.videos_failed != 0) {
            failed = PushStr8F(scratch.arena, " %llu could not be indexed.", (unsigned long long)idx.videos_failed);
         }
         String8 by_name = results->by_name ? Str8Lit(" Matched by file name: no frames to search yet.") : Str8Lit("");
         String8 left_out = {0};
         if (library->left_out != 0) {
            left_out = PushStr8F(scratch.arena, " %llu copies left out.", (unsigned long long)library->left_out);
         }
         status = PushStr8F(scratch.arena, "%S%llu videos in %llu folders.%S%S%S%S", hits,
                            (unsigned long long)library->video_count, (unsigned long long)library->folders.node_count,
                            left_out, reading, failed, by_name);
      }
      _FR_BuildBar(R2F32P(0, 0, window_dim.x, bar_h), pad, (notice.size != 0) ? Str8Lit("notice") : Str8Lit("dim"), status,
                   "status");

      F32 rows_h = Max(window_dim.y - search_h - bar_h * 2.0f, 0);

      //- bgz: under the bars, the list, and the player at its right, empty
      // until a clip is open. A click on another row plays that one there.
      B32 was_playing = (app_state->play_video != 0);
      F32 min_list = 220.0f * ui;
      F32 min_tree = 150.0f * ui;
      F32 min_player = 360.0f * ui;
      F32 list_part = (app_state->list_part > 0) ? app_state->list_part : 0.27f;
      F32 tree_part = (app_state->tree_part > 0) ? app_state->tree_part : 0.18f;
      F32 list_w = (F32)(S32)Clamp(min_list, window_dim.x * list_part, Max(window_dim.x - min_player - min_tree, min_list));
      F32 pick_folders_w = (F32)(S32)Clamp(min_tree, window_dim.x * tree_part, Max(window_dim.x - min_player - list_w, min_tree));
      F32 player_w = window_dim.x - list_w - pick_folders_w;
      //- bgz: the picks, in folders: each search's picks are one, named for
      // it, in the order they were first picked into.
      PCK_Picks* picks = app_state->picks;
      F32        button_h = (F32)(S32)(30.0f * ui);

      // The folders, in the order they were first picked into.
      String8* folders = PushArray(scratch.arena, String8, picks->count + 1);
      U64      folder_count = 0;
      for (U64 i = 0; i < picks->count; i += 1) {
         U64 f = 0;
         while (f < folder_count && !Str8Match(folders[f], picks->v[i].query, 0)) f += 1;
         if (f == folder_count) {
            folders[folder_count++] = picks->v[i].query;
         }
      }
      S64 open = -1; // the folder shown, while it has picks
      for (U64 f = 0; app_state->picks_folder_open && f < folder_count && open < 0; f += 1) {
         if (Str8Match(folders[f], Str8(app_state->picks_folder, app_state->picks_folder_size), 0)) {
            open = (S64)f;
         }
      }
      app_state->picks_folder_open = (open >= 0);
      String8 folder = (open >= 0) ? folders[open] : Str8Lit("");
      U64*    rows = PushArray(scratch.arena, U64, picks->count + 1); // in the folder: which picks
      U64     row_count = folder_count;
      if (open >= 0) {
         row_count = 0;
         for (U64 i = 0; i < picks->count; i += 1) {
            if (Str8Match(picks->v[i].query, folder, 0)) rows[row_count++] = i;
         }
      }

      B32 back = 0;
      B32 clear = 0;
      S64 send = -2; // the folder whose new picks are written as a timeline; -1: all of them
      S64 results_of = -1; // the folder whose search is shown again
      S64 open_to = -1;
      S64 remove_folder = -1;
      S64 remove = -1; // done after the list has been gone through
      S64 move = -1;
      S64 move_by = 0;
      S64 play = -1;

      UI_SetNextPrefWidth(UI_Px(window_dim.x, 1));
      UI_SetNextPrefHeight(UI_Px(rows_h, 1));
      UI_SetNextChildLayoutAxis(Axis2_X);
      UI_Box* content = UI_BuildBoxFromStringf(0, "###content");
      B32     folders_shown = 0;
      B32     picks_shown = 0;
      UI_Parent(content) {
         //- bgz: the edges between the columns, dragged to make them wider or
         // narrower, as the editor's panels are; a double click puts them
         // back. Built first, so they take the press and are drawn over the
         // columns.
         for (U64 d = 0; d < 2; d += 1) {
            F32 edge_x = (d == 0) ? list_w : window_dim.x - pick_folders_w;
            F32 strip_w = (F32)(S32)(8.0f * ui);
            UI_SetNextRect(R2F32P(edge_x - strip_w * 0.5f, 0, edge_x + strip_w * 0.5f, rows_h));
            UI_SetNextHoverCursor(WM_Cursor_LeftRight);
            UI_Box*   edge = UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_MouseClickable, "###column edge %llu", (unsigned long long)d);
            UI_Signal edge_signal = UI_SignalFromBox(edge);
            if (UI_Hovering(edge_signal) || UI_Dragging(edge_signal)) {
               edge->flags |= UI_BoxFlag_DrawBackground;
               edge->background_color = UI_ThemeColor(Str8Lit("edge hot"), UI_ColorSlot_Background);
            }
            UI_SetNextRect(R2F32P(edge_x, 0, edge_x + 1.0f, rows_h));
            UI_SetNextColorTag(Str8Lit("edge"));
            UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###column line %llu", (unsigned long long)d);

            F32* part = (d == 0) ? &app_state->list_part : &app_state->tree_part;
            if (UI_Pressed(edge_signal)) {
               F32 start_w = (d == 0) ? list_w : pick_folders_w;
               UI_StoreDragStruct(&start_w);
               if (UI_DoubleClicked(edge_signal)) {
                  *part = 0;
               }
            } else if (UI_Dragging(edge_signal)) {
               F32 w = *UI_GetDragStruct(F32) + ((d == 0) ? UI_DragDelta().x : -UI_DragDelta().x);
               *part = Max(w, 1.0f) / window_dim.x;
            }
         }

         // What the list shows: the Folders panel, a pick folder - on a
         // background of its own, under a green title - or the hits, under a
         // blue one.
         folders_shown = (app_state->play_video == 0 && (app_state->folders_open || library->folders.node_count == 0));
         picks_shown = (!folders_shown && app_state->picks_open && open >= 0);
         F32 list_title_h = (F32)(S32)(30.0f * ui);
         UI_SetNextPrefWidth(UI_Px(list_w, 1));
         UI_SetNextPrefHeight(UI_Px(rows_h, 1));
         UI_SetNextChildLayoutAxis(Axis2_Y);
         UI_SetNextColorTag(picks_shown ? Str8Lit("picks panel") : Str8Lit("panel"));
         UI_Box* list_column = UI_BuildBoxFromStringf(UI_BoxFlag_Clip | UI_BoxFlag_DrawBackground, "###list column");
         UI_Parent(list_column) {
            //- bgz: the Folders panel, in the list's place: the folders searched,
            // each with how many videos it has and a way to take it out, and a
            // button that asks Windows for one to add.
            if (folders_shown) {
               F32     line_h = (F32)(S32)(40.0f * ui);
               F32     button_h = (F32)(S32)(30.0f * ui);
               String8 remove = {0}; // done after the list has been gone through
               B32     add = 0;
               B32     reindex = 0;

               UI_SetNextPrefWidth(UI_Px(list_w, 1));
               UI_SetNextPrefHeight(UI_Px(rows_h, 1));
               UI_SetNextChildLayoutAxis(Axis2_Y);
               UI_Box* panel = UI_BuildBoxFromStringf(UI_BoxFlag_Clip, "###folders panel");
               UI_Parent(panel) {
                  UI_Spacer(UI_Px(pad, 1));
                  UI_SetNextChildLayoutAxis(Axis2_X);
                  UI_SetNextPrefWidth(UI_Pct(1, 0));
                  UI_SetNextPrefHeight(UI_Px(line_h, 1));
                  UI_Box* head = UI_BuildBoxFromStringf(0, "###folders head");
                  UI_Parent(head) UI_PrefHeight(UI_Pct(1, 1)) {
                     UI_Spacer(UI_Px(pad, 1));
                     add = _FR_Button(Str8Lit("Add a folder..."), (F32)(S32)(170.0f * ui), button_h, "###folders add");
                     UI_Spacer(UI_Px(18.0f * ui, 1));
                     UI_SetNextPrefWidth(UI_Pct(1, 0));
                     UI_SetNextColorTag(Str8Lit("dim"));
                     UI_Label((library->folders.node_count == 0)
                                  ? Str8Lit("No folders yet. Add one that has videos in it, or drop it on the window.")
                                  : Str8Lit("Every video in these folders, and in the folders under them, is searched."));
                     if (library->video_count != 0) {
                        reindex = _FR_Button(Str8Lit("Re-index everything"), (F32)(S32)(200.0f * ui), button_h, "###folders reindex");
                        UI_Spacer(UI_Px(pad, 1));
                     }
                  }
                  UI_Spacer(UI_Px(pad * 0.5f, 1));

                  U64 folder_idx = 0;
                  for (String8Node* node = library->folders.first; node != 0; node = node->next, folder_idx += 1) {
                     // Its videos: the ones whose path starts with it.
                     U64 videos = 0;
                     for (U64 i = 0; i < library->video_count; i += 1) {
                        String8 path = library->videos[i].path;
                        if (path.size > node->string.size && path.str[node->string.size] == '\\' &&
                            Str8Match(Str8Prefix(path, node->string.size), node->string, StringMatchFlag_CaseInsensitive)) {
                           videos += 1;
                        }
                     }

                     UI_SetNextColorTag(Str8Lit("row"));
                     UI_Box* row_box = UI_ListRow(line_h, 0, 0, "###folder %llu", (unsigned long long)folder_idx);
                     UI_Parent(row_box) UI_PrefHeight(UI_Pct(1, 1)) {
                        UI_Spacer(UI_Px(pad, 1));
                        if (_FR_Button(Str8Lit("Remove"), (F32)(S32)(90.0f * ui), button_h, "###folder remove %llu",
                                       (unsigned long long)folder_idx)) {
                           remove = node->string;
                        }
                        UI_Spacer(UI_Px(18.0f * ui, 1));
                        UI_SetNextPrefWidth(UI_TextDim(1, 1));
                        UI_SetNextColorTag(Str8Lit("video"));
                        UI_Label(node->string);
                        UI_Spacer(UI_Px(18.0f * ui, 1));
                        UI_SetNextPrefWidth(UI_TextDim(1, 0));
                        UI_SetNextColorTag(Str8Lit("dim"));
                        UI_Label(PushStr8F(scratch.arena, "%llu videos", (unsigned long long)videos));
                     }
                  }
               }

               if (remove.size != 0) {
                  FR_RemoveFolder(app_state, remove);
               }
               // What was made of every video is thrown away and made again.
               if (reindex) {
                  IDX_Reindex(app_state->indexer, library);
                  SRCH_Forget(app_state->search);
                  LogInfoF("Re-indexing everything\n");
                  FR_Notice(app_state, Str8Lit("Indexing every video again."));
               }
               // Windows' window for it: the frame waits here until it is answered.
               if (add) {
                  String8 folder = PICK_Folder(scratch.arena, Str8Lit("Add a folder of videos"));
                  if (folder.size != 0) {
                     FR_AddFolder(app_state, folder);
                     app_state->folders_open = 1; // stays up, to show it was added
                  }
               }
            }

            //- bgz: a pick folder, opened from the column at the right, in the
            // hits' place: its clips in the order they go into its timeline,
            // each with ways to move it and take it out. A click on a clip
            // plays it, where I and O change where it starts and ends.
            if (picks_shown) {
               // The folder's name and how much is in it, over its buttons.
               F64 folder_s = 0;
               for (U64 r = 0; r < row_count; r += 1) {
                  folder_s += Max(picks->v[rows[r]].end_s - picks->v[rows[r]].start_s, 0.0);
               }
               UI_SetNextPrefWidth(UI_Px(list_w, 1));
               UI_SetNextPrefHeight(UI_Px(list_title_h + button_h + pad, 1));
               UI_SetNextChildLayoutAxis(Axis2_Y);
               UI_Box* head_box = UI_BuildBoxFromStringf(0, "###picks head box");
               UI_Parent(head_box) {
                  UI_SetNextChildLayoutAxis(Axis2_X);
                  UI_SetNextPrefWidth(UI_Pct(1, 0));
                  UI_SetNextPrefHeight(UI_Px(list_title_h, 1));
                  UI_SetNextColorTag(Str8Lit("picks title"));
                  UI_Box* title = UI_BuildBoxFromStringf(UI_BoxFlag_DrawBackground | UI_BoxFlag_Clip, "###picks title");
                  UI_Parent(title) UI_PrefHeight(UI_Pct(1, 1)) {
                     UI_Spacer(UI_Px(pad * 0.5f, 1));
                     UI_SetNextFont(UI_IconFont());
                     UI_SetNextPrefWidth(UI_TextDim(1, 1));
                     UI_Label(UI_IconStringFromKind(UI_IconKind_FolderOpen));
                     UI_SetNextPrefWidth(UI_TextDim(1, 1));
                     UI_SetNextFontSize(FR_UIFontSize((F32)(S32)(12.0f * ui)));
                     UI_Label(Str8Lit(" PICK FOLDER  "));
                     UI_SetNextPrefWidth(UI_Pct(1, 0));
                     UI_SetNextColorTag(Str8Lit("video"));
                     UI_Label((folder.size != 0) ? folder : Str8Lit("(no search)"));
                     UI_SetNextPrefWidth(UI_TextDim(1, 1));
                     UI_SetNextColorTag(Str8Lit("dim"));
                     UI_Label(PushStr8F(scratch.arena, "%llu clips, %S", (unsigned long long)row_count, _FR_Clock(scratch.arena, folder_s)));
                     UI_Spacer(UI_Px(pad, 1));
                  }
                  UI_Spacer(UI_Px(pad * 0.5f, 1));
                  UI_SetNextChildLayoutAxis(Axis2_X);
                  UI_SetNextPrefWidth(UI_Pct(1, 0));
                  UI_SetNextPrefHeight(UI_Px(button_h, 1));
                  UI_Box* head = UI_BuildBoxFromStringf(0, "###picks head");
                  UI_Parent(head) {
                     UI_Spacer(UI_Px(pad, 1));
                     back = _FR_Button(Str8Lit("< Back"), (F32)(S32)(64.0f * ui), button_h, "###picks back");
                     UI_Spacer(UI_Px(6.0f * ui, 1));
                     if (_FR_Button(Str8Lit("Results"), (F32)(S32)(72.0f * ui), button_h, "###picks results")) {
                        results_of = open;
                     }
                     UI_Spacer(UI_Px(6.0f * ui, 1));
                     _fr_button_on = 1;
                     if (_FR_Button(Str8Lit("Export"), (F32)(S32)(72.0f * ui), button_h, "###picks send")) {
                        send = open;
                     }
                     UI_Spacer(UI_Px(6.0f * ui, 1));
                     clear = _FR_Button(Str8Lit("Clear"), (F32)(S32)(60.0f * ui), button_h, "###picks clear");
                  }
               }

               F32                picks_h = Max(rows_h - (list_title_h + button_h + pad), 0);
               UI_ScrollRowsFlags scroll_flags = UI_ScrollRowsFlag_RowClicks;
               UI_ScrollRowsFrame rows_frame = UI_ScrollRowsBegin(&app_state->picks_scroll, V2F32(list_w, picks_h), (S64)row_count,
                                                                  row_h, 0, scroll_flags, "###picks");
               S64 show_row = 0;
               for (U64 r = 0; app_state->list_show_open && r < row_count; r += 1) {
                  if (rows[r] + 1 == app_state->play_pick) {
                     show_row = (S64)r;
                     app_state->picks_scroll.show_picked = 1;
                  }
               }
               app_state->list_show_open = 0;
               UI_ScrollRowsEnd(&app_state->picks_scroll, &rows_frame, show_row, scroll_flags);

               UI_Parent(rows_frame.rows_box) UI_ColorTag(Str8Lit("row")) {
                  for (S64 row_idx = rows_frame.first_row; row_idx < rows_frame.last_row; row_idx += 1) {
                     B32 button_clicked = 0;
                     //- bgz: a pick of the folder that is open
                     S64       pick_idx = (S64)rows[row_idx];
                     PCK_Pick* pick = &picks->v[pick_idx];
                     UI_Box*   row_box = UI_ListRow(row_h, 0, UI_BoxFlag_Clickable | UI_BoxFlag_DrawBackground, "###pick %lld", pick_idx);
                     if (app_state->play_pick == (U64)(pick_idx + 1)) {
                        row_box->background_color = UI_ThemeColor(Str8Lit("playing"), UI_ColorSlot_Background);
                     }

                     String8 when = (pick->end_s > pick->start_s)
                                        ? PushStr8F(scratch.arena, "%S to %S", _FR_Clock(scratch.arena, pick->start_s),
                                                    _FR_Clock(scratch.arena, pick->end_s + 0.5))
                                        : Str8Lit("whole video");
                     F32       thumb_h = row_h - (F32)(S32)(8.0f * ui);
                     F32       thumb_w = (F32)(S32)(thumb_h * 16.0f / 9.0f);
                     THM_Thumb thumb = THM_Get(app_state->thumbs, pick->path, pick->best_s);

                     UI_Parent(row_box) UI_PrefHeight(UI_Pct(1, 1)) {
                        UI_Spacer(UI_Px(pad, 1));
                        UI_SetNextPrefWidth(UI_TextDim(1, 1));
                        UI_SetNextColorTag(Str8Lit("dim"));
                        UI_Label(PushStr8F(scratch.arena, "%lld", row_idx + 1));
                        UI_Spacer(UI_Px(14.0f * ui, 1));
                        UI_SetNextPrefWidth(UI_Px(thumb_w, 1));
                        UI_SetNextChildLayoutAxis(Axis2_Y);
                        UI_Box* thumb_box = UI_BuildBoxFromStringf(0, "###pick thumb %lld", pick_idx);
                        if (thumb.size.x > 0 && thumb.size.y > 0) {
                           F32     shown_x = Min((F32)thumb.size.x, (F32)thumb.size.y * 16.0f / 9.0f);
                           F32     cut_x = ((F32)thumb.size.x - shown_x) * 0.5f;
                           F32     picture_w = Min(thumb_w, (F32)(S32)(thumb_h * shown_x / (F32)thumb.size.y));
                           Rng2F32 region = R2F32P(cut_x, 0, cut_x + shown_x, (F32)thumb.size.y);
                           UI_Parent(thumb_box) {
                              UI_Spacer(UI_Px((row_h - thumb_h) * 0.5f, 1));
                              UI_SetNextPrefWidth(UI_Px(picture_w, 1));
                              UI_SetNextPrefHeight(UI_Px(thumb_h, 1));
                              UI_ImageF(thumb.texture, R_Tex2DSampleKind_Linear, region, V4F32(1, 1, 1, 1), 0, "###pick picture %lld",
                                        pick_idx);
                           }
                        }
                        UI_Spacer(UI_Px(10.0f * ui, 1));
                        // The name over when it is: either is cut short to fit.
                        UI_SetNextPrefWidth(UI_Pct(1, 0));
                        UI_SetNextChildLayoutAxis(Axis2_Y);
                        UI_Box* text = UI_BuildBoxFromStringf(UI_BoxFlag_Clip, "###pick text %lld", pick_idx);
                        UI_Parent(text) UI_PrefWidth(UI_Pct(1, 0)) UI_PrefHeight(UI_Pct(0.5f, 1)) {
                           UI_SetNextColorTag(Str8Lit("video"));
                           UI_Label(Str8SkipLastSlash(pick->path));
                           UI_SetNextColorTag(Str8Lit("dim"));
                           UI_Label(pick->sent ? PushStr8F(scratch.arena, "%S, sent in %u", when, pick->sent) : when);
                        }
                        UI_Spacer(UI_Px(8.0f * ui, 1));

                        // The buttons, in the middle of the row's height.
                        char* names[] = {"Up", "Down", "Remove"};
                        for (U64 b = was_playing ? 2 : 0; b < ArrayCount(names); b += 1) {
                           F32 w = (F32)(S32)(((b == 2) ? 72.0f : 52.0f) * ui);
                           UI_SetNextPrefWidth(UI_Px(w, 1));
                           UI_SetNextChildLayoutAxis(Axis2_Y);
                           UI_Box* column = UI_BuildBoxFromStringf(0, "###pick column %llu %lld", (unsigned long long)b, pick_idx);
                           UI_Parent(column) {
                              UI_Spacer(UI_Px((row_h - button_h) * 0.5f, 1));
                              if (_FR_Button(Str8CString(names[b]), w, button_h, "###pick button %llu %lld", (unsigned long long)b,
                                             pick_idx)) {
                                 button_clicked = 1;
                                 if (b == 2) {
                                    remove = pick_idx;
                                 } else {
                                    move = pick_idx;
                                    move_by = (b == 0) ? -1 : 1;
                                 }
                              }
                           }
                           UI_Spacer(UI_Px(((b == 2) ? pad * 0.5f : 6.0f * ui), 1));
                        }
                     }

                     UI_Signal signal = UI_SignalFromBox(row_box);
                     if (UI_Hovering(signal)) {
                        row_box->background_color = UI_ThemeColor(Str8Lit("hot"), UI_ColorSlot_Background);
                     }
                     if (UI_Clicked(signal) && !button_clicked) {
                        play = pick_idx;
                     }
                  }
               }

            }

            //- bgz: the hits
            if (!folders_shown && !picks_shown) {
               UI_ScrollRowsFlags scroll_flags = UI_ScrollRowsFlag_RowClicks;
               UI_SetNextPrefWidth(UI_Px(list_w, 1));
               UI_SetNextPrefHeight(UI_Px(list_title_h, 1));
               UI_SetNextChildLayoutAxis(Axis2_X);
               UI_SetNextColorTag(Str8Lit("results title"));
               UI_Box* title = UI_BuildBoxFromStringf(UI_BoxFlag_DrawBackground | UI_BoxFlag_Clip, "###results title");
               UI_Parent(title) UI_PrefHeight(UI_Pct(1, 1)) {
                  UI_Spacer(UI_Px(pad * 0.5f, 1));
                  UI_SetNextFont(UI_IconFont());
                  UI_SetNextPrefWidth(UI_TextDim(1, 1));
                  UI_Label(Str8Lit("N"));
                  UI_SetNextPrefWidth(UI_TextDim(1, 1));
                  UI_SetNextFontSize(FR_UIFontSize((F32)(S32)(12.0f * ui)));
                  UI_Label(app_state->results_kept ? Str8Lit(" RESULTS, AS PICKED FROM  ") : Str8Lit(" SEARCH RESULTS  "));
                  UI_SetNextPrefWidth(UI_Pct(1, 0));
                  UI_SetNextColorTag(Str8Lit("video"));
                  UI_Label(app_state->results_query);
                  UI_SetNextPrefWidth(UI_TextDim(1, 1));
                  UI_SetNextColorTag(Str8Lit("dim"));
                  UI_Label(PushStr8F(scratch.arena, "%llu hits", (unsigned long long)results->count));
                  UI_Spacer(UI_Px(pad * 0.5f, 1));
                  // Once every hit is picked, the button takes them out again.
                  // Looked for only when the picks or the hits change.
                  U64 all_key = U64HashFromStr8(app_state->results_query) ^ (app_state->picks->count * 0x9E3779B97F4A7C15ull) ^
                                (results->count << 32);
                  if (all_key != app_state->pick_all_key) {
                     app_state->pick_all_key = all_key;
                     app_state->all_picked = (results->count != 0);
                     for (U64 i = 0; i < results->count && app_state->all_picked; i += 1) {
                        SRCH_Hit* hit = &results->v[i];
                        app_state->all_picked = (PCK_Find(app_state->picks, library->videos[hit->video_idx].path, hit->start_s, hit->end_s) >= 0);
                     }
                  }
                  B32 pick_all = 0;
                  if (results->count != 0) {
                     UI_SetNextPrefWidth(UI_Px((F32)(S32)(96.0f * ui), 1));
                     UI_SetNextChildLayoutAxis(Axis2_Y);
                     UI_Box* pick_all_column = UI_BuildBoxFromStringf(0, "###pick all column");
                     UI_Parent(pick_all_column) {
                        UI_Spacer(UI_Px((F32)(S32)(4.0f * ui), 1));
                        _fr_button_icon = Str8Lit("p");
                        pick_all = _FR_Button(app_state->all_picked ? Str8Lit("Unpick all") : Str8Lit("Pick all"),
                                              (F32)(S32)(96.0f * ui), list_title_h - (F32)(S32)(8.0f * ui), "###pick all");
                     }
                     UI_Spacer(UI_Px(pad * 0.5f, 1));
                  }
                  // Every hit not picked yet, in the hits' order, into the
                  // search's folder: written once, not once a hit. Or all of
                  // them out again.
                  if (pick_all && app_state->all_picked) {
                     B32*      out = PushArray(scratch.arena, B32, app_state->picks->count + 1);
                     PCK_Pick* kept = PushArray(scratch.arena, PCK_Pick, app_state->picks->count + 1);
                     U64       kept_count = 0;
                     for (U64 i = 0; i < results->count; i += 1) {
                        SRCH_Hit* hit = &results->v[i];
                        S64       idx = PCK_Find(app_state->picks, library->videos[hit->video_idx].path, hit->start_s, hit->end_s);
                        if (idx >= 0) {
                           out[idx] = 1;
                        }
                     }
                     for (U64 i = 0; i < app_state->picks->count; i += 1) {
                        if (!out[i]) {
                           kept[kept_count++] = app_state->picks->v[i];
                        }
                     }
                     U64 removed = app_state->picks->count - kept_count;
                     PCK_Set(app_state->picks, kept, kept_count);
                     if (app_state->play_video != 0) {
                        app_state->play_pick = (U64)(PCK_Find(app_state->picks, app_state->play_path, app_state->play_hit.start_s,
                                                              app_state->play_hit.end_s) + 1);
                     }
                     FR_Notice(app_state, PushStr8F(scratch.arena, "Unpicked %llu. Ctrl+Z puts them back.", (unsigned long long)removed));
                  } else if (pick_all) {
                     PCK_Pick* all = PushArray(scratch.arena, PCK_Pick, PCK_CAP);
                     U64       count = app_state->picks->count;
                     U64       added = 0;
                     U64       left_out = 0;
                     MemoryCopy(all, app_state->picks->v, count * sizeof(PCK_Pick));
                     for (U64 i = 0; i < results->count; i += 1) {
                        SRCH_Hit* hit = &results->v[i];
                        String8   path = library->videos[hit->video_idx].path;
                        if (PCK_Find(app_state->picks, path, hit->start_s, hit->end_s) < 0) {
                           if (count < PCK_CAP) {
                              PCK_Pick* pick = &all[count++];
                              pick->path = path;
                              pick->query = app_state->results_query;
                              pick->start_s = hit->start_s;
                              pick->end_s = hit->end_s;
                              pick->best_s = hit->best_s;
                              pick->sent = 0;
                              added += 1;
                           } else {
                              left_out += 1;
                           }
                        }
                     }
                     if (added != 0) {
                        PCK_Set(app_state->picks, all, count);
                        if (app_state->play_video != 0) {
                           app_state->play_pick = (U64)(PCK_Find(app_state->picks, app_state->play_path, app_state->play_hit.start_s,
                                                                 app_state->play_hit.end_s) + 1);
                        }
                     }
                     FR_Notice(app_state, (left_out != 0) ? PushStr8F(scratch.arena, "Picked %llu. %llu more did not fit: the picks hold %d.",
                                                                       (unsigned long long)added, (unsigned long long)left_out, PCK_CAP)
                                          : (added != 0) ? PushStr8F(scratch.arena, "Picked %llu, into the folder \"%S\".",
                                                                     (unsigned long long)added, app_state->results_query)
                                                         : Str8Lit("Every hit is picked already."));
                  }
               }
               UI_ScrollRowsFrame rows_frame = UI_ScrollRowsBegin(&app_state->results_scroll, V2F32(list_w, Max(rows_h - list_title_h, 0)),
                                                                  (S64)results->count, row_h, 0, scroll_flags, "###hits");
               // The open clip's row, scrolled to once it was chosen on the
               // player's lines: the hit it is, or else one it overlaps.
               S64 show_row = -1;
               for (U64 i = 0; app_state->list_show_open && i < results->count; i += 1) {
                  SRCH_Hit* hit = &results->v[i];
                  if (hit->start_s < app_state->play_hit.end_s && app_state->play_hit.start_s < hit->end_s &&
                      Str8Match(library->videos[hit->video_idx].path, app_state->play_path, 0)) {
                     B32 exact = (hit->start_s == app_state->play_hit.start_s && hit->end_s == app_state->play_hit.end_s);
                     if (show_row < 0 || exact) {
                        show_row = (S64)i;
                     }
                     if (exact) break;
                  }
               }
               app_state->list_show_open = 0;
               app_state->results_scroll.show_picked |= (show_row >= 0);
               UI_ScrollRowsEnd(&app_state->results_scroll, &rows_frame, Max(show_row, 0), scroll_flags);

               UI_Parent(rows_frame.rows_box) UI_ColorTag(Str8Lit("row")) {
                  for (S64 row_idx = rows_frame.first_row; row_idx < rows_frame.last_row; row_idx += 1) {
                     SRCH_Hit*  hit = &results->v[row_idx];
                     LIB_Video* video = &library->videos[hit->video_idx];

                     UI_Box* row_box = UI_ListRow(row_h, 0, UI_BoxFlag_Clickable | UI_BoxFlag_DrawBackground, "###hit %lld", row_idx);
                     S64     pick_idx = PCK_Find(app_state->picks, video->path, hit->start_s, hit->end_s);
                     B32     pick_clicked = 0;
                     // Picked too when a pick of it was trimmed, or marked within it.
                     for (U64 i = 0; pick_idx < 0 && hit->end_s > hit->start_s && i < app_state->picks->count; i += 1) {
                        PCK_Pick* pick = &app_state->picks->v[i];
                        if (pick->start_s < hit->end_s && hit->start_s < pick->end_s && Str8Match(pick->path, video->path, 0)) {
                           pick_idx = (S64)i;
                        }
                     }
                     // The open clip's: the hit it was opened from, or one it overlaps.
                     B32 is_open = (hit->start_s == app_state->play_from.start_s && hit->end_s == app_state->play_from.end_s) ||
                                   (hit->start_s < app_state->play_hit.end_s && app_state->play_hit.start_s < hit->end_s);
                     if (was_playing && is_open && Str8Match(video->path, app_state->play_path, 0)) {
                        row_box->background_color = UI_ThemeColor(Str8Lit("playing"), UI_ColorSlot_Background);
                     }

                     // How well a clip matched, as 1 to 100, and whether it was
                     // by its sound, or by both.
                     String8 when = Str8Lit("whole video");
                     if (hit->end_s > hit->start_s) {
                        F32 match = Clamp(1.0f, hit->score * 100.0f, 100.0f);
                        when = PushStr8F(scratch.arena, "%S to %S   %smatch %d", _FR_Clock(scratch.arena, hit->start_s),
                                         _FR_Clock(scratch.arena, hit->end_s + 0.5),
                                         was_playing ? "" : hit->by_both ? "picture and sound " : hit->by_sound ? "sound " : "",
                                         (int)(match + 0.5f));
                     }

                     // The picture of its best moment, in a place 16 wide and 9
                     // high: a wider one has its sides cut off, a narrower one is in
                     // the middle.
                     F32       thumb_h = row_h - (F32)(S32)(8.0f * ui);
                     F32       thumb_w = (F32)(S32)(thumb_h * 16.0f / 9.0f);
                     THM_Thumb thumb = THM_Get(app_state->thumbs, video->path, hit->best_s);

                     UI_Parent(row_box) UI_PrefHeight(UI_Pct(1, 1)) {
                        UI_Spacer(UI_Px(pad, 1));
                        UI_SetNextPrefWidth(UI_Px(thumb_w, 1));
                        UI_SetNextChildLayoutAxis(Axis2_Y);
                        UI_Box* thumb_box = UI_BuildBoxFromStringf(0, "###thumb %lld", row_idx);
                        if (thumb.size.x > 0 && thumb.size.y > 0) {
                           F32     picture_w = Min(thumb_w, (F32)(S32)(thumb_h * (F32)thumb.size.x / (F32)thumb.size.y));
                           F32     shown_x = Min((F32)thumb.size.x, (F32)thumb.size.y * 16.0f / 9.0f);
                           F32     cut_x = ((F32)thumb.size.x - shown_x) * 0.5f;
                           Rng2F32 region = R2F32P(cut_x, 0, cut_x + shown_x, (F32)thumb.size.y);
                           UI_Parent(thumb_box) {
                              UI_Spacer(UI_Px((row_h - thumb_h) * 0.5f, 1));
                              UI_SetNextPrefWidth(UI_Pct(1, 0));
                              UI_SetNextPrefHeight(UI_Px(thumb_h, 1));
                              UI_SetNextChildLayoutAxis(Axis2_X);
                              UI_Box* across = UI_BuildBoxFromStringf(0, "###thumb_across %lld", row_idx);
                              UI_Parent(across) {
                                 UI_Spacer(UI_Px((thumb_w - picture_w) * 0.5f, 1));
                                 UI_SetNextPrefWidth(UI_Px(picture_w, 1));
                                 UI_SetNextPrefHeight(UI_Px(thumb_h, 1));
                                 UI_ImageF(thumb.texture, R_Tex2DSampleKind_Linear, region, V4F32(1, 1, 1, 1), 0, "###thumb_picture %lld",
                                           row_idx);
                              }
                           }
                        }
                        UI_Spacer(UI_Px(10.0f * ui, 1));
                        // The name over when it is: either is cut short to fit.
                        UI_SetNextPrefWidth(UI_Pct(1, 0));
                        UI_SetNextChildLayoutAxis(Axis2_Y);
                        UI_Box* text = UI_BuildBoxFromStringf(UI_BoxFlag_Clip, "###hit text %lld", row_idx);
                        UI_Parent(text) UI_PrefWidth(UI_Pct(1, 0)) UI_PrefHeight(UI_Pct(0.5f, 1)) {
                           UI_SetNextColorTag(Str8Lit("video"));
                           UI_Label(video->name);
                           UI_SetNextColorTag(Str8Lit("dim"));
                           UI_Label(when);
                        }
                        UI_Spacer(UI_Px(8.0f * ui, 1));

                        // Into the picks, or out of them again: a small pin, lit when
                        // picked, in the middle of the row's height.
                        F32 pick_w = (F32)(S32)(26.0f * ui);
                        F32 pick_h = pick_w;
                        UI_SetNextPrefWidth(UI_Px(pick_w, 1));
                        UI_SetNextChildLayoutAxis(Axis2_Y);
                        UI_Box* column = UI_BuildBoxFromStringf(0, "###hit pick column %lld", row_idx);
                        UI_Parent(column) {
                           UI_Spacer(UI_Px((row_h - pick_h) * 0.5f, 1));
                           _fr_button_on = (pick_idx >= 0);
                           _fr_button_icon = (pick_idx >= 0) ? Str8Lit("V") : Str8Lit("p");
                           pick_clicked = _FR_Button(Str8Zero(), pick_w, pick_h, "###hit pick %lld", row_idx);
                        }
                        UI_Spacer(UI_Px(pad * 0.5f, 1));
                     }

                     UI_Signal signal = UI_SignalFromBox(row_box);
                     if (UI_Hovering(signal)) {
                        row_box->background_color = UI_ThemeColor(Str8Lit("hot"), UI_ColorSlot_Background);
                     }
                     if (pick_clicked) {
                        if (pick_idx >= 0) {
                           PCK_Remove(app_state->picks, (U64)pick_idx);
                        } else if (!PCK_Add(app_state->picks, video->path, app_state->results_query, hit->start_s, hit->end_s,
                                            hit->best_s)) {
                           FR_Notice(app_state, Str8Lit("No room for more picks."));
                        }
                        if (app_state->play_video != 0) {
                           app_state->play_pick = (U64)(PCK_Find(app_state->picks, app_state->play_path, app_state->play_hit.start_s,
                                                                 app_state->play_hit.end_s) + 1);
                        }
                     } else if (UI_Clicked(signal)) {
                        _FR_PlayClip(app_state, video->path, hit, pick_idx);
                     }
                  }
               }
            }
         }

         //- bgz: the clip being played, at the right of the list, as large as
         // fits. A click on the picture pauses and plays; a double click on
         // its left half goes back 10 seconds, on its right half on 10, and
         // each click more another 10.
         B32 close_player = 0;
         if (was_playing && app_state->play_video != 0) {
            VID_Video* video = app_state->play_video;
            SRCH_Hit*  clip = &app_state->play_hit;
            Vec2S32    size = VID_Size(video);
            F64        duration_s = VID_Duration(video);
            F32        trim_h = (F32)(S32)(44.0f * ui);
            F32        main_h = (F32)(S32)(26.0f * ui); // of that, the line's own: under it is its overview
            F32        controls_h = (F32)(S32)(48.0f * ui);
            // The reel's line, when there are two clips or more to put on it.
            _FR_Reel* reel = _FR_ReelGet(app_state, scratch.arena);
            S64       reel_idx = _FR_ReelIdx(app_state, reel);
            U64       reel_count = reel->count;
            F64       reel_s = 0;
            for (U64 i = 0; i < reel->count; i += 1) {
               reel_s += reel->v[i].end_s - reel->v[i].start_s;
            }
            F32        reel_h = (reel_count >= 2) ? (F32)(S32)(40.0f * ui) : 0;
            F32        title_h = (F32)(S32)(20.0f * ui); // over each line, what it is: the source video, the reel
            F32        titles_h = (reel_count >= 2) ? title_h * 2.0f : title_h;
            // The bar made taller by dragging its top edge: the room goes to
            // the lines, shared by the two when there is a reel.
            F32 bar_extra = (F32)(S32)Clamp(0.0f, app_state->bar_extra,
                                            Max(rows_h - reel_h - trim_h - controls_h - titles_h - 80.0f * ui, 0.0f));
            F32 reel_extra = (reel_h > 0) ? (F32)(S32)(bar_extra * 0.5f) : 0;
            trim_h += bar_extra - reel_extra;
            main_h += bar_extra - reel_extra;
            reel_h += reel_extra;
            F32        picture_h = Max(rows_h - reel_h - trim_h - controls_h - titles_h, 1.0f);
            F32        scale = Min(player_w / (F32)size.x, picture_h / (F32)size.y);
            Vec2F32    dim = V2F32((F32)(S32)((F32)size.x * scale), (F32)(S32)((F32)size.y * scale));
            F32        line_w = Max(player_w - pad * 2.0f, 1.0f);
            B32        trimmed = 0;

            UI_SetNextPrefWidth(UI_Px(player_w, 1));
            UI_SetNextPrefHeight(UI_Px(rows_h, 1));
            UI_SetNextChildLayoutAxis(Axis2_Y);
            UI_SetNextColorTag(Str8Lit("player"));
            UI_Box* player_column = UI_BuildBoxFromStringf(UI_BoxFlag_DrawBackground | UI_BoxFlag_Clip, "###player column");
            UI_Parent(player_column) {
               // The edge between the picture and the bar, dragged up or down
               // as the columns' edges are; a double click puts it back.
               {
                  F32 strip_h = (F32)(S32)(8.0f * ui);
                  UI_SetNextRect(R2F32P(0, picture_h - strip_h * 0.5f, player_w, picture_h + strip_h * 0.5f));
                  UI_SetNextHoverCursor(WM_Cursor_UpDown);
                  UI_Box*   edge = UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_MouseClickable, "###bar edge");
                  UI_Signal edge_signal = UI_SignalFromBox(edge);
                  if (UI_Hovering(edge_signal) || UI_Dragging(edge_signal)) {
                     edge->flags |= UI_BoxFlag_DrawBackground;
                     edge->background_color = UI_ThemeColor(Str8Lit("edge hot"), UI_ColorSlot_Background);
                  }
                  if (UI_Pressed(edge_signal)) {
                     UI_StoreDragStruct(&bar_extra);
                     if (UI_DoubleClicked(edge_signal)) {
                        app_state->bar_extra = 0;
                     }
                  } else if (UI_Dragging(edge_signal)) {
                     app_state->bar_extra = Max(*UI_GetDragStruct(F32) - UI_DragDelta().y, 0.0f);
                  }
               }
               UI_SetNextPrefWidth(UI_Px(player_w, 1));
               UI_SetNextPrefHeight(UI_Px(picture_h, 1));
               UI_SetNextChildLayoutAxis(Axis2_Y);
               UI_Box* player = UI_BuildBoxFromStringf(UI_BoxFlag_Clickable, "###player");
               UI_Parent(player) {
                  UI_Spacer(UI_Px((picture_h - dim.y) * 0.5f, 1));
                  UI_SetNextPrefWidth(UI_Pct(1, 0));
                  UI_SetNextPrefHeight(UI_Px(dim.y, 1));
                  UI_SetNextChildLayoutAxis(Axis2_X);
                  UI_Box* across = UI_BuildBoxFromStringf(0, "###player_across");
                  UI_Parent(across) {
                     UI_Spacer(UI_Px((player_w - dim.x) * 0.5f, 1));
                     UI_SetNextPrefWidth(UI_Px(dim.x, 1));
                     UI_SetNextPrefHeight(UI_Px(dim.y, 1));
                     UI_Image(VID_Texture(video), R_Tex2DSampleKind_Linear, R2F32P(0, 0, (F32)size.x, (F32)size.y), V4F32(1, 1, 1, 1),
                              0, Str8Lit("###player_picture"));
                  }
               }
               UI_Signal player_signal = UI_SignalFromBox(player);
               if (UI_DoubleClicked(player_signal)) {
                  // The first click of the two paused or played it: put back.
                  U64 now_us = NowTimeUS();
                  if (now_us - app_state->play_skip_us > (U64)(1000000.0 * Core_WM_GetSystemInfo()->double_click_time)) {
                     _FR_Shuttle(app_state, (VID_IsPlaying(video) || app_state->play_shuttle < 0) ? 0 : 1);
                  }
                  app_state->play_skip_us = now_us;
                  app_state->play_skip_eat = 1;
                  B32 back = (UI_Mouse().x < (player->rect.x0 + player->rect.x1) * 0.5f);
                  VID_Seek(video, Max(VID_Position(video) + (back ? -10.0 : 10.0), 0.0));
                  app_state->play_to_end = 0;
                  FR_Notice(app_state, back ? Str8Lit("Back 10 seconds.") : Str8Lit("On 10 seconds."));
               }
               if (UI_Clicked(player_signal)) {
                  app_state->search_focused = 0;
                  if (app_state->play_skip_eat) {
                     app_state->play_skip_eat = 0;
                  } else {
                     _FR_Shuttle(app_state, (VID_IsPlaying(video) || app_state->play_shuttle < 0) ? 0 : 1);
                  }
               }

               //- bgz: under the picture, a bar of its own colour with the
               // two lines and the buttons.
               UI_SetNextPrefWidth(UI_Px(player_w, 1));
               UI_SetNextPrefHeight(UI_Px(reel_h + trim_h + controls_h + titles_h, 1));
               UI_SetNextChildLayoutAxis(Axis2_Y);
               UI_SetNextColorTag(Str8Lit("panel_bar"));
               UI_Box* player_bar = UI_BuildBoxFromStringf(UI_BoxFlag_DrawBackground, "###player bar");
               UI_Parent(player_bar) {
                  //- bgz: under the picture, the whole video as a line: the
                  // clip on it, its two ends handles that are dragged to make
                  // it longer or shorter, the video's picks, the search's
                  // other clips in it, and where it is now. A press or a drag
                  // anywhere else on it goes there. The mouse's wheel over it
                  // shows less of the video, closer, about where the mouse is,
                  // and what is shown follows the video as it plays out of it.
                  B32 has_clip = (clip->end_s > clip->start_s);
                  F64 last_s = (duration_s > 0) ? duration_s : 1000000.0;
                  F64 whole_s = Max(duration_s, Max(clip->end_s, 1.0));
                  // The wheel's zoom is gone to a quarter of the way a frame,
                  // the time that was under the mouse staying where it is.
                  B32 zooming = 0;
                  {
                     F64 zoom = Max(app_state->play_zoom, 1.0);
                     F64 zoom_to = Max(app_state->play_zoom_to, 1.0);
                     if (zoom != zoom_to) {
                        zoom = (fabs(zoom_to - zoom) > zoom * 0.002) ? zoom + (zoom_to - zoom) * 0.25 : zoom_to;
                        app_state->play_zoom = zoom;
                        app_state->play_view0_s = app_state->play_zoom_at_s - app_state->play_zoom_frac * whole_s / zoom;
                        zooming = 1;
                     }
                  }
                  F64 span_s = whole_s / Max(app_state->play_zoom, 1.0);
                  if (!zooming && !app_state->play_pan_drag && VID_IsPlaying(video) && (VID_Position(video) < app_state->play_view0_s ||
                                               VID_Position(video) > app_state->play_view0_s + span_s)) {
                     app_state->play_view0_s = VID_Position(video) - span_s * 0.1;
                  }
                  app_state->play_view0_s = Clamp(0.0, app_state->play_view0_s, whole_s - span_s);
                  app_state->play_view1_s = app_state->play_view0_s + span_s;
                  F64 view0_s = app_state->play_view0_s;
                  F64 view1_s = Max(app_state->play_view1_s, view0_s + 0.1);
                  F32 view_per_s = line_w / (F32)(view1_s - view0_s);
                  S32 dragged = 0; // 1: the clip's start, 2: its end
                  // The overview's ends leave room for the times beside it.
                  F32 over_x = pad + (F32)(S32)(64.0f * ui);
                  F32 over_w = Max(line_w - (F32)(S32)(176.0f * ui), 1.0f);

                  // Over it, what it is: all of the video the clip is from.
                  UI_SetNextPrefWidth(UI_Px(player_w, 1));
                  UI_SetNextPrefHeight(UI_Px(title_h, 1));
                  UI_SetNextChildLayoutAxis(Axis2_X);
                  UI_Box* source_title = UI_BuildBoxFromStringf(0, "###source title");
                  UI_Parent(source_title) UI_PrefHeight(UI_Pct(1, 1)) UI_FontSize(FR_UIFontSize((F32)(S32)(12.0f * ui))) {
                     UI_Spacer(UI_Px(pad, 1));
                     UI_SetNextPrefWidth(UI_TextDim(1, 1));
                     UI_SetNextColorTag(Str8Lit("dim"));
                     UI_Label(Str8Lit("SOURCE VIDEO   "));
                     UI_SetNextPrefWidth(UI_Pct(1, 0));
                     UI_Label(app_state->play_name);
                     UI_SetNextPrefWidth(UI_TextDim(1, 1));
                     UI_SetNextColorTag(Str8Lit("dim"));
                     UI_Label(PushStr8F(scratch.arena, "all of it: %S", _FR_Clock(scratch.arena, duration_s)));
                     UI_Spacer(UI_Px(pad, 1));
                  }
                  UI_SetNextPrefWidth(UI_Px(player_w, 1));
                  UI_SetNextPrefHeight(UI_Px(trim_h, 1));
                  UI_Box* trim = UI_BuildBoxFromStringf(UI_BoxFlag_Clickable | UI_BoxFlag_Scroll | UI_BoxFlag_Clip, "###trim");
                  UI_Parent(trim) {
                     F32 line_h = (F32)(S32)(4.0f * ui);
                     F32 clip_h = (F32)(S32)Max(12.0f * ui, main_h * 0.46f);
                     F32 handle_w = Max((F32)(S32)(5.0f * ui), 4.0f);
                     F32 mid = (F32)(S32)(main_h * 0.5f);

                     // Under the line, all of the video in little: the part
                     // the line shows lit, and where it is now. A drag on it
                     // moves what the line shows.
                     {
                        F32 over_per_s = over_w / (F32)whole_s;
                        F32 over_mid = main_h + (trim_h - main_h) * 0.5f;
                        F32 over_now_x = over_x + (F32)Clamp(0.0, VID_Position(video), whole_s) * over_per_s;
                        UI_SetNextRect(R2F32P(over_now_x - 1.0f, over_mid - 4.0f, over_now_x + 1.0f, over_mid + 4.0f));
                        UI_SetNextColorTag(Str8Lit("timeline_now"));
                        UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###over_now");
                        F32 over_x0 = over_x + (F32)view0_s * over_per_s;
                        F32 over_x1 = over_x + (F32)view1_s * over_per_s;
                        UI_SetNextRect(R2F32P(over_x0, over_mid - 3.0f, Max(over_x1, over_x0 + 3.0f), over_mid + 3.0f));
                        UI_SetNextColorTag(Str8Lit("timeline_view"));
                        UI_Box* over_view = UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###over_view");
                        for EachEnumVal(Corner, corner) {
                           over_view->corner_radii[corner] = 2.0f;
                        }
                        UI_SetNextRect(R2F32P(over_x, over_mid - 1.0f, over_x + over_w, over_mid + 1.0f));
                        UI_SetNextColorTag(Str8Lit("timeline"));
                        UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###over_line");

                        // At its two ends, always: from when to when the line
                        // shows, and how many times closer.
                        UI_SetNextRect(R2F32P(pad, main_h, pad + line_w, trim_h));
                        UI_SetNextChildLayoutAxis(Axis2_X);
                        UI_Box* over_times = UI_BuildBoxFromStringf(UI_BoxFlag_Floating, "###over_times");
                        UI_Parent(over_times) UI_PrefHeight(UI_Pct(1, 1)) UI_FontSize(FR_UIFontSize((F32)(S32)(12.0f * ui))) {
                           UI_SetNextPrefWidth(UI_TextDim(1, 1));
                           UI_SetNextColorTag(Str8Lit("dim"));
                           UI_Label(_FR_Clock(scratch.arena, view0_s));
                           UI_Spacer(UI_Pct(1, 0));
                           UI_SetNextPrefWidth(UI_TextDim(1, 1));
                           UI_SetNextColorTag(Str8Lit("dim"));
                           UI_Label(PushStr8F(scratch.arena, "%S   %.*fx", _FR_Clock(scratch.arena, view1_s),
                                              (app_state->play_zoom < 10) ? 1 : 0, Max(app_state->play_zoom, 1.0)));
                        }
                     }

                     // The last built is drawn first (_FR_DrawUITree), so what is
                     // on top is built first: the ends, where it is now, the
                     // clip, the other clips, the line.
                     if (has_clip) {
                        for (S32 end = 0; end < 2; end += 1) {
                           F64 end_at_s = (end == 0) ? clip->start_s : clip->end_s;
                           if (end_at_s < view0_s || end_at_s > view1_s) continue;
                           F32 x = pad + (F32)(end_at_s - view0_s) * view_per_s;
                           UI_SetNextRect((end == 0) ? R2F32P(x - handle_w, 3.0f, x, main_h - 3.0f) : R2F32P(x, 3.0f, x + handle_w, main_h - 3.0f));
                           UI_SetNextColorTag(Str8Lit("trim_handle"));
                        UI_SetNextHoverCursor(WM_Cursor_LeftRight);
                           UI_Box*   handle = UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_Clickable | UI_BoxFlag_DrawBackground,
                                                                     "###trim handle %d", end);
                           UI_Signal handle_signal = UI_SignalFromBox(handle);
                           for EachEnumVal(Corner, corner) {
                              handle->corner_radii[corner] = 3.0f;
                           }
                           if (UI_Hovering(handle_signal) || UI_Dragging(handle_signal)) {
                              handle->background_color = UI_ThemeColor(Str8Lit("trim_handle hot"), UI_ColorSlot_Background);
                           }
                           if (UI_Dragging(handle_signal)) {
                              dragged = end + 1;
                           }
                        }
                     }

                     F64 at_s = VID_Position(video);
                     if (at_s >= view0_s && at_s <= view1_s) {
                        F32 now_x = pad + (F32)(at_s - view0_s) * view_per_s;
                        F32 now_w = Max((F32)(S32)(2.0f * ui), 2.0f);
                        UI_SetNextRect(R2F32P(now_x - now_w * 0.5f, 1.0f, now_x + now_w * 0.5f, main_h - 1.0f));
                        UI_SetNextColorTag(Str8Lit("timeline_now"));
                        UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###trim_now");
                     }

                     if (has_clip && clip->start_s < view1_s && clip->end_s > view0_s) {
                        F32 x0 = pad + (F32)(Max(clip->start_s, view0_s) - view0_s) * view_per_s;
                        F32 x1 = pad + (F32)(Min(clip->end_s, view1_s) - view0_s) * view_per_s;
                        UI_SetNextRect(R2F32P(x0, mid - clip_h * 0.5f, Max(x1, x0 + 2.0f), mid + clip_h * 0.5f));
                        UI_SetNextColorTag(Str8Lit("timeline_clip"));
                        UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###trim_clip");
                     }

                     // The picks from this video, but for the one the clip is.
                     for (U64 i = 0; i < app_state->picks->count; i += 1) {
                        PCK_Pick* pick = &app_state->picks->v[i];
                        if (i + 1 != app_state->play_pick && pick->end_s > pick->start_s && pick->start_s < view1_s &&
                            pick->end_s > view0_s && Str8Match(pick->path, app_state->play_path, 0)) {
                           F32 x0 = pad + (F32)(Max(pick->start_s, view0_s) - view0_s) * view_per_s;
                           F32 x1 = pad + (F32)(Min(pick->end_s, view1_s) - view0_s) * view_per_s;
                           UI_SetNextRect(R2F32P(x0, mid - clip_h * 0.5f, Max(x1, x0 + 2.0f), mid + clip_h * 0.5f));
                           UI_SetNextColorTag(Str8Lit("timeline_pick"));
                           UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###trim_pick %llu", (unsigned long long)i);
                        }
                     }

                     if (app_state->results_library_gen == library->generation) {
                        for (U64 i = 0; i < results->count; i += 1) {
                           SRCH_Hit* other = &results->v[i];
                           B32       is_played = (other->start_s < clip->end_s && clip->start_s < other->end_s);
                           if (other->end_s > other->start_s && !is_played && other->start_s < view1_s && other->end_s > view0_s &&
                               Str8Match(library->videos[other->video_idx].path, app_state->play_path, 0)) {
                              F32 x0 = pad + (F32)(Max(other->start_s, view0_s) - view0_s) * view_per_s;
                              F32 x1 = pad + (F32)(Min(other->end_s, view1_s) - view0_s) * view_per_s;
                              UI_SetNextRect(R2F32P(x0, mid - line_h * 0.5f, Max(x1, x0 + 2.0f), mid + line_h * 0.5f));
                              UI_SetNextColorTag(Str8Lit("timeline_other"));
                              UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###trim_other %llu",
                                                     (unsigned long long)i);
                           }
                        }
                     }

                     UI_SetNextRect(R2F32P(pad, mid - line_h * 0.5f, pad + line_w, mid + line_h * 0.5f));
                     UI_SetNextColorTag(Str8Lit("timeline"));
                     UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###trim_line");
                  }
                  UI_Signal trim_signal = UI_SignalFromBox(trim);
                  F64       trim_s = Clamp(view0_s, view0_s + (F64)((UI_Mouse().x - trim->rect.x0 - pad) / view_per_s), view1_s);
                  // With Shift some systems turn the wheel sideways.
                  S32 wheel = (trim_signal.scroll.y != 0) ? trim_signal.scroll.y : trim_signal.scroll.x;
                  if (wheel != 0) {
                     // Twice as close for each turn of the wheel, a quarter
                     // closer with Shift, down to two seconds across; the
                     // time under the mouse stays under it.
                     F64 by = (Core_WM_GetModifiers() & WM_Modifier_Shift) ? 1.25 : 2.0;
                     F64 zoom_to = Max(app_state->play_zoom_to, 1.0) * ((wheel < 0) ? by : 1.0 / by);
                     app_state->play_zoom_to = Clamp(1.0, zoom_to, Max(whole_s / 2.0, 1.0));
                     app_state->play_zoom_at_s = trim_s;
                     app_state->play_zoom_frac = (trim_s - view0_s) / (view1_s - view0_s);
                  }
                  // A press on the overview, and the drag from it, puts the
                  // middle of what the line shows where the mouse is.
                  if (UI_Pressed(trim_signal) && dragged == 0 && UI_Mouse().y >= trim->rect.y0 + main_h) {
                     app_state->play_pan_drag = 1;
                  }
                  if (app_state->play_pan_drag) {
                     F64 over_s = (F64)((UI_Mouse().x - trim->rect.x0 - over_x) / over_w) * whole_s;
                     app_state->play_view0_s = over_s - (view1_s - view0_s) * 0.5;
                     app_state->play_zoom_to = app_state->play_zoom;
                     if (!UI_Dragging(trim_signal) && !UI_Pressed(trim_signal)) {
                        app_state->play_pan_drag = 0;
                     }
                  } else if (dragged != 0) {
                     // The end goes where the mouse is, and the picture with it,
                     // stopped: what is seen is the frame the clip will start or
                     // end on.
                     if (dragged == 1) {
                        clip->start_s = Max(Min(trim_s, clip->end_s - 0.1), 0.0);
                     } else {
                        clip->end_s = Min(Max(trim_s, clip->start_s + 0.1), last_s);
                     }
                     trimmed = 1;
                     F64 end_s = (dragged == 1) ? clip->start_s : clip->end_s;
                     if (app_state->play_shuttle != 0) {
                        _FR_Shuttle(app_state, 0);
                     }
                     if (!app_state->play_trim_drag || fabs(end_s - app_state->play_scrub_s) > 0.01) {
                        VID_Scrub(video, end_s);
                        app_state->play_scrub_s = end_s;
                     }
                  } else if (app_state->play_select_drag ||
                             (UI_Pressed(trim_signal) && (Core_WM_GetModifiers() & WM_Modifier_Shift))) {
                     // With Shift, a press and a drag on the line mark
                     // another section of the video: from where it was
                     // pressed to where the mouse is, the picture with it.
                     if (UI_Pressed(trim_signal)) {
                        app_state->play_select_drag = 1;
                        app_state->play_select_s = trim_s;
                        app_state->play_pick = 0;
                        app_state->play_to_end = 0;
                        if (app_state->play_shuttle != 0) {
                           _FR_Shuttle(app_state, 0);
                        }
                     }
                     clip->start_s = Max(Min(app_state->play_select_s, trim_s), 0.0);
                     clip->end_s = Min(Max(Max(app_state->play_select_s, trim_s), clip->start_s + 0.1), last_s);
                     clip->best_s = clip->start_s;
                     if (UI_Pressed(trim_signal) || fabs(trim_s - app_state->play_scrub_s) > 0.5 / view_per_s) {
                        VID_Scrub(video, trim_s);
                        app_state->play_scrub_s = trim_s;
                     }
                     if (!UI_Dragging(trim_signal) && !UI_Pressed(trim_signal)) {
                        app_state->play_select_drag = 0;
                        // A click with no drag: five seconds from there.
                        if (clip->end_s - clip->start_s < 0.2) {
                           clip->end_s = Min(clip->start_s + 5.0, last_s);
                        }
                        _FR_PickSection(app_state);
                     }
                  } else if (UI_Pressed(trim_signal) || UI_Dragging(trim_signal)) {
                     // Stopped while it is dragged: the picture is the frame
                     // under the mouse, not what plays on from it.
                     if (UI_Pressed(trim_signal) && app_state->play_shuttle > 0) {
                        app_state->play_scrub_resume = app_state->play_shuttle;
                        _FR_Shuttle(app_state, 0);
                     }
                     // A press on another of this video's picks: that one is the
                     // clip now, its ends the ones dragged.
                     B32 switched = 0;
                     for (U64 i = 0; UI_Pressed(trim_signal) && i < app_state->picks->count; i += 1) {
                        PCK_Pick* pick = &app_state->picks->v[i];
                        if (i + 1 != app_state->play_pick && trim_s >= pick->start_s && trim_s < pick->end_s &&
                            Str8Match(pick->path, app_state->play_path, 0)) {
                           clip->start_s = pick->start_s;
                           clip->end_s = pick->end_s;
                           clip->best_s = pick->best_s;
                           app_state->play_pick = i + 1;
                           app_state->undo->moved_on = 1;
                           app_state->list_show_open = 1;
                           switched = 1;
                           break;
                        }
                     }
                     // Or on another of the search's clips in it: that one.
                     for (U64 i = 0; UI_Pressed(trim_signal) && !switched &&
                                     app_state->results_library_gen == library->generation && i < results->count;
                          i += 1) {
                        SRCH_Hit* other = &results->v[i];
                        B32       is_played = (other->start_s < clip->end_s && clip->start_s < other->end_s);
                        if (other->end_s > other->start_s && !is_played && trim_s >= other->start_s && trim_s < other->end_s &&
                            Str8Match(library->videos[other->video_idx].path, app_state->play_path, 0)) {
                           *clip = *other;
                           app_state->play_from = *other;
                           app_state->play_pick = (U64)(PCK_Find(app_state->picks, app_state->play_path, other->start_s, other->end_s) + 1);
                           app_state->undo->moved_on = 1;
                           app_state->list_show_open = 1;
                           break;
                        }
                     }
                     // Not sought again for a mouse that has not moved: a
                     // seek throws away what the player has decoded.
                     if (UI_Pressed(trim_signal) || fabs(trim_s - app_state->play_scrub_s) > 0.5 / view_per_s) {
                        VID_Scrub(video, trim_s);
                        app_state->play_scrub_s = trim_s;
                        app_state->play_to_end = 0;
                     }
                  }
                  if (UI_Released(trim_signal) && app_state->play_scrub_resume != 0) {
                     _FR_Shuttle(app_state, app_state->play_scrub_resume);
                     app_state->play_scrub_resume = 0;
                  }
                  app_state->play_trim_drag = (dragged != 0);

                  //- bgz: under the line, the buttons, in the middle of their
                  // row's height. At the left: play or pause, 10 seconds back
                  // and on, the time. At the right: how fast, loop, the volume,
                  // pick, close. The pictures on them are the icon font's.
                  F32 button_h = (F32)(S32)(32.0f * ui);
                  F32 gap = (F32)(S32)(6.0f * ui);
                  F32 group = (F32)(S32)(16.0f * ui);
                  B32 roomy = (player_w >= 760.0f * ui); // else the video's length and the volume's slider are left out
                  UI_Spacer(UI_Px((controls_h - button_h) * 0.5f, 1));
                  UI_SetNextPrefWidth(UI_Px(player_w, 1));
                  UI_SetNextPrefHeight(UI_Px(button_h, 1));
                  UI_SetNextChildLayoutAxis(Axis2_X);
                  UI_Box* controls = UI_BuildBoxFromStringf(0, "###player_controls");
                  UI_Parent(controls) UI_PrefHeight(UI_Pct(1, 1)) {
                     B32 going = (VID_IsPlaying(video) || app_state->play_shuttle < 0);
                     F64 shuttle = app_state->play_shuttle;
                     UI_Spacer(UI_Px(pad, 1));
                     _fr_button_on = 1;
                     _fr_button_icon = going ? Str8Lit("r") : Str8Lit("g");
                     if (_FR_Button(Str8Lit(""), (F32)(S32)(40.0f * ui), button_h, "###play button")) {
                        _FR_Shuttle(app_state, going ? 0 : 1);
                     }
                     F64 skip_s = 0;
                     UI_Spacer(UI_Px(gap, 1));
                     _fr_button_icon = Str8Lit("j");
                     if (_FR_Button(Str8Lit("10"), (F32)(S32)(50.0f * ui), button_h, "###back button")) {
                        skip_s = -10.0;
                     }
                     UI_Spacer(UI_Px(gap, 1));
                     _fr_button_icon = Str8Lit("u");
                     if (_FR_Button(Str8Lit("10"), (F32)(S32)(50.0f * ui), button_h, "###on button")) {
                        skip_s = 10.0;
                     }
                     if (skip_s != 0) {
                        VID_Seek(video, Max(VID_Position(video) + skip_s, 0.0));
                        app_state->play_to_end = 0;
                     }

                     // The jog, as Resolve's: a little ball between < and >.
                     // Pressed and dragged sideways it goes a frame for
                     // every few pixels the mouse moves, stopped, from where
                     // it was.
                     {
                        F32 frame_px = Max((F32)(S32)(5.0f * ui), 3.0f);
                        F32 arrow_w = (F32)(S32)(12.0f * ui);
                        F32 ball_d = (F32)(S32)(14.0f * ui);
                        UI_Spacer(UI_Px(gap, 1));
                        UI_SetNextPrefWidth(UI_Px(ball_d + 2.0f * arrow_w, 1));
                        UI_SetNextChildLayoutAxis(Axis2_X);
                        UI_SetNextHoverCursor(WM_Cursor_LeftRight);
                        UI_Box*   jog = UI_BuildBoxFromStringf(UI_BoxFlag_Clickable, "###jog");
                        UI_Signal jog_signal = UI_SignalFromBox(jog);
                        B32       jog_hot = (UI_Hovering(jog_signal) || UI_Dragging(jog_signal));
                        UI_Parent(jog) UI_FontSize(FR_UIFontSize((F32)(S32)(13.0f * ui))) {
                           UI_SetNextPrefWidth(UI_Px(arrow_w, 1));
                           UI_SetNextColorTag(Str8Lit("dim"));
                           UI_SetNextTextAlignment(UI_TextAlign_Center);
                           UI_Label(Str8Lit("<"));
                           UI_SetNextPrefWidth(UI_Px(ball_d, 1));
                           UI_SetNextChildLayoutAxis(Axis2_Y);
                           UI_Box* column = UI_BuildBoxFromStringf(0, "###jog column");
                           UI_Parent(column) {
                              UI_Spacer(UI_Pct(1, 0));
                              UI_SetNextPrefHeight(UI_Px(ball_d, 1));
                              UI_SetNextColorTag(Str8Lit("timeline_now"));
                              UI_Box* ball = UI_BuildBoxFromStringf(UI_BoxFlag_DrawBackground, "###jog ball");
                              for EachEnumVal(Corner, corner) {
                                 ball->corner_radii[corner] = ball_d * 0.5f;
                              }
                              ball->background_color.w = jog_hot ? 1.0f : 0.7f;
                              UI_Spacer(UI_Pct(1, 0));
                           }
                           UI_SetNextPrefWidth(UI_Px(arrow_w, 1));
                           UI_SetNextColorTag(Str8Lit("dim"));
                           UI_SetNextTextAlignment(UI_TextAlign_Center);
                           UI_Label(Str8Lit(">"));
                        }
                        // On the reel, it goes on across the hits as the
                        // reel's line does: its times are the reel's, from
                        // the first hit's start.
                        B32 jog_reel = (app_state->play_reel && reel_idx >= 0 && reel_count >= 2);
                        if (UI_Pressed(jog_signal)) {
                           if (app_state->play_shuttle != 0) {
                              _FR_Shuttle(app_state, 0);
                           }
                           // The cursor is hidden and held where it was
                           // pressed: each frame's move from there is added up.
                           app_state->play_jog_from = Core_WM_MouseOnScreen();
                           app_state->play_jog_px = 0;
                           Core_WM_SetCursorHidden(1);
                           app_state->play_jog_s = VID_Position(video);
                           if (jog_reel) {
                              SRCH_Hit* hit = &reel->v[reel_idx];
                              app_state->play_jog_s = Clamp(0.0, VID_Position(video) - hit->start_s, hit->end_s - hit->start_s);
                              for (S64 i = 0; i < reel_idx; i += 1) {
                                 app_state->play_jog_s += reel->v[i].end_s - reel->v[i].start_s;
                              }
                           }
                           app_state->play_jog_frames = 0;
                           app_state->play_to_end = jog_reel;
                        }
                        if (UI_Dragging(jog_signal)) {
                           app_state->play_jog_held = 1;
                           app_state->play_jog_px += Core_WM_MouseOnScreen().x - app_state->play_jog_from.x;
                           Core_WM_SetMouseOnScreen(app_state->play_jog_from);
                           S64 frames = (S64)floor(app_state->play_jog_px / frame_px + 0.5f);
                           if (frames != app_state->play_jog_frames) {
                              // Each step in the frames of the video it is in then: the
                              // reel's clips can be at different rates.
                              // One frame on is the frame after the one showing, at once;
                              // anything else an exact seek. Not a scrub: its keyframe,
                              // shown first, would flash back between the frames.
                              F64 end_s = jog_reel ? reel_s : Max(duration_s, 0.0);
                              B32 one_on = (frames - app_state->play_jog_frames == 1);
                              app_state->play_jog_s = Clamp(0.0, app_state->play_jog_s + (F64)(frames - app_state->play_jog_frames) / app_state->play_fps, end_s);
                              app_state->play_jog_frames = frames;
                              if (jog_reel) {
                                 F64 left_s = app_state->play_jog_s;
                                 S64 to_idx = -1;
                                 F64 to_s = 0;
                                 for (U64 i = 0; i < reel->count; i += 1) {
                                    SRCH_Hit* hit = &reel->v[i];
                                    to_idx = (S64)i;
                                    to_s = hit->start_s + Min(left_s, hit->end_s - hit->start_s);
                                    if (left_s < hit->end_s - hit->start_s) break;
                                    left_s -= hit->end_s - hit->start_s;
                                 }
                                 if (to_idx != reel_idx) {
                                    app_state->play_reel_go = (U64)to_idx + 1;
                                    app_state->play_reel_go_s = to_s;
                                    app_state->play_reel_go_play = 0;
                                 } else if (one_on) {
                                    VID_StepFrame(video);
                                 } else {
                                    VID_Seek(video, to_s);
                                 }
                              } else if (one_on) {
                                 VID_StepFrame(video);
                              } else {
                                 VID_Seek(video, app_state->play_jog_s);
                              }
                           }
                        }
                     }
                     UI_Spacer(UI_Px(group, 1));
                     UI_SetNextPrefWidth(UI_TextDim(1, 1));
                     UI_Label(_FR_Clock(scratch.arena, VID_Position(video)));
                     if (roomy) {
                        UI_SetNextPrefWidth(UI_TextDim(1, 1));
                        UI_SetNextColorTag(Str8Lit("dim"));
                        UI_Label(PushStr8F(scratch.arena, " / %S", _FR_Clock(scratch.arena, duration_s)));
                     }
                     UI_Spacer(UI_Pct(1, 0));

                     // How fast: a click doubles it, and from 8 it is 1 again.
                     _fr_button_on = (shuttle > 1);
                     if (_FR_Button((shuttle > 1) ? PushStr8F(scratch.arena, "%.0fx", shuttle) : Str8Lit("1x"), (F32)(S32)(44.0f * ui),
                                    button_h, "###speed button")) {
                        _FR_Shuttle(app_state, (shuttle >= 1 && shuttle < 8) ? shuttle * 2 : 1);
                     }
                     UI_Spacer(UI_Px(gap, 1));
                     _fr_button_on = app_state->play_loop;
                     _fr_button_icon = Str8Lit("q");
                     if (_FR_Button(Str8Lit(""), button_h, button_h, "###loop button")) {
                        app_state->play_loop = !app_state->play_loop;
                     }
                     // On to the next hit at this one's end, or stop there.
                     UI_Spacer(UI_Px(2.0f, 1));
                     _fr_button_on = app_state->play_reel;
                     _fr_button_icon = Str8Lit("h");
                     if (_FR_Button(Str8Lit(""), button_h, button_h, "###reel button")) {
                        app_state->play_reel = !app_state->play_reel;
                     }

                     // The volume: the speaker (a click mutes), and a slider
                     // to press or drag, or turn the wheel over.
                     UI_Spacer(UI_Px(group, 1));
                     _fr_button_on = AUD_IsMuted();
                     _fr_button_icon = Str8Lit("t");
                     if (_FR_Button(Str8Lit(""), button_h, button_h, "###mute button")) {
                        AUD_SetMuted(!AUD_IsMuted());
                     }
                     if (roomy) {
                        F32 slider_w = (F32)(S32)(64.0f * ui);
                        F32 knob_d = (F32)(S32)(10.0f * ui);
                        F32 track_h = Max((F32)(S32)(3.0f * ui), 2.0f);
                        F32 inset = knob_d * 0.5f + 2.0f;
                        F32 level = AUD_IsMuted() ? 0.0f : AUD_Volume();
                        UI_Spacer(UI_Px(4.0f, 1));
                        UI_SetNextPrefWidth(UI_Px(slider_w, 1));
                        UI_Box*   slider = UI_BuildBoxFromStringf(UI_BoxFlag_Clickable | UI_BoxFlag_Scroll, "###volume slider");
                        UI_Signal slider_signal = UI_SignalFromBox(slider);
                        UI_Parent(slider) {
                           F32 mid = button_h * 0.5f;
                           F32 knob_x = inset + level * (slider_w - 2.0f * inset);
                           UI_SetNextRect(R2F32P(knob_x - knob_d * 0.5f, mid - knob_d * 0.5f, knob_x + knob_d * 0.5f, mid + knob_d * 0.5f));
                           UI_SetNextColorTag(Str8Lit("timeline_now"));
                           UI_Box* knob = UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###volume knob");
                           for EachEnumVal(Corner, corner) {
                              knob->corner_radii[corner] = knob_d * 0.5f;
                           }
                           UI_SetNextRect(R2F32P(inset, mid - track_h * 0.5f, knob_x, mid + track_h * 0.5f));
                           UI_SetNextColorTag(Str8Lit("button on"));
                           UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###volume level");
                           UI_SetNextRect(R2F32P(inset, mid - track_h * 0.5f, slider_w - inset, mid + track_h * 0.5f));
                           UI_SetNextColorTag(Str8Lit("timeline"));
                           UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###volume track");
                        }
                        F32 volume = AUD_Volume();
                        if (UI_Pressed(slider_signal) || UI_Dragging(slider_signal)) {
                           volume = (UI_Mouse().x - slider->rect.x0 - inset) / (slider_w - 2.0f * inset);
                        }
                        if (slider_signal.scroll.y != 0) {
                           volume -= 0.05f * (F32)slider_signal.scroll.y;
                        }
                        volume = Clamp(0.0f, volume, 1.0f);
                        if (volume != AUD_Volume()) {
                           AUD_SetVolume(volume);
                           AUD_SetMuted(0);
                        }
                     }

                     // Into the picks as it is now, trimmed, or out of them.
                     UI_Spacer(UI_Px(group, 1));
                     _fr_button_on = (app_state->play_pick != 0);
                     _fr_button_icon = (app_state->play_pick != 0) ? Str8Lit("V") : Str8Lit("p");
                     if (_FR_Button((app_state->play_pick != 0) ? Str8Lit("Picked") : Str8Lit("Pick"), (F32)(S32)(80.0f * ui),
                                    button_h, "###player pick button")) {
                        if (app_state->play_pick != 0) {
                           PCK_Remove(app_state->picks, app_state->play_pick - 1);
                           app_state->play_pick = 0;
                        } else if (PCK_Add(app_state->picks, app_state->play_path, app_state->results_query, clip->start_s,
                                           clip->end_s, clip->best_s)) {
                           app_state->play_pick = app_state->picks->count;
                        } else {
                           FR_Notice(app_state, Str8Lit("Not picked: it is among the picks already, or they are full."));
                        }
                     }
                     // Another section of this video, from where it is.
                     UI_Spacer(UI_Px(2.0f, 1));
                     _fr_button_icon = Str8Lit("+");
                     if (_FR_Button(Str8Lit(""), button_h, button_h, "###section button")) {
                        _FR_NewSection(app_state);
                     }
                     UI_Spacer(UI_Px(gap, 1));
                     _fr_button_icon = Str8Lit("x");
                     if (_FR_Button(Str8Lit(""), button_h, button_h, "###close button")) {
                        close_player = 1;
                     }
                     UI_Spacer(UI_Px(pad, 1));
                  }
                  //- bgz: at the bottom, the reel: the search's hits back to back, each as
                  // wide as it is long, the one that is open lit, and where
                  // it is now. A press or a drag goes there, into whichever
                  // hit that is: another one is opened at the next frame's
                  // start (_FR_UpdatePlaying).
                  UI_Spacer(UI_Px((controls_h - button_h) * 0.5f, 1));
                  if (reel_count >= 2) {
                     UI_SetNextPrefWidth(UI_Px(player_w, 1));
                     UI_SetNextPrefHeight(UI_Px(title_h, 1));
                     UI_SetNextChildLayoutAxis(Axis2_X);
                     UI_Box* reel_title = UI_BuildBoxFromStringf(0, "###reel title");
                     UI_Parent(reel_title) UI_PrefHeight(UI_Pct(1, 1)) UI_FontSize(FR_UIFontSize((F32)(S32)(12.0f * ui))) {
                        UI_Spacer(UI_Px(pad, 1));
                        UI_SetNextPrefWidth(UI_TextDim(1, 1));
                        UI_SetNextColorTag(Str8Lit("dim"));
                        UI_Label(reel->of_picks ? Str8Lit("PICKS REEL   ") : Str8Lit("SEARCH REEL   "));
                        UI_SetNextPrefWidth(UI_Pct(1, 0));
                        UI_Label(reel->of_picks ? PushStr8F(scratch.arena, "%S: %llu picks, back to back",
                                                            Str8(app_state->picks_folder, app_state->picks_folder_size),
                                                            (unsigned long long)reel_count)
                                                : PushStr8F(scratch.arena, "hits %llu to %llu of %llu, back to back",
                                                            (unsigned long long)reel->first + 1,
                                                            (unsigned long long)Min(reel->first + _FR_REEL_HITS, results->count),
                                                            (unsigned long long)results->count));
                        // The pages before and after, when there are.
                        S64 page_to = -1;
                        for (U64 b = 0; b < 2; b += 1) {
                           S64 to = (b == 0) ? reel->before : reel->after;
                           if (!reel->of_picks && to >= 0) {
                              if (_FR_Button(PushStr8F(scratch.arena, (b == 0) ? "< %d before" : "%d after >", _FR_REEL_HITS),
                                             (F32)(S32)(84.0f * ui), title_h - 2.0f, "###reel page %llu", (unsigned long long)b)) {
                                 page_to = to;
                              }
                              UI_Spacer(UI_Px(8.0f * ui, 1));
                           }
                        }
                        if (page_to >= 0) {
                           app_state->play_result_go = (U64)page_to + 1;
                           app_state->play_reel_go_play = 0;
                        }
                        UI_SetNextPrefWidth(UI_TextDim(1, 1));
                        UI_SetNextColorTag(Str8Lit("dim"));
                        UI_Label((app_state->reel_zoom > 1.0f)
                                    ? PushStr8F(scratch.arena, "%S   %.*fx", _FR_Clock(scratch.arena, reel_s),
                                                (app_state->reel_zoom < 10) ? 1 : 0, app_state->reel_zoom)
                                    : _FR_Clock(scratch.arena, reel_s));
                        UI_Spacer(UI_Px(pad, 1));
                     }
                     // Zoomed in by the wheel, the reel is wider than its line
                     // and reel_scroll_x of it is off to the left.
                     F32 reel_gap = 2.0f;
                     F32 gaps_w = reel_gap * (F32)(reel_count - 1);
                     F32 whole_per_s = Max(line_w - gaps_w, 1.0f) / (F32)Max(reel_s, 0.1);
                     F32 most_zoom = Max(line_w / 2.0f / whole_per_s, 1.0f); // down to two seconds across
                     app_state->reel_zoom = Clamp(1.0f, app_state->reel_zoom, most_zoom);
                     F32 reel_per_s = whole_per_s * app_state->reel_zoom;
                     F32 reel_w = (F32)reel_s * reel_per_s + gaps_w;
                     {
                        // Where it is now stays in sight while it plays, or
                        // when another clip is opened, but not while the
                        // mouse is on the reel. Dragged past an end, the
                        // reel goes by.
                        F32 now_x = 0;
                        for (S64 i = 0; i < reel_idx; i += 1) {
                           now_x += (F32)(reel->v[i].end_s - reel->v[i].start_s) * reel_per_s + reel_gap;
                        }
                        if (reel_idx >= 0) {
                           SRCH_Hit* hit = &reel->v[reel_idx];
                           now_x += (F32)Clamp(0.0, VID_Position(video) - hit->start_s, hit->end_s - hit->start_s) * reel_per_s;
                        }
                        F32 scroll_x = app_state->reel_scroll_x;
                        if (app_state->reel_drag) {
                           F32 at_x = UI_Mouse().x - app_state->reel_drag_x0;
                           if (at_x < pad) {
                              scroll_x -= (pad - at_x) * 0.3f;
                           } else if (at_x > pad + line_w) {
                              scroll_x += (at_x - pad - line_w) * 0.3f;
                           }
                        } else if ((VID_IsPlaying(video) || reel_idx != app_state->reel_follow_idx) &&
                                   (now_x < scroll_x || now_x > scroll_x + line_w)) {
                           scroll_x = now_x - line_w * 0.1f;
                        }
                        app_state->reel_follow_idx = reel_idx;
                        app_state->reel_scroll_x = Clamp(0.0f, scroll_x, Max(reel_w - line_w, 0.0f));
                     }
                     F32 block_h = (F32)(S32)Max(12.0f * ui, reel_h - 6.0f * ui); // tall enough for the clips' pictures
                     F32 mid = (F32)(S32)(reel_h * 0.5f);
                     UI_SetNextPrefWidth(UI_Px(player_w, 1));
                     UI_SetNextPrefHeight(UI_Px(reel_h, 1));
                     UI_Box* reel_box = UI_BuildBoxFromStringf(UI_BoxFlag_Clickable | UI_BoxFlag_Scroll | UI_BoxFlag_Clip, "###reel");
                     F32     mouse_x = UI_Mouse().x - reel_box->rect.x0;
                     S64     mouse_idx = -1; // the hit the mouse is on, and where in its video
                     F64     mouse_s = 0;
                     F64     mouse_reel_s = 0; // and where in the reel
                     UI_Parent(reel_box) {
                        // The last built is drawn first: where it is now, then the clips.
                        F32 x = pad - app_state->reel_scroll_x;
                        F64 reel_at_s = 0;
                        for (U64 i = 0; i < reel->count; i += 1) {
                           SRCH_Hit* hit = &reel->v[i];
                           F32       w = (F32)(hit->end_s - hit->start_s) * reel_per_s;
                           if ((S64)i == reel_idx) {
                              F32 now_x = x + (F32)Clamp(0.0, VID_Position(video) - hit->start_s, hit->end_s - hit->start_s) * reel_per_s;
                              F32 now_w = Max((F32)(S32)(2.0f * ui), 2.0f);
                              UI_SetNextRect(R2F32P(now_x - now_w * 0.5f, 2.0f, now_x + now_w * 0.5f, reel_h - 2.0f));
                              UI_SetNextColorTag(Str8Lit("timeline_now"));
                              UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground, "###reel_now");
                           }
                           if (mouse_idx < 0 || mouse_x >= x) {
                              mouse_idx = (S64)i;
                              mouse_s = hit->start_s + Clamp(0.0, (F64)((mouse_x - x) / reel_per_s), hit->end_s - hit->start_s);
                              mouse_reel_s = reel_at_s + (mouse_s - hit->start_s);
                           }
                           x += w + reel_gap;
                           reel_at_s += hit->end_s - hit->start_s;
                        }
                        x = pad - app_state->reel_scroll_x;
                        for (U64 i = 0; i < reel->count; i += 1) {
                           SRCH_Hit* hit = &reel->v[i];
                           F32       w = (F32)(hit->end_s - hit->start_s) * reel_per_s;
                           F32 block_w = Max(w, 1.0f);
                           if (x + block_w < 0 || x > player_w) {
                              x += w + reel_gap; // out of sight
                              continue;
                           }
                           UI_SetNextRect(R2F32P(x, mid - block_h * 0.5f, x + block_w, mid + block_h * 0.5f));
                           UI_SetNextColorTag(((S64)i == reel_idx) ? Str8Lit("timeline_clip") : Str8Lit("timeline_other"));
                           UI_SetNextChildLayoutAxis(Axis2_Y);
                           UI_Box* block = UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_DrawBackground | UI_BoxFlag_Clip,
                                                                  "###reel_hit %llu", (unsigned long long)i);
                           // Its best moment's picture, inside its colour, cut to the
                           // block's shape: in a narrow block, a strip of its middle.
                           F32 inset = ((S64)i == reel_idx) ? Max((F32)(S32)(2.0f * ui), 2.0f) : 1.0f;
                           F32 shown_w = block_w - inset * 2.0f;
                           F32 shown_h = block_h - inset * 2.0f;
                           THM_Thumb thumb = {0};
                           if (shown_w >= 3.0f && shown_h >= 8.0f) {
                              thumb = THM_Get(app_state->thumbs, reel->paths[i], hit->best_s);
                           }
                           if (thumb.size.x > 0 && thumb.size.y > 0) {
                              F32     sx = (F32)thumb.size.x;
                              F32     sy = (F32)thumb.size.y;
                              F32     shown_x = Min(sx, sy * shown_w / shown_h);
                              F32     shown_y = Min(sy, sx * shown_h / shown_w);
                              Rng2F32 region = R2F32P((sx - shown_x) * 0.5f, (sy - shown_y) * 0.5f, (sx + shown_x) * 0.5f, (sy + shown_y) * 0.5f);
                              UI_Parent(block) {
                                 UI_Spacer(UI_Px(inset, 1));
                                 UI_SetNextPrefWidth(UI_Px(block_w, 1));
                                 UI_SetNextPrefHeight(UI_Px(shown_h, 1));
                                 UI_SetNextChildLayoutAxis(Axis2_X);
                                 UI_Box* across = UI_BuildBoxFromStringf(0, "###reel_across %llu", (unsigned long long)i);
                                 UI_Parent(across) {
                                    UI_Spacer(UI_Px(inset, 1));
                                    UI_SetNextPrefWidth(UI_Px(shown_w, 1));
                                    UI_SetNextPrefHeight(UI_Px(shown_h, 1));
                                    UI_ImageF(thumb.texture, R_Tex2DSampleKind_Linear, region, V4F32(1, 1, 1, 1), 0, "###reel_picture %llu",
                                              (unsigned long long)i);
                                 }
                              }
                           }
                           x += w + reel_gap;
                        }
                     }
                     UI_Signal reel_signal = UI_SignalFromBox(reel_box);
                     app_state->reel_drag = (UI_Pressed(reel_signal) || UI_Dragging(reel_signal));
                     app_state->reel_drag_x0 = reel_box->rect.x0;
                     // The wheel zooms, as on the video's line: twice as close a
                     // turn, a quarter with Shift, the time under the mouse
                     // staying under it. Turned sideways, it goes along.
                     if (reel_signal.scroll.y != 0 && mouse_idx >= 0) {
                        F32 by = (Core_WM_GetModifiers() & WM_Modifier_Shift) ? 1.25f : 2.0f;
                        F32 zoom = Clamp(1.0f, app_state->reel_zoom * ((reel_signal.scroll.y < 0) ? by : 1.0f / by), most_zoom);
                        F32 mouse_at_x = (F32)mouse_reel_s * whole_per_s * zoom + reel_gap * (F32)mouse_idx;
                        app_state->reel_zoom = zoom;
                        app_state->reel_scroll_x = mouse_at_x - (mouse_x - pad);
                     } else if (reel_signal.scroll.x != 0) {
                        app_state->reel_scroll_x += (F32)reel_signal.scroll.x * line_w * 0.1f;
                     }
                     if (mouse_idx >= 0 && (UI_Pressed(reel_signal) || UI_Dragging(reel_signal))) {
                        if (UI_Pressed(reel_signal) && app_state->play_shuttle > 0) {
                           app_state->play_scrub_resume = app_state->play_shuttle;
                           _FR_Shuttle(app_state, 0);
                        }
                        if (mouse_idx != reel_idx) {
                           app_state->play_reel_go = (U64)mouse_idx + 1;
                           app_state->play_reel_go_s = mouse_s;
                           app_state->play_reel_go_play = 0;
                        } else if (UI_Pressed(reel_signal) || fabs(mouse_s - app_state->play_scrub_s) > 0.5 / reel_per_s) {
                           VID_Scrub(video, mouse_s);
                           app_state->play_scrub_s = mouse_s;
                           app_state->play_to_end = 1;
                        }
                     }
                     if (UI_Released(reel_signal) && app_state->play_scrub_resume != 0) {
                        if (app_state->play_reel_go != 0) {
                           app_state->play_reel_go_play = app_state->play_scrub_resume;
                        } else {
                           _FR_Shuttle(app_state, app_state->play_scrub_resume);
                        }
                        app_state->play_scrub_resume = 0;
                     }
                  }

               }
            }

            if (trimmed) {
               app_state->play_to_end = 0;
               clip->best_s = Clamp(clip->start_s, clip->best_s, clip->end_s);
               if (app_state->play_pick != 0) {
                  PCK_SetRange(app_state->picks, app_state->play_pick - 1, clip->start_s, clip->end_s);
               }
            }
         } else {
            UI_SetNextPrefWidth(UI_Px(player_w, 1));
            UI_SetNextPrefHeight(UI_Px(rows_h, 1));
            UI_SetNextChildLayoutAxis(Axis2_Y);
            UI_SetNextColorTag(Str8Lit("player"));
            UI_Box* empty_player = UI_BuildBoxFromStringf(UI_BoxFlag_DrawBackground | UI_BoxFlag_Clip, "###player column");
            UI_Parent(empty_player) {
               UI_Spacer(UI_Px((F32)(S32)(rows_h * 0.5f - 12.0f * ui), 1));
               UI_SetNextPrefWidth(UI_Px(player_w, 1));
               UI_SetNextTextAlignment(UI_TextAlign_Center);
               UI_SetNextColorTag(Str8Lit("dim"));
               UI_Label(Str8Lit("A result clicked plays here."));
            }
         }
         // At the next frame's start: this frame still draws its picture.
         app_state->play_close = close_player;

         //- bgz: at the right, the picks' folders. A double click opens one in
         // the list's place. A folder, or all of them, is written as a
         // timeline for Resolve.
         UI_SetNextPrefWidth(UI_Px(pick_folders_w, 1));
         UI_SetNextPrefHeight(UI_Px(rows_h, 1));
         UI_SetNextChildLayoutAxis(Axis2_Y);
         UI_Box* folders_column = UI_BuildBoxFromStringf(UI_BoxFlag_Clip, "###pick folders column");
         UI_Parent(folders_column) {
            F32 title_h = (F32)(S32)(20.0f * ui);
            F32 folders_head_h = title_h + button_h + pad;
            UI_SetNextPrefWidth(UI_Px(pick_folders_w, 1));
            UI_SetNextPrefHeight(UI_Px(title_h, 1));
            UI_SetNextChildLayoutAxis(Axis2_X);
            UI_Box* title = UI_BuildBoxFromStringf(0, "###pick folders title");
            UI_Parent(title) UI_PrefHeight(UI_Pct(1, 1)) UI_FontSize(FR_UIFontSize((F32)(S32)(12.0f * ui))) {
               UI_Spacer(UI_Px(pad * 0.5f, 1));
               UI_SetNextPrefWidth(UI_TextDim(1, 1));
               UI_SetNextColorTag(Str8Lit("dim"));
               UI_Label(Str8Lit("PICKS   "));
               UI_SetNextPrefWidth(UI_Pct(1, 0));
               UI_SetNextColorTag(Str8Lit("dim"));
               UI_Label((picks->count == 0) ? Str8Lit("none yet: Pick on a row, or P while it plays")
                                            : PushStr8F(scratch.arena, "%llu clips, %S", (unsigned long long)picks->count,
                                                        _FR_Clock(scratch.arena, PCK_Seconds(picks))));
            }
            UI_SetNextPrefWidth(UI_Px(pick_folders_w, 1));
            UI_SetNextPrefHeight(UI_Px(button_h + pad, 1));
            UI_SetNextChildLayoutAxis(Axis2_X);
            UI_Box* folders_head = UI_BuildBoxFromStringf(0, "###pick folders head");
            UI_Parent(folders_head) {
               UI_Spacer(UI_Px(pad * 0.5f, 1));
               if (picks->count != 0) {
                  _fr_button_on = 1;
                  if (_FR_Button(Str8Lit("Export all"), (F32)(S32)(110.0f * ui), button_h, "###pick folders send")) {
                     send = -1;
                  }
               }
            }

            // The rows: each folder, and under an open one its picks.
            F32  tree_row_h = (F32)(S32)(26.0f * ui);
            F32  indent_w = (F32)(S32)(14.0f * ui);
            F32  icon_w = (F32)(S32)(22.0f * ui);
            S64* row_folder = PushArray(scratch.arena, S64, folder_count + picks->count + 1);
            S64* row_pick = PushArray(scratch.arena, S64, folder_count + picks->count + 1); // -1: the folder's own row
            B32* folder_is_open = PushArray(scratch.arena, B32, folder_count + 1);
            S64  tree_count = 0;
            for (U64 f = 0; f < folder_count; f += 1) {
               U64 hash = U64HashFromStr8(folders[f]);
               for (U64 o = 0; o < app_state->pick_tree_open_count; o += 1) {
                  folder_is_open[f] |= (app_state->pick_tree_open[o] == hash);
               }
               row_folder[tree_count] = (S64)f;
               row_pick[tree_count++] = -1;
               for (U64 i = 0; folder_is_open[f] && i < picks->count; i += 1) {
                  if (Str8Match(picks->v[i].query, folders[f], 0)) {
                     row_folder[tree_count] = (S64)f;
                     row_pick[tree_count++] = (S64)i;
                  }
               }
            }
            S64 toggle = -1; // a folder to open or close in the tree

            // The right click menu, built before the rows so a press on it is
            // its own and it is drawn over them.
            if (app_state->pick_menu_folder > (S64)folder_count || app_state->pick_menu_pick > (S64)picks->count) {
               app_state->pick_menu_folder = 0;
               app_state->pick_menu_pick = 0;
            }
            if (app_state->pick_menu_folder != 0 || app_state->pick_menu_pick != 0) {
               B32   on_folder = (app_state->pick_menu_folder != 0);
               char* names[] = {"Open", "Results", "Export Resolve timeline", "Remove"};
               U64   first = on_folder ? 0 : 3;
               F32   item_h = (F32)(S32)(26.0f * ui);
               F32   menu_w = Min((F32)(S32)(200.0f * ui), pick_folders_w);
               F32   menu_h = item_h * (F32)(ArrayCount(names) - first);
               F32   menu_x = Clamp(0.0f, app_state->pick_menu_at.x, Max(pick_folders_w - menu_w, 0.0f));
               F32   menu_y = Clamp(0.0f, app_state->pick_menu_at.y, Max(rows_h - menu_h, 0.0f));
               UI_SetNextRect(R2F32P(menu_x, menu_y, menu_x + menu_w, menu_y + menu_h));
               UI_SetNextChildLayoutAxis(Axis2_Y);
               UI_SetNextColorTag(Str8Lit("popup"));
               UI_Box* menu = UI_BuildBoxFromStringf(UI_BoxFlag_Floating | UI_BoxFlag_Clickable | UI_BoxFlag_DrawBackground |
                                                         UI_BoxFlag_DrawBorder,
                                                     "###pick menu");
               B32     chosen = 0;
               UI_Parent(menu) {
                  for (U64 n = first; n < ArrayCount(names); n += 1) {
                     UI_Box* item = UI_ListRow(item_h, 0, UI_BoxFlag_Clickable | UI_BoxFlag_DrawBackground, "###pick menu %llu",
                                               (unsigned long long)n);
                     UI_Parent(item) UI_PrefHeight(UI_Pct(1, 1)) {
                        UI_Spacer(UI_Px(8.0f * ui, 1));
                        UI_SetNextPrefWidth(UI_Pct(1, 0));
                        UI_Label(Str8CString(names[n]));
                     }
                     UI_Signal item_signal = UI_SignalFromBox(item);
                     if (UI_Hovering(item_signal)) {
                        item->background_color = UI_ThemeColor(Str8Lit("button hot"), UI_ColorSlot_Background);
                     }
                     if (UI_Clicked(item_signal)) {
                        chosen = 1;
                        S64 f = app_state->pick_menu_folder - 1;
                        if (!on_folder) {
                           remove = app_state->pick_menu_pick - 1;
                        } else if (n == 0) {
                           open_to = f;
                           toggle = folder_is_open[f] ? -1 : f;
                        } else if (n == 1) {
                           results_of = f;
                        } else if (n == 2) {
                           send = f;
                        } else {
                           remove_folder = f;
                        }
                     }
                  }
               }
               UI_SignalFromBox(menu);
               if (chosen || UI_MousePressedOutside(menu->rect)) {
                  app_state->pick_menu_folder = 0;
                  app_state->pick_menu_pick = 0;
               }
            }

            UI_ScrollRowsFrame rows_frame =
                UI_ScrollRowsBegin(&app_state->pick_folders_scroll, V2F32(pick_folders_w, Max(rows_h - folders_head_h, 0)), tree_count,
                                   tree_row_h, 0, 0, "###pick folders");
            S64 mouse_row = rows_frame.mouse_row;
            B32 on_row = (0 <= mouse_row && mouse_row < tree_count);

            // A click picks a row; a double click on one opens or closes a
            // folder - open, it is the list and the reel too - or plays a pick
            // in its folder. Clicks pair up, as in the editor's file tree: the
            // press after a double click starts a new pair.
            if (UI_Pressed(rows_frame.list_signal) && on_row) {
               B32 double_click = UI_DoubleClicked(rows_frame.list_signal) && app_state->pick_tree_last_press == mouse_row + 1;
               app_state->pick_tree_picked = mouse_row;
               app_state->pick_tree_last_press = double_click ? 0 : mouse_row + 1;
               if (double_click && row_pick[mouse_row] < 0) {
                  toggle = row_folder[mouse_row];
                  if (!folder_is_open[toggle]) {
                     open_to = toggle;
                  }
               } else if (double_click) {
                  play = row_pick[mouse_row];
                  if (!(picks_shown && open == row_folder[mouse_row])) {
                     open_to = row_folder[mouse_row];
                  }
               }
            }
            // A right click picks the row and opens its menu under it.
            if (UI_RightClicked(rows_frame.list_signal) && on_row) {
               app_state->pick_tree_picked = mouse_row;
               app_state->pick_menu_folder = (row_pick[mouse_row] < 0) ? row_folder[mouse_row] + 1 : 0;
               app_state->pick_menu_pick = (row_pick[mouse_row] < 0) ? 0 : row_pick[mouse_row] + 1;
               app_state->pick_menu_at = V2F32(UI_Mouse().x - folders_column->rect.x0, UI_Mouse().y - folders_column->rect.y0 + 4.0f);
            }
            app_state->pick_tree_picked = Clamp(0, app_state->pick_tree_picked, Max(0, tree_count - 1));
            UI_ScrollRowsEnd(&app_state->pick_folders_scroll, &rows_frame, app_state->pick_tree_picked, 0);

            UI_Parent(rows_frame.rows_box) UI_ColorTag(Str8Lit("row")) {
               for (S64 row = rows_frame.first_row; row < rows_frame.last_row; row += 1) {
                  S64     f = row_folder[row];
                  S64     pick_idx = row_pick[row];
                  B32     lit = (pick_idx < 0) ? (picks_shown && open == f) : (app_state->play_pick == (U64)(pick_idx + 1));
                  UI_Box* row_box = UI_ListRow(tree_row_h, row == app_state->pick_tree_picked, UI_BoxFlag_DrawBackground,
                                               "###pick tree %lld", row);
                  if (lit && row != app_state->pick_tree_picked) {
                     row_box->background_color = UI_ThemeColor(Str8Lit("row playing"), UI_ColorSlot_Background);
                  }
                  UI_Parent(row_box) UI_PrefHeight(UI_Pct(1, 1)) {
                     UI_Spacer(UI_Px(6.0f * ui + ((pick_idx < 0) ? 0 : indent_w), 1));
                     // A caret for a folder, a space as wide for a pick, so the
                     // names line up; then a folder, open or closed, or a file.
                     UI_Font(UI_IconFont()) UI_ColorTag(Str8Lit("dim")) {
                        UI_SetNextPrefWidth(UI_Px(indent_w, 1));
                        UI_Label((pick_idx >= 0)   ? Str8Lit("")
                                 : folder_is_open[f] ? UI_IconStringFromKind(UI_IconKind_DownCaret)
                                                     : UI_IconStringFromKind(UI_IconKind_RightCaret));
                        UI_SetNextPrefWidth(UI_Px(icon_w, 1));
                        UI_Label(UI_IconStringFromKind((pick_idx >= 0)     ? UI_IconKind_File
                                                       : folder_is_open[f] ? UI_IconKind_FolderOpen
                                                                           : UI_IconKind_FolderClosed));
                     }
                     if (pick_idx < 0) {
                        U64 count = 0;
                        for (U64 i = 0; i < picks->count; i += 1) {
                           count += Str8Match(picks->v[i].query, folders[f], 0) ? 1 : 0;
                        }
                        UI_SetNextPrefWidth(UI_Pct(1, 0));
                        UI_SetNextColorTag(Str8Lit("video"));
                        UI_Label((folders[f].size != 0) ? folders[f] : Str8Lit("(no search)"));
                        UI_SetNextPrefWidth(UI_TextDim(1, 1));
                        UI_SetNextColorTag(Str8Lit("dim"));
                        UI_Label(PushStr8F(scratch.arena, "%llu", (unsigned long long)count));
                     } else {
                        // Not sent yet: brighter than one that has been.
                        PCK_Pick* pick = &picks->v[pick_idx];
                        UI_SetNextPrefWidth(UI_Pct(1, 0));
                        UI_SetNextColorTag(pick->sent ? Str8Lit("dim") : Str8Lit(""));
                        UI_Label(Str8SkipLastSlash(pick->path));
                        UI_SetNextPrefWidth(UI_TextDim(1, 1));
                        UI_SetNextColorTag(Str8Lit("dim"));
                        UI_Label(_FR_Clock(scratch.arena, pick->start_s));
                     }
                     UI_Spacer(UI_Px(6.0f * ui, 1));
                  }
               }
            }
            if (toggle >= 0) {
               U64 hash = U64HashFromStr8(folders[toggle]);
               if (folder_is_open[toggle]) {
                  for (U64 o = 0; o < app_state->pick_tree_open_count; o += 1) {
                     if (app_state->pick_tree_open[o] == hash) {
                        app_state->pick_tree_open[o--] = app_state->pick_tree_open[--app_state->pick_tree_open_count];
                     }
                  }
               } else if (app_state->pick_tree_open_count < ArrayCount(app_state->pick_tree_open)) {
                  app_state->pick_tree_open[app_state->pick_tree_open_count++] = hash;
               }
            }
         }
      }

      //- bgz: what was done to the picks, after both of their lists
      if (back) {
         app_state->picks_open = 0;
         app_state->picks_folder_open = 0;
         MemoryZeroStruct(&app_state->picks_scroll);
      }
      // A folder's search in the bar again, and its hits in the list,
      // its picks among them.
      if (results_of >= 0) {
         String8 name = PushStr8Copy(scratch.arena, folders[results_of]);
         app_state->query_cursor = 0;
         app_state->query_mark = app_state->query_size;
         _FR_QueryReplace(app_state, name);
         app_state->picks_open = 0;
         app_state->folders_open = 0;
         app_state->results_query = Str8Zero();
         app_state->results_from_file = 1;
      }
      if (open_to >= 0) {
         String8 name = folders[open_to];
         app_state->picks_folder_size = Min(name.size, sizeof(app_state->picks_folder));
         MemoryCopy(app_state->picks_folder, name.str, app_state->picks_folder_size);
         app_state->picks_folder_open = 1;
         app_state->picks_open = 1;
         app_state->folders_open = 0;
         MemoryZeroStruct(&app_state->picks_scroll);
         // Its first pick in the player, stopped, with the folder as the reel -
         // unless a pick of it is to be played.
         _FR_Reel* reel = _FR_ReelGet(app_state, scratch.arena);
         if (reel->count != 0 && play < 0) {
            _FR_ReelOpen(app_state, 0, reel->v[0].start_s, 0);
            app_state->play_auto = (app_state->play_video != 0);
         }
      }
      if (play >= 0) {
         PCK_Pick* pick = &picks->v[play];
         SRCH_Hit  clip = {0};
         clip.start_s = pick->start_s;
         clip.end_s = pick->end_s;
         clip.best_s = pick->best_s;
         _FR_PlayClip(app_state, pick->path, &clip, play);
      }
      if (move >= 0) {
         PCK_Move(picks, (U64)move, move_by);
      }
      if (remove >= 0) {
         PCK_Remove(picks, (U64)remove);
      }
      // A folder cleared, or removed: all its picks taken out.
      String8 emptied = clear ? folder : (remove_folder >= 0) ? folders[remove_folder] : Str8Lit("");
      if (clear || remove_folder >= 0) {
         emptied = PushStr8Copy(scratch.arena, emptied);
         for (U64 i = picks->count; i > 0; i -= 1) {
            if (Str8Match(picks->v[i - 1].query, emptied, 0)) {
               PCK_Remove(picks, i - 1);
            }
         }
      }
      // The clip that is open may be another of the picks now, or none.
      if ((move >= 0 || remove >= 0 || clear || remove_folder >= 0) && app_state->play_video != 0) {
         app_state->play_pick = (U64)(PCK_Find(picks, app_state->play_path, app_state->play_hit.start_s,
                                               app_state->play_hit.end_s) + 1);
      }
      // The picks not sent yet, of a folder or of all, written as a timeline
      // file to import into Resolve and paste onto the end of the one
      // there. Each such file is numbered: the picks in it are marked with
      // its number. With Shift, all of them, as the first timeline again,
      // unnumbered. Windows' window for where to save it: the frame waits
      // here until it is answered.
      if (send >= -1) {
         B32        again = (Core_WM_GetModifiers() & WM_Modifier_Shift) != 0;
         PCK_Picks* sent = PushArray(scratch.arena, PCK_Picks, 1);
         U64*       sent_idx = PushArray(scratch.arena, U64, picks->count + 1);
         U32        batch = 1;
         for (U64 i = 0; i < picks->count; i += 1) {
            if (send < 0 || Str8Match(picks->v[i].query, folders[send], 0)) {
               batch = Max(batch, picks->v[i].sent + 1);
               if (again || picks->v[i].sent == 0) {
                  sent_idx[sent->count] = i;
                  sent->v[sent->count++] = picks->v[i];
               }
            }
         }
         String8 name = Str8Lit("videosearch picks");
         if (send >= 0 && folders[send].size != 0) {
            name = PushStr8Copy(scratch.arena, folders[send]);
            for (U64 c = 0; c < name.size; c += 1) {
               if (CharIsAlpha(name.str[c]) == 0 && CharIsDigit(name.str[c], 10) == 0 && name.str[c] != '-' && name.str[c] != '_') {
                  name.str[c] = ' ';
               }
            }
         }
         if (again) {
            batch = 1;
         } else if (batch > 1) {
            name = PushStr8F(scratch.arena, "%S %u", name, batch);
         }
         if (sent->count == 0) {
            FR_Notice(app_state, Str8Lit("Nothing new to send: all of these have been. Shift and the button sends them all again."));
         } else {
            String8 path = PICK_SaveFile(scratch.arena, Str8Lit("Save the new picks as a timeline"), name,
                                         Str8Lit("Final Cut Pro XML, for Resolve"), Str8Lit("fcpxml"));
            if (path.size != 0) {
               PCK_Exported made = PCK_Export(sent, path);
               if (made.written) {
                  for (U64 i = 0; i < sent->count; i += 1) {
                     PCK_SetSent(picks, sent_idx[i], batch);
                  }
               }
               FR_Notice(app_state, !made.written
                                        ? Str8Lit("The timeline could not be written: the log says why.")
                                        : PushStr8F(scratch.arena,
                                                    "%llu clips written%s. In Resolve: File, Import, Timeline; then copy its clips "
                                                    "onto the end of yours.",
                                                    (unsigned long long)(made.clips),
                                                    (made.left_out != 0) ? " (some videos could not be read and are left out)" : ""));
            }
         }
      }

      //- bgz: the foot: what can be done
      _FR_BuildBar(R2F32P(0, 0, window_dim.x, bar_h), pad, Str8Lit("dim"),
                   (app_state->play_video != 0 && app_state->search_focused)
                       ? Str8Lit("Type to search again. Esc gives the keys back to the player.")
                   : (app_state->play_video != 0)
                       ? Str8Lit("Click another row to play it. Drag the clip's ends, or I and O, to trim. Double click the picture: "
                                 "10 s. Space, J K L play. , and . a frame. P picks. Esc closes.")
                       : folders_shown
                             ? Str8Lit("Add a folder to search its videos, or Remove one. Results or Esc goes back.")
                             : picks_shown
                                   ? Str8Lit("Click a pick to play it, where I and O change its start and end. Export Resolve timeline writes "
                                             "them as a timeline. Back, Results or Esc goes back.")
                                   : Str8Lit("Type to search. Click a hit to play it, Pick to keep it for the timeline. Esc empties "
                                             "the search."),
                   "foot");
   }

   ScratchEnd(scratch);
}

////////////////////////////////
//~ bgz: the frame

// The font cache's turn of the frame, before any text is measured or drawn.
internal void
_FR_BeginText(App_State* app_state, Vec2F32 window_dim) {
   // Text is drawn at sizes that follow the window's (FR_UIScale), and the font
   // cache keeps every glyph of every size it has drawn, in textures. Left
   // alone, dragging the window's edge would fill it with sizes never used
   // again. So a new window size empties it: what this frame draws is put
   // back in as it is drawn.
   if (window_dim.x != app_state->text_window_dim.x || window_dim.y != app_state->text_window_dim.y) {
      app_state->text_window_dim = window_dim;
      Core_FNT_Reset();
   }

   // Lets go of the last frame's measured strings.
   Core_FNT_Frame();
}

internal void
FrameWork(App_State* app_state) {
   // What is logged this frame is gathered, and written at the frame's end.
   LogSelect(app_state->log);
   LogScopeBegin();

   Vec2F32 window_dim = Dim2F32(Core_WM_ClientRectFromWindow(app_state->window));

   _FR_BeginText(app_state, window_dim);
   _FR_Input(app_state);
   _FR_UpdatePlaying(app_state);
   THM_Update(app_state->thumbs);
   IDX_Update(app_state->indexer, app_state->library);
   SRCH_Update(app_state->search, app_state->library, app_state->indexer);
   _FR_UpdateResults(app_state);

   // The UI tree, built after the input. UI_EndBuild lays it out; it is
   // drawn below.
   {
      UI_EventList ui_events = _FR_UIEventsFromEvents(app_state);
      _FR_BeginUI(app_state, &ui_events, window_dim);

      // What is shown is text as it is - names, paths - never a box's key:
      // the UI would show only what is before a ##.
      UI_FlagsAdd(UI_BoxFlag_DisableIDString) {
         _FR_BuildScreen(app_state, window_dim);
      }

      UI_EndBuild();
   }

   // The jog let go of, or gone with the player: the cursor back.
   if (!app_state->play_jog_held) {
      Core_WM_SetCursorHidden(0);
   }
   app_state->play_jog_held = 0;

   // A pick from the results just made: they are saved as they are now.
   {
      U64 picks = _FR_PicksOf(app_state, app_state->results_query);
      if (picks > app_state->results_picks && app_state->results.count != 0 && !app_state->results.by_name) {
         Temp scratch = ScratchBegin(0, 0);
         SRCH_SaveResults(&app_state->results, app_state->library, app_state->results_query,
                          _FR_ResultsFile(scratch.arena, app_state->results_query));
         ScratchEnd(scratch);
      }
      app_state->results_picks = picks;
   }

   // After all that can edit: a step to undo if anything is not as it was.
   {
      B32       has_player = (app_state->play_video != 0);
      SRCH_Hit* clip = &app_state->play_hit;
      UND_Track(app_state->undo, app_state->picks, has_player ? app_state->play_path : Str8Lit(""), has_player ? clip->start_s : 0,
                has_player ? clip->end_s : 0, has_player ? clip->best_s : 0, app_state->play_trim_drag || app_state->play_select_drag);
   }

   Core_D_BeginFrame();
   D_Bucket* bucket = Core_D_BucketMake();
   Core_D_BucketScope(bucket) {
      _FR_DrawUITree(app_state);
   }
   Core_D_SubmitBucket(app_state->window, app_state->window_eqp, bucket);

   FR_WriteLogs(app_state, LogScopeEnd(app_state->frame_arena));
}
