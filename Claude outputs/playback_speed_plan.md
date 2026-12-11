# Fast, responsive playback and scrubbing

A plan for making the player answer at once: a click on a row, a drag on
its lines, a step of a frame, J K L. Nothing in it is built yet. It is
written to be carried out a stage at a time by whoever picks it up, with no
more context than this file, `CLAUDE.md`, and the layers' own `.md` files.

## What is slow now, and why

Found by reading the code and J's log (`bin\local\logs`), not yet measured:
stage 0 measures it. The code in stages 1 to 7 was put into a copy of the
sources and type-checked there (the check under "For whoever implements
this"); it has not been built or run.

J's videos are film trailers re-encoded with x265 (HEVC), 1920 wide, 24
frames a second, in `.mp4`. x265 puts a keyframe every 250 frames unless
told otherwise: one every ten seconds. A frame can only be decoded from the
keyframe before it, through every frame between. So a seek to a time
decodes 125 frames on average and up to 250 before it has the one asked
for. Everything below follows from that.

1. **The player decodes on the processor.** `VID_Open` (`video.c`) calls
   `VID_DecoderOpen`. The indexer already decodes on the graphics card
   (`VID_DecoderOpenOnCard`) and gets through the test videos at well over
   1,000 frames a second there (`indexer.md`). The player does not use it.
2. **Every frame on the way to a time is decoded in full.** Codecs mark the
   frames that no other frame is built from (most B-frames: with x265's
   defaults, about three in five). They can be thrown away undecoded on the
   way to a time. The decoder does not do that.
3. **After a seek the sound is decoded before the picture.** The decode
   thread (`_VID_DecodeThread`) turns to sound whenever less than half a
   second of it waits, which after a seek is always. The seek landed on the
   keyframe, up to ten seconds before the time, so up to ten seconds of
   sound are read, decoded and thrown away before the first frame is.
4. **A click on a row opens the file twice, on the main thread.**
   `_FR_PlayClip` (`frame.c`) calls `VID_Open` and then
   `VID_DecoderMediaInfo`, which opens and probes the file again, only for
   its frame rate, which `VID_Open` already has. And a click on another row
   of the video that is already open closes it and opens it again.
5. **A step of one frame forward is a whole seek.** The comma and period
   keys call `VID_Seek`: back to the keyframe, and up to 250 frames to get
   one frame on. The next frame is already decoded and waiting in the queue.
6. **While the mouse moves, a scrub never gets to its frame.** Each move
   asks for a new seek, which throws away the one on its way. What is seen
   is the keyframe before the mouse, which for these files changes once in
   ten seconds, until the mouse rests.
7. **At 2x to 8x every frame is made into pixels and sent to the card**,
   though the screen shows 60 a second. The decoder can't keep up, so it
   plays slower than asked.

## How editors and players get there

- **The graphics card decodes.** Puget Systems measured Premiere with and
  without it on H.264 and HEVC: scrubbing "massively smoother", and playing
  backwards or fast (J K L) only usable with it. Resolve does the same.
- **Frames nothing depends on are dropped on the way to a time.** mpv sets
  `skip_frame = AVDISCARD_NONREF` on the codec for every packet before the
  time sought, and takes it off for the rest (`vd_lavc.c`, the "hr-seek"
  framedrop).
- **Long runs between keyframes are the root of it.** Blender's and
  Frame.io's guides both say so: an editor that must scrub such a file
  smoothly makes a second copy of it that has only keyframes, at a lower
  size (a proxy; Resolve's "optimized media"), and keeps decoded frames in
  memory around the playhead. This plan leaves those for last: stages 1 to
  7 should make them unnecessary for 1080p files on J's card.
- **Frames stay on the card** from the decoder to the screen in the best
  players (SDL's and mpv's Direct3D 11 paths). Here a frame is brought back
  to memory, converted and sent up again. At 24 frames a second that is
  affordable. It is the last thing in this plan too.

## For whoever implements this

- The rules in `CLAUDE.md` hold: work on `main`, pull first, push each
  stage when it is done; only touch the files a stage names; the app calls
  bgz's PascalCase functions; FFmpeg is known to `video_ffmpeg.c` only;
  never edit `src/bgz/rad/`; the slideshow is not touched; comments short,
  in the plain style of the ones there; keep each file's line endings.
- One stage is one commit. A stage changes its layer's `.md`
  (`src/video/video.md`, `src/frame.md`) in the same commit, and the last
  stage done adds a bullet to "Where we left off" in `CLAUDE.md`.
- The stages are in order of what they give for what they risk. Each one
  works without the ones after it. Stop after any of them if J is happy.
- It can't be built off Windows. Before each push, type-check as
  `CLAUDE.md` says. From the repo root, once:

  ```
  mkdir -p /tmp/stub/x64 /tmp/stub/X11/extensions
  touch /tmp/stub/x64/x64_exceptions.h /tmp/stub/X11/extensions/Xfixes.h \
        /tmp/stub/X11/extensions/Xrandr.h /tmp/stub/windows.h \
        /tmp/stub/shobjidl.h /tmp/stub/mmdeviceapi.h /tmp/stub/audioclient.h
  ```

  and then, each time:

  ```
  clang -fsyntax-only -ferror-limit=0 -w -mavx -D_USE_MATH_DEFINES -I/tmp/stub \
    -Isrc/bgz/rad -Isrc/bgz/bgz -Isrc/bgz -Isrc -Isrc/third_party/ffmpeg/include \
    -Isrc/third_party/onnxruntime/include src/main.c 2>&1 \
    | grep -o "^[^ ]*\.[ch]:[0-9]*:[0-9]*: error" | sed -E 's/:[0-9]+:[0-9]+: error//' | sort | uniq -c
  ```

  It passes when the only files listed are `audio_wasapi.c` (137),
  `picker_win32.c` (95) and `base_inc.h` (1). Any line for `video.c`,
  `video_ffmpeg.c` or `frame.c` is a mistake to fix.
- J builds (`build`) and runs. After a stage, ask J to pull, build, open a
  clip, and do what the stage's "To see" says. Then read
  `bin\local\logs\videosearch_log.txt` rather than asking J to paste it,
  and write the numbers into the table at the end of this file.
- If a stage's numbers do not get better, say so and stop: do not go on to
  the next on a guess.

## Stage 0: the numbers, in the log

Nothing gets faster. Three lines in the log say where the time goes, so
that every later stage has a before and an after.

**`video_decoder.h`**, after `VID_DecoderNextFrameIfFrom`:

```c
// What the decoder has done since it was opened, for the log: the time
// spent decoding and the time spent making frames into pixels, in
// microseconds, how many frames of each, and whether the last frame made
// into pixels was decoded by the graphics card.
typedef struct VID_DecoderStats VID_DecoderStats;
struct VID_DecoderStats {
   U64 decode_us;
   U64 convert_us;
   U64 decoded;
   U64 converted;
   B32 on_card;
};
internal void VID_DecoderGetStats(VID_Decoder* decoder, VID_DecoderStats* stats_out);
```

**`video_ffmpeg.c`**: a `VID_DecoderStats stats;` in `struct VID_Decoder`.
`_VID_DecodeFrame` has one `return`: take `NowTimeUS()` at its top, and
before the `return` add the difference to `stats.decode_us`, and 1 to
`stats.decoded` if `result`. `_VID_ConvertFrame` the same into
`stats.convert_us` and `stats.converted`, and at its top
`decoder->stats.on_card = (frame->format == AV_PIX_FMT_D3D11);`.
`VID_DecoderGetStats` copies the struct out.

**`video.c`**:

- `_VID_Frame` gets `U64 decoded_before; // frames the decoder gave since the seek, up to this one`.
- `VID_Video`, under the mutex: `VID_DecoderStats decoder_stats; // as of the last frame queued`.
- `VID_Video`, the main thread's: `seek_asked_us` (when the seek on its way
  was asked for, 0 for none), and the sums for the lines: `stat_seeks_asked`,
  `stat_seeks_shown`, `stat_seek_ms`, `stat_seek_ms_worst`,
  `stat_seek_decoded`, `stat_shown`, `stat_passed`, `stat_starved`,
  `stat_upload_us`, `stat_longest_s`, `stat_seek_line_us`,
  `stat_play_line_us`, and `VID_DecoderStats stat_decoder` (the decoder's
  as of the last "Playing" line).
- `_VID_DecodeThread`: a local `U64 decoded_since_seek`, set to 0 where
  `do_seek` is handled, and 1 added whenever `got_frame` (before the
  `continue` for a skipped one). Where the frame is queued, also set the
  slot's `decoded_before`, and call
  `VID_DecoderGetStats(video->decoder, &video->decoder_stats);` (the mutex
  is held there).
- `VID_Open`: time the `VID_DecoderOpen` call, and add
  `, opened in %.0f ms` to the "Video ..." line.
- `_VID_SeekTo`: `video->seek_asked_us = NowTimeUS(); video->stat_seeks_asked += 1;`.
- `VID_Update`:
  - before `dt_s` is clamped: `video->stat_longest_s = Max(video->stat_longest_s, dt_s);`
  - under the mutex, before the loop over the queue:
    `if (video->playing && !video->need_frame && video->queue_count == 0 && !video->at_end) video->stat_starved += 1;`
  - in the loop, count the frames taken. Where `need_frame` is set to 0
    for a frame, if `seek_asked_us != 0`: add 1 to `stat_seeks_shown`, the
    milliseconds since `seek_asked_us` to `stat_seek_ms` (and keep the
    worst), the frame's `decoded_before` to `stat_seek_decoded`, and set
    `seek_asked_us = 0`.
  - around `Core_R_FillTex2DRegion`: its time into `stat_upload_us`, 1 to
    `stat_shown`, and the frames taken less one to `stat_passed`.
  - copy `video->decoder_stats` to a local while the mutex is held.
  - after the mutex is let go, the lines, each followed by setting its sums
    back to 0:

    ```c
    if (video->stat_seeks_shown != 0 && now_us - video->stat_seek_line_us >= 500000) {
       LogInfoF("Seeks: %llu asked, %llu shown, %.0f ms to the picture, %.0f at worst, %.0f frames decoded for each\n", ...);
    }
    if (video->stat_shown != 0 && now_us - video->stat_play_line_us >= 5000000) {
       LogInfoF("Playing: %llu frames shown, %llu passed over, %llu times none was ready, decoding %.1f ms a frame, "
                "into pixels %.1f ms, into the texture %.1f ms, %s, the program's longest frame %.0f ms\n", ...);
    }
    ```

    Decoding is the growth of `decode_us` over the growth of `decoded`
    since the last line, into pixels the same with `convert_us` and
    `converted`, into the texture `stat_upload_us` over `stat_shown`, and
    `%s` is "on the card" or "on the processor". Guard every division
    against 0.

**To see.** J opens a clip, lets it play ten seconds, clicks four or five
places on the whole-video line, drags along it for a few seconds, clicks
three other rows. The log has the three kinds of line. Write the first run's
numbers into the table as "before".

What the numbers mean: "ms to the picture" under 100 feels immediate, over
300 feels broken. "frames decoded for each" is how far the keyframes are.
"none was ready" above 0 while playing at 1x means the decoder can't keep
up. "the program's longest frame" over 25 ms means the hold-up is in the
main thread (the UI, or opening a file), not in the player.

## Stage 1: one opening a click, and none for the video already open

**`video.h` / `video.c`**: add

```c
// 0 if the file does not say.
internal F64 VID_FramesPerSecond(VID_Video* video);   // returns video->info.frames_per_second
```

**`frame.c`**, `_FR_PlayClip`, whole body:

```c
   // The video that is open already stays open: only the place changes.
   B32 same_video = (app_state->play_video != 0 && Str8Match(app_state->play_path, path, 0));
   if (!same_video) {
      _FR_StopPlaying(app_state);
      app_state->play_video = VID_Open(path);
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
      app_state->play_from = *hit;
      app_state->play_trim_drag = 0;
      app_state->play_to_end = (hit->end_s > hit->start_s);
      app_state->play_pick = (U64)(pick_idx + 1);
      F64 fps = VID_FramesPerSecond(app_state->play_video);
      app_state->play_fps = (fps > 0) ? fps : 25.0;
      app_state->play_last_s = hit->start_s;
      app_state->play_shuttle = 1;
      VID_SetSpeed(app_state->play_video, 1.0);
      if (same_video || hit->start_s > 0) {
         VID_Seek(app_state->play_video, hit->start_s);
      }
      VID_SetPlaying(app_state->play_video, 1);
   }
```

`VID_Seek` before `VID_SetPlaying`, as written: playing a video that had
ended would otherwise start it from 0. The `VID_DecoderMediaInfo` call goes
(the picks still use that function: leave it in the decoder).

**To see.** A click on another row of the same video changes the picture
without the "Video ...: opened in" line appearing again. For a row of
another video, "the program's longest frame" in the next "Playing" line is
about half what it was.

## Stage 2: after a seek, the picture before the sound

**`video.c`**, `_VID_DecodeThread`. A local beside `want_preview`:

```c
   B32 picture_first = 0; // since a seek, until its frame is in the queue: sound waits
```

Set it to 1 where `do_seek` is handled (beside `skip_before = seek_time_s`).
Change the choice of sound in the wait loop from

```c
         if (sound_wants && (sound_is_low || !frames_want)) {
```

to

```c
         if (sound_wants && ((sound_is_low && !picture_first) || !frames_want)) {
```

and after the `if (got_frame && skipped) { continue; }` add

```c
         if (!got_frame || !is_preview) {
            picture_first = 0;
         }
```

**`video_ffmpeg.c`**: sound from well before the time sought is not decoded
at all. A field `F64 sound_from_s; // set by a seek: sound from before it is not decoded. 0: all of it is`.
In `VID_DecoderSeek`, beside `decoder->last_time_s = time_s;`:
`decoder->sound_from_s = time_s;`. In `VID_DecoderNextSound`, where the
packet is sent:

```c
      if (_VID_NextPacket(decoder, 1)) {
         // Sound from well before the time sought is let go undecoded: the
         // player cuts it off. A quarter of a second of it is decoded, for
         // the codecs whose sound leans on what came just before.
         S64 pts = decoder->packet->pts;
         B32 is_before = (decoder->sound_from_s > 0 && pts != AV_NOPTS_VALUE &&
                          (F64)pts * decoder->sound_seconds_per_tick - decoder->sound_zero_s < decoder->sound_from_s - 0.25);
         if (!is_before) {
            avcodec_send_packet(decoder->sound_codec, decoder->packet);
         }
         av_packet_unref(decoder->packet);
      }
```

The indexer never seeks, so `sound_from_s` stays 0 for it and its sound is
what it was.

**To see.** "ms to the picture" drops, most for seeks while paused. Sound
and picture still agree after a seek while playing: check a clip where
someone speaks.

## Stage 3: frames nothing depends on are not decoded on the way

**`video_ffmpeg.c`**. `_VID_DecodeFrame` gets the time the caller is on its
way to:

```c
#define _VID_EVERY_FRAME (-1.0e30)

// ... A frame from before from_s that no other frame is decoded from is not
// decoded: it never comes out. _VID_EVERY_FRAME: every frame does.
internal B32
_VID_DecodeFrame(VID_Decoder* decoder, F64 from_s, F64* time_s_out) {
```

and where the video's packet is sent:

```c
      if (_VID_NextPacket(decoder, 0)) {
         S64 pts = decoder->packet->pts;
         B32 is_before = (pts != AV_NOPTS_VALUE &&
                          (F64)(pts - decoder->start_ticks) * decoder->seconds_per_tick < from_s);
         decoder->codec->skip_frame = is_before ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
         avcodec_send_packet(decoder->codec, decoder->packet);
         av_packet_unref(decoder->packet);
      }
```

The callers: `VID_DecoderNextFrame` and `VID_DecoderNextFrameFrom` pass
`_VID_EVERY_FRAME` (the thumbnails and the indexer behave exactly as
before), `VID_DecoderNextFrameIfFrom` passes its `from_s`. The player
passes -1 there for a scrub's first frame, which skips nothing: right, it
is the keyframe.

Why it is safe: a frame marked as one that nothing is decoded from can be
left out without any other frame changing, and one from before the time is
never shown. `skip_frame` is read by the codec for each packet as it is
sent, on the card as well (mpv changes it packet by packet in the same
way). A codec that ignores it decodes as before.

**To see.** "frames decoded for each" drops to under half for the x265
files, and "ms to the picture" with it. The frame a seek lands on is the
same as before: step to a known frame (the timecode in the status line)
before and after.

*Later, on its own, measured with the bench:* pass `from_s` in
`VID_DecoderNextFrameFrom` too. The indexer's frames come out the same and
its decoding, the longest part of indexing, should be quicker. The index
files of a re-index must be byte for byte what they were.

## Stage 4: the player decodes on the graphics card

**`app_state.h`**: `B32 use_gpu; // --cpu was not given: the indexer, the models and the player use the graphics card`.
**`main.c`**: `app_state.use_gpu = use_gpu;` where `use_gpu` is declared.
**`video.h` / `video.c`**: `VID_Open(String8 path, B32 on_card)`; inside,
`on_card ? VID_DecoderOpenOnCard(...) : VID_DecoderOpen(...)` with the same
arguments. Say in `video.h` that a video the card can't decode is decoded
on the processor.
**`frame.c`**: `VID_Open(path, app_state->use_gpu)`.

Nothing else: `_VID_ConvertFrame` already brings a card's frame back to
memory, and `_VID_PickFormat` already falls back to the processor.

**To see.** The "Playing" line says "on the card". "ms to the picture"
drops again; "decoding ... ms a frame" is well under 2. Task Manager shows
the processor nearly idle while a clip plays, and "Video Decode" on the
graphics card in use. `bin\videosearch.exe --cpu` still plays, "on the
processor".

If "opened in" is more than 40 ms longer than with `--cpu`, the time is
going into making the card's device at every open. Then, as stage 4b: in
`video_ffmpeg.c` keep one device for players,

```c
// The card, for players: made by the first that asks and kept for the
// next. Touched from the main thread only.
global AVBufferRef* _vid_kept_card = 0;
```

give `_VID_DecoderOpen` a `B32 keep_card`, and where it calls
`av_hwdevice_ctx_create`: with `keep_card`, create into `_vid_kept_card`
if that is 0 and set `decoder->card = av_buffer_ref(_vid_kept_card)`;
without, as now. Add `VID_DecoderOpenForPlayer` to `video_decoder.h` (as
`VID_DecoderOpenOnCard`, the card kept from one call to the next, from one
thread only) and use it in `VID_Open`. The indexer keeps
`VID_DecoderOpenOnCard`: it opens on its own thread.

## Stage 5: a frame's step forward takes the frame that is waiting

**`video.h` / `video.c`**:

```c
// Stopped: shows the frame after the one showing. It is already decoded,
// so this is at once, where a seek would start from the keyframe.
internal void VID_StepFrame(VID_Video* video);

internal void
VID_StepFrame(VID_Video* video) {
   if (!video->playing && !video->ended) {
      video->need_frame = 1; // the next in the queue, whatever the clock says (VID_Update)
   }
}
```

Stopped, `VID_Update` shows the first frame in the queue when `need_frame`
is set and moves `position_s` to it: nothing else is needed for the
picture. The sound is: the ring still holds sound from where it stopped,
and on Play the picture would wait for it. So in `VID_Update` change the
"let go" test from

```c
   if (video->playing && video->speed != 1.0 && video->ring_count != 0 && video->ring_time_s < video->position_s) {
```

to

```c
   if ((!video->playing || video->speed != 1.0) && video->ring_count != 0 && video->ring_time_s < video->position_s) {
```

and reword its comment: sound the clock has passed, at another speed or
stepped past while stopped, is let go.

**`frame.c`**, `_FR_Input`, where `frames` is used:

```c
      if (frames == 1 && seek_s == 0) {
         _FR_Shuttle(app_state, 0);
         VID_StepFrame(video);
         app_state->play_to_end = 0;
      } else if (frames != 0) {
         _FR_Shuttle(app_state, 0);
         seek_s += (F64)frames / app_state->play_fps;
      }
```

A step back stays a seek. After stages 3 and 4 it is quick; "Later" has
what would make it immediate.

**To see.** Holding period down runs through the frames smoothly, the
timecode going up a frame at a time. Step forward 30 frames, press Space:
sound and picture start together from there.

## Stage 6: a scrub is finished before the next one starts

While the mouse moves, a scrub on its way is given up to 150 ms to show
its frame. A time asked for meanwhile waits, and only the last one is gone
to. So frames at the mouse appear as fast as the decoder can make them,
not only when the mouse rests.

**`video.c`**:

```c
// How long a scrub is given to get to its frame before the next one takes its place.
#define _VID_SCRUB_WAIT_US 150000
```

`VID_Video`, the main thread's: `B32 scrubbing; // the last seek was a scrub`,
`U64 scrub_asked_us;`, `B32 scrub_next; // another time was asked for meanwhile`,
`F64 scrub_next_s;`.

```c
internal void
VID_Seek(VID_Video* video, F64 time_s) {
   video->scrubbing = 0;
   video->scrub_next = 0;
   _VID_SeekTo(video, time_s, 0);
}

internal void
VID_Scrub(VID_Video* video, F64 time_s) {
   U64 now_us = NowTimeUS();
   if (video->scrubbing && video->need_frame && now_us - video->scrub_asked_us < _VID_SCRUB_WAIT_US) {
      // The one on its way first. The clock says where the mouse is meanwhile.
      video->scrub_next = 1;
      video->scrub_next_s = time_s;
      video->position_s = Max(time_s, 0.0);
   } else {
      video->scrubbing = 1;
      video->scrub_next = 0;
      video->scrub_asked_us = now_us;
      _VID_SeekTo(video, time_s, 1);
   }
}
```

At the very end of `VID_Update`, after the mutex is let go:

```c
   // The scrub that waited: when the one before it has its frame, or has taken too long.
   if (video->scrub_next && (!video->need_frame || now_us - video->scrub_asked_us >= _VID_SCRUB_WAIT_US)) {
      video->scrub_next = 0;
      video->scrub_asked_us = now_us;
      _VID_SeekTo(video, video->scrub_next_s, 1);
   }
```

And a scrub's frame is shown at once even while playing, not when its
sound is heard. In `VID_Update`'s loop change

```c
         if (by_sound && !(is_heard && frame->time_s <= heard_s)) {
```

to

```c
         if (by_sound && !video->scrubbing && !(is_heard && frame->time_s <= heard_s)) {
```

`frame.c` does not change: it calls `VID_Scrub` as now, and the backwards
shuttle (`_FR_UpdatePlaying`) reads `VID_Position`, which the waiting
branch keeps at the time asked for.

**To see.** Dragging along the whole-video line, the picture follows the
mouse with frames from where the mouse is, several a second, not one
keyframe held for ten seconds. Each "Seeks" line written during a drag
(there are two a second) has several "shown", where before it had none or
one. If the picture trails the mouse, try 100000; if it mostly shows
keyframes, 250000. J decides by feel.

## Stage 7: faster than 1x, only the frames that will be seen

At 2x to 8x the screen still shows 60 frames a second. The decode thread
makes into pixels one frame for each of those and lets the rest go, which
with stage 3 also leaves most of them undecoded.

**`video.c`**:

```c
// Frames the screen shows a second, near enough. Faster than 1x, one frame
// is made into pixels for each of these and no more.
#define _VID_SHOWN_A_SECOND 60.0
```

`VID_Video`, under the mutex: `F64 decode_speed; // speed, for the decode thread`.
Set it to 1 in `VID_Open` and to `video->speed` in `VID_SetSpeed`, inside
the mutex it already takes. In `_VID_DecodeThread`: locals
`F64 speed = 1.0;` and `F64 next_wanted_s = 0;`; read
`speed = video->decode_speed;` in the block that holds the mutex at the
top of the loop; set `next_wanted_s = 0` where `do_seek` is handled; change

```c
         F64 from_s = skip_before - frame_s * 0.5;
```

to

```c
         F64 from_s = Max(skip_before, next_wanted_s) - frame_s * 0.5;
```

and where a frame that is not a preview is queued:

```c
               next_wanted_s = (speed > 1.0) ? time_s + speed / _VID_SHOWN_A_SECOND : 0;
```

**To see.** L pressed three times (8x) goes through a clip eight times as
fast, by the status line's time against a watch, and "none was ready" in
the "Playing" line stays near 0.

## Later, if the numbers still ask for it

Each of these wants a plan of its own, written once stages 0 to 7 have
been measured. In the order they are likely to matter:

- **A step back, and backwards play, without a seek each time.** On the
  way to a time, the last eight or so frames before it are made into
  pixels too and kept. A step back shows the one before from those, and
  only seeks when they run out. About 66 MB at 1080p.
- **Going on instead of seeking**, when the time asked for is a little
  ahead of the frame last decoded and no keyframe lies between (FFmpeg's
  `avformat_index_get_entry_from_timestamp` says where the keyframe is).
  A drag to the right is then a frame or two of decoding for each move.
  The sound is what makes it hard: after it, the sound decoder is no
  longer where the picture is, so it is only for a stopped video, with a
  real seek when Play is pressed.
- **Making frames into pixels on more threads**, if "into pixels" is over
  5 ms a frame: libswscale's newer way (`sws_alloc_context`, `threads`,
  `sws_scale_frame`) is in the FFmpeg this program ships with. Or
  `SWS_FAST_BILINEAR` in place of `SWS_BILINEAR`, one word, to try first.
- **Frames that never leave the card**: the decoder's texture converted
  to RGBA on the card (Direct3D 11's video processor) into a texture the
  renderer draws. It needs a new function in bgz's renderer
  (`src/bgz/bgz/render/sokol`) that hands out its device and takes a
  texture made outside it. The right end state for 4K and for 60 frames a
  second; not needed for 1080p at 24.
- **Opening on the decode thread**, if "opened in" is still over 100 ms:
  the click returns at once and the picture follows.
- **Proxies**, what Resolve calls optimized media: for a video whose
  keyframes are far apart, the indexer writes a small copy with only
  keyframes to `bin\local`, and the player scrubs in that. Only if a
  file is still slow after everything above.
- **The thumbnails** (`thumbs.c`) make every frame on the way to theirs
  into pixels (`VID_DecoderNextFrame` in a loop).
  `VID_DecoderNextFrameFrom` does not, and with stage 3's skipping passed
  on, a thumbnail costs a fraction of the processor it does now.

## The numbers

From J's PC, the same clip and the same moves each time (stage 0's "To
see"). One row a stage, filled in as it is measured.

| After stage | ms to the picture (worst) | frames decoded for each | decoding, ms a frame | into pixels, ms | none was ready | longest frame, ms | opened in, ms |
|---|---|---|---|---|---|---|---|
| 0 (before) | 30 to 116 (133) | 3 to 158, mostly 20 to 60 | 1.0 to 1.7 | 2.9 | 0 | 34 | 43 |
| 1, 2, 3, 5, 6, 7 together | 31 to 48, 80 to 100 for the far ones (100) | 9 to 35, up to 100 | 0.5 to 0.9 | 2.7 | 0 | 17 to 34 | 43 |

In a drag, each half second now has 10 to 15 seeks asked for and as many shown (it was 16 to 25 asked, 1 to 3 shown). J: better.
| 4 | | | | | | | |

What stage 0 found (one x265 film, 1920 x 1040, on the processor): the
decoder is quick, a millisecond a frame, and the keyframes are nearer than
feared, so a seek has its picture in 30 to 130 ms. What is wrong is the
dragging: of 16 to 25 seeks asked for in half a second, 1 to 3 were shown.
That is stage 6's. Stage 4, the card, is left until the numbers ask for
it: the processor is not what is waited for.

## Sources

- mpv, `video/decode/vd_lavc.c`: `skip_frame = AVDISCARD_NONREF` while
  catching up to a seek.
  https://git.quad4.io/Mirrors/mpv/src/commit/3b5777d86a62b9975c4c0fd224140e494db66ada/video/decode/vd_lavc.c
- Puget Systems, "Premiere Pro GPU Decoding for H.264 / HEVC media - is it
  faster?": scrubbing and J K L with and without the card.
  https://www.pugetsystems.com/labs/articles/Premiere-Pro-GPU-Decoding-for-H-264-HEVC-media---is-it-faster-1908/
- Blender's video editing guide, proxies and the cache.
  https://vse-docs.readthedocs.io/video_editing/setup/proxies.html
- Frame.io, why compressed codecs are slow to edit.
  https://workflow.frame.io/guide/compressed-codecs-slow-editing
- SDL, decoding and showing with Direct3D 11 without a copy.
  https://discourse.libsdl.org/t/sdl-added-support-for-0-copy-decode-and-display-using-d3d11/46501
- FFmpeg, the `scale_d3d11` filter (2025).
  https://ffmpeg.org/pipermail/ffmpeg-devel/2025-May/344326.html
