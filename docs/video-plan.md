# Plan: Videos

Status: implemented in Fireplace 1.1.18 · 2026-12-22 · Internal planning document (not packaged)

[Features in detail](features.md) · [Development](development.md) · [yt-dlp and music plan](youtube-library-plan.md)

## 1. Goals

1. Download videos from any site yt-dlp supports, using the yt-dlp installation Fireplace already manages.
2. Play them on the fireplace display with sound, controlled from the web remote. The fire returns afterwards.
3. Keep videos in their own library, separate from the music: one list with a search field, opened with a **Library** button.

### Non-goals

- Playlists, shuffle, repeat, artists, albums, tag editing, uploads and folder rescans for videos.
- Playing the video in the browser, live streams, subtitles, thumbnails and resuming at the last position.
- Linking or bundling a video decoder.

## 2. Decisions

| # | Question | Decision |
| --- | --- | --- |
| D1 | Where does a video play? | On the fireplace display, like music plays on the fireplace computer |
| D2 | How is it decoded? | By the installed `ffmpeg` in a child process. Downloads need ffmpeg anyway, so there is no new dependency and nothing to bundle |
| D3 | One or two ffmpeg processes? | Two: one for the picture, one for the sound. A full buffer in one can't block the other |
| D4 | What keeps picture and sound together? | The samples the audio device has played. Without sound, a steady clock |
| D5 | What happens to the fire? | It is held: wood, flame colors and message timers stop, as with the fire switched off |
| D6 | What happens to music and crackle? | Both are silent while a video is open. Music continues at the same position afterwards |
| D7 | Resolution? | Up to 1080p60 on a Mac, 720p30 on ARM Linux, matching the 1280-pixel render limit. H.264 is preferred within that |
| D8 | Second download queue? | No. The existing worker runs music and video jobs in turn. Each job knows its kind |
| D9 | Index format? | `videos.tsv`, like the music index. Search runs in the browser, as it does for music |

## 3. What exists and what changes

| File | Today | Change |
| --- | --- | --- |
| `src/ytdlp.cpp` | Installer, queue, logs. `download()` always creates an MP3 | Job kind, video arguments, ffprobe check, import into the video library |
| `src/process.cpp` | Runs a child and reads its output as lines | `ProcessStream` for binary output. Shared `launch()`, `toolFolders()`, `findTool()` |
| `src/library.cpp` | MP3 index with playlists | Only the "publish under a free name" step moves to `store.hpp` for reuse |
| `src/audio.cpp` | Mixes crackle and music | Mixes the video sound and holds the music while a video is open |
| `src/renderer.cpp` | Draws the hearth | `drawVideo()`: three textures, YUV to RGB, letterboxed, PIN on top |
| `src/remote.cpp` | All routes | `GET /api/videos`, `POST /api/video`, `video` in the status, held fire |
| `src/main.cpp` | Render loop, keys | Shows the video instead of the fire. **Space** pauses it, **V** closes it |
| `assets/*` | Music and yt-dlp cards | **Videos** card: player, URL field, downloads; **Video library** dialog: search, list |
| `src/video_library.{hpp,cpp}` | – | New: index, import, delete |
| `src/video.{hpp,cpp}` | – | New: decoder threads, clock, controls |

## 4. Download

```text
yt-dlp … --match-filters "!is_live & duration<=?14400" -f "bv*+ba/b" -S "res:1080,fps:60,vcodec:h264,acodec:aac"
       --merge-output-format mp4/mkv --embed-metadata … -o "video.%(ext)s" -- <url>
```

- `ffprobe` checks the result for a video stream and reads the title, channel and duration.
- The download archive holds only the keys of the video library, so one URL can be saved as music and as a video.
- Limits: 4 hours of video, 3 hours of download time, 2 GB free before starting. A running download stops when
  less than 512 MB is left, so a long video can't fill the Pi's SD card.

## 5. Playback

```text
ffmpeg (picture, yuv4mpegpipe) ─▶ picture thread ─▶ 6 frames ─▶ VideoPlayer::frame() ─▶ Renderer::drawVideo()
ffmpeg (sound, 48 kHz stereo)  ─▶ sound thread   ─▶ 1 s ring ─▶ VideoPlayer::mix()   ─▶ FireAudio callback
```

- YUV4MPEG announces the frame size and rate, so nothing has to be probed first.
- Playback starts once both buffers are filled. If the picture falls 0.75 s behind, both wait for it to catch up.
- Seeking restarts both processes at the new position. The last picture stays until the new one arrives.
- The fire stays visible until the first picture is ready, and returns when the video ends, stops or fails.
- The audio callback only try-locks. Neither ffmpeg nor the library is touched while holding the player's lock.

## 6. HTTP API

| Method and path | Parameters | Result |
| --- | --- | --- |
| `GET /api/videos` | – | Videos, revision, size and free space |
| `POST /api/video` | `action=play&id=…` | 204, 404 unknown video, 412 ffmpeg missing. Wakes a sleeping Pi display |
| | `action=pause` · `resume` · `stop` · `seek&value=<ms>` | 204, 409 without an open video |
| | `action=delete&id=…` | 204, 404 or 500. Closes the video first if it is playing |
| `POST /api/ytdlp` | `action=queue&kind=video&url=…` · `clear&kind=video` | As for music |
| `POST /api/settings` | `name=videoVolume&value=0..100` | 204 |

`/api/state` and `/api/messages` add a `video` object with the playback state and library revision.

## 7. Verification

- `tests/test_video.cpp`: index, import, delete, playback clock, pause, seek, end, errors and shutdown, with a fake
  ffmpeg script. No real ffmpeg needed.
- `tests/test_ytdlp.cpp`: video jobs, separate archives, a file without a picture, persistence of the job kind.
- `tests/test_remote.cpp`: authorization, validation and the held fire.
- Done on 2026-12-22: a real download, playback, pause and seek on a Mac, exact colors for BT.709 test bars, the remote
  in a headless browser, and golden snapshots of the fire byte-identical.
- **Open:** frame rate and sync on a Pi 4 with its real audio output.
- Known limit: ffmpeg treats HD videos without color information as BT.601, so their colors shift slightly.
