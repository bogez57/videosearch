# Video Search - notes for Claude

A native C unity-build Windows program, built like the slideshow
(`..\slideshow`): `bgz.dll` (raddebugger's layers in `src/bgz/rad/`, bgz's on
top in `src/bgz/bgz/`) and the app, `bin\videosearch.exe`, whose one unit is
`src/main.c`. It has a search bar; what is typed finds the clips that match
in the folders of videos the user gave it.

How the code works now: each layer's own `<folder>/<folder>.md` (e.g.
`src/search/search.md`) - what it's for, State, Functions, Used by. Current
facts only. A change to a layer updates its `.md` in the same change.

Where it is going: `Claude outputs/clip_search_plan.md`, the plan for finding
clips by what is in them (frames sampled with FFmpeg, a CLIP-style model run
through ONNX Runtime, vectors on disk) in five steps. And
`Claude outputs/playback_speed_plan.md`, the plan for a player that
answers at once (clicks, scrubbing, steps, J K L), in stages, none built
yet.

How well it finds things is measured, not guessed: `bench/` (`bench/README.md`).
A change to the model, to how a frame or a query is made into a vector, or
to `search.h`'s numbers is tried there first, on J's PC, where the test
videos and the models are.

## How J works

- J and Claude both work on `main` of `bogez57/videosearch` on GitHub, no
  branches or pull requests. Claude pushes each step there when it is done;
  J pulls, builds and runs. Pull before starting, so neither overwrites the
  other.
- J builds and runs: `build` from the repo root (an MSVC prompt, clang-cl),
  then `bin\videosearch.exe [folder ...]`. Plan larger features first, then
  small, clearly explained steps.
- Only touch the files that are necessary. Don't abstract or pull things into
  functions unnecessarily.
- Comments only where the code can't explain itself - short, no narrating the
  change.
- Line endings: hand-written sources and `.bat` files are CRLF; generated meta
  files are LF. Preserve each file's endings.
- The program writes its log to `bin\local\logs\videosearch_log.txt`
  (`videosearch_log_previous.txt` for the run before). Read that rather than
  asking J to paste output.

## Rules of the code

- `src/bgz/`, `src/ui`, `src/text`, `src/video` and `src/audio` began as
  copies of the slideshow's, and are this program's own now: change them
  here. The slideshow is a separate program and is not touched from this
  one.
- `src/bgz/rad/` is an unedited copy of raddebugger - never edit it.
- The app calls bgz's PascalCase functions (`Core_WM_...`, `Core_D_...`,
  `FileOpen`, `PushStr8F`, ...), never raddebugger's snake_case ones, and
  includes no `rad/` header itself: `bgz_inc.h` does.
- A layer is a folder under `src/` with a `.h`, a `.c` and a `.md`; `main.c`
  includes every header, then every `.c`, in dependency order. Its functions
  share a prefix (`LIB_`, `SRCH_`, `FR_`); its own ones start with `_`.
- A library from outside (FFmpeg, ONNX Runtime) is known to one `.c` file
  only, behind a seam header, as `video_decoder.h` / `video_ffmpeg.c` are in
  the slideshow.
- Style: `.clang-format` (3 spaces, `Type* name`).

## Where we left off

- The skeleton: the window, the search bar, the library of folders (from the
  command line, dropped on the window, remembered in
  `bin\local\folders.txt`), and the stand-in search by file name.
- Step 1 of the plan, frames: the indexer (`src/indexer`) reads a frame a
  second from every video with the slideshow's decoder (`src/video`).
- Step 2, image vectors: ONNX Runtime (`src/third_party/onnxruntime`) runs
  the picture model's image half (`src/embed`, the model in `data/models`,
  see its README) on each frame, and the vectors go to one file per video in
  `bin\local\index` (`src/index`).
- Step 3, real search: CLIP's tokenizer (`src/embed/embed_tokenizer.c`,
  merges in `data/clip`) and text half put the query into a vector;
  `src/search` loads the index files and ranks every frame by its dot
  product with it.
- Step 4, clips: runs of frames that score nearly as well as their best are
  one clip (`src/search`); each row has a thumbnail of its best frame
  (`src/thumbs`); a click plays the clip in the window with the slideshow's
  player and audio (`src/video`, `src/audio`, copied as they are).
- Folders in the app: the Folders panel (`frame.c`) lists the folders with
  Remove, "Add a folder..." opens Windows' folder window (`src/picker`), and
  "Re-index everything" throws the index files away and makes them again.
  A video found twice is in the library once (`LIB_Rescan`): the same path
  from a folder under another, or a copy somewhere else, told by its size
  and three pieces of what is in it.
- `main.c` only lists includes: warnings are turned off in `build.bat`, not
  with pragmas around includes.
- Sound search: CLAP (`data/models/clap-htsat-unfused`, optional; its
  tokenizer's files in `data/clap`) through the embed layer
  (`embed_sound.c`, `embed_sound_tokenizer.c`); the indexer reads the sound
  five seconds at a time in the same pass, into a second index file per
  video (`.vsa`); the search finds clips of sound as it does clips of
  frames, in one list ("sound match").
- Ranking, measured: `bench/` (Python, not part of the program; its README
  has what it found) scores ways of searching against twelve test videos
  whose every frame is labelled by eye, 224 searches. From it: the picture
  model is MobileCLIP-B (`data/models/mobileclip_blt`; it was CLIP
  ViT-B/32), each frame is shown to it four ways and the four vectors
  averaged (`EMB_View`, the indexer), the query is read five ways and has
  the average of words that could be about anything taken from it
  (`EMB_QueryVector`, `data/clip/any_words.txt`), and the bands, the
  margins and what is kept in `search.h` are set from its numbers. The
  first hit is right for 8 searches in 10, from 6.
- Sound's ranking: the query as "This is a sound of ...", less the average
  of words about sound (`data/clap/sound_words.txt`), and the sound is only
  searched when the words are about sound (`EMB_SoundQueryVector`,
  `SRCH_SOUND_WORDS`): the sound model itself can't tell words about
  something seen from words about something heard. A clip that matches by
  picture and by sound at once is one row ("picture and sound match").
  Each search's line in the log says how much about sound the words were.
- The GPU: the picture and sound models run on the graphics card through
  DirectML (ONNX Runtime's DirectML build), and the indexer decodes on the
  card too (`VID_DecoderOpenOnCard`, `VID_DecoderNextFrameFrom`: added to
  the decoder here, for J to copy back to the slideshow). `--cpu` turns both
  off.
- Indexing speed, measured (`indexer.md` has where the time goes): the
  indexer has two threads a run, one reading the video and making frames
  and sound ready, one running the models; the picture model is run in
  half precision on the card (`vision_model_fp16.onnx`, optional, very
  nearly the same vectors); and both models are told the sizes of what is
  coming before they load (`EMB_IMAGE_BATCH`, `_EMB_Size`). On J's PC (RTX
  5060) the twelve test videos, 29 minutes, index in 39 s, from 107 s (35 s
  built with `build o2`), and the 224 searches come out as before. The
  log's line for each video says where its time went.
- A large library (J's: 133 videos, 26 hours, 93,576 frames, indexed in 28
  minutes): a search waits for a pause in the typing and takes 52 ms, from
  154 (`_FR_SEARCH_PAUSE_US`, `_SRCH_Dot`), and the status line says how far
  the indexing is as h:mm:ss and in MB, with a guess of the MB in all
  (`IDX_Status`).
- Search, collect, send (for cutting in DaVinci Resolve): the player has
  the whole video as a line under the picture, with the clip, the search's
  other clips and where it is, and a click on it seeks; a hit is picked
  with its row's Pick button or P while it plays, and trimmed with I and O;
  the picks (`src/picks`, kept in `bin\local\picks.txt`) have a panel of
  their own, and "Export Resolve timeline" writes them as an FCPXML timeline
  that points at the videos themselves (`PCK_Export`,
  `VID_DecoderMediaInfo`). Not done: dragging a row into Resolve, and
  Resolve's scripting for a live link.
- The player's keys, as an editor's (`frame.c`): a frame at a time
  (comma, period, or J and L with K held), J K L shuttling up to 8 times
  as fast either way, Shift with the arrows for a second, Home and End to
  the clip's ends, Ctrl+/ loops the clip, Up and Down the volume, M mutes,
  and the status line has where it is to the frame. Faster play and the
  volume are `VID_SetSpeed` and `AUD_SetVolume`, added to the video and
  audio layers here. Backspace, and typing after a click on
  the search bar, edit the search while a clip plays.
- The player by the mouse: it is always at the right of the list (empty
  until a clip is open), with the pick tree at its right, and the edges
  between the three are dragged wider or narrower as the editor's panels
  are, as is the one between the picture and the bar under it, for
  taller lines (type-checked, not yet tried), so another row's click plays that one there. A double click on
  the picture's left or right half skips 10 seconds; under the picture
  the clip is shown close up with its ends to drag longer or shorter,
  then the whole video as a line, then buttons: Play or Pause, 10 seconds
  back and on, the time, how fast, loop, the volume, Pick and close,
  with pictures from the icon font (`data/fonts/Icons.ttf`: g play, r
  pause, j and u the round arrows, q loop, t speaker (drawn into the font here), p pin, x close, N search, C
  folder). Results and Folders are tabs beside the search bar, the one
  in use lit.
- The search bar is a line of text to edit: a cursor to move, selecting
  with Shift or the mouse, a word at a time with Ctrl, and copy, cut and
  paste (`_FR_QueryReplace`, `_FR_QueryStep`). The player stays open
  while the search is changed.
- Scrubbing: a drag on the player's lines shows at once the keyframe
  before where the mouse is and then the exact frame (`VID_Scrub`), and
  no seek makes the frames it passes over into pixels any more
  (`VID_DecoderNextFrameIfFrom`). Not measured: J's PC has the videos.
- This container can check that `frame.c` and the other files that are
  not Windows' own parse and type-check: `clang -fsyntax-only
  -ferror-limit=0 -w -mavx` on `src/main.c` with the build's include
  paths and empty stand-ins for the headers it can't find; the errors
  left are in `audio_wasapi.c` and `picker_win32.c` only.
- A faster player, made on the branch `faster_scrub` and merged into `main`
  (J works on `main` again), from `Claude outputs/playback_speed_plan.md`: the log says
  where the player's time goes (stage 0, measured: a seek has its picture
  in 30 to 130 ms, but of 20 seeks asked for in a drag one or two were
  shown), and stages 1 to 3 and 5 to 7 are in, type-checked, not yet
  measured: one opening a click, the picture before the sound after a
  seek, frames nothing depends on left undecoded on the way to a time, a
  frame's step without a seek, scrubs finished one at a time, and fast
  play that only makes the frames it shows; then measured: in a drag
  every seek asked for is shown, 10 to 15 each half second, in 31 to 48
  ms. Stage 4, the graphics card's decoder in the player, is in and not
  yet measured.
- The reel (type-checked, tried by J in parts): a search
  opens its first hit, stopped, and the player has a line with a page of
  50 hits back to back (the page the open hit is in; buttons and Page
  Up/Down go on to the pages before and after; each clip drawn with its
  picture, from thumbs, whose cap is 192 now that bgz's renderer has room
  for 512 textures: type-checked, not yet tried), to scrub and play across as one video
  (`_FR_ReelOpen`, `###reel`, `play_reel`); Page Down and Page Up step a
  hit. And several sections of one video: N or the + beside Pick starts
  another from where it is (`_FR_NewSection`), the video's picks are
  green on the line, and a press on one, or on another hit there, makes
  it the clip and scrolls the list to its row (type-checked, not yet tried). The player's
  bar is, as J asked, Resolve's order: one line for the whole video with
  the clip's ends on it (no close-up), the buttons, the reel at the
  bottom, each line under a title ("SOURCE VIDEO", "SEARCH REEL"). The video's line is zoomed with the mouse's wheel (`play_zoom`), and
  Shift with a drag on it marks another section (`play_select_drag`);
  a marked section is a pick at once (`_FR_PickSection`).
  A pick folder open in the list is the reel instead ("PICKS REEL", its
  picks in order, `_FR_ReelGet`; type-checked, not yet tried).
- The reel zoomed and smoother (type-checked, not yet tried): the wheel
  over it zooms about the mouse, a drag past its end moves it along
  (`reel_zoom`, `reel_scroll_x`); the last four videos played stay open,
  stopped (`play_parked`), so going back to one has no opening or first
  seek to wait for; and a seek up to 2 s forward of where the decoder is
  decodes on to it instead of going back to the keyframe
  (`_VID_GO_ON_S`). The log had seeks in J's long movies at 50 to 180
  ms, 100 frames decoded each, and every reel crossing opening the file
  again (a first seek 265 ms).
- The jog (type-checked, not yet tried): a little
  ball between < and > beside the 10 second buttons; pressed and dragged
  sideways it goes a frame for every 5 pixels, as Resolve's jog does
  (`###jog`); on the reel it goes on across the hits. Held, the cursor
  is hidden and stays where it was pressed (`Core_WM_SetCursorHidden`,
  added to bgz's window manager here). The volume is the speaker (mute) and a small slider.
- Pick folders (tried by J: the export works): a folder for each search,
  named what was searched (the pick's `query`), always in a column at the
  right of the player as a tree like the editor's file tree (folders
  open and close with a double click, their picks under them; a right
  click has the rest; type-checked, not yet tried); an opened one is
  in the list's place too, and each folder is sent to Resolve
  as its own timeline file, named for the search, or all of them as one.
  "Export Resolve timeline" writes only the picks not sent yet as a
  numbered timeline file ("laughing 2"), to import and paste onto the end
  of the timeline in Resolve; sent picks are marked with the file's number
  (`PCK_Pick.sent`). A folder's "Results" puts its search back in the
  bar, and its hits, as they were when it was picked from (saved with
  each pick, `SRCH_SaveResults`, in `bin\local\results`; Enter searches
  afresh), show its picks (type-checked, not yet tried). "Pick all" on
  the results' title picks every hit, and is "Unpick all" once they are (type-checked, not yet tried). Resolve's scripting was tried and dropped, as J
  asked: its clips came in at the wrong times.
- Undo (type-checked, not yet tried): Ctrl+Z and
  Ctrl+Y step through the picks and the clip's ends as they were
  (`src/undo`: each step is the whole of what is edited, kept flat and
  copied back, found by looking once a frame for what differs, so
  nothing that edits calls it). Not in it: the search bar's text, the
  folders.
- Next: new videos found while it runs, speech search (whisper.cpp), or
  more speed: the decoder is now the longest part (22 s of those 39), then
  the picture model (20 s), and loading the models at each start (6 s). For
  better matches still: SigLIP 2 beside MobileCLIP-B (the bench has both
  added at 9 in 10 searches kept, from 8.5; it needs a SentencePiece
  tokenizer), and a low end of the band of its own for each query
  (`search.md`).
