////////////////////////////////
//~ bgz: search
//
// See search.h.
//
// The loaded frames are kept per video, for the library's generation: a new
// one empties them and they are loaded again as the indexer says each
// video's file is up to date. The vectors stay F16, as on disk, and are
// turned into F32 as they are multiplied (_SRCH_Dot).
//
// A video's sound is kept the same way beside its frames, and searched the
// same way with the sound model's vector of the query: there a "frame" is a
// stretch of sound.

// One index file, loaded: a video's frames, or its stretches of sound.
typedef struct _SRCH_Track _SRCH_Track;
struct _SRCH_Track {
   B32  loaded;
   U64  count;
   F32* times;
   U16* vectors; // count by EMB_DIM
};

typedef struct _SRCH_Video _SRCH_Video;
struct _SRCH_Video {
   _SRCH_Track pictures;
   _SRCH_Track sound;
};

struct SRCH_Search {
   Arena*     arena;  // the loaded frames', emptied with each library generation
   String8    index_folder;
   EMB_Model* model;
   B32        model_loaded;
   B32        sound_model_loaded;

   U64          library_gen;
   _SRCH_Video* videos;
   U64          video_count;
   U64          frame_count;
   U64          sound_count; // stretches of sound
   U64          generation;

};

// A frame's vector, as on disk, times the query's: the processor turns F16
// into F32 itself, eight at once (F16C, which every one that has the AVX
// the program is built for has but the first of them, of 2011). EMB_DIM is
// a whole number of sixteens. Written as sums of vectors, not as calls of
// intrinsics, which in a build that is not optimised are slower than one
// number at a time.
__attribute__((target("avx,f16c"))) internal F32
_SRCH_Dot(F32* q, U16* v) {
   typedef _Float16 _SRCH_Halves __attribute__((vector_size(16), aligned(1), may_alias));
   __m256 sum_a = {0};
   __m256 sum_b = {0};
   for (U64 j = 0; j < EMB_DIM; j += 16) {
      sum_a += *(__m256_u*)(q + j) * __builtin_convertvector(*(_SRCH_Halves*)(v + j), __m256);
      sum_b += *(__m256_u*)(q + j + 8) * __builtin_convertvector(*(_SRCH_Halves*)(v + j + 8), __m256);
   }
   sum_a += sum_b;
   return ((sum_a[0] + sum_a[1]) + (sum_a[2] + sum_a[3])) + ((sum_a[4] + sum_a[5]) + (sum_a[6] + sum_a[7]));
}

internal SRCH_Search*
SRCH_Alloc(String8 index_folder, EMB_Model* model) {
   Arena*       arena = ArenaAlloc();
   SRCH_Search* search = PushArray(arena, SRCH_Search, 1);
   search->arena = ArenaAlloc();
   search->index_folder = PushStr8Copy(arena, index_folder);
   search->model = model;
   search->library_gen = max_U64;
   return search;
}

internal void
SRCH_Update(SRCH_Search* search, LIB_Library* library, IDX_Indexer* indexer) {
   if (search->library_gen != library->generation) {
      ArenaClear(search->arena);
      search->library_gen = library->generation;
      search->video_count = library->video_count;
      search->videos = PushArray(search->arena, _SRCH_Video, search->video_count);
      search->frame_count = 0;
      search->sound_count = 0;
      search->generation += 1;
   }

   if (!search->model_loaded && EMB_IsLoaded(search->model)) {
      search->model_loaded = 1;
      search->generation += 1;
   }

   if (!search->sound_model_loaded && EMB_SoundIsLoaded(search->model)) {
      search->sound_model_loaded = 1;
      search->generation += 1;
   }

   for (U64 idx = 0; idx < search->video_count; idx += 1) {
      _SRCH_Video* video = &search->videos[idx];
      for (U64 is_sound = 0; is_sound < 2; is_sound += 1) {
         _SRCH_Track* track = is_sound ? &video->sound : &video->pictures;
         B32          indexed = is_sound ? IDX_SoundIsIndexed(indexer, library->generation, idx)
                                         : IDX_IsIndexed(indexer, library->generation, idx);
         if (!track->loaded && indexed) {
            Temp    scratch = ScratchBegin(0, 0);
            String8 path = INX_FilePath(scratch.arena, search->index_folder, library->videos[idx].path,
                                        is_sound ? INX_SOUND : INX_PICTURES);
            // Loaded or not, it is not tried again: a file the indexer has just
            // written that can't be read would only fail again.
            track->loaded = 1;
            if (INX_Read(search->arena, path, &track->count, &track->times, &track->vectors)) {
               *(is_sound ? &search->sound_count : &search->frame_count) += track->count;
               search->generation += 1;
            } else {
               LogUserErrorF("Could not read %S, the index of %S\n", path, library->videos[idx].path);
            }
            ScratchEnd(scratch);
         }
      }
   }
}

internal void
SRCH_Forget(SRCH_Search* search) {
   search->library_gen = max_U64;
}

internal U64
SRCH_Generation(SRCH_Search* search) {
   return search->generation;
}

// A frame of a video and how well it matched, for sorting best first.
typedef struct _SRCH_Frame _SRCH_Frame;
struct _SRCH_Frame {
   U64 idx;
   F32 score;
};

internal int
_SRCH_FrameIsWorse(_SRCH_Frame* a, _SRCH_Frame* b) {
   return (a->score < b->score) ? 1 : (a->score > b->score) ? -1 : 0;
}

// Into its place in hits, best first. With the hits full, one no better than
// the last of them is left out.
internal void
_SRCH_Insert(SRCH_Hit* hits, U64* count, SRCH_Hit hit) {
   U64 at = *count;
   while (at > 0 && hits[at - 1].score < hit.score) at -= 1;
   if (at < SRCH_MAX_HITS) {
      U64 move = Min(*count, SRCH_MAX_HITS - 1) - at;
      MemoryCopy(&hits[at + 1], &hits[at], move * sizeof(SRCH_Hit));
      hits[at] = hit;
      *count = Min(*count + 1, SRCH_MAX_HITS);
   }
}

// A video is a hit for each word of the query that is in its name, and the
// whole video is the clip.
internal SRCH_Results
_SRCH_ByName(Arena* arena, LIB_Library* library, String8 query) {
   SRCH_Results result = {0};
   result.by_name = 1;
   Temp scratch = ScratchBegin(&arena, 1);

   // The query's words: what is between spaces.
   String8List words = {0};
   {
      U64 pos = 0;
      while (pos < query.size) {
         while (pos < query.size && CharIsSpace(query.str[pos])) pos += 1;
         U64 start = pos;
         while (pos < query.size && !CharIsSpace(query.str[pos])) pos += 1;
         if (pos > start) {
            Str8ListPush(scratch.arena, &words, Str8Substr(query, R1U64(start, pos)));
         }
      }
   }

   if (words.node_count != 0) {
      SRCH_Hit* hits = PushArray(arena, SRCH_Hit, SRCH_MAX_HITS);
      U64       count = 0;

      for (U64 video_idx = 0; video_idx < library->video_count; video_idx += 1) {
         String8 name = library->videos[video_idx].name;

         U64 found = 0;
         for (String8Node* word = words.first; word != 0; word = word->next) {
            if (Str8FindNeedle(name, 0, word->string, StringMatchFlag_CaseInsensitive) < name.size) {
               found += 1;
            }
         }
         if (found != 0) {
            SRCH_Hit hit = {0};
            hit.video_idx = video_idx;
            hit.score = (F32)found / (F32)words.node_count;
            _SRCH_Insert(hits, &count, hit);
         }
      }

      result.v = hits;
      result.count = count;
   }

   ScratchEnd(scratch);
   return result;
}

// The clips of one video's frames, or of its stretches of sound, that match
// q, into hits. A score is the dot product with q stretched so that 0 is no
// match and 1 a good one (search.h), which is what lets clips found by
// picture and by sound go in one list. A clip that scores 0 or under is not
// a hit.
internal void
_SRCH_Clips(SRCH_Hit* hits, U64* count, U64 video_idx, _SRCH_Track* track, F32* q, B32 is_sound) {
   Temp scratch = ScratchBegin(0, 0);
   F32  low = is_sound ? SRCH_SOUND_LOW : SRCH_PICTURE_LOW;
   F32  high = is_sound ? SRCH_SOUND_HIGH : SRCH_PICTURE_HIGH;
   F32  margin = is_sound ? SRCH_SOUND_MARGIN : SRCH_CLIP_MARGIN;
   F64  step = is_sound ? IDX_SOUND_SECONDS : IDX_SAMPLE_SECONDS;

   // Only the frames that score over 0 can start a clip, and those are few:
   // they alone are sorted.
   _SRCH_Frame* frames = PushArrayNoZero(scratch.arena, _SRCH_Frame, track->count);
   U64          frames_count = 0;
   F32*         scores = PushArrayNoZero(scratch.arena, F32, track->count);
   S64*         clip_of = PushArrayNoZero(scratch.arena, S64, track->count);
   for (U64 i = 0; i < track->count; i += 1) {
      scores[i] = (_SRCH_Dot(q, track->vectors + i * EMB_DIM) - low) / (high - low);
      clip_of[i] = -1;
      if (scores[i] > 0) {
         frames[frames_count].idx = i;
         frames[frames_count].score = scores[i];
         frames_count += 1;
      }
   }

   // The clips: the best frame not yet in one starts one, which takes in its
   // neighbours on each side for as long as they score nearly as well as it
   // does and come straight after one another (silence is left out of the
   // sound, so its neighbours may not). So each frame is in one clip, and a
   // clip's score is its best frame's.
   quick_sort(frames, frames_count, sizeof(_SRCH_Frame), _SRCH_FrameIsWorse);
   F32* times = track->times;
   F32  gap = (F32)(step * 1.5);

   for (U64 k = 0; k < frames_count; k += 1) {
      U64 best = frames[k].idx;
      F32 score = frames[k].score;
      if (clip_of[best] != -1) {
         continue;
      }
      if (*count == SRCH_MAX_HITS && score <= hits[*count - 1].score) {
         break; // the rest are worse still
      }
      U64 first = best;
      U64 last = best;
      clip_of[best] = (S64)k;
      while (first > 0 && clip_of[first - 1] == -1 && scores[first - 1] >= score - margin &&
             times[first] - times[first - 1] <= gap) {
         first -= 1;
         clip_of[first] = (S64)k;
      }
      while (last + 1 < track->count && clip_of[last + 1] == -1 && scores[last + 1] >= score - margin &&
             times[last + 1] - times[last] <= gap) {
         last += 1;
         clip_of[last] = (S64)k;
      }

      // From its first frame to the end of its last. A clip found by its
      // frames is padded by a second each side, so it shows what led up to
      // it and what came after; a stretch of sound is long enough as it is.
      F64 pad = is_sound ? 0.0 : 1.0;
      F64 video_end = times[track->count - 1] + step;

      SRCH_Hit hit = {0};
      hit.video_idx = video_idx;
      hit.start_s = Max(0.0, (F64)times[first] - pad);
      hit.end_s = Min(video_end, (F64)times[last] + step + pad);
      hit.best_s = is_sound ? times[best] + step * 0.5 : times[best];
      hit.score = score;
      hit.by_sound = is_sound;
      _SRCH_Insert(hits, count, hit);
   }
   ScratchEnd(scratch);
}

internal SRCH_Results
SRCH_Run(Arena* arena, SRCH_Search* search, LIB_Library* library, String8 query) {
   SRCH_Results result = {0};
   F32          q[EMB_DIM];
   F32          sound_q[EMB_DIM];
   F32          about_sound = 0;
   B32          current = (search->library_gen == library->generation);
   U64          begin_us = NowTimeUS();
   B32          by_pictures = (query.size != 0 && current && search->frame_count != 0 && EMB_QueryVector(search->model, query, q));
   // The sound only for words that are about sound.
   B32 by_sound = (query.size != 0 && current && search->sound_count != 0 &&
                   EMB_SoundQueryVector(search->model, query, sound_q, &about_sound) && about_sound >= SRCH_SOUND_WORDS);
   F32 words_ms = (F32)(NowTimeUS() - begin_us) / 1000.0f;
   if (query.size == 0) {
      // No hits.
   } else if (!by_pictures && !by_sound) {
      result = _SRCH_ByName(arena, library, query);
   } else {
      Temp      scratch = ScratchBegin(&arena, 1);
      SRCH_Hit* found = PushArray(scratch.arena, SRCH_Hit, SRCH_MAX_HITS);
      U64       found_count = 0;
      for (U64 video_idx = 0; video_idx < search->video_count; video_idx += 1) {
         _SRCH_Video* video = &search->videos[video_idx];
         if (by_pictures && video->pictures.count != 0) {
            _SRCH_Clips(found, &found_count, video_idx, &video->pictures, q, 0);
         }
         if (by_sound && video->sound.count != 0) {
            _SRCH_Clips(found, &found_count, video_idx, &video->sound, sound_q, 1);
         }
      }

      // A clip of frames and a clip of sound that both match well and are at
      // the same time in the same video are one hit: each with the best of
      // the other kind that it overlaps, the best clips choosing first. It
      // runs from where the first of them starts to where the last ends,
      // and its best moment is the frames'.
      SRCH_Hit* hits = PushArray(arena, SRCH_Hit, SRCH_MAX_HITS);
      U64       count = 0;
      B8*       taken = PushArray(scratch.arena, B8, SRCH_MAX_HITS);
      for (U64 i = 0; i < found_count; i += 1) {
         if (taken[i]) {
            continue;
         }
         SRCH_Hit hit = found[i];
         for (U64 k = i + 1; k < found_count && found[k].score >= SRCH_BOTH_FLOOR; k += 1) {
            SRCH_Hit* other = &found[k];
            if (!taken[k] && other->video_idx == hit.video_idx && other->by_sound != hit.by_sound &&
                other->start_s < hit.end_s && hit.start_s < other->end_s) {
               taken[k] = 1;
               hit.best_s = hit.by_sound ? other->best_s : hit.best_s;
               hit.start_s = Min(hit.start_s, other->start_s);
               hit.end_s = Max(hit.end_s, other->end_s);
               hit.score += SRCH_BOTH_SHARE * other->score;
               hit.by_sound = 0;
               hit.by_both = 1;
               break;
            }
         }
         _SRCH_Insert(hits, &count, hit);
      }
      ScratchEnd(scratch);

      // The clips far below the best found the way they were are not hits:
      // by its frames, by its sound and by both are each their own way, so a
      // good clip of sound does not put out the best of the frames.
      F32 best[3] = {0};
      B32 has_best[3] = {0};
      U64 kept = 0;
      for (U64 i = 0; i < count; i += 1) {
         U64 way = hits[i].by_both ? 2 : hits[i].by_sound ? 1 : 0;
         if (!has_best[way]) {
            has_best[way] = 1;
            best[way] = hits[i].score;
         }
         if (hits[i].score >= SRCH_KEEP * best[way]) {
            hits[kept++] = hits[i];
         }
      }
      count = kept;
      result.v = hits;
      result.count = count;
   }
   result.about_sound = about_sound;
   result.words_ms = words_ms;
   return result;
}

internal void
SRCH_SaveResults(SRCH_Results* results, LIB_Library* library, String8 query, String8 file_path) {
   Temp        scratch = ScratchBegin(0, 0);
   String8List lines = {0};
   Str8ListPushF(scratch.arena, &lines, "%S\n", query);
   for (U64 i = 0; i < results->count; i += 1) {
      SRCH_Hit* hit = &results->v[i];
      Str8ListPushF(scratch.arena, &lines, "%llu\t%llu\t%llu\t%llu\t%u\t%S\n", (unsigned long long)(hit->start_s * 1000.0 + 0.5),
                    (unsigned long long)(hit->end_s * 1000.0 + 0.5), (unsigned long long)(hit->best_s * 1000.0 + 0.5),
                    (unsigned long long)(Max(hit->score, 0.0f) * 100000.0f + 0.5f), (hit->by_sound ? 1u : 0u) | (hit->by_both ? 2u : 0u),
                    library->videos[hit->video_idx].path);
   }
   WriteDataToFilePath(file_path, Str8ListJoin(scratch.arena, &lines, 0));
   ScratchEnd(scratch);
}

internal B32
SRCH_LoadResults(Arena* arena, LIB_Library* library, String8 query, String8 file_path, SRCH_Results* out) {
   Temp    scratch = ScratchBegin(&arena, 1);
   String8 data = DataFromFilePath(scratch.arena, file_path);
   U64     pos = 0;
   String8 lines[SRCH_MAX_HITS + 1] = {0};
   U64     line_count = 0;
   while (pos < data.size && line_count < ArrayCount(lines)) {
      U64 line_start = pos;
      while (pos < data.size && data.str[pos] != '\n') pos += 1;
      lines[line_count++] = Str8Substr(data, R1U64(line_start, pos));
      pos += 1;
   }
   // The first line is the query: two queries could have the same file.
   B32 result = (line_count != 0 && Str8Match(lines[0], query, 0));
   if (result) {
      MemoryZeroStruct(out);
      out->v = PushArray(arena, SRCH_Hit, line_count);
      for (U64 l = 1; l < line_count; l += 1) {
         // Five numbers, then the video's path.
         U64 numbers[5] = {0};
         U64 at = 0;
         for (U64 n = 0; n < 5; n += 1) {
            while (at < lines[l].size && CharIsDigit(lines[l].str[at], 10)) {
               numbers[n] = numbers[n] * 10 + (U64)(lines[l].str[at] - '0');
               at += 1;
            }
            at += 1;
         }
         String8 path = Str8Skip(lines[l], at);
         for (U64 v = 0; v < library->video_count; v += 1) {
            if (Str8Match(library->videos[v].path, path, 0)) {
               SRCH_Hit* hit = &out->v[out->count++];
               hit->video_idx = v;
               hit->start_s = (F64)numbers[0] / 1000.0;
               hit->end_s = (F64)numbers[1] / 1000.0;
               hit->best_s = (F64)numbers[2] / 1000.0;
               hit->score = (F32)numbers[3] / 100000.0f;
               hit->by_sound = (numbers[4] & 1) != 0;
               hit->by_both = (numbers[4] & 2) != 0;
               break;
            }
         }
      }
   }
   ScratchEnd(scratch);
   return result;
}
