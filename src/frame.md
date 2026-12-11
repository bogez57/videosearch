# frame

One frame's work: this frame's input, searching again when needed, and the
screen - the search bar, the status line, the list of hits or the clip being
played, and the foot - built with the UI layer and drawn. `frame.h` has what `main.c` calls.

## State

All in `App_State` (app_state.h): the query (`query`, `query_size`), the
results and what they were found for (`results_arena`, `results_query`,
`results_library_gen`, `results`, `results_scroll`), the clip being played
(`play_video`, `play_hit`, `play_name`, `play_path`, `play_to_end`,
`play_pick`), the picks and their panel (`picks`, `picks_open`,
`picks_scroll`), the notice, the log, and the UI layer's state.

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
- Playing: `_FR_PlayClip` opens a hit's or a pick's video with the player
  (`src/video`) in the list's place, from the clip's start; `_FR_UpdatePlaying` stops it
  at the clip's end, once (`play_to_end`), or starts it again while
  `play_loop` is on; `_FR_StopPlaying`. While a clip is open the keys are
  the player's: Space (or a click) pauses and plays; J K L shuttle
  (`_FR_Shuttle`, `play_shuttle`): L plays and again twice as fast up to 8
  (`VID_SetSpeed`, not heard above 1), J the same backwards (paused, a
  seek back every tenth of a second), K stops; comma and period, or J and
  L with K held, step a frame (`play_fps`, from `VID_DecoderMediaInfo`);
  Left and Right go 5 seconds, with Shift 1; Home and End go to the clip's
  ends; Ctrl+/ loops; Up and Down are the volume (`AUD_SetVolume`) and M
  mutes, everything; Esc goes back to the hits. The status line has where
  it is to the frame (`_FR_Timecode`). Backspace edits the search all the
  same, and a click on the search bar gives it the typing until Esc: a
  changed search stops the clip and shows the hits. A double
  click on the picture's left half goes back 10 seconds, on its right
  half on 10, and each click more another 10 (`play_skip_us`,
  `play_skip_eat`). Under the line are the buttons (`###player_controls`):
  Play or Pause, 10 seconds back and on, the time, Loop and Mute. Under
  the picture
  is the whole video as a line (`###timeline`, its pieces floating boxes at
  their places): the clip played on it, the search's other clips in the
  same video, and where it is now. A press or a drag on it seeks there.
  I and O make the clip start or end where the video is, and P puts it
  among the picks; a clip that is a pick (`play_pick`) is changed there
  too.
- The picks (`src/picks`): each hit's row has a Pick button, which puts it
  among them or takes it out again. The Picks button beside the search bar
  shows them in the list's place (`picks_open`), in their order, each with
  Up, Down and Remove; a click plays one. "Send to Resolve..." asks where
  to save (`PICK_SaveFile`) and writes them as a timeline (`PCK_Export`).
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

- The search bar shows a blinking caret after the text while it is where
  the user is (`search_focused`: set by a click on it or by typing, and from
  the start; cleared by playing a hit or the Folders button). Typing goes to
  it either way.
- The search bar has no cursor to move, no selection and no paste: typing
  adds at the end, Backspace takes off the last character.
- Backwards is a jump back every tenth of a second, not smooth, and no
  sound is heard at any speed but 1.
