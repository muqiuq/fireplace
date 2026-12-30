<img src="macos/icon.png" alt="Fireplace app icon" width="88">

# Fireplace for Raspberry Pi and macOS

**A real-time wood fire you can control from your phone.** Keep it going all evening or let the last logs burn down.
Listen to the coals crackle, put on a song, or hide a message in the flames.

[![Raspberry Pi 4](https://img.shields.io/badge/Raspberry%20Pi-4-A22846?style=flat)](#raspberry-pi-4)
[![macOS](https://img.shields.io/badge/platform-macOS-555555?style=flat)](#macos)
[![C++17 and SDL2](https://img.shields.io/badge/C%2B%2B17-SDL2-276D95?style=flat)](#-development)
[![PolyForm Strict 1.0.0](https://img.shields.io/badge/license-PolyForm%20Strict%201.0.0-BC6029?style=flat)](LICENSE)

**[Features](#-features)** · **[Features in detail](docs/features.md)** · **[Installation](#-installation)** ·
**[Web&nbsp;remote](#-web-remote)** · **[Development](#-development)**

![Flames rising between four charred logs over a bed of glowing coals](docs/preview.png)

## ⭐ Features

### 🔥 Fire and wood

- **[Live flames](docs/features.md#fire-controls)** rise from the logs and carry sparks in the updraft.
  Adjust intensity, brightness, speed and sparks as you watch.
- **[Continuous fire](docs/features.md#wood-and-burn-time)** keeps the hearth lit as the logs char and settle.
- **[Burn down](docs/features.md#wood-and-burn-time)** lets each log burn away. Tap **Add log** to feed the fire
  or relight the hearth after the last embers fade.
- **[Flame colors](docs/features.md#flame-colors)** from five chemicals turn the flames crimson, yellow, green,
  blue or lilac for up to about 10 minutes. **Clean up** brings back the natural fire.
- **[HTTP endpoints](docs/features.md#http-endpoints)** let buttons and automations read live status, send messages, add logs, control the fire,
  clean up flame colors, play music, set its volume, play in the casino and switch the Raspberry Pi screen on or off.
- **[Home Assistant](docs/features.md#home-assistant)** adds switches, buttons, a music volume control and
  REST commands. Download `fireplace.yaml` and copy automation examples from the web remote.

### 🎵 Sound and music

- **[Fire sounds](docs/features.md#fire-sounds)** start with an occasional soft crackle. Set how often it happens
  and how loud it is. [Listen to a 30-second sample](docs/crackle.m4a).
- **[Music library](docs/features.md#music)** on the fireplace computer. Browse by track, artist, album or playlist,
  search, edit details and download any track to your phone. Adjust the music volume independently of the crackle.
- **[Playlists](docs/features.md#playlists)** with shuffle and repeat. Play the whole library or one playlist.
- **[yt-dlp downloads](docs/features.md#yt-dlp-downloads)** save audio from a URL as MP3 in the background.
  Fireplace installs yt-dlp from the GitHub address you enter and shows the full output if a download fails.

### 🎬 Videos

- **[Watch videos on the fireplace](docs/features.md#videos)** with sound. Download them from a URL with yt-dlp, search
  your library and control playback from your phone. The fire waits and returns when the video ends.

### 🎰 Casino

- **[Carmelo’s Chicken Casino](docs/features.md#slot-machine)** plays on the fireplace, with every phone as a control panel.
  Add play credits, hold the reels, and try to **Fry the Chicken**, **Throw the Chicken** or **Lay THE GOLDEN EGG**.
- **Three hens call their friends.** In the **CHICKEN OVERRUN**, a wheel decides on 3 to 12 free spins, 100 chickens lose their heads, and
  then you are crowned **Chicken King Champion Queen**, with your own song and fireworks. A full egg basket ends in **EGG PANIC**.
- **THE GOLDEN EGG makes you the Supreme Galactic Chicken Emperor.** A song plays while you leave the Earth, the Milky Way and
  finally the universe behind, with real pictures from NASA.
- **Something always happens.** Whack the fox, bet on a hen, find Carmelo under the buckets, help him cross the road,
  build a tower of hens, sing with the choir or stop the escape from the slaughterhouse.
- **[Roulette](docs/features.md#roulette)** with zero and double zero. Up to eight players put their own chips on the same table, each in their own color.
- **[Your own money](docs/features.md#accounts).** Pay out into your pocket and in again, or let an admin give everybody their own account.
  [Link two devices](docs/features.md#link-devices) with a QR code to share one.
  [Cash out](docs/features.md#cash-out) sends a signed code to a system of your choice.
  Now and then, somebody turns off the light.
- **[Play with the game master controller](docs/features.md#controller-mode).** Another program sends the players and books every bet and every win
  on their accounts there. They need no pairing, and your own credits wait until you turn it off.
- **Your timing, aim and thumbs count.** Pushing works best when the whole room helps.

### 💌 Secret messages

- **[Hide a note](docs/features.md#message-effects)** one letter at a time in a flame, spell it out in the embers
  or let it drift up in smoke. [See all three together](docs/messages.png).
- **[Message timers](docs/features.md#message-timing)** run for up to four hours. Keep a note visible or let it
  appear only some of the time.
- **[Manage up to 32 notes](docs/features.md#message-queue)** from the remote. Pause, edit or remove individual
  messages while others keep playing.

### 📱 Remote and display

- **[Pair a phone or browser](docs/features.md#pairing)** with a six-digit PIN shown on the fire.
  Switch to fullscreen or adjust the fire from across the room.
- **[Set an admin PIN](docs/features.md#admins)** so that only you can add play credits, delete music and see the HTTP endpoints.
- **[Raspberry Pi screen power](docs/features.md#raspberry-pi-screen)** puts the display to sleep and wakes it
  on a daily schedule, including overnight hours. Music can keep playing while the screen sleeps.
- **[Open after reboot](docs/features.md#raspberry-pi-startup)** launches Fireplace when the Raspberry Pi desktop starts.

<p>
  <a href="docs/remote.png"><img src="docs/remote.png" alt="Desktop remote with fire controls, music and two active messages" width="76%"></a>
  <a href="docs/remote-mobile.png"><img src="docs/remote-mobile.png" alt="Phone remote showing remaining wood, playback and messages" width="21.6%"></a>
</p>

## 🔧 Installation

### macOS

From the project root, with the Xcode Command Line Tools and Homebrew installed, run

```sh
brew install sdl2 libpng
./build.sh
open build/Fireplace.app
```

You can also double-click **Fireplace.app** in Finder. Press **F** to fill the screen.

### Raspberry Pi 4

Use a 64-bit Raspberry Pi OS desktop with hardware-accelerated OpenGL ES 3.0. To build the installer on a Mac,
start Docker and run `./build.sh pi` from the project root. Use `./build.sh all` to build both platforms.

Copy `build/fireplace-arm64.deb` to the Pi. Open the file to install it or run the following command
from the folder containing the package.

```sh
sudo apt install ./fireplace-arm64.deb
```

To update a running fireplace, install the new package and tap [Restart](docs/features.md#restart-and-update) in the web remote.

Launch **Fireplace** from the applications menu. It opens fullscreen on the Pi.

- [Build directly on the Pi](docs/development.md#build-on-the-pi) or [run the portable archive](docs/development.md#portable-archive).
- [Tune the frame rate and rendering resolution](docs/development.md#display-and-performance) for your screen.

## 📡 Web remote

1. Press **W** in Fireplace to show the remote address for ten seconds.
2. Open that address on a phone on the same network. On the fireplace computer, the default is `http://localhost:8080`.
3. Tap **Show PIN**, enter the six digits shown on the fire and tap **Connect**.

This browser stays paired when you close the tab or restart Fireplace. Use **Sign out** to disconnect it.
On a shared device, sign out before leaving.

Try **New message** → **Flames**. Enter a short word, tap **Send to fire** and look for one letter at a time.

**Use a trusted network.** The remote listens on `0.0.0.0:8080` by default and uses unencrypted HTTP.
Keep it off the public internet. See [network settings](docs/features.md#network-and-privacy) and
[keyboard controls](docs/features.md#keyboard-controls).

## 🛠 Development

Fireplace uses C++17 and SDL2, with OpenGL on macOS and OpenGL ES on Linux. The simulation runs at 60 steps
per second, independently of the display frame rate.

```sh
make run           # Launch from the source tree
make -j4 debug     # Build with debug symbols
make test          # Check the simulation, remote, schedules, text, audio and video
make smoke         # Render two test frames at different aspect ratios
make sanitize      # Run both checks with sanitizers
```

- [Debug on macOS](docs/development.md#debug-on-macos) with VS Code or LLDB.
- [Render a repeatable snapshot](docs/development.md#verification) or [explore the simulation](docs/development.md#rendering).
- [Build the packages](docs/development.md#packages) and [manage the version](docs/development.md#versioning).

## 🪵 Motivation

Fireplace was built for a 34-inch ultrawide display driven by a Raspberry Pi 4. The wide screen leaves room to watch
a spark lift off one end of a log and drift across the hearth. Putting the controls on a phone keeps menus and
sliders out of that view.

## License

Fireplace is licensed under the [PolyForm Strict License 1.0.0](LICENSE). It permits noncommercial use and does not
grant permission to redistribute, modify or create derivative works from Fireplace. See the
[official license text](https://polyformproject.org/licenses/strict/1.0.0) for the full terms.

Third-party components retain their own licenses. The source tree includes their notices in `src/vendor/`.
