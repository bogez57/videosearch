////////////////////////////////
//~ bgz: app state
//
// Everything the program knows, in one struct. There is one, made in
// _EntryPoint (main.c).

#ifndef APP_STATE_H
#define APP_STATE_H

// The longest search that can be typed, in bytes.
#define APP_QUERY_CAP 256

typedef struct App_State App_State;
struct App_State {
   WM_Window    window;
   R_Handle     window_eqp;
   Arena*       frame_arena; // cleared at the end of every frame
   WM_EventList events;      // this frame's, on frame_arena
   B32          quit;
   B32          use_gpu; // --cpu was not given: the indexer, the models and the player use the graphics card

   // Text. A change in the window's size changes every size text is drawn
   // at, and the font cache is emptied of the old ones - see _FR_BeginText
   // (frame.c).
   TXT_Fonts fonts;
   Vec2F32   text_window_dim; // the window's size when the font cache was last emptied

   // The UI layer (src\ui): its box cache, hot and active boxes, and so on,
   // made once at the start. A UI tree is built inside FrameWork every frame,
   // between _FR_BeginUI and UI_EndBuild (frame.c).
   UI_State* ui_state;
   FNT_Tag   ui_icon_font;     // raddebugger's icon font, data\fonts\Icons.ttf. The zero tag without it: no icons
   U64       ui_last_frame_us; // when the last UI build began, for its animations. 0: none yet

   // What is logged (LogInfoF, LogUserErrorF) is gathered a frame at a time
   // and written to local\logs\videosearch_log.txt beside the program, and
   // to the console (FR_WriteLogs).
   Log* log;
   File log_file;
   U64  log_file_off; // how much has been written to it

   // The folders of videos, and the videos in them (src\library).
   LIB_Library* library;

   // CLIP, run by the indexer on frames and by the search on what is typed
   // (src\embed). 0 if it could not be opened.
   EMB_Model* model;

   // Runs the videos' frames through the model on a thread of its own
   // (src\indexer).
   IDX_Indexer* indexer;

   // The frames indexed so far, and the search through them (src\search).
   SRCH_Search* search;

   // The Folders panel is up, in the list's place. It is also up whenever
   // there are no folders, whatever this says.
   B32 folders_open;

   // The clips picked out of the hits (src\picks), in folders, one a search:
   // the folders in a column of their own at the right, and the one open
   // (picks_open) in the list's place when the Folders panel is not.
   PCK_Picks*    picks;
   UND_Undo*     undo; // what was edited, to step back through (src\undo)
   B32           picks_open;
   UI_ScrollRows picks_scroll;
   UI_ScrollRows pick_folders_scroll;
   // How wide the list and the pick tree are, as parts of the window's
   // width, from dragging the edges between the columns. 0: as they start.
   F32 list_part;
   F32 tree_part;
   F32 bar_extra; // how much taller the player's bar is than it starts, from dragging its top edge
   // The list scrolls to the open clip's row, once: set when another clip is
   // chosen on the player's lines.
   B32 list_show_open;
   // The tree of pick folders at the right: which folders are open in it (by
   // their name's hash), the row picked, the last press (row + 1, for double
   // clicks), and the right click menu, on a folder or a pick (+ 1).
   U64     pick_tree_open[64];
   U64     pick_tree_open_count;
   S64     pick_tree_picked;
   S64     pick_tree_last_press;
   S64     pick_menu_folder;
   S64     pick_menu_pick;
   Vec2F32 pick_menu_at; // in the column
   B32           picks_folder_open; // a folder of them is shown, its name picks_folder: a search's picks are one
   U8            picks_folder[APP_QUERY_CAP];
   U64           picks_folder_size;

   // The search bar: what is typed, as UTF-8.
   U8  query[APP_QUERY_CAP];
   U64 query_size;
   U64 query_cursor; // where what is typed goes, in bytes
   U64 query_mark;   // the other end of what is selected: the cursor's place when nothing is
   U64 query_hash;       // of what was typed as of the last frame
   U64 query_changed_us; // when it last became something else

   // The search bar is where the user is: it was clicked or typed into last,
   // and shows a blinking caret. Typing goes to it either way. caret_us is
   // when the caret last started a blink, so it is on just after a key.
   B32 search_focused;
   U64 search_caret_us;

   // What the list shows: the search's hits, for the query they were found
   // for. Searched again when the query or the library changes (FrameWork).
   Arena*        results_arena;
   String8       results_query;       // on results_arena
   U64           results_library_gen; // the library's generation they were found in
   U64           results_search_gen;  // the search's
   SRCH_Results  results;
   UI_ScrollRows results_scroll;
   // A pick made from the results saves them (SRCH_SaveResults), for its
   // folder's Results to bring back as they were: results_from_file asks
   // the next new query's results from there, and results_kept says they
   // are, so they are not searched again until Enter or another query.
   // results_picks: how many picks the query had when they were last saved.
   B32           results_from_file;
   B32           results_kept;
   U64           results_picks;

   // The rows' pictures (src\thumbs).
   THM_Thumbs* thumbs;

   // The clip being played, in place of the list: a hit that was clicked.
   // 0: none. play_hit is a copy - the results can be searched again under
   // it - and play_name and play_path are on play_arena. play_to_end: the
   // clip's end stops it, once; played again or sought, it goes on past it.
   VID_Video* play_video;
   // Videos played before, stopped and kept open, the last first: going
   // back to one has no file to open and no first seek into it to wait for.
   VID_Video* play_parked[4];
   Arena*     play_arena;
   SRCH_Hit   play_hit;
   String8    play_name;
   String8    play_path;
   B32        play_to_end;
   U64        play_pick; // which of the picks it is, plus one. 0: a hit that is not one
   F64        play_fps;  // the video's frames a second, for stepping a frame and the time shown. 25 if the file does not say
   F64        play_last_s; // where it was as of the last frame, for seeing it play past the clip's end
   B32        play_loop;   // the clip plays over and over: at its end it starts again. For every clip, until turned off
   F64        play_shuttle; // J K L: 0 stopped, 1 playing, 2, 4, 8 that many times as fast; -1 to -8 backwards
   U64        play_back_us; // backwards, when it last went back
   U64        play_skip_us;  // when a double click on the picture last skipped
   B32        play_skip_eat; // that double click's second click is not a pause
   SRCH_Hit   play_from;      // the clip as it was when opened, untrimmed: which row it is
   F64        play_view0_s;   // what the video's line under the picture shows, from and to
   F64        play_view1_s;
   F64        play_zoom;      // how many times closer than the whole video that is: the mouse's wheel. 1, or 0: all of it
   F64        play_zoom_to;   // what play_zoom is on its way to, a part of the way each frame
   F64        play_zoom_at_s; // the time that stays where it is on the line meanwhile, and how far along the line that is, 0 to 1
   F64        play_zoom_frac;
   B32        play_pan_drag;  // the line's overview is being dragged: what the line shows goes with the mouse
   B32        play_select_drag; // with Shift, a drag on the line is marking another section, from play_select_s
   F64        play_select_s;
   F64        play_scrub_s;   // where a drag on one of the player's lines last sought to
   Vec2F32    play_jog_from;   // the jog: where on screen the mouse pressed it (the hidden cursor is held there), how far it has moved since,
   F32        play_jog_px;     // where it has gone to, and how many frames the drag has made
   B32        play_jog_held;   // dragged this frame: the cursor stays hidden
   F64        play_jog_s;
   S64        play_jog_frames;
   F64        play_scrub_resume; // the shuttle that drag stopped, taken up again when the mouse lets go. 0: none
   B32        play_close;     // the player's Close was clicked: closed at the next frame's start
   B32        play_trim_drag; // one of the clip's ends is being dragged: the close-up stays as it is
   // The reel: the search's first hits that are clips, back to back on a
   // line of their own in the player (_FR_ReelIdx).
   B32        play_reel;        // at a hit's end, on to the next of them
   B32        play_auto;        // the clip was opened by a search, not picked: the next search opens its own
   U64        play_reel_go;     // a hit of the reel to open at the next frame's start: which of the results, plus one. 0: none
   F64        play_reel_go_s;   // and where in its video
   F64        play_reel_go_play; // and the shuttle to play it at. 0: stopped
   U64        pick_all_key;      // the picks and hits all_picked was looked for in
   B32        all_picked;        // every hit is a pick: "Pick all" is "Unpick all"
   F32        reel_zoom;         // how many times wider than its line the reel is: the wheel. 1, or 0: all of it
   F32        reel_scroll_x;     // how much of it is off to the left, zoomed in
   B32        reel_drag;         // the mouse is held on it: past an end, it goes by
   F32        reel_drag_x0;      // where it is on the screen, for that
   S64        reel_follow_idx;   // the clip it was on: another one is scrolled to
   U64        play_result_go;   // or one of the results, plus one, off the reel's page: into the page before or after

   // A line of text shown for a few seconds: a folder added, a folder
   // refused. FR_Notice copies it into notice_text.
   String8 notice;
   U8      notice_text[512];
   U64     notice_us; // when it was set
};

#endif // APP_STATE_H
