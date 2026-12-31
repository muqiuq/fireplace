# Building and debugging Fireplace

[Back to the README](../README.md) · [Features in detail](features.md) · [Artwork](artwork.md)

## Packages

Run the build commands from the project root. On macOS, install the Xcode Command Line Tools and Homebrew,
then run `brew install sdl2 libpng`. On Raspberry Pi OS, [install the build dependencies](#build-on-the-pi).

| Command | Output |
| --- | --- |
| `./build.sh` | A Mac app on macOS or a Debian package and portable archive on Linux |
| `./build.sh pi` | The Pi package and archive, using Docker when building on macOS |
| `./build.sh all` | Both platforms on a Mac with Docker running |

The first Docker build downloads an ARM64 Debian toolchain. The resulting files are in `build/`.

- **Fireplace.app** bundles the runtime libraries, artwork and shaders. It is signed locally for the build machine’s
  architecture. Double-click it in Finder or move it to Applications.
- **fireplace-arm64.deb** includes the executable, assets, icon and launcher for the 64-bit Pi desktop.
  [Install the package](../README.md#raspberry-pi-4) to add Fireplace to the applications menu.
- **fireplace-linux-aarch64.tar.gz** runs on a 64-bit Pi desktop with the runtime libraries installed.

### GitHub Actions

Pushing a new tag such as `v1.1.6` builds two packages from the tagged commit. In **Actions → Build tagged packages**,
open the run for the tag and download the files under **Artifacts**.

- `Fireplace-macOS-arm64.zip` contains the locally signed app for Apple silicon. Unzip it before opening.
- `fireplace-arm64.deb` installs on 64-bit Raspberry Pi OS. The workflow builds it in Debian Bookworm.

The builds use the tagged commit’s `VERSION` file. Branch pushes and changes to existing tags skip both builds.
The workflow does not create a GitHub Release.

### Build on the Pi

```sh
sudo apt update
sudo apt install build-essential libsdl2-dev libgles-dev libpng-dev libpango1.0-dev libglib2.0-dev \
  libwayland-dev libwayland-bin libx11-dev libxext-dev pkg-config fonts-dejavu-core
./build.sh
sudo apt install ./build/fireplace-$(dpkg --print-architecture).deb
```

To create just the archive for the current Linux architecture, run `make package`.

### Portable archive

Copy `build/fireplace-linux-aarch64.tar.gz` to a 64-bit Raspberry Pi OS desktop. From the folder containing the archive, run

```sh
tar -xzf fireplace-linux-aarch64.tar.gz
./fireplace/fireplace
```

Keep the executable and its `assets` directory together. The binary needs SDL2, libpng16, GLib, Pango/Cairo,
DejaVu fonts, the GLES runtime, libwayland-client, libX11 and libXext. The build dependencies above also install
the runtime libraries. yt-dlp downloads also need `curl` and `ffmpeg`. Playing videos needs `ffmpeg`.

## Display and performance

The Mac app starts in a resizable 1434 × 600 window. On ARM Linux the app opens fullscreen at the desktop
resolution, targets 30 fps and renders at up to 1280 pixels wide to limit the shader workload. A 3440 × 1440
ultrawide shows almost the entire hearth. On a 16:9 screen, Fireplace crops the sides to preserve the proportions
of the logs. The app asks SDL to keep the display awake while running.

Use a graphical desktop with hardware-accelerated OpenGL ES 3.0 on the Pi. To measure performance after a source
build, run

```sh
./build/release/fireplace --frames 300
```

Check the GPU name printed at startup. If it says `llvmpipe`, the system is rendering in software.
If performance falls below 30 fps, try `--max-width 960`. For finer detail, try `--max-width 1600` or
`--max-width 0` for native resolution.

## Debug on macOS

Open this folder in VS Code with the Microsoft C/C++ extension and press **F5**. The launch task builds an
unoptimized executable with symbols. To debug directly in Terminal, run

```sh
make -j4 debug
lldb -- build/debug/fireplace --windowed
```

```text
(lldb) breakpoint set -n Fire::advance
(lldb) run
(lldb) frame variable tick
(lldb) breakpoint disable 1
(lldb) continue
```

When running from the build tree, edit `assets/fire.frag` and press **R** to see changes immediately. The Finder app
uses a private copy of the assets, so rebuild it with `make app` to pick up changes.

## Verification

- `make test` checks the simulation, fuel consumption, flame colors, daily and overnight screen schedules, remote API, persistent pairing, lettering,
  crackle, MP3 uploads and playback, ID3 tags, the library index, playlists, the yt-dlp installer and download queue, the video library and video playback
  without opening a window or playing through speakers. The yt-dlp tests use a fake `curl` and a fake yt-dlp script
  and never touch the network. The video tests use a fake ffmpeg script. The remote test uses
  loopback only. Run `build/release/test_remote --expiry` to also test the full 60-second PIN expiration.
- `make smoke` exercises the graphics path at two aspect ratios and with flame colors, and writes PNGs under
  `build/release/`. It needs a display session.
- `make sanitize` runs both checks with AddressSanitizer and UndefinedBehaviorSanitizer.

For a repeatable frame at a chosen size, use

```sh
./build/release/fireplace --snapshot build/fire.png --size 3440x1440 --max-width 0 --fps 30 --frames 60
```

Snapshot mode advances at the chosen frame interval and saves the final frame. It skips audio and the web remote.
It uses a hidden SDL window and still needs a graphics context.

## Rendering

`src/fire.cpp` moves three layers of burning gas through a 288 × 120 velocity field at 60 simulation steps per
second. The solver applies buoyancy, pressure correction and vorticity confinement. Sparks sample the same flow. A
blurred copy of the gas field drives reflected light on the hearth.

Flame colors from `src/chemistry.hpp` travel in a separate dye field that follows the same air but never changes it.
The gas, sparks and wood stay identical with or without chemicals. `src/renderer.cpp` compiles `assets/fire.frag`
twice. The variant with `#define CHEMISTRY` recolors the flames and runs only while dye remains. Without chemicals
the preprocessor removes every color change. Before changing the flames, save snapshots with the commands under
[Verification](#verification) and compare them byte for byte afterwards. Snapshot mode is deterministic.

`src/hearth.cpp` tracks the position, angle, grain and age of each piece of wood. Each log pivots about its lower
end as its supports crumble. The front piece also settles with the wood under it. Hot fragments fall through the
updraft and cool in the ash. The flame sources follow the receding stack. `assets/fire.frag` uses the wood grain and
a separate erosion pattern to reveal glowing fissures, form ash and burn away the edges. The remaining wood blocks
flames behind it. macOS uses desktop OpenGL and Linux uses OpenGL ES. See [artwork notes](artwork.md) for the
generated source assets and prompts.

MP3 playback uses David Reid’s dr_mp3 0.7.4, included with its license in `src/vendor/dr_mp3.h`. `src/library.cpp`
indexes the music folder and reads ID3 tags with `src/id3.cpp`. `src/ytdlp.cpp` runs curl and yt-dlp through
`src/process.cpp`, which starts each child in its own process group with only stdin, stdout and stderr open. The remote uses
cpp-httplib 0.28.0, included under its MIT license in `src/vendor/`. The app rasterizes text with Core Text on macOS
and Pango/Cairo on Linux. Glyph coverage depends on installed fonts. The 40-character limit counts Unicode code
points, so a combined emoji may take multiple places.

`Ytdlp::Impl::learn()` reacts when YouTube blocks a download. The job goes back to the queue, `ready()` skips YouTube jobs until the pause is over, and
the end of the pause is saved in the first line of `jobs.tsv`. `blockedBy()` knows the error messages of yt-dlp, so look there if they change.
`youtubeCookies()` passes on only complete lines for YouTube, because yt-dlp prints broken ones, and every paired phone can read the output.

Videos play through two `ffmpeg` child processes that `src/video.cpp` starts for each video and each seek: one sends
pictures as YUV4MPEG, the other sound as 48 kHz samples. The samples taken by the audio callback drive the clock, and
without a sound device a steady clock takes over. `Renderer::drawVideo` converts the pictures to RGB in a shader.
Fireplace links no video decoder. `src/video_library.cpp` keeps the index.

`src/slot.cpp` holds the slot machine's rules, credit and timing. Amounts are in credits. A game is a chain of phases with
fixed lengths, and whoever looks at the machine first works through everything that has happened since. Light and reels are
drawn when a game starts, and every field and position is equally likely. The bet is saved before the light starts.
Prizes wait in a pending amount until they are shown, and a background thread saves them, so drawing never waits for the
disk. Phones ask `GET /api/slot` for a short status, which never contains results that aren't on the display yet.

`src/roulette.hpp` holds the rules of the second machine. It is a phase of the same `SlotMachine`, which owns the money.

With personal accounts, every player has a `Seat` with their own chips. `SlotMachine::roll()` marks a player as ready. When all are, it
saves the bets and the prizes first and then starts the ball. When the time for the last bets is over, the render loop starts the ball,
and the background thread saves at the same moment, long before anybody can see the result. The prizes wait as
`Purse::pending`, so a power cut can't take them away.

`src/purses.cpp` keeps a purse for each player, found by the digests of the pairings of their browsers, which never leave the server. The
purses are lines of `slot.tsv`, so a payment between the machine and a purse is one atomic write. While somebody plays the slot machine with
a personal account, their credits are in the machine, and `Purses::player` says whose they are. Everything that moves money
holds `saving` and then `lock`.

`SlotMachine::account()` decides which purse a browser uses. All admins use the key `admin` instead of their own, unless
`separate()` says otherwise. `offer()` makes a code of eight digits, and `link()` fuses the two accounts. The routes are `offer`, `inspect`, `link`
and `unlink`, for admins also `separate` and `absorb`, on `POST /api/slot`. The page draws the QR code itself (`qrModules()` in
`assets/remote.js`, always version 3 with error correction M) and reads photos with `assets/jsqr.js`, which it only loads when needed.

The other routes are `POST /api/slot` with `open`, `leave`, `payout`, `payin`, `name`, `bet`, `wipe`, `again` and `roll`, for admins also
`personal`, `remove` and an `account` for `credit` and `reset`, and `GET /api/accounts`. HTTP 423 means that somebody else has the seat, and 422 that all places at the table are taken.

`src/cashier.cpp` makes the codes for cashing out and sends them with curl. `SlotMachine::cash()` first saves the voucher and the debit
together, then `Remote` sends the code without holding a lock, and `settle()` ends it. A voucher that is still open
after a crash or a lost answer is sent again with the same code. Only the answer to the first try can give the credits back by
itself. The routes are `cash` and, for admins, `refund` on `POST /api/slot`, `GET /api/vouchers`, and `/api/cashier` for the settings.
The tests use the installed curl and a server of their own.

`src/slot_sound.cpp` calculates the sounds and tunes, reads the chickens from `assets/chicken.wav` and mixes timed cues.
It also decodes the winner's songs `assets/king-1.mp3` to `king-4.mp3` when the machine opens for the first time, and measures their drums,
so that the show follows the music. The show lasts as long as the song. The songs for the golden egg, `assets/eternal-1.mp3` to
`eternal-4.mp3`, work the same way. `src/triumph.hpp` has a timetable for each of them, because their words come at different
moments. If you replace a song, change its times there too. The decoder itself is compiled once, in `src/mp3.cpp`.

`SlotMachine::trigger()` starts an event for the debug mode. `POST /api/slot` accepts it only from an admin, and never without
a PIN.

`src/casino.cpp` draws the scenes from `SlotMachine::View` alone. Look at any of them without playing:

```sh
build/release/fireplace --snapshot throw.png --size 1280x720 --fps 10 --frames 12 --slot flight
```

`--help` lists the scenes. `--slot triumph:3:12.5` shows the triumph of the golden egg at any moment, here 12.5 seconds into the
third song.

`src/space.cpp` draws the sky of the triumph in one pass per picture: a sphere with photographs of the Alps, Europe and
the world, from fine to coarse, then clouds, air, city lights, Moon and stars, and in a second shader the galaxies
and universes. The camera zooms out over eight powers of ten, so the shader gets its position relative to a glacier in the
Alps, and doubles prepare everything that needs more precision. A thread reads the pictures from `assets/space` while the player
still pushes, and `Renderer` forgets them after the game. On a computer with a limited render width, half of them are
smaller, and the sky gets coarser in two steps if a picture takes longer than 42 ms. JPEG files are read by Sean
Barrett's stb_image 2.34, included with its license in `src/vendor/stb_image.h`.
The page reads QR codes with Cosmo Wolfe's jsQR 1.4.0, unchanged in `assets/jsqr.js`, under the Apache License 2.0 in
`src/vendor/jsqr.LICENSE`.

`tests/test_slot.cpp` plays whole evenings through the machine with four kinds of players and
checks the payback. Run it after changing any prize or probability. `build/release/test_slot payback` runs only this part and
prints what each kind of game pays back.

<a id="controller-mode"></a>
### Controller mode

In this mode another program, the game master controller, sends the players and books the money. It always calls Fireplace, never the other way round.
`src/visits.hpp` holds the records, `src/slot.cpp` the rules, `src/remote.cpp` the routes and `src/unit.hpp` the way amounts are
written. Inside, everything still counts in credits.

**State:** the mode is on as long as `controller.tsv` exists beside `slot.tsv`. A damaged file keeps the mode on, so local money never
comes back by accident. `Impl::Aside` keeps the normal money in memory, and `slot.tsv` is only written for what was still open, such as a
code for cashing out that waits for its answer. `controller.tsv` contains
the pot, the basket, the unit and all games that have started and aren’t settled. It is written with `fsync` on the file and its
folder. The token is in `controller.token` with access rights 0600.

**A game** is a `Wager` and goes through these states:

| State | Means | On the disk |
| --- | --- | --- |
| `asked` | SPIN was tapped, or the ball should roll. The game master has three seconds | No |
| `accepted` | Its bet is booked. At the roulette table, others are still missing | No |
| `running` | Saved, then started | Yes, with the prize for an interruption |
| `finished` | Over, and the win is saved | Yes |
| `void` | It never started: no answer in time, the seat was given up or the disk failed | No |

- Nothing blocks. `askSpin()` and `askTable()` only create the wagers, also when the render loop finds that the time for the last bets is over.
  The saver thread wakes up when all answers are there (`review()`), writes the file and then starts the game (`launch()`).
- `Wager::win` holds the prize or the average prize until the game is over, which is what a restart would report. `told()` says `running` until the
  end is on the disk, and no route shows the win before the screen does.
- One wager covers everything a player stakes in one game, and its win everything the game has paid: reels, quick game, party game and pot.
- Whoever moves money holds `saving` and then `lock`, as everywhere else.

**The interface** has form data in the requests and JSON in the answers. All amounts are credits. Everything starts with `/v1/<token>`:

| Request | Fields | What it does |
| --- | --- | --- |
| `GET /casino?after=<n>` | | Returns the state. If `change` is still `n`, it waits for the next change, for two seconds at most |
| `POST /visit/<uuid>` | `game`, `name`, `balance`, `price`, `symbol`, `position`, `back` | Seats a player, or updates the name and the balance |
| `POST /visit/<uuid>/link` | | Returns `{"url":"…"}`, a link for one phone |
| `POST /visit/<uuid>/end` | `now` | Ends the visit after the running game, with `now=1` at once |
| `POST /game/<id>/accept` | `balance` | The bet is booked |
| `POST /game/<id>/refuse` | `reason` (`balance` or `closed`), `balance` | The bet is not booked |
| `POST /game/<id>/settled` | `balance` | The win, or the return of a void game, is booked. Fireplace forgets the game |

`price` is what 100 credits cost, in hundredths of the unit. `position` is `before` or `after`.

| Status | Meaning |
| --- | --- |
| 400 | A field is missing or wrong |
| 403 | Wrong token, or the mode is off |
| 404 | Unknown visit or game. `settled` accepts an unknown game |
| 409 | A video or the other game is running, or the game is in a state that doesn’t allow this, such as `accept` for a void game |
| 422 | The table is full |
| 423 | The slot machine is in use |
| 500 | The disk can’t be written |

```json
{"version":"1.1.31","change":418,"open":true,"busy":null,"disk":true,"pot":1240,
 "game":"roulette","phase":"idle","seats":{"slot":0,"roulette":5},
 "visits":[{"id":"0197…","game":"roulette","idle":4}],
 "games":[{"id":"9f3c…","visit":"0197…","game":"roulette","state":"finished","bet":200,"win":3600,"on":"red, 17","result":"17"}]}
```

`change` starts at a random number, so an old one never matches after a restart. If the game master hasn’t asked for five seconds, no bet can start.
At most four requests wait at the same time and others are answered at once. `Workers` in `src/remote.cpp` gives the server more threads
while the mode is on, so waiting requests don’t hold up the phones.
The Makefile raises `CPPHTTPLIB_LISTEN_BACKLOG` from 5 to 64. Linux drops connections above this number, and they only come back a second later.

**Phones of players** open `/#play=<code>`. The page removes the code from the address and exchanges it at `POST /api/play` for the cookie
`fireplace_play`. `GET /api/play` returns the status of the casino for this visit, and `POST` makes the moves. The cookie counts only as long as
the visit lasts, because `SlotMachine::visitor()` looks for it in the open visits.

`authenticate()` in `src/remote.cpp` decides for every other route who is asking:

| The browser has | `owner` | Rights | In the casino |
| --- | --- | --- | --- |
| A pairing | Of the pairing | Of the pairing, also as admin | Watches |
| A visit (`guest`) | A negative number, new for every visit | Of a paired phone, never an admin: `trusted()` is false and `/api/admin` and `/api/logout` return 403 | The visit |
| Both | Of the pairing | Of the pairing, also as admin | The visit |

The page has two views. `onlyCasino` shows just the casino and asks only `/api/play`. In the full view, `refresh()` runs as for a paired phone, and
`paired` in the answer says whether there is a pairing. `showView()` switches without a request that changes anything, and
`sessionStorage` keeps the view. `GET` and `POST /api/controller` are the switch for admins, with the actions `on`, `off` and `token`.
`off` needs the ids of all open games in `lose`, so nobody can lose one that the question didn’t show.

`build/release/test_slot controller` runs only the tests of this mode, in about four seconds.

## Restart and pointer

`POST /api/restart` runs the installed program with `--version` first, then `Remote::restarting()` ends the main loop.
Everything closes in the usual order, and `startAgain()` in `src/main.cpp` replaces the process with `execv`, so the
process ID stays. The path is read at launch, because Linux marks it as deleted once an update replaces the file.

A Wayland desktop asks a window for its cursor only when the pointer enters or moves. Without a move, the desktop's own
arrow stays on top of a new fullscreen window. `desktop::nudgePointer()` therefore moves it one step and back through the
wlroots virtual pointer protocol after launch, after a change between window and fullscreen, and after standby.

## Versioning

`VERSION` supplies the version for the executable, Mac bundle and Linux packages. Increase only its last number once
per change set. To see the built version, run `build/release/fireplace --version`.

After cloning, run `git config --local core.hooksPath .githooks` to enable automatic patch bumps for commits in this
checkout. To build the new version before committing, increment the patch in `VERSION` and stage it with the rest of
your changes. The hook skips a bump that is already staged. Rebuilding alone keeps the version unchanged.
