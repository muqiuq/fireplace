# Fireplace features in detail

[Back to the README](../README.md) · [Installation](../README.md#-installation) · [Development](development.md)

- **Fire** · [Controls](#fire-controls) · [Wood and burn time](#wood-and-burn-time) · [Keyboard shortcuts](#keyboard-controls)
- **Audio** · [Fire sounds](#fire-sounds) · [Music](#music)
- **Messages** · [Effects](#message-effects) · [Timing](#message-timing) · [Queue and privacy](#message-queue)
- **Remote and display** · [Pairing](#pairing) · [Raspberry Pi screen](#raspberry-pi-screen) · [Network and privacy](#network-and-privacy)

## Fire

### Fire controls

On a [phone](remote-mobile.png), tap **Fire controls** to expand the sliders. **Intensity** changes the heat,
**Brightness** changes the light, **Speed** changes how fast the simulation runs and **Sparks** changes how many
embers rise from the wood. Changes sync across paired devices. The fire controls reset when you restart the app.

**Fullscreen** switches between a window and the full display. The remote follows changes made with **F** or **F11**.

| Action | Picture | Wood | Message timers | Crackle | Music |
| --- | --- | --- | --- | --- | --- |
| Pause the fire | Frozen fire | Held | Continue | Silent | Continues |
| Switch the fire off | Black | Held | Held | Silent | Continues |
| Switch the Pi screen off | Display in standby | Continues burning | Continue | Continues | Continues |

Screen standby leaves the fire in its current state. To save the remaining wood overnight, switch off the fire too.
**Show PIN** and **W** still work with the fire off.

### Wood and burn time

**Continuous** is the default. Four logs char and settle into the coals. At normal heat and speed, the larger
shifts happen over the first 18 minutes. The charred cores keep burning as cracks glow, cool and shed embers.

Choose **Burn down** to let the fire go out on its own. A full load lasts 20 minutes at 100% intensity and speed
by default. Choose a load duration from 1 minute to 2 hours. Raising either intensity or speed consumes wood faster.
The remote shows the percentage of wood left and an estimate of the time remaining.

Tap **Add wood** to light a fresh load at any time. Once the last embers fade, the hearth stays dark until you add wood.

### Keyboard controls

| Key | Action |
| --- | --- |
| **W** | Show the remote address for ten seconds and wake a sleeping Pi display |
| **F** or **F11** | Toggle fullscreen |
| **↑** or **↓** | Raise or lower the heat |
| **Space** | Pause or resume the fire |
| **R** | Reload the fragment shader and keep the last working shader if compilation fails |
| **Esc** or **Q** | Quit Fireplace |

Use `--heat 0.5` for a low burn or `--heat 1.4` for a vigorous fire. Run the executable with `--help` for all options.

## Audio

### Fire sounds

In **Fire sounds**, adjust **Crackle intensity** to hear more or fewer clusters of soft ticks and sizzles.
**Volume** changes their loudness. Set either slider to zero to mute the fire.

[Listen to the 30-second sample](crackle.m4a). The first 18 seconds use the defaults of 16% intensity and 22% volume.
The last 12 seconds use 70% intensity and 50% volume.

Sound plays through the fireplace computer’s default audio output. If the app cannot open a device at startup,
the remote shows **Audio unavailable**.

### Music

1. Tap **Upload MP3** and select one or more tracks. Each file can be up to 64 MiB. The app keeps existing files
   if names collide.
2. Choose a track and press **Play**. Music starts stopped on every launch.
3. Use **Music volume** to adjust playback independently of the crackle. Use the previous and next buttons to skip
   tracks, **Pause** to hold your place or **Stop** to return to the beginning of the track.

**Repeat off** plays the remaining tracks in filename order and stops. **Repeat all** loops the library.
**Repeat one** loops the current track.

All paired devices share the library and playback controls. Files stay in `~/.fireplace/music` on the fireplace
computer. You can also place MP3s there before launching the app.

## Messages

### Message effects

Select **New message** and enter up to 40 Unicode characters. Some combined emoji count as more than one character.
Choose an effect, set the duration and tap **Send to fire**.

- **Flames** reveals one faint letter at a time inside a moving flame. A space creates a pause.
- **Embers** spells out the words in glowing spots across the logs.
- **Smoke** lifts the words above the fire.

![Messages in the flames, embers and smoke at the same time](messages.png)

### Message timing

Set **Duration** from 1 to 240 minutes. **Always** keeps the effect visible for the full timer.
**Sometimes** adds gaps. With **Frequency** set to 25% over 20 minutes, the message is visible for five minutes
in total. The gaps count toward the timer. You can choose any whole percentage from 1% to 99%.

Each appearance in **Flames** fits a complete letter sequence. For longer notes at low frequencies, allow at least
one second per letter in the total visible time.

### Message queue

The [message list](remote.png) holds up to 32 notes. Each effect can show one note at a time, so three different
effects can appear together.

| Status | What happens |
| --- | --- |
| Showing | The effect is running and its timer counts down. |
| Queued | Notes with the same effect take turns. The timer waits. Flames finishes its letter sequence before switching. |
| Resting | A scheduled gap in **Sometimes** mode counts toward the duration. |
| Paused | The note is hidden and its timer is frozen. Tap play to resume. |

Use the pencil to edit a note you sent. Saving restarts its timer and preserves its paused state.
The trash button removes one note. **Clear all** removes every note, including those from other devices.
Both actions ask for confirmation.

Only the paired browser that sent a note can read or edit its text through the remote. Other paired devices see a numbered
private message and can pause, resume or remove it. Signing out leaves active messages on the fire. The app keeps
no message history. The shared status endpoint omits message text and the PIN.

## Remote and display

### Pairing

Press **W** to show the address on the fire. You can also find it in the window title and terminal.
Open the address on the same network, select **Show PIN**, enter the six digits on the display and tap **Connect**.

The PIN expires after 60 seconds or one successful login. Five failed attempts cancel it and start a 30-second cooldown.
After pairing, reopen the same address in the same browser profile to go straight to the controls. The pairing
survives closing tabs, restarting the browser and restarting Fireplace. **Sign out** revokes access for all tabs
in that browser. Other paired browsers stay connected.

The browser stores an `HttpOnly` cookie. Fireplace renews it for 400 days when you return and daily while the remote is open.
There is no server-side timeout. If the browser clears or expires the cookie, or you switch to a different host
address, pair again. Private browsing can discard the cookie when you close the last private window.

Fireplace stores pairing hashes in `~/.fireplace/pairings/` on the fireplace computer. To disconnect every browser,
quit Fireplace, remove that directory and relaunch the app.

### Raspberry Pi screen

On a Raspberry Pi desktop, **Screen** appears below the fire switch. **On** and **Off** control standby for all
connected displays. The Pi and web remote stay running.

1. Open **Daily schedule** and check **Enable schedule**.
2. Choose different **Turn on** and **Turn off** times in the Pi’s local time. An interval from 21:30 to 06:30
   keeps the display on through midnight.
3. Tap **Save schedule**. The current interval takes effect immediately. A manual change lasts until the next
   scheduled switch. To stop scheduling without changing screen power, uncheck **Enable schedule** and save.

<img src="screen.png" alt="Pi screen controls with an overnight schedule from 21:30 to 06:30" width="320">

Scheduling starts disabled. Fireplace saves the hours in `~/.fireplace/screen.conf` and reapplies them on launch.
Leave the app running with the remote enabled for automatic wake. **Show PIN** can wake a sleeping display until
pairing completes or the PIN expires.

Screen control requires Wayland with the wlroots output power protocol or X11 with DPMS. The monitor must support
standby and wake from the Pi’s display signal. The remote reports when the desktop cannot confirm power changes.
Desktop power settings and keyboard or mouse activity may also affect standby.

### Network and privacy

The remote listens on all IPv4 interfaces at `0.0.0.0:8080` by default. It accepts private IPv4, link-local and
loopback clients. Use the numeric address shown on the display or `http://localhost:8080` on the same computer.
If the preferred port is busy, the app chooses an available port and shows it in the address.

**Use a trusted network.** HTTP traffic includes the PIN, pairing cookie, messages and MP3 uploads in clear text. Anyone on the
local network can request a PIN on the display. Keep the port off the public internet.

| Option | Effect |
| --- | --- |
| `--port 8888` | Request a different port between 1024 and 65535 |
| `--local-only` | Accept connections only from the fireplace computer |
| `--no-web` | Disable the remote and Pi screen scheduler |
