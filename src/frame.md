# frame

One frame's work: this frame's input, searching again when needed, and the
screen - the search bar, the status line, the list of hits or the clip being
played, and the foot - built with the UI layer and drawn. `frame.h` has what `main.c` calls.

## State

All in `App_State` (app_state.h): the query (`query`, `query_size`), the
results and what they were found for (`results_arena`, `results_query`,
`results_library_gen`, `results`, `results_scroll`), the clip being played
(`play_video`, `play_hit`, `play_name`, `play_path`, `play_to_end`,
`play_pick`), the picks, the folder of them open and the column of
their folders (`picks`, `picks_open`, `picks_scroll`,
`pick_folders_scroll`), the notice, the log, and the UI layer's state.

## Functions

- `FrameWork`: the frame. `_FR_Input` (typing, Backspace, Esc, a folder
  dropped, the window closed), `_FR_UpdateResults` (calls `SRCH_Run` when the
  query, the library's generation or the search's changed, and logs each
  search by the frames with its best three hits), then the UI build
  (`_FR_BuildScreen`) and its drawing (`_FR_DrawUITree`).
- The rows: each hit with a thumbnail of its best frame (`THM_Get`), its
  name, its stretch, how well it matched as 1 to 100 (the hit's score
  times 100; "sound match" when it was found by its sound, "picture and
  sound match" when by both), its folder. A click plays it.
- The player's bar, top to bottom, as Resolve has it: a title, "SOURCE
  VIDEO" with the video's name and how long all of it is
  (`###source title`), over the whole video as one line (`###trim`: the clip with its two ends to drag, the picks, the
  other hits, where it is), the buttons, and at the bottom the reel, under its own title
  ("SEARCH REEL" or "PICKS REEL", how many clips and how long, `###reel title`). The
  close-up line of the clip is gone: what is said of it below is of this
  one line. It shows the whole video, or less of it closer: the mouse's
  wheel over it (`play_zoom`, gone to a quarter of the way a frame towards
  `play_zoom_to`, twice as close a turn, a quarter closer with Shift), about where the mouse is,
  following the video as it plays out of what is shown. Under the line
  is all of the video in little with the part shown lit and where it is
  (`###over_view`); a drag there moves what the line shows
  (`play_pan_drag`), and at its two ends, always, from when to when the
  line shows and how many times closer (`###over_times`). With Shift a
  press and a drag on the line mark another section of the video, from
  the press to the mouse (`play_select_drag`); a click alone, five
  seconds. A section marked so, or with N or the +, is in the picks at
  once (`_FR_PickSection`).
- The jog (`###jog`), beside the 10 second buttons, as Resolve's: a
  little ball between < and >. A press on any of it stops the video, and
  a drag sideways from there goes a frame for every 5 pixels
  (`play_jog_px`, `play_jog_frames`): one frame on is `VID_StepFrame`,
  any other step an exact `VID_Seek` - not `VID_Scrub`, whose keyframe,
  shown first, flashed back between the frames. Where it has gone to (`play_jog_s`) moves by each new
  frame at the rate of the video open then, so going on into a clip of
  another rate does not move what came before. While it is held the cursor is hidden and put
  back each frame where it was pressed (`Core_WM_SetCursorHidden`,
  `Core_WM_SetMouseOnScreen`), so the drag never meets the screen's edge;
  `FR_Frame` shows it again once no jog was dragged that frame. On the reel (`play_reel`) its times are the
  reel's, so it goes on from one hit into the next, as a drag on the
  reel's line does (`play_reel_go`).
- The volume: the speaker button mutes, and a slider beside it
  (`###volume slider`) is pressed, dragged or turned with the wheel.
- Undo: Ctrl+Z steps back through what was edited (a pick added, taken
  out, moved, all cleared; a clip's ends dragged or set with I and O; a
  section marked), Ctrl+Y or Ctrl+Shift+Z on again (`_FR_Undo`, the
  undo layer). `FR_Frame` shows the undo layer what there is after the
  UI is built (`UND_Track`), a drag held back until it is over; what
  opens another clip or closes the player sets `undo->moved_on`, so that
  is no step.
- The reel: clips back to back (`_FR_ReelGet`, made again where it is
  wanted; `_FR_ReelIdx`, `_FR_ReelOpen`). With a pick folder open in the
  list, its picks that have two ends, in their order (up to
  `_FR_REEL_CAP`; the open one told by `play_pick`, so trimming it keeps
  it); else a page of `_FR_REEL_HITS` (50) of the search's hits that are
  clips: the page the open clip is among, by the hit it was opened from,
  or the first. The reel's title says which hits ("hits 51 to 100 of
  230") and has "< 50 before" and "50 after >" to open the last clip of
  the page before or the first of the page after; played into the
  page's end, or Page Down and Page Up past either end, it goes on into
  the next page (`_FR_OpenResult`, at the next frame's start by
  `play_result_go`). Each of the reel's clips is drawn with its best
  moment's picture inside its colour (`THM_Get`, cut to the block's
  shape: in a narrow block a strip of its middle); the reel is 40
  pixels high to start with, taller as the bar is. A
  double click on a pick folder opens its first pick, stopped. A new
  search opens its first hit, stopped, with what is typed still going to the
  search bar (`play_auto`: until a row is clicked, the next search opens
  its own). In the player's bar, above the close-up, `###reel` has each
  hit as wide as it is long, the open one lit, and where it is; a press
  or a drag goes there, another hit being opened at the next frame's
  start (`play_reel_go`). At a hit's end it plays on into the next
  (`play_reel`, the button beside loop); Page Down and Page Up go a hit
  on or back. The wheel over the reel zooms it, twice as close a turn (a
  quarter with Shift), the time under the mouse staying there, down to
  two seconds across, the zoom in the title (`reel_zoom`); zoomed, the
  part off to the left is `reel_scroll_x`, a sideways wheel goes along,
  a drag past either end of it moves it that way (`reel_drag`), and it
  keeps where it is now in sight while it plays or when another clip is
  opened (`reel_follow_idx`), not while the mouse is held. Clips out of
  sight are not built.
- Several sections of one video: N, or the + beside Pick, makes the
  clip a new section from where the video is (`_FR_NewSection`: no longer
  the pick it was, which stays), a pick of its own at once. The
  video's other picks are green on both lines (`timeline_pick`), and a
  press on one on the whole-video line makes it the clip, as a press on
  one of the search's other clips there does (`timeline_other`). Then,
  and when the reel opens another clip, the list scrolls to the clip's
  row once (`list_show_open`: its pick in a pick folder, else the hit it
  is or overlaps), and that row is lit (a hit is lit when it is the one
  opened or overlaps the clip).
- Playing: `_FR_PlayClip` opens a hit's or a pick's video with the player
  (`src/video`) at the right of the list (`###content`: the list's
  column, then `###player column`, which is there, empty, with nothing
  open too, then `###pick folders column`; 27, 55 and 18 hundredths
  of the width to start with. The two edges between them (`###column
  edge`, built first, so they take the press and are drawn on top) are
  dragged to make the list or the tree wider or narrower, as the
  editor's panels are (`list_part`, `tree_part`; not kept between runs),
  and a double click puts one back; none is narrower than 220, 360 and
  150 pixels by the UI's scale), from the clip's
  start. A click on another row plays that one there, and a row of the
  video that is open already only seeks in it. The close-up of the clip
  keeps what it shows after an end is dragged, so the end stays where it
  was let go, and is fitted to the clip again only for a new clip, an end
  near its edge or a clip small in it. A drag on either of the
  player's lines stops it while the mouse is down and takes it up again
  at the release (`play_scrub_resume`); the row whose clip
  is open is lit (`play_from`, `play_pick`). `_FR_UpdatePlaying` stops it
  at the clip's end, once (`play_to_end`), or starts it again while
  `play_loop` is on; `_FR_StopPlaying` stops the video and keeps it
  open among the last four (`play_parked`, closed when a fifth comes or
  the program ends), and `_FR_PlayClip` takes one back from there
  (`VID_Path`) rather than opening its file again: going from one video
  to another and back on the reel waits for no opening and no first seek.
- The player's column, from the top: the picture (a click pauses and
  plays; a double click on its left half goes back 10 seconds, on its
  right half on 10, each click more another 10: `play_skip_us`,
  `play_skip_eat`); the clip close up (`###trim`: the clip with as much
  again on either side, `play_view0_s` to `play_view1_s`, its ends
  handles that are dragged to make it longer or shorter, the picture
  going with them, and a press elsewhere on it seeks; what it shows stays
  while an end is dragged, `play_trim_drag`); the whole video as a line
  (`###timeline`: the clip, the search's other clips in the same video,
  where it is now, a press or a drag seeks); and the buttons
  (`###player_controls`), with the icon font's pictures: play or pause,
  10 seconds back and on, the time, how fast, loop, the jog, the volume
  (the speaker mutes, a slider beside it), Pick (the clip as it is now,
  trimmed) and close (`play_close`: at the next frame's start, since this
  frame still draws the picture). The two lines and the buttons are on a
  bar of their own colour (`###player bar`). `_fr_button_on` makes the
  next `_FR_Button` lit, `_fr_button_icon` gives it a picture.
- The search bar's text (`query`, `query_cursor`, `query_mark`: bytes,
  never inside a character): typing goes in at the cursor, in place of
  what is selected (`_FR_QueryReplace`); Left, Right, Home and End move
  it, with Shift selecting and Ctrl a word at a time (`_FR_QueryStep`);
  Backspace and Delete, with Ctrl a word; Ctrl+A, Ctrl+C, Ctrl+X, Ctrl+V
  (`Core_WM_GetClipboardText`, on one line). The mouse: a press puts the
  cursor at the nearest place between two characters, with Shift
  selecting to there, a drag selects, a double click selects the word.
  The caret blinks while the bar is where the user is (`search_focused`:
  set by a click on it or by typing, and from the start; cleared by
  playing a clip, a click on the picture, or a tab). Typing goes to it
  either way while no clip is open. Text longer than the bar is not
  scrolled.
- The tabs beside the search bar: Results and Folders, the one the list
  is in lit (neither while a pick folder is open there); a click on
  another goes there (Folders closes the player), so does Esc back to
  Results.
- The player's keys, while a clip is open: Space pauses and plays; J K L
  shuttle (`_FR_Shuttle`, `play_shuttle`): L plays and again twice as
  fast up to 8 (`VID_SetSpeed`, not heard above 1), J the same backwards
  (paused, a seek back every tenth of a second), K stops; comma and
  period, or J and L with K held, step a frame (`play_fps`, from
  `VID_FramesPerSecond`; one frame on is `VID_StepFrame`, no seek); Left and Right go 5 seconds, with Shift 1;
  Home and End go to the clip's ends; Ctrl+/ loops; Up and Down are the
  volume (`AUD_SetVolume`) and M mutes, everything; I and O make the clip
  start or end where the video is, and P puts it among the picks; a clip
  that is a pick is changed there too; Esc closes the player. The status
  line has where it is to the frame (`_FR_Timecode`). Backspace edits the
  search all the same, and a click on the search bar gives it the typing
  until Esc: the player stays open while the search is changed.
- The picks (`src/picks`): each hit's row has a small pin button (lit,
  with a tick, once picked; the row's text is clipped short of it), which puts it
  among them or takes it out again; it is lit as picked too when a pick
  of the same video overlaps the hit (trimmed, or a section in it).
  They are in folders: a search's picks are one folder, named what was
  searched (the pick's `query`). The folders are always in the column at
  the right of the player, as a tree like the editor's file tree:
  "PICKS" and how many in all, "Export all", then a row a folder (a
  caret, a folder icon, its name, how many) and, under an open one, a row
  a pick (a file icon, the video's name, where it starts; dimmer once
  sent). A click picks a row (`pick_tree_picked`); a double click opens
  or closes a folder (`pick_tree_open`, by the name's hash), and opened it
  is shown in the list's place too, or plays a pick in its folder.
  Clicks pair up (`pick_tree_last_press`). A right click opens a menu at
  the mouse (`pick_menu_folder`, `pick_menu_pick`, `pick_menu_at`; built
  before the rows, so it takes its own presses, and closed by a choice or
  a press anywhere else, `UI_MousePressedOutside`): on a folder Open,
  Results (its search in the bar again, and its hits as they were when
  it was picked from), Export Resolve timeline and Remove (all its
  picks); on a pick Remove. A folder shown in the list's place
  (`picks_open`, `picks_folder_open`, `picks_folder`; its row lit) has
  its name and size over "< Back" (to the hits), "Results", "Export" and
  Clear, then its picks in their order, each with the video's name over
  where it is, Up, Down (among the folder's; not while a clip is open)
  and Remove, a click playing one. What is done to them is done after
  both lists are built.
- What the list shows is told by a title over it: the hits under a blue
  one ("SEARCH RESULTS", or "RESULTS, AS PICKED FROM" when they are kept
  ones, the query and how many), a pick folder under a green one ("PICK
  FOLDER", its name and size) on a greener background of its own
  (`picks panel`, `picks title`, `results title`). The hits' title has
  "Pick all": every hit not picked yet goes into the search's folder, in
  the hits' order, as far as `PCK_CAP` allows, written at once
  (`PCK_Set`), one step for Ctrl+Z. Once every hit is a pick it is
  "Unpick all", which takes those picks out (`all_picked`, looked for
  again only when the query, the hits' count or the picks' count change:
  `pick_all_key`).
- The edge between the player's picture and its bar (`###bar edge`) is
  dragged up to make the bar taller (`bar_extra`; a double click puts it
  back; the picture keeps at least 80 pixels): the room goes to the
  whole-video line and the reel, half each when there is a reel, and
  their clips are drawn taller with it.
- However wide the columns, every row fits: a hit's or a pick's
  name is over its times, both cut short to fit. Under 760 pixels (by the
  UI's scale) the player's buttons leave out the video's length and the
  volume's slider.
- Export writes the folder's picks not sent yet (with Shift, all of them)
  as a timeline file (`PCK_Export`), named for the search and numbered
  from the second on ("laughing 2"), where Windows' save window
  (`PICK_SaveFile`) says, and marks them with that number (`PCK_SetSent`,
  "sent in 2" on their rows). With Shift it is the whole folder again,
  unnumbered, and every pick is marked 1: the next is 2. "Export all" is
  the same for every folder at once. In Resolve the file is imported
  (File, Import, Timeline) and its clips copied onto the end of the
  timeline there.
- Results kept: a pick made from the results (a query's picks more than
  there were, `results_picks`, looked at after the UI) saves them,
  `SRCH_SaveResults`, to `bin\local\results\` (`_FR_ResultsFile`: the
  query's hash). A folder's "Results" sets `results_from_file`, so the
  query's results are loaded from there (`results_kept`) and not
  searched; they stay until another query or Enter, which searches
  afresh. A video the library no longer has is left out of them, and
  with no file it is searched.
- The Folders panel, in the list's place when `folders_open` is set (the
  Folders button beside the search bar) or there are no folders: each
  folder with how many videos it has and a Remove button, and "Add a
  folder...", which asks with Windows' folder window (`PICK_Folder`), and
  "Re-index everything" (`IDX_Reindex`, `SRCH_Forget`). Esc,
  the button again, or typing closes it. `_FR_Button` is its buttons.
- `FR_AddFolder`, `FR_RemoveFolder`, `FR_LoadFolders`: the library's
  folders, kept a line each in `bin\local\folders.txt`.
- The log: `FR_OpenLogFile`, `FR_WriteLogs`, to
  `bin\local\logs\videosearch_log.txt` and the console.
- `FR_Notice`, `FR_CurrentNotice`, `FR_WholePath`, `FR_LocalFolder`,
  `FR_UIScale`, `FR_UIFontSize`.
- `_FR_UIEventsFromEvents`, `_FR_BeginUI`, `_FR_DrawUITree`: the UI layer's
  frame, as the slideshow's frame.c has them, with this program's colours.

## Not done yet

- A drag on either of the player's lines, or of one of the clip's ends,
  seeks with `VID_Scrub` whenever the mouse has moved (`play_scrub_s`): a
  picture from just before is there at once, the exact frame when the
  mouse rests.
- Backwards is a jump back every tenth of a second, not smooth, and no
  sound is heard at any speed but 1.
