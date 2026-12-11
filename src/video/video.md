# video

The slideshow's video layer, copied as it is: the player (`video.h`,
`video.c`: a decode thread, sound through `src/audio`, a clock and a
texture), `video_decoder.h`, the seam, and `video_ffmpeg.c`, the only file
that includes FFmpeg's headers. The slideshow's `video.md` has the whole of
it.

They are this program's own now, changed here. Since the copy the decoder
gained `VID_DecoderOpenOnCard` (the video decoded by the graphics card,
through FFmpeg's Direct3D 11 decoder, and by the processor if the card
can't) and `VID_DecoderNextFrameFrom` (the first frame at or after a time;
the ones before are decoded and let go without being made into pixels),
and `VID_DecoderMediaInfo` (what a file says of itself - its picture's
size, frame rate, length, sound and timecode - with nothing decoded).
What was there behaves as it did. Added here since: the player
plays faster or slower (`VID_SetSpeed`: by the computer's clock, not heard,
and the sound the clock passes let go), and the mixer has a volume
(`AUD_SetVolume`). And for a time dragged about, `VID_Scrub`: a seek whose
first decoded frame - the keyframe before the time - is shown at once
(`_VID_Frame.preview`), and the frame at the time when it has been decoded
up to, if no other seek comes first. After any seek the frames from before
the time are no longer made into pixels (`VID_DecoderNextFrameIfFrom`, one
frame a call so that a new seek is seen between two).

Where the time goes is in the log (`VID_Update`, from the decoder's
`VID_DecoderGetStats`): "Video ...: opened in N ms"; "Seeks: ..." at most
twice a second, with how long from a seek being asked for to its frame
being in the texture and how many frames the decoder gave on the way;
and "Playing: ..." every five seconds of it, with the frames shown and
passed over, how often none was ready, the milliseconds a frame for
decoding, making into pixels and sending to the texture, whether the
card decodes, and the longest gap between two of the program's frames.
`Claude outputs/playback_speed_plan.md` says what they are for.

From that plan, stages 1 to 3 and 5 to 7 (type-checked, on J's PC to be
measured): `VID_FramesPerSecond`; after a seek the decode thread makes the
picture before the sound (`picture_first`), and the decoder lets sound
from well before the time go undecoded (`sound_from_s`); on the way to a
time, frames no other frame is decoded from are not decoded
(`_VID_DecodeFrame`'s `from_s`, `skip_frame`; only through
`VID_DecoderNextFrameIfFrom`, so the indexer and the thumbnails are as
they were); `VID_StepFrame` shows the next frame waiting, with no seek,
and sound stepped past while stopped is let go; a scrub on its way is
given `_VID_SCRUB_WAIT_US` to show its frame before the next takes its
place, only the last time asked for meanwhile is gone to, and a scrub's
frame is shown at once even while playing, with the keyframe before it
shown meanwhile only when the frame is slow to come
(`_VID_PREVIEW_WAIT_US`: shown at once, every scrub flashed back to it);
the player decodes on the graphics card unless `--cpu` (`VID_Open`'s
`on_card`, stage 4); and faster than 1x one frame
is made into pixels for each the screen shows (`_VID_SHOWN_A_SECOND`,
`decode_speed`). A seek to no further than `_VID_GO_ON_S` (2 s) past the
last frame decoded is decoded on to, not sought (`on_s` in the decode
thread): a drag forward, or the jog, decodes only the frames between,
not again from the keyframe before. `VID_Path` gives the path a video was
opened with.

## Used by

- `src/indexer`: `VID_DecoderOpenOnCard` (or `VID_DecoderOpen` with
  `--cpu`), `VID_DecoderNextFrameFrom`, `VID_DecoderNextSound`,
  `VID_DecoderClose`, on the indexer's thread.
- `src/thumbs`: the same and `VID_DecoderSeek`, on its thread.
- `src/picks`: `VID_DecoderMediaInfo`, for the timeline it writes.
- `frame.c`: the player, for the clip being played (`VID_Open`, `VID_Seek`,
  `VID_SetPlaying`, `VID_SetSpeed`, `VID_Update`, `VID_Texture`,
  `VID_Close`, `VID_Path`, `VID_Scrub`, `VID_StepFrame`).

## FFmpeg

`src/third_party/ffmpeg` is the slideshow's: the BtbN LGPL shared build,
headers, import libraries and DLLs. `build.bat` copies the DLLs next to the
exe. A program that ships with them has to say that it uses FFmpeg and under
which licence, and let the DLLs be replaced.
