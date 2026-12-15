# Fireplace

A native C++17 and SDL2 fireplace for a large landscape display. The flames, sparks and embers animate in real time. Four pieces of wood char and settle into the coals. At normal heat, the larger shifts happen over the first 18 minutes. The charred wood stays in place as cracks glow, cool and shed small embers. The arrow keys change both the heat and the rate at which the wood burns. The fireplace plays occasional soft stereo crackles through the computer’s default audio output.

![A frame from Fireplace](docs/preview.png)

## Pair a phone or browser

By default the remote listens on all IPv4 interfaces (`0.0.0.0:8080`). The app displays the computer's LAN address so you can open it on another device. If port 8080 is busy, use the port shown on the display.

1. Launch Fireplace. Press **W** to see the remote address on the fire for ten seconds. It also appears in the window title and terminal.
2. Open that address on a phone on the same network. On the fireplace computer itself you can use `http://localhost:8080` if port 8080 is free.
3. Tap **Show PIN**. Enter the six digits displayed on the fire and tap **Connect**. A PIN expires after 60 seconds or one successful use. Five failed attempts cancel it and start a 30-second cooldown.
4. Open **Fire controls** to adjust intensity, brightness, animation speed and sparks, or pause the fire. Changes sync across paired devices. Settings reset on restart.

**Fullscreen** switches the fireplace display between windowed and fullscreen modes. The switch stays in sync with **F** and **F11**. The Pi starts fullscreen and macOS starts windowed.

Under **Fire sounds**, **Crackle intensity** changes how often you hear small clusters of ticking and sizzling embers. **Volume** changes how loud they sound. The defaults are 16% intensity and 22% volume. Set either to zero to mute. Pausing the fire silences the crackle. The remote shows **Audio unavailable** if the app cannot open an audio device at startup. Snapshots skip audio entirely.

[Listen to the 30-second sample](docs/crackle.m4a). The first 18 seconds use the defaults. The last 12 seconds use 70% intensity and 50% volume.

## Turn the fire off or let it burn down

The **Fire on** switch turns the display black and silences the crackle. Remaining wood and message timers are held until you relight the fire. **Show PIN** and **W** still work while the fire is off.

- **Continuous** is the default. The charred logs keep burning indefinitely.
- **Burn down** consumes a load of wood. Choose a duration from 1 minute to 2 hours. The default is 20 minutes at 100% intensity and speed. Raising either setting burns wood faster. The remote shows the remaining wood and estimated time left. **Pause** suspends the burn.
- **Add wood** supplies a fresh load and lights it. You can do this early or wait until the last embers fade out. Once the hearth is empty, it stays dark until you add wood.

## Schedule the Raspberry Pi display

On a Raspberry Pi desktop, the [Screen controls](docs/screen.png) appear below the fire switch. **On** and **Off** control standby for all connected displays. They leave the Pi and remote running. Wood consumption, message timers and audio continue. To save the wood, turn the fire off separately.

1. Open **Daily schedule** and check **Enable schedule**.
2. Set different **Turn on** and **Turn off** times using the Pi’s local clock. Overnight hours work too. For example, 21:30 to 06:30 keeps the display on through midnight.
3. Select **Save schedule**. The current interval takes effect immediately. A manual change lasts until the next scheduled switch. To stop scheduling without changing the current screen state, uncheck **Enable schedule** and save.

Scheduling starts disabled. Fireplace saves the hours in `~/.fireplace/screen.conf` and reapplies them when launched. Leave Fireplace running with the remote enabled for automatic wake. **Show PIN** can briefly wake a sleeping display until pairing completes or the PIN expires. Press **W** on the Pi to wake the display and show the remote address.

Screen control requires a Wayland desktop supporting the wlroots output power protocol or an X11 desktop with DPMS. A monitor must support standby and wake from the Pi’s display signal. The remote reports when the desktop cannot confirm power changes. Other desktop power settings or keyboard and mouse activity may also affect standby.

## Play music

Select **Upload MP3** to add one or more files to `~/.fireplace/music` on the computer running Fireplace. Each upload can be up to 64 MiB. Existing files are never overwritten. You can also put MP3s in that directory before launching the app.

Music starts stopped on every launch. Choose a song and press **Play**. The player runs on the fireplace computer and keeps playing when you pause or turn off the fire. All paired devices share the same library and controls. Use the previous and next buttons to change tracks, **Pause** to hold your place or **Stop** to return to the start of the track. **Music volume** is separate from the crackle volume.

**Repeat off** plays through the remaining tracks in filename order and stops. **Repeat all** loops the library. **Repeat one** loops the current track.

## Send a message

Select **New message**, enter up to 40 Unicode characters and choose **1–240 minutes** (up to four hours). **Always** keeps the effect running for the full timer. **Sometimes** leaves gaps between appearances. Set **Frequency** from 1% to 99% to choose how much of the timer the message occupies. For example, 25% over 20 minutes gives five minutes of total display time. The countdown includes the gaps.

Choose an effect and tap **Send to fire**.

- **Flames** hides one faint letter at a time inside a moving flame. Spaces give you a pause. Each appearance fits a complete sequence. For longer notes at low frequencies, allow at least a second per letter in the total visible time.
- **Embers** forms the words over the logs.
- **Smoke** lifts the words above the flames.

## Manage messages

The [message list](docs/remote.png) shows each note’s effect, frequency, time left and current state. On a [phone](docs/remote-mobile.png), tap **Fire controls** to expand the sliders. Up to 32 messages can be in the list at once.

- **Showing** means the effect is running. Flames, Embers and Smoke can each show [one message at the same time](docs/messages.png).
- **Queued** messages take turns with others using the same effect. The timer waits while queued. Flames finishes its letter sequence before switching.
- **Resting** is a scheduled gap in Sometimes mode. This time counts toward the duration.
- **Paused** means the message is hidden and its timer is frozen. Use the play button to resume it. Pausing the fire itself leaves message timers running.

Use the pencil to edit a note you sent. Saving restarts its timer and keeps it paused if it was paused. The trash button removes one message and **Clear all** removes every message, including those from other devices. Both ask for confirmation.

Only the sending browser session can read or edit the text through the remote. Other paired devices see a numbered private message and can pause, resume or remove it. Signing out leaves active messages on the fire.

The browser keeps its session in that tab for up to 12 hours. Signing out revokes the session. Quitting the app ends all sessions. The app keeps no message history. The shared status endpoint omits message text and the PIN.

**Network privacy.** This is a local HTTP remote. Traffic including the PIN, messages and MP3 uploads is unencrypted. Use it on a trusted network and keep the port off the public internet. Anyone on the local network can request a PIN to appear on the display. The server accepts private IPv4, link-local and loopback clients. Use the numeric address shown on the display or localhost.

- `--port 8888` selects a port from 1024 to 65535. If the preferred port is busy the app picks an available port and shows it in the address.
- `--local-only` restricts the remote to the fireplace computer.
- `--no-web` disables the server. Snapshots also run without the server.

## Versioning

`VERSION` supplies the version for the executable, Mac bundle and Linux packages. Increase only its last number once per change set. To see the built version, run `build/release/fireplace --version`.

After cloning, run `git config --local core.hooksPath .githooks` to enable automatic patch bumps for commits in this checkout. To build the new version before committing, increment the patch in `VERSION` and stage it with the rest of your changes. The hook skips a bump that is already staged. Rebuilding alone keeps the version unchanged.

## Build clickable apps

Run `./build.sh` to build for the current computer. On a Mac with Docker running, use `./build.sh all` to build both apps or `./build.sh pi` for just the 64-bit Pi installer. The first Pi build downloads an ARM64 Debian toolchain into Docker.

| Output | How to launch |
| --- | --- |
| `build/Fireplace.app` | Double-click in Finder. You can move it into Applications. |
| `build/fireplace-arm64.deb` | Open on a 64-bit Pi desktop, install it, then select **Fireplace** in the applications menu. |

## macOS

Open `build/Fireplace.app` in Finder or run `make run` from the project root. On a fresh Mac with the Xcode command line tools and Homebrew, build it with

```sh
brew install sdl2 libpng
./build.sh
open build/Fireplace.app
```

The Mac bundle includes the Homebrew runtime libraries, artwork and shaders. It is signed locally for the build machine's architecture. It starts in a resizable 1434 × 600 window. Press **F** for fullscreen.

## Raspberry Pi 4

Use a graphical session with hardware-accelerated OpenGL ES 3.0. Fullscreen uses the current desktop resolution. A 3440 × 1440 ultrawide shows almost the entire hearth. On a 16:9 screen, the app crops the sides to preserve the proportions of the logs.

### Install the prebuilt 64-bit package

Copy `build/fireplace-arm64.deb` to the Pi. If the file manager has no graphical installer, open a terminal in the folder with the package and run

```sh
sudo apt install ./fireplace-arm64.deb
```

Launch **Fireplace** from the applications menu. The installer includes the application icon, the launcher, the executable and the assets.

### Run without installing

Copy `build/fireplace-linux-aarch64.tar.gz` to a 64-bit Raspberry Pi OS desktop. In the directory containing the archive, run

```sh
tar -xzf fireplace-linux-aarch64.tar.gz
./fireplace/fireplace
```

Keep the executable and its `assets` directory together. The binary needs SDL2, libpng16, Pango/Cairo, DejaVu fonts, the GLES runtime, libwayland-client, libX11 and libXext. If any are missing, the development packages in the next section also install the runtime libraries.

### Build from source on the Pi

From the project root on the Pi, run

```sh
sudo apt update
sudo apt install build-essential libsdl2-dev libgles-dev libpng-dev libpango1.0-dev libwayland-dev libwayland-bin libx11-dev libxext-dev pkg-config fonts-dejavu-core
./build.sh
sudo apt install ./build/fireplace-$(dpkg --print-architecture).deb
```

On ARM Linux the app starts fullscreen, targeting 30 fps and rendering at up to 1280 pixels wide. This limits the shader workload while filling the display. To measure performance on the Pi, run the following for 300 frames.

```sh
./build/release/fireplace --frames 300
```

If the frame rate drops below 30, try `--max-width 960`. For finer detail, try `--max-width 1600` or `--max-width 0` for native resolution. The GPU name is printed at startup. If it shows `llvmpipe`, the system is rendering in software.

To create a new Linux archive for the architecture you're building on, run `make package`.

## Controls

| Key | Action |
| --- | --- |
| W | Show the web remote address |
| F or F11 | Toggle fullscreen |
| ↑ or ↓ | Raise or lower the heat |
| Space | Pause or resume |
| R | Reload the fragment shader, keeping the last working shader on a compile error |
| Esc or Q | Quit |

Use `--heat 0.5` for a low burn or `--heat 1.4` for a vigorous fire. Run `--help` for all options. The app asks SDL to keep the display awake while it runs.

## Debug on macOS

Open this folder in VS Code with the Microsoft C/C++ extension and press **F5**. The launch task builds an unoptimized executable with symbols. To debug directly in Terminal, run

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

When running from the build tree, edit `assets/fire.frag` and press **R** to see changes immediately. The Finder app uses a private copy of the assets, so rebuild it with `make app` to pick up changes.

## Verification

- `make test` checks the simulation, fuel consumption, daily and overnight screen schedules, remote API, lettering, crackle, MP3 uploads and playback without opening a window or playing through speakers. The remote test uses loopback only. Run `build/release/test_remote --expiry` to also test the full 60-second PIN expiration.
- `make smoke` exercises the graphics path at two aspect ratios and writes PNGs under `build/release/`. It needs a display session.
- `make sanitize` runs both checks with AddressSanitizer and UndefinedBehaviorSanitizer.

For a repeatable frame at a chosen size, use

```sh
./build/release/fireplace --snapshot build/fire.png --size 3440x1440 --max-width 0 --fps 30 --frames 60
```

Snapshot mode advances at the chosen frame interval and saves the final frame. It uses a hidden SDL window and still needs a graphics context.

## Rendering

`src/fire.cpp` moves three layers of burning gas through a 288 × 120 velocity field at 60 simulation steps per second. The solver applies buoyancy, pressure correction and vorticity confinement. Sparks sample the same flow. A blurred copy of the gas field drives reflected light on the hearth.

`src/hearth.cpp` tracks the position, angle, grain and age of each piece of wood. Each log pivots about its lower end as its supports crumble. The front piece also settles with the wood under it. Hot fragments fall through the updraft and cool in the ash. The flame sources follow the receding stack. `assets/fire.frag` uses the wood grain and a separate erosion pattern to reveal glowing fissures, form ash and burn away the edges. The remaining wood blocks flames behind it. macOS uses desktop OpenGL and Linux uses OpenGL ES. See [artwork notes](docs/artwork.md) for the generated source assets and prompts.

MP3 playback uses David Reid’s dr_mp3 0.7.4, included with its license in `src/vendor/dr_mp3.h`. The remote uses cpp-httplib 0.28.0, included under its MIT license in `src/vendor/`. The app rasterizes text with Core Text on macOS and Pango/Cairo on Linux. Glyph coverage depends on installed fonts. The 40-character limit counts Unicode code points, so a combined emoji may take multiple places.
