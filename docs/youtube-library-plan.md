# Plan: yt-dlp downloads, music library and playlists

Status: implemented in Fireplace 1.1.11 · 2026-12-16 · Internal planning document (not packaged)

[Features in detail](features.md) · [Development](development.md)

## 1. Goals

1. Download audio from any site yt-dlp supports as MP3 into the Fireplace music library. The feature is called
   **yt-dlp downloads**, not YouTube downloads.
2. Keep yt-dlp **and its download address** out of every Fireplace package. The user enters a GitHub repository
   URL in the **yt-dlp downloads** card of the web remote. Fireplace resolves the newest release for its own
   architecture, verifies the file and stores it under `~/.fireplace/yt-dlp/`.
3. Queue URLs from the remote and download them one at a time in a background task. A failed job shows the
   complete yt-dlp output.
4. Turn the music card into a library manager with metadata, search, editing, deletion and playlists.
5. Let a paired browser download any MP3 from the library.

### Non-goals

- Shipping, bundling or linking yt-dlp, ffmpeg or a JavaScript runtime.
- Video playback, live streams, or streaming audio without saving it first.
- Sign-in, browser cookies, or age-restricted and members-only content.
- Formats other than MP3. dr_mp3 remains the only decoder.
- Exporting a playlist as a ZIP file and HTTPS for the remote.

### Constraint: the URL must not ship

Packaged files must not contain the yt-dlp repository URL. This covers the binary, `assets/`, `README.md`,
`docs/features.md` and `docs/development.md`, because `make package` and `build.sh` copy all of them.
The remote's input placeholder stays generic (`https://github.com/owner/repository`). User documentation says
"Enter the GitHub address of the yt-dlp project". This plan names the upstream repository for reference only.
The Makefile does not copy it into any package.

## 2. Decisions

| # | Question | Decision |
| --- | --- | --- |
| D1 | Which URLs can be queued? | Any `http` or `https` URL that yt-dlp supports. The feature is named **yt-dlp downloads** |
| D2 | Require the code on the fire display to change the source URL? | Yes |
| D3 | Update yt-dlp automatically? | No. **Check for updates** and **Update** buttons only |
| D4 | Write edited title and artist back into ID3 tags? | No. Only the index changes. Downloads use the edited title in the filename |
| D5 | MP3 quality? | `--audio-quality 2` (about 190 kbit/s VBR) |
| D6 | Verify the GPG signature of `SHA2-256SUMS`? | No. SHA-256 integrity plus D2 |
| D7 | Expand playlist URLs into jobs? | Later. v1 passes `--no-playlist` |
| D8 | Offer a GitHub installer for Deno? | Later. v1 detects Deno and shows an install hint |
| D9 | Debian dependency on ffmpeg? | `Suggests: ffmpeg`. `curl` becomes a hard dependency |

## 3. External facts this plan relies on

These were checked against yt-dlp release `2026.12.12` and the upstream README and EJS wiki on 2026-12-16.

| Fact | Consequence |
| --- | --- |
| `https://github.com/<owner>/<repo>/releases/latest` redirects with 302 to `…/releases/tag/<tag>` | Resolve the newest release without the GitHub API, JSON parsing or API rate limits |
| Release assets include `yt-dlp_macos` (universal, 10.15+), `yt-dlp_linux_aarch64` and `yt-dlp_linux` (x86_64), each a single file of about 40 MB | Use one standalone executable per platform |
| `armv7l` exists only as `yt-dlp_linux_armv7l.zip` | Not supported. Fireplace packages target arm64 only |
| Each release has `SHA2-256SUMS` (`<hash>  <name>` lines) | Verify the download before installing it |
| ffmpeg and ffprobe are required to extract audio as MP3 | Detect them and show install hints. Fireplace never downloads them |
| Full YouTube support needs a JavaScript runtime. **Deno ≥ 2.3** is enabled by default. Node ≥ 22 and QuickJS need `--js-runtimes` | Debian Bookworm ships Node 18, so recommend Deno on the Pi. Detect it and pass the path explicitly |
| Official executables bundle the yt-dlp-ejs scripts | No `--remote-components` needed |
| `--download-archive FILE` skips entries already listed as `<extractor> <id>` and appends new ones after success | Detect duplicates on every site and learn the new entry's key without parsing URLs |
| Machine-readable output should come from `--print`, `--progress-template` and similar options, not from normal stdout | Parse only template lines Fireplace defines. Store everything else verbatim |

## 4. User experience

### yt-dlp downloads card

**Setup**

- **yt-dlp GitHub address** field and **Install** button. The button shows a six-digit code on the fire,
  and the user enters it to confirm the source (D2).
- After installing, the card shows the release tag, the version yt-dlp reports, the repository and the SHA-256 of the
  installed file. Buttons: **Check for updates**, **Update to …** (once a newer tag is known), **Change source** and
  **Remove**.
- A dependency list shows ✓ or ✗ for **ffmpeg**, **ffprobe** and a **JavaScript runtime**, with install hints.
  A missing ffmpeg blocks downloads. A missing runtime only shows a warning, because many sites need none.
- A failed install or check shows its error and **Show output** with the full curl and yt-dlp output.

**Download queue**

- **URL** field and **Download** button. The job appears at once in the list.

| Status | Shows | Actions |
| --- | --- | --- |
| Queued | URL | Cancel |
| Downloading | Title, percentage, size, time left | Cancel |
| Converting | "Converting to MP3" | Cancel |
| Added | Track title | Play, Show output, Remove |
| Already in library | — | Show output, Remove |
| Failed | First error line (`ERROR: …`) | **Show output**, Retry, Remove |
| Canceled | — | Retry, Remove |

- **Show output** opens a dialog with the shell-quoted command line, the complete combined stdout and stderr,
  and the exit status or signal. **Copy output** falls back to `execCommand` when the Clipboard API is unavailable.
- **Clear finished** removes every row that is not queued or running.

### Library and playlists

The Music card shows the current title, artist, elapsed and total time, transport controls, the source
(**Library** or a playlist), **Shuffle**, **Repeat** and the music volume. **Library** opens a dialog with

- search across title, artist and album, and sorting by **Title**, **Artist**, **Recently added** or **Duration**
- rows with title, artist, duration and a source badge (**Upload** or **yt-dlp**)
- row actions: **Play**, **Add to playlist**, **Download MP3**, **Edit details** (title, artist, album) and
  **Delete**, which asks for confirmation
- **Upload MP3**, **Rescan folder** and storage usage (library size and free disk space)
- a **Playlists** tab: create, rename, delete, open, play, remove entries and reorder with up and down buttons

Downloads, the library and playlists are shared by all paired browsers.

## 5. Architecture

```text
Browser ──HTTP──▶ Remote ──▶ Ytdlp (worker thread) ──fork/exec──▶ curl, yt-dlp (▶ ffmpeg, deno)
                    │           │ import finished MP3
                    ├──▶ Library ◀┘  (track index, ID3, playlists; own mutex, no slow work under it)
                    └──▶ Music (decoder thread) ──▶ FireAudio callback (try_lock only)
```

| New file | Responsibility |
| --- | --- |
| `src/process.{hpp,cpp}` | Start a child with an argv vector, capture output line by line, cancel, timeout |
| `src/digest.{hpp,cpp}` | Incremental SHA-256 (CommonCrypto or GLib), shared with `pairings.cpp` |
| `src/id3.{hpp,cpp}` | Read title, artist and album from ID3v2.2–2.4 and ID3v1 |
| `src/library.{hpp,cpp}` | Track index with stable IDs, metadata, upload and import, delete, rescan, playlists, persistence |
| `src/ytdlp.{hpp,cpp}` | Installer, dependency detection, job queue, worker thread, logs |

- `Music` keeps playback only. It plays a *play order* of track IDs from `Library`. It never calls `Library`
  while holding the mutex that the audio callback try-locks.
- `Remote` handles library, playlist, download and yt-dlp routes outside its display lock. The render loop
  calls `Remote::state()` every frame, and slow work under that lock would stall the fire.
- `text.hpp` gains `jsonString()` and `cleanText()`. ID3 tags and yt-dlp output can contain control characters
  and invalid UTF-8, which `std::quoted` does not escape.

## 6. Storage under `~/.fireplace`

```text
~/.fireplace/
  music/                  MP3 files (unchanged, still scanned at launch)
  library.tsv             track index
  playlists.tsv           playlists
  yt-dlp/                 0700, checked before every exec
    source                the GitHub repository URL the user confirmed
    release               tag, asset, SHA-256, reported version, latest known tag
    bin/yt-dlp            installed executable, 0700
    jobs.tsv              queue and history (last 100 jobs)
    logs/<job>.log        complete output per job, logs/0.log for the last install or check
    work/<job>/           staging directory, deleted after the job
    tmp/                  TMPDIR for yt-dlp (PyInstaller extracts here), emptied at launch
    cache/                yt-dlp --cache-dir
```

Files are written to a temp file and published with `rename`. TSV fields are percent-encoded, and each file starts with a
format header.

## 7. Installing yt-dlp

1. **Validate the URL.** Accept only `https://github.com/<owner>/<repo>` with an optional trailing slash, where
   `owner` matches `[A-Za-z0-9-]{1,39}` and `repo` matches `[A-Za-z0-9._-]{1,100}`.
2. **Confirm on the fire.** `action=code` shows `yt-dlp 123 456` on the display for 60 seconds and wakes a sleeping
   Pi screen. `action=source` must carry that code. Five wrong codes cancel it.
3. **Resolve the release.** Request `<repo>/releases/latest` without following redirects. The `Location` must be
   `https://github.com/<same owner>/<same repo>/releases/tag/<tag>`, compared case-insensitively, with `tag`
   matching `[A-Za-z0-9._-]{1,64}`.
4. **Select the asset** from Fireplace's compile-time target: `yt-dlp_macos` on macOS, `yt-dlp_linux_aarch64` on
   Linux arm64 and `yt-dlp_linux` on Linux x86_64. Other targets report that no standalone build exists.
5. **Download** the asset (up to 200 MB) and `SHA2-256SUMS` (up to 64 KB) with `/usr/bin/curl --fail --proto =https`.
6. **Verify** the SHA-256 against the matching line.
7. **Smoke test** `yt-dlp --version` with a 60-second timeout. It must exit 0.
8. **Activate** with `chmod 0700` and `rename` over `bin/yt-dlp`.

**Check for updates** repeats step 3 and stores the latest tag. **Update** repeats steps 3–8. **Remove** deletes
the executable, `source` and `release` and keeps jobs and logs.

**Dependencies:** Finder-launched apps get `PATH=/usr/bin:/bin:/usr/sbin:/sbin`. Search `PATH`, `/opt/homebrew/bin`,
`/usr/local/bin` and `~/.deno/bin` for `ffmpeg`, `ffprobe`, `deno`, `node` and `qjs`. Pass the results with
`--ffmpeg-location` and `--js-runtimes`. Check Deno ≥ 2.3 and Node ≥ 22. Detection runs when the card opens and
before each job.

## 8. Download queue

- One job runs at a time. Install, check and update share the worker and wait for the current job.
- The queue survives restarts. A job that was running at shutdown returns to the queue.
- Limits: 50 queued jobs and 100 in the history. URLs use `http` or `https`, are at most 2000 bytes long and contain
  no whitespace or control characters. The same URL cannot be queued twice at once.
- At least 512 MiB must be free before a job starts.

```text
<home>/yt-dlp/bin/yt-dlp
  --ignore-config --no-plugin-dirs --color never --newline --progress-delta 1
  --progress-template "download:[fireplace] %(progress.downloaded_bytes)s %(progress.total_bytes,progress.total_bytes_estimate)s %(progress.eta)s %(info.title)s"
  --progress-template "postprocess:[fireplace-post] %(progress.postprocessor)s %(progress.status)s"
  --no-playlist --match-filters "!is_live & duration<=?7200"
  --socket-timeout 30 --no-mtime --download-archive <work>/archive.txt
  -f bestaudio/best -x --audio-format mp3 --audio-quality 2 --embed-metadata
  [--ffmpeg-location <dir>] [--no-js-runtimes --js-runtimes <name>:<path>]
  --cache-dir <home>/yt-dlp/cache -P <work> -P temp:<work>/tmp -o "audio.%(ext)s"
  -- <url>
```

- `archive.txt` starts with the source keys of every library track. yt-dlp skips those and appends the new key
  after a successful download.
- Exit 0 without `audio.mp3` is a failure, unless the output says the entry was already recorded in the archive.
- The child runs in its own process group with nice 10 and only stdin, stdout and stderr open. Cancel sends `SIGTERM`
  to the group, then `SIGKILL` after 3 seconds. Jobs time out after 45 minutes.
- `[fireplace]` lines update progress and are left out of the log except the last one. Everything else is stored
  after removing escape sequences and invalid UTF-8. Logs over 1 MiB keep the first and last 512 KiB.
- Import reads ID3 tags, derives a safe unique filename from the title, checks that dr_mp3 can decode the file and
  publishes it with `link()`.

## 9. Library and playback

- Tracks have stable numeric IDs. Playlists and the API never use filenames.
- Launch and **Rescan folder** reconcile the index with `music/`. New files get IDs and ID3 metadata. Missing files
  leave the index and every playlist.
- Durations are calculated in a background thread and cached with the file size and mtime.
- **Delete** unlinks the file, removes it from playlists and moves playback on if the track was playing.
- Playlists hold up to 1000 entries, duplicates allowed. There are at most 100 playlists, with names up to 60 characters.
- The source is the library (title order) or a playlist. **Shuffle** keeps the current track first. **Repeat**
  keeps its current meaning. Edits to the source keep the current track playing.
- The status keeps `track` and `tracks` filenames for one release so that open tabs keep working after an upgrade.

## 10. HTTP API

POST bodies are form-encoded with `X-Fireplace: 1` and at most 2048 bytes. Every route requires pairing.

| Method and path | Parameters | Result |
| --- | --- | --- |
| `GET /api/ytdlp` | — | Source, release, task, dependencies, jobs |
| `POST /api/ytdlp` | `action=code` | `{"seconds":60}` and the code on the fire |
| | `action=source&url=…&code=…` | Saves the source and starts the install. 400 invalid URL, 403 wrong code, 410 no code |
| | `action=install` · `update` · `check` · `uninstall` · `detect` | 202, 409 while another task runs |
| | `action=queue&url=…` | `{"id":N}`. 400 invalid URL, 409 duplicate or queue full, 412 yt-dlp missing |
| | `action=cancel` · `retry` · `remove&id=…`, `action=clear` | 204, 404 or 409 |
| `GET /api/ytdlp/log?id=…` | `0` for the last install or check | `text/plain; charset=utf-8` |
| `GET /api/library` | — | Tracks, playlists, revision, size and free space |
| `POST /api/library` | `action=edit&id=…&title=…&artist=…&album=…` · `delete&id=…` · `rescan` | 204 |
| `POST /api/playlist` | `action=create&name=…` · `rename&id&name` · `delete&id` · `add&id&tracks=1,2` · `remove&id&index` · `move&id&from&to` | 204 or `{"id":N}` |
| `POST /api/music` | existing, `select` and `play` with a track ID, `source=library\|<id>`, `shuffle=0\|1` | 204 |
| `GET /api/download?id=…` | — | MP3 attachment |

`/api/messages` adds `ytdlp.revision` and `music.libraryRevision`. The browser fetches the details only when a
revision changes.

## 11. Security and privacy

- Fireplace now connects to the internet, but only to GitHub after the user confirms a source and to the sites in
  queued URLs. The network section of `features.md` says so.
- Anyone who controls the source URL can make the fireplace computer run any executable. Changing it needs the code on
  the display. Before every exec, `yt-dlp/` and the executable must belong to the user and must not be writable by others.
- Argv only, no shell. `--` precedes the URL. The output template is fixed and `--ignore-config` applies.
- The API takes numeric track and job IDs. The server builds every path itself.
- Logs may contain URLs and titles and are visible to every paired browser.
- The card and `features.md` say "Only download content you have the right to download."

## 12. Testing

| Test | Covers |
| --- | --- |
| `tests/test_library.cpp` | ID3 variants, `jsonString`, index persistence, rescan, edit, delete, playlists, play order, shuffle, SHA-256 |
| `tests/test_ytdlp.cpp` | URL validation, process helper (output, exit codes, cancel of a process group, timeout), full install through a fake curl that serves a fake yt-dlp, checksum mismatch, queue, progress, failure output, duplicates, import, persistence |
| `tests/test_remote.cpp` | Authorization of every new route, body limit, download headers, playlists, the display code for the source |
| `tests/test_audio.cpp` | Playback from the new library |

Manual checks: install and download on macOS from Finder and on a Pi 4. While a long video converts on the Pi,
`--frames 600` must stay at or above 28 fps.

## 13. Delivery

All phases ship as one change set with one patch bump: foundations (`process`, `digest`, `id3`, `Library`),
the installer, the queue, the library manager, playlists, then documentation.
