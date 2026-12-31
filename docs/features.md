# Fireplace features in detail

[Back to the README](../README.md) · [Installation](../README.md#-installation) · [Development](development.md)

- **Fire** · [Controls](#fire-controls) · [Wood and burn time](#wood-and-burn-time) · [Flame colors](#flame-colors) · [HTTP endpoints](#http-endpoints) · [Home Assistant](#home-assistant) · [Keyboard shortcuts](#keyboard-controls)
- **Audio** · [Fire sounds](#fire-sounds) · [Music](#music) · [Playlists](#playlists) · [yt-dlp downloads](#yt-dlp-downloads)
- **Video and games** · [Videos](#videos) · [Casino](#slot-machine) · [Game master controller](#controller-mode)
- **Messages** · [Effects](#message-effects) · [Timing](#message-timing) · [Queue and privacy](#message-queue)
- **Remote and display** · [Pairing](#pairing) · [Admins](#admins) · [Raspberry Pi startup](#raspberry-pi-startup) · [Raspberry Pi screen](#raspberry-pi-screen) · [Network and privacy](#network-and-privacy)

## Fire

### Fire controls

On a [phone](remote-mobile.png), tap **Fire controls** to expand the sliders. **Intensity** changes the heat,
**Brightness** changes the light, **Speed** changes how fast the simulation runs and **Sparks** changes how many
embers rise from the wood. Changes sync across paired devices. The fire controls reset when you restart the app.

**Fullscreen** switches between a window and the full display. The remote follows changes made with **F** or **F11**.

| Action | Picture | Wood | Flame colors | Message timers | Crackle | Music |
| --- | --- | --- | --- | --- | --- | --- |
| Pause the fire | Frozen fire | Held | Held | Continue | Silent | Continues |
| Switch the fire off | Black | Held | Held | Held | Silent | Continues |
| Switch the Pi screen off | Display in standby | Continues burning | Continue burning | Continue | Continues | Continues |
| Open a [video](#videos) | The video | Held | Held | Held | Silent | Waits, then continues |
| Open the [casino](#slot-machine) | The game | Held | Held | Held | Silent | Continues |

Screen standby leaves the fire in its current state. To save the remaining wood overnight, switch off the fire too.
**Show PIN** and **W** still work with the fire off.

### Wood and burn time

**Continuous** is the default. Four logs char and settle into the coals. At normal heat and speed, the larger
shifts happen over the first 18 minutes. The charred cores keep burning as cracks glow, cool and shed embers.

Choose **Burn down** to let the fire go out on its own. The starting four logs last 20 minutes at normal
intensity and speed. Choose a duration from 1 minute to 2 hours. Raising either intensity or speed consumes
wood faster. Switching to **Continuous** holds the remaining fuel until you switch back.

**Add log** puts one fresh piece on the fire. The flames dip, rise as the bark catches and settle again.
Older logs keep their char and burn away independently. Each new log adds a quarter of the selected time.
With the default settings, adding a fifth log at startup takes the fire from 20 to 25 minutes (125%).
Once all the wood is gone, the hearth stays dark until you add another log.

At five logs, the control changes to **Sawdust**. A handful of fine particles catches in the draft and the
flames surge briefly. This adds no burn time. When a piece burns away, the next press adds wood again.

### Flame colors

Below the wood, choose a chemical and an amount, then tap **Throw in**. The crystals arc into the coals, flash
and color the flames rising from that part of the bed.

| Chemical | Flame color |
| --- | --- |
| Strontium chloride | Crimson |
| Table salt | Bright yellow |
| Boric acid | Green |
| Copper chloride | Blue |
| Potassium chloride | Lilac |

Each scoop colors the fire for about 2 minutes at normal intensity and speed. The coals hold 5 scoops of all
chemicals together, so a full load lasts about 10 minutes. Higher intensity or speed burns them faster. More scoops
color a wider part of the fire. Different chemicals land in different places and rise as separate colored tongues.
Each color fades out over its last 30 seconds. A partly burned scoop keeps its place until it’s gone.

**Clean up** removes every chemical. The flames return to their natural color within a few seconds, and the wood
stays as it is. Pausing or switching off the fire holds the remaining chemicals. Throwing in chemicals resumes a
paused fire. They burn away with the last of the wood, and restarting Fireplace clears them.

Fireplace only simulates these colors. Don’t throw chemicals into a real fire.

<a id="external-button"></a>
### HTTP endpoints

1. Pair with Fireplace, then select **HTTP endpoints** below the log count. With an [admin PIN](#admins), only admins
   see this button. The window groups actions by automation, fire, music, screen and casino. Each action has its own private token. Existing add-log URLs still work.
2. Select **Create URL** or **Show URL** for an action. For music volume, choose a whole percentage. To add
   credits, choose an amount.
3. Select **Copy URL**. Use **GET** for status and **POST** with form data for messages.
   Other actions accept either **GET** or an empty **POST**. The URL itself grants access to that action.

| Action | URL path | What happens |
| --- | --- | --- |
| Current status | `/button/status/<token>` | GET returns a JSON snapshot. |
| Send message | `/button/message/<token>` | POST adds a message to the shared queue. |
| Add log | `/button/add-log/<token>` | Adds a log or tosses sawdust at five logs. Resumes a paused fire or relights one that is off. |
| Fire on | `/button/fire-on/<token>` | Resumes the fire using the remaining wood. Add a log first if the hearth is empty. |
| Fire off | `/button/fire-off/<token>` | Holds the remaining wood and leaves music playing. |
| Music on | `/button/music-on/<token>` | Plays or resumes the current selection. |
| Music off | `/button/music-off/<token>` | Stops playback and returns to the start of the track. |
| Next track | `/button/music-next/<token>` | Advances in the current play order. |
| Music volume | `/button/music-volume/<token>/35` | Sets music volume to 35%. Replace the last number with any integer from 0 to 100. Crackle volume stays unchanged. |
| Screen on | `/button/screen-on/<token>` | Wakes all Raspberry Pi displays. |
| Screen off | `/button/screen-off/<token>` | Puts Raspberry Pi displays in standby. Fire and music continue. |
| Clean up colors | `/button/chemicals-clear/<token>` | Removes all chemicals. The flames return to their natural color within seconds. |
| Slot machine, main button | `/button/slot-main/<token>` | Opens the casino, then does what the big button on the phone does: spin, shoo, take him out, throw, push, cluck, cheer, hop, drop or chop. At the roulette table: spin, or the same bets again. With [personal accounts](#accounts) it only asks for the last bets. |
| Slot machine, buttons 1 to 4 | `/button/slot-1/<token>` to `/button/slot-4/<token>` | Pick lemon, grapes, melon or strawberry. A third fruit replaces the other two. During a spin, 1 to 3 hold or release a reel. In the games they choose a lane, hole, hen, bucket or note. At the slingshot, 1 and 2 pull less or more, 3 and 4 aim lower or higher. At the roulette table they bet 100 C on red, black, odd or even, but not with personal accounts. |
| Slot machine, add credits | `/button/slot-credit/<token>/1000` | Adds 1’000 C. Replace the last number with 100 to 100000, in steps of 100. With [personal accounts](#accounts) they go to whoever is playing. If several people sit at the roulette table, it returns 409. **This URL needs no admin PIN.** |

Screen requests return HTTP 202 while the Pi applies the change. The next scheduled switch still takes effect.
Add log returns HTTP 200 with the effect and log count, such as `{"effect":"log","logs":5}`. Fire, color and
music controls return HTTP 204. Invalid volume values return 400. An empty hearth or queue can return 409.
The slot machine returns 204, 402 without enough credit, and 409 if a button has nothing to do at the moment, the
machine is closed, a video plays or, with personal accounts, nobody is playing. The main button ignores presses for about a second after a game, so
that hammering it doesn't start the next spin.

**Replace URL** invalidates the selected token and creates a new one. **Disable** revokes it without creating
a replacement. Replacing or disabling the music volume URL affects every percentage using that token.
Other actions keep their URLs. Tokens survive restarts and browser sign-out.

While the casino plays with the [game master controller](#controller-mode), the URL for adding credits returns 409, and the main button and
buttons 1 to 4 act for the player at the slot machine. The game master controller has an address of its own, `/v1/<token>/`, which you find in
**Accounts**.

Use only on a trusted local network. HTTP sends these tokens in clear text. Keep the URLs out of shared logs
and messages. If the fireplace computer changes address or port, copy the updated URLs. External devices cannot
reach a remote started with `--local-only`.

#### Read status and send messages

Use the two URLs under **Automation**. For example, with the URLs stored in `STATUS_URL` and `MESSAGE_URL`,
run these commands on your local network.

```sh
curl "$STATUS_URL"
curl "$MESSAGE_URL" --data-urlencode 'text=Welcome home!' \
  --data 'effect=embers&seconds=90&frequency=50'
```

Status returns HTTP 200 and JSON. Read `power`, `paused` and `manual` as 0 or 1. Check `logs`, `fuel`
(percent), `woodRemaining` (seconds), `heat`, `chemicals`, `messageCount` and sound settings.
When available, `music` and `video` include playback state and the current title, `slot` the slot machine's credit and pot in credits, its phase and the last result, and `screen` includes power and
schedule settings. Status omits message text, PINs and access tokens.

Send messages as `application/x-www-form-urlencoded`. The only required field is `text` (1–40 characters).
Choose `effect` from `flames` (default), `embers` or `smoke`. Set either `seconds` (1–14400) or `minutes`
(1–240). The default is 60 seconds. Set `frequency` to 1–100 for the percentage of time visible (default 100).
Success returns HTTP 201 and a message ID such as `{"id":7}`. Invalid fields return 400, a full queue returns
409 and unsupported content types return 415. Paired browsers can pause, resume or remove these messages
without seeing their text. The message URL only adds new messages.

### Home Assistant

1. In the paired remote, open **HTTP endpoints → Home Assistant**. The preview includes enabled URLs.
   Choose **Create missing URLs** for every supported action. This enables disabled actions and keeps
   existing URLs working. You can also create individual URLs in the list below the preview.
2. Select **Download fireplace.yaml**. In the directory containing Home Assistant’s `configuration.yaml`,
   create a `packages` folder if needed and save the download as `packages/fireplace.yaml`.
3. If you haven’t enabled [configuration packages](https://www.home-assistant.io/docs/configuration/packages/),
   merge these lines into `configuration.yaml`. Keep a single `homeassistant` section.

   ```yaml
   homeassistant:
     packages: !include_dir_named packages
   ```

4. Check the configuration and restart Home Assistant. Try **Fireplace Music Volume** at 35%.

The package includes [REST commands](https://www.home-assistant.io/integrations/rest_command/) and
[template entities](https://www.home-assistant.io/integrations/template/). Each switch requires both
its on and off URLs. Screen controls appear only on Raspberry Pi.

| Entity | Control |
| --- | --- |
| `switch.fireplace_screen` | Raspberry Pi screen power |
| `switch.fireplace_music` | Play or stop music |
| `switch.fireplace_fire` | Fire power |
| `button.fireplace_music_next` | Next track |
| `button.fireplace_fire_add_log` | Add a log |
| `button.fireplace_chemicals_clear` | Clean up flame colors |
| `button.fireplace_slot_main` | The slot machine's main button |
| `button.fireplace_slot_1` to `button.fireplace_slot_4` | The slot machine's buttons 1 to 4 |
| `number.fireplace_music_volume` | Music volume from 0 to 100% |

The action `rest_command.fireplace_slot_credit` adds credits to the slot machine. Set its `amount` to 100 to 100000. It is rounded down to a multiple of 100.

The switches and volume control are optimistic. They show the last setting sent by Home Assistant.
Changes made in Fireplace or by a schedule won’t sync back. Keep the file private because its URLs
contain access tokens. Replace it and restart Home Assistant after changing an endpoint, address or port.

#### Automation examples

Enable **Current status** and **Send message**, then install the updated package. Open **HTTP endpoints →
Home Assistant → Automation examples** to copy individual actions or this complete automation into the
Home Assistant YAML editor. The automation checks live status at 19:00 and sends a greeting if the fire is running.

```yaml
alias: Evening fireplace greeting
triggers:
  - trigger: time
    at: "19:00:00"
actions:
  - action: rest_command.fireplace_status
    response_variable: fireplace
  - condition: template
    value_template: >-
      {{ fireplace.status == 200 and fireplace.content.power == 1
         and fireplace.content.paused == 0 }}
  - action: rest_command.fireplace_message
    data:
      text: "Welcome home!"
      effect: flames
      seconds: 60
      frequency: 100
```

Use `fireplace.content.logs` or `fireplace.content.fuel` in later conditions. The message action accepts
`text`, `effect`, `seconds` and `frequency`. Home Assistant stores the text in the automation, so keep
sensitive greetings out of shared configurations.

### Keyboard controls

| Key | Action |
| --- | --- |
| **W** | Show the remote address for ten seconds and wake a sleeping Pi display |
| **F** or **F11** | Toggle fullscreen |
| **↑** or **↓** | Raise or lower the heat |
| **Space** | Pause or resume the fire, or the open video |
| **V** | Close the video and return to the fire |
| **S** | Open or close the [casino](#slot-machine). It has its own keys |
| **1**–**5** | Throw one scoop of strontium, table salt, boric acid, copper or potassium into the fire |
| **C** | Clean up the flame colors |
| **R** | Reload the fragment shader and keep the last working shader if compilation fails |
| **Esc** or **Q** | Quit Fireplace |

Use `--heat 0.5` for a low burn or `--heat 1.4` for a vigorous fire. `--chemical copper:3` starts with three scoops
of copper chloride. Run the executable with `--help` for all options.

## Audio

### Fire sounds

In **Fire sounds**, adjust **Crackle intensity** to hear more or fewer clusters of soft ticks and sizzles.
**Volume** changes their loudness. Set either slider to zero to mute the fire.

**Burn down** spaces the clusters farther apart as the wood runs out. A lit, unpaused fire with both sliders
above zero still produces crackle. The longest scheduled gap is about 30 seconds at minimum intensity,
10 seconds at the default and less than half a second at 100%.

**Active** means Fireplace recently generated a crackle signal. **Quiet for …** shows the gap between sounds.
If silence lasts longer than the maximum gap plus a second, Fireplace restarts the crackle generator and shows
the restart count since launch. Music keeps playing. Pausing, muting or switching off the fire suspends the check.

The indicator measures the sound before mixing in music. If it shows **Active** but you hear only music,
pause the music briefly to check whether it masks the crackle. For diagnostics, the paired browser can open
`/api/state` to see the effective intensity (`crackleActivity`), silence in milliseconds (`crackleQuietMs`)
and automatic restart count (`crackleRecoveries`).

[Listen to the 30-second sample](crackle.m4a). The first 18 seconds use the defaults of 16% intensity and 22% volume.
The last 12 seconds use 70% intensity and 50% volume.

Sound plays through the fireplace computer’s default audio output. If the app cannot open a device at startup,
the remote shows **Audio unavailable**.

### Music

1. Tap **Library**, then **Upload MP3** and select one or more tracks. Each file can be up to 64 MiB. The app keeps
   existing files if names collide.
2. Tap a track to play it. Music starts stopped on every launch.
3. Use **Music volume** to adjust playback independently of the crackle. Use the previous and next buttons to skip
   tracks, **Pause** to hold your place or **Stop** to return to the beginning of the track.
4. Tap or drag the position bar to jump within the track. Playing music continues from there. A paused or stopped
   track waits at the new position until you press **Play**. The bar works once Fireplace knows the track's length,
   which it measures shortly after you add the file.

The music card shows the current track, where it plays from and the next three tracks. Tap **Playing from** to open
that list in the library, or tap a track under **Up next** to play it now. **Shuffle** mixes the order and keeps the
current track first. **Repeat off** plays to the end and stops. **Repeat all** loops. **Repeat one** loops the
current track.

The library has four tabs. Search filters the open list.

| Tab | Shows | Plays |
| --- | --- | --- |
| **Tracks** | Every track, sorted by title, artist, date added or duration | The whole library in title order |
| **Artists** | Each artist with their tracks and albums | The artist's albums in track order |
| **Albums** | Albums from the MP3 tags | The album in track number order |
| **Playlists** | Your playlists | The playlist in your order |

A tapped track keeps playing through the list you picked it from. **Play** and **Shuffle** above a list play all of
it. Long lists load more tracks as you scroll.

Tap **⋯** next to a track for more:

- **Add to playlist**, **Go to artist** and **Go to album**.
- **Download MP3** saves a copy on the device you're using, named after the artist and title.
- **Edit details** changes the title, artist and album that the remote shows. The MP3 file stays unchanged.
- **Delete from library** removes the file from the fireplace computer and from every playlist. With an
  [admin PIN](#admins), only admins can delete music.

To change many tracks at once, tap **Select**, then tap tracks or **Select all**. **Select all** picks every track
the search shows. Then tap **Add to playlist** or **Delete**.

All paired devices share the library, playlists and playback controls. Files stay in `~/.fireplace/music` on the
fireplace computer. You can also copy MP3s there and tap **Rescan folder**. Titles, artists, albums and track numbers
come from the files' ID3 tags. A file without tags appears under its filename and **Unknown artist**. Fireplace
keeps its index in `~/.fireplace/library.tsv`.

### Playlists

1. Open **Library → Playlists**, enter a name and tap **Create**.
2. Tap **Add tracks**. Search, select the tracks and tap **Add to “…”**.
3. Drag **≡** to change the order. For long moves, tap **⋯** and choose **Move to top** or **Move to bottom**.

Search inside a playlist to find an entry. Dragging works when the search is empty. Deleting a playlist keeps its
tracks in the library. A track can appear more than once. You can keep up to 100 playlists with up to 1000 tracks
each.

### yt-dlp downloads

Fireplace can save audio from a URL as MP3, or a whole [video](#videos), with yt-dlp, a separate open-source downloader. Fireplace doesn't include
yt-dlp or its download address. You enter the address once and confirm it on the fire.

1. Install ffmpeg on the fireplace computer: run `brew install ffmpeg` on a Mac or `sudo apt install ffmpeg` on the Pi.
   YouTube also needs Deno 2.3 or later. On a Mac, run `brew install deno`. For the Pi, see the Linux instructions on
   deno.com.
2. In **yt-dlp downloads**, enter the GitHub address of the yt-dlp project and tap **Install**.
3. The fire shows `yt-dlp` and a six-digit code for 60 seconds. Enter the code and tap **Confirm and install**.
   Fireplace downloads the newest release for this computer, compares it with the checksum published in the release
   and test-runs it.
4. Paste a URL and tap **Download**.

Fireplace downloads one URL at a time in the background, converts it to MP3 and adds it to the library. Downloads
continue when you close the remote. Queued URLs resume after a restart.

| Status | Meaning |
| --- | --- |
| Queued | Waiting for the downloads ahead of it |
| Waits for YouTube until … | YouTube is blocking downloads for now. See [below](#youtube-blocks) |
| Downloading | Shows progress and the time left |
| Converting to MP3 | ffmpeg is creating the MP3 |
| Added to your library | Tap play to listen |
| Already in your library | The same item was downloaded before. Delete the track to download it again |
| Failed | Shows the first error. Tap the output button for the full yt-dlp command and everything it printed |
| Canceled | Stopped before it finished. Tap **Try again** to restart it |

A URL that points into a playlist downloads only that item. Live streams and recordings longer than two hours are
skipped. A download starts only while at least 512 MB of disk space is free. A download stops after 45 minutes.

The card lists ffmpeg, ffprobe and the JavaScript runtime it found. Install anything missing and tap **Check again**.

**Check for updates** asks GitHub for the newest release, and **Update to …** installs it. Sites change often, so
update yt-dlp when downloads start to fail. **Change source** needs a new code from the fire. **Remove** deletes
yt-dlp and forgets the address. Your music, videos and the download list stay. Fireplace keeps yt-dlp, the queue and the
output of each download in `~/.fireplace/yt-dlp/`.

<a id="youtube-blocks"></a>
**When YouTube blocks downloads:** YouTube sometimes answers with *Sign in to confirm you’re not a bot*. This is about your internet connection, usually
after many downloads, and not about the video. Fireplace leaves 5 to 10 seconds between two YouTube downloads to avoid it. If it happens anyway,
all YouTube downloads wait, and Fireplace tries again after 15 minutes, 1 hour and 4 hours. Then they fail, and you can try again
later. Downloads from other sites continue. **Try now** asks YouTube at once, but doing that often makes it worse.
Install Deno if the card says that it is missing, and turn off a VPN.

**YouTube cookies:** if it still happens often, Fireplace can log in to YouTube with cookies from your browser.

1. Use a spare Google account. YouTube can block an account that is used with yt-dlp, for some time or forever.
2. Open a private browser window and log in to YouTube. Then open `https://www.youtube.com/robots.txt` in the same tab.
3. Export the cookies of `youtube.com` in the Netscape format, for example with a browser extension. The
   [yt-dlp FAQ](https://github.com/yt-dlp/yt-dlp/wiki/FAQ#how-do-i-pass-cookies-to-yt-dlp) names some and warns about one that was malware.
   Close the window without logging out. Otherwise the cookies stop working soon.
4. Save the file as `~/.fireplace/yt-dlp/cookies.txt` on the fireplace computer. To copy it to a Pi, use `scp`.
5. Tap **Check again**. The card then says whether the file contains a login.

Fireplace uses the cookies only after YouTube has blocked a download without them, and then for six hours. It gives yt-dlp a copy with nothing but the
lines for `youtube.com`, and makes your file readable only for you. When the cookies expire, the card tells you, and you
export them again. **Whoever has this file can use the account.** That is why you can't upload it in the remote, which has no HTTPS. Delete
the file to stop using it.

Only download content you have the right to download.

## Video

### Videos

Fireplace can download videos and play them on the fireplace screen with sound. They have their own library, separate
from the music.

1. Install ffmpeg and yt-dlp as described under [yt-dlp downloads](#yt-dlp-downloads).
2. In **Videos**, paste a URL and tap **Download**. Music and videos share one download queue.
3. Tap **Library** in **Videos** and choose a video to play it on the fireplace. Use the search field to filter by title
   or channel.

The remote can pause the video, jump to another position and change its volume. **Back to the fire** closes it. When a
video ends, the fire returns by itself. While a video is open, the fire waits: wood, flame colors and message timers
are held, the crackle is silent and music continues afterwards where it left off. Messages stay hidden, but a pairing
PIN still appears. On a Raspberry Pi, starting a video wakes a sleeping screen.

Videos play in up to 1080p on a Mac and 720p on the Pi. Other shapes get black bars. Live streams and videos longer
than four hours are skipped. A download starts only while at least 2 GB of disk space is free. It stops after three
hours or when less than 512 MB is left.

The trash button deletes a video from the fireplace computer. Files stay in `~/.fireplace/videos`, and the index is
`~/.fireplace/videos.tsv`. Fireplace lists only the videos it downloaded itself.

<a id="slot-machine"></a>
### Casino

Two machines play on the fireplace screen: the chicken slot machine and [roulette](#roulette). They share the money, the
sound and the remote. Every paired phone is a control panel, and one person plays at a time.

#### Chicken slots

**Carmelo’s Chicken Casino** is a slot machine with play credits, made for a party. It runs on the fireplace screen, and
every paired phone is a control panel. Carmelo is a chicken. He has opinions, and he always survives.

1. In **Casino**, tap **Add credits** and choose an amount. With an [admin PIN](#admins), only admins can do this.
2. Tap **Chicken slots**.
3. Pick one or two fruits and the bet for each, then tap **SPIN**. This big button never moves. In the games it becomes
   the one to tap, and everything else changes above it.
4. After about two seconds the reels stop. Tap the ones to **hold** before the others turn once more. A pair is already
   held for you, and you can change that.

You bet 100, 200 or 500 C (credits) on each fruit. A light runs around 20 fields, and each one is equally likely:

| The light stops on | Fields | You get |
| --- | --- | --- |
| A fruit you picked | 3 for each fruit | 2.5 times the bet on that fruit |
| The cherry | 1 | Your bet back |
| The fox | 1 | Half your bet back if you tap **SHOO!** within 2.5 seconds |
| Carmelo | 2 | He sits on the middle reel in the next game and counts as anything |
| The rotten egg, or another fruit | The rest | Nothing |

**Two equal reels** pay a tenth of the bet, except for feathers.

**Quick games** wait on the five fields marked with **?**. The marks change with every spin, and about every fourth game
stops on one. The games take about ten seconds and pay a little every time. The same one comes at most twice in a row:

| Quick game | What you do | You get |
| --- | --- | --- |
| **Whack the fox** | Tap **1** to **4** when the fox looks out of a hole. Hitting Carmelo costs a fox | 0.1× for every two foxes, up to 0.5× |
| **Chicken race** | Bet on one of four hens within four seconds, then **CHEER!** Cheering is loud and changes nothing | 0.8×, 0.3× or 0.1× |
| **Where is Carmelo?** | Follow his bucket while six pairs change places, then tap its number | 0.5×, or 0.1× for a wrong one |
| **Cross the road** | Tap **HOP!** for each of five lanes. A car ends the walk, but not Carmelo | 0.1× to 0.8× |
| **Chicken tower** | Six hens swing on a rope. Tap **DROP!** when one is above the others. If one misses, the tower falls | 0.1× to 0.8× |
| **Chicken choir** | Four hens sing 3, 4 and then 5 notes. Tap **1** to **4** to sing them back. A wrong note ends the concert | 0.1×, 0.2×, 0.3× or 0.6× |
| **Slaughterhouse** | Seven hens run for the door, and none of them runs like the others. Tap **CHOP!** when one is on the block. Whoever escapes moves to the country | 0.1× to 0.8× |

**Surprises** interrupt every other spin: a power cut, a UFO, a disco, flying eggs or Carmelo’s mother. They never change
a result, and the reels stay readable while you choose what to hold.

Three equal reels start something bigger. The prizes are multiples of your whole bet. The
screen shows only the credits you win.

| Three | What happens | What you do |
| --- | --- | --- |
| Pans | **Fry the Chicken**, over the real fire | The prize grows from 1× to 20×. He never burns below 1.8×, and he smokes for two seconds first: take him out! If he burns, 0.5× is left |
| Slingshots | **Throw the Chicken** | Pull back on the phone and let go, twice. Mind the wind. The church tower pays 2×, the window before it nothing |
| Eggs | **Lay THE GOLDEN EGG** | Tap **PUSH!** and keep the pressure in the green zone. All phones can help |
| Hens | **CHICKEN OVERRUN** | A wheel decides how many free spins you get, from 3 to 12. Then they run while 100 chickens lose their heads and lay eggs everywhere. Tap **CLUCK!** for more points. A million points are 100 C |
| Corn cobs | Carmelo eats them | You get 1.5× |
| Feathers | Carmelo has none left | Look away |

**The wheel of free spins** has one field for each number from 3 to 12, and all are equally likely. It waits three
seconds, turns for ten and stops at the pointer. The more free spins there are, the faster they follow each other.

**After the overrun, you are the Chicken King Champion Queen.** One of four songs plays, never the same one twice in a row,
and for about 20 seconds you are the biggest winner of all time: a coronation, the top of the world, the front page and
fireworks. Every tap on **CHEER!** launches a rocket. The credits you won appear when the song is over.

**The golden egg** pays 10× and the whole pot. The pot is always visible and grows by 2% of every bet. But first comes the
triumph: one of four songs plays, and the camera leaves the Alps, the Earth, the Moon, the Sun and the Milky Way behind.
Out there you become the **Supreme Galactic Chicken Emperor**, King of Kings and Queen of Queens. Every
title appears when it is sung. It takes about 20 seconds, as long as the song, and other music waits. Every tap on **HAIL!**
launches a rocket. The credits you won appear at the end. The pictures of the Earth, the Moon and the galaxies come from
[NASA](artwork.md#assetsspace). Back at the
fire, the flames then burn golden for a while if there is wood.

**The egg basket** at the bottom right fills up while you play. Every game adds an egg, and the rotten egg adds three.
With 40 eggs, after a little under 40 games, **EGG PANIC** starts: your own eggs rain down again, and Carmelo has to
catch them. Tap **1** to **4** to send him to a lane. Two eggs are worth a tenth of your average bet while
collecting. Golden eggs count five times, and a rotten one costs three. The basket survives a restart.

On average the machine pays back about 85% of the credits played. Perfect play raises that to about 91%, and careless play
lowers it to about 67%. Almost 80% of all games pay something, mostly a little. Three equal reels start a party game about
every 13 games.

If a game is interrupted, its prize or the average prize of the quick or party game is added.

**Debug mode** is for trying things out. When an [admin PIN](#admins) is on and you are logged in as an admin, **Debug: start an
event** appears below the machine. It starts any quick game, party game or surprise right away, the winner's show and the
golden egg too, and ends the game that is running. These games cost nothing and pay as usual, but they don't count in the
totals, add no eggs and leave the pot alone. Without an admin PIN there is no debug mode.

#### Roulette

Tap **Roulette** in **Casino**. The wheel has 38 pockets: 1 to 36, the zero and the double zero.

1. Pick a chip of 100, 500, 1’000 or 5’000 C and tap the fields to bet on. Every tap adds a chip. **−** takes the chips off
   the next field you tap, and **Clear** takes all of them.
2. Tap **SPIN**. Only now the bets cost something.
3. Afterwards, **SAME BETS** puts the last chips down again.

| Bet on | A winning chip becomes |
| --- | --- |
| One number, 0 or 00 | 36 chips |
| A dozen or a column | 3 chips |
| Red or black, odd or even, 1 – 18 or 19 – 36 | 2 chips |

These are the usual rules of the American wheel. Every pocket is equally likely, and with 0 and 00 only their own number
wins. On average the table pays back 94.7% of the bets, so more than the slot machine. It takes at most 20’000 C a
game from each player. Roulette adds no eggs and leaves the pot alone. The screen shows the last numbers.

**Playing together:** without [personal accounts](#accounts), everybody puts chips on the table with the credits in the machine. With them,
up to eight people play at the same time, each with their own credits and a color of their own:

- The screen shows whose chips lie where, and what everybody bets and wins. On your phone, your chips show their value and those of the
  others are dots.
- Tap **I’M READY** when you are done. The ball rolls as soon as all are ready. The first one who is ready starts a countdown of 15 seconds
  for the last bets, so nobody can hold up the table. If you play alone, it rolls at once.
- Whoever has chips on the table when the time is over plays, ready or not. Changing your bets means you aren’t ready any more.
- **I’m done** takes your chips off the table and gives up your place. Without chips you lose it 30 seconds after your last tap if somebody
  else needs it.

<a id="accounts"></a>
#### Money and accounts

The credits are play money. The machine and each account hold up to 1’000’000 C, and
everything survives a restart.

**Pay out and in:** at first, everybody plays with the credits in the machine. Between two games, **Pay out** moves all of them
into your own pocket, and **Pay in** puts your whole pocket back. The pocket belongs to your browser. The fireplace
keeps the money, so nobody can change it on their phone. If you use **Sign out** or delete the cookies, this browser loses
its access to the pocket.

**Personal accounts:** an [admin](#admins) can give everybody their own account.

1. Log in as admin, tap **Accounts** in **Casino** and turn on **Everybody plays with their own account**. The credits in the machine
   move to your account.
2. Tap **+** beside an account to add credits. The list shows the credits, games and wins of everybody. The trash button removes an account and its
   credits.
3. At the slot machine, whoever taps **PLAY** gets the seat and plays with their account. The others see who plays. They can cheer and
   cluck, but not touch anything else. At the [roulette](#roulette) table, everybody plays at the same time.
4. **I’m done** frees the seat. After 30 seconds without a tap, somebody else can take it, and after five minutes the casino closes.
   A game that is running always ends first.

Every account starts with a funny name and no credits. Tap **Account**, then **Rename** to change yours. The pot and the egg basket belong to everybody.
Turning personal accounts off keeps all of them, and everybody can pay their credits into the machine.

<a id="link-devices"></a>
**One account on several devices:** link your phone and your tablet, or play as a team with a friend.

1. On one device, tap **Account** in **Casino**, then **Show QR code**.
2. Point the camera app of the other device at it and open the address. A device that is new to this fireplace pairs first. If the
   camera opens a different browser from the one you use, tap **Account** and **Scan QR code** in yours instead, and take a photo of the code or
   type its eight digits.
3. Tap **Link** on the second device.

Both devices now use the account of the device that has shown the code. Their credits, games and codes from
[cashing out](#cash-out) are added together, unless that makes more than 1’000’000 C. A code works once and for three minutes.
**Separate this device** gives the device a new, empty account. The credits stay with the others. It works the same
with pockets, without personal accounts. The page can’t show a live camera picture, because browsers only allow that with HTTPS.

**The account of the admins:** all devices that are logged in as admin share one account. The first one brings its own account and
its credits. If another device had credits before, they wait until it logs out as admin, or you move them with
**Account** and **Move … into the admin account**. There you can also turn off **Use the admin account on this device**, until the next login.
Turning off the admin PIN leaves the shared account to the device that does it.

<a id="cash-out"></a>
**Cash out:** with an [admin PIN](#admins), credits can also leave the fireplace as a code for another system, such as a
shop or a bar at your party.

1. Log in as admin and open **Accounts** in **Casino**. At **Cash out**, tap **Set up**.
2. Enter the URL of the other system, choose **POST** or **GET** and enter a preshared key of at least 16 characters.
   **Generate** makes a good one. Copy it to the other system, because Fireplace never shows it again.
3. Everybody now finds **Cash out** beside their credits. It turns all the credits in their pocket or account into one code.

Fireplace sends these three values, for GET in the URL and for POST as form data (`application/x-www-form-urlencoded`):

| Value | Example | |
| --- | --- | --- |
| `code` | `0001-1800-4285-8608-2694` | 20 digits in groups of four |
| `amount` | `1180` | The credits |
| `date` | `2026-12-23T22:10:05+01:00` | When the player tapped **Cash out** |

The other system answers within ten seconds with status 200 and `OK`, or with a JSON object that contains `"status": "OK"`.
Only then the player sees the code. It stays on their phone under **Cash out**.

- **Any other answer** below status 500 means no, and the credits go back to the player. The same happens if nobody can be reached.
- **No answer, or status 500 and above:** Fireplace can't know whether the code has arrived. The credits wait, and **Try again** sends
  the same code. The other system must therefore answer `OK` again to a code it already has, without counting it
  twice. If that never works, an admin can give the credits back in **Accounts**.

The code itself contains everything needed to check it:

| Digits | Meaning |
| --- | --- |
| 1 – 7 | The amount |
| 8 – 11 | A running number, so that two codes for the same amount differ |
| 12 – 20 | The signature: HMAC-SHA256 of digits 1 to 11 as text with the preshared key. The first 12 hexadecimal digits of the result, as a number, modulo 1,000,000,000 |

In Python, for example:

```python
import hashlib, hmac

def amount_of(code, key):
    """The credits, or None if the code is wrong."""
    digits = code.replace("-", "")
    if len(digits) != 20 or not (digits.isascii() and digits.isdigit()):
        return None
    full = hmac.new(key.encode(), digits[:11].encode(), hashlib.sha256).hexdigest()
    signature = "%09d" % (int(full[:12], 16) % 1_000_000_000)
    return int(digits[:7]) if hmac.compare_digest(signature, digits[11:]) else None
```

A right signature doesn't mean that a code is new. The other system has to remember which codes it has paid. After 10,000 codes the
running number starts again, so change the key before. The signature doesn't cover the date.

If codes are worth something, think about who can add credits: the [URL for adding credits](#external-button) needs no PIN. Disable it if you
don't use it. Prefer `https://` for the other system, because `http://` sends the code in clear text. Turning
off the admin PIN also deletes the URL and the key. They are saved in `~/.fireplace/cashier`, readable only for the user that
runs Fireplace.

<a id="controller-mode"></a>
#### Playing with the game master controller

Another program, the game master controller, can send the players and keep the money. Then only its players can play, and it books every bet
and every win on their accounts there. Fireplace keeps no money of its own in this mode. You need an [admin PIN](#admins).

1. Log in as admin, tap **Accounts** in **Casino** and turn on **Play with the game master controller**. This isn’t possible while somebody
   plays.
2. Copy the **Address** and the **Token** to the game master controller. Whoever knows the token can send players and settle games, so keep
   it secret. **New token** replaces it, and the old one stops working.
3. Players start on their own page in the game master controller. It opens the casino on their phone, without pairing.

**Your own casino waits.** Its credits, accounts, codes, pot and egg basket stay untouched and are back as soon as you turn the mode off.
In the mode, the pot and the basket start empty every time you turn it on, and all players share them. The mode survives a restart.

**For players:**

- One person plays at the slot machine, or up to eight at the roulette table. The first one decides which game runs. To change it,
  everybody has to stop first.
- The page starts with only the casino: the name, the balance, **I’m done** and a link back to the game master. The link for a phone works
  once and for three minutes, but several phones can open the same visit, each with its own link.
- **Show everything** opens the whole page with fire, music, videos and messages. **Only the casino** at the top goes back. Switching
  works at any time and changes nothing in the game. Reloading the page keeps the view.
- As long as the visit lasts, a player can do the same as a paired phone, without a PIN. They can never log in as admin, so everything that
  needs an admin stays closed.
- If the phone is also paired, it keeps its own rights, also those of an admin. In the casino it plays with the balance of the visit.
- After a tap on **SPIN**, nothing turns until the bet is booked. If there is no answer within three seconds, the phone says **No connection to the
  game master. Nothing was taken.**
- At the roulette table, all bets are asked for together. If one is refused, these chips go back and the ball rolls for the others.
- The next bet has to wait until the last game is booked.
- A visit ends with **I’m done**, after 30 seconds without a tap if somebody else needs the place, and after five minutes without a tap in
  any case, also when others play on. It also ends when the casino closes or Fireplace restarts. A game that is running always ends first.
  Only taps in the casino count, not those for the fire or the music.
- After the visit, a paired phone shows the normal page. Any other phone loses all access at once. It can go back to the game master or
  connect with the PIN from the screen.

**What else is different:**

- All amounts appear in the unit of the game master, such as **2 €** instead of 200 C. The screen shows bets and wins, but never how much
  money somebody has.
- Paired phones control fire, music and videos as before. In the casino they can only watch, cheer and cluck.
- These are off: adding credits, also with the [URL](#external-button), setting to zero, paying in and out, renaming and removing accounts, linking
  devices, cashing out, the shared account of the admins and the debug mode.
- The keyboard and the button URLs act for the player at the slot machine.
- While somebody plays, only an admin can start a video, close the casino or restart Fireplace. **S** on the keyboard doesn’t close it either.

**If something goes wrong:** Fireplace saves a bet before the game starts and a win before it reports it. After a power cut, a
running game counts with its prize or the average prize. The win waits until the game master has booked it, even for hours. If the disk
can’t be written, no game starts.

**Turning it off** asks for confirmation and ends all visits. If games are not settled yet, the question lists their bets and wins, because the
game master will never hear about them. It is better to wait until they are booked. Turning off the admin PIN also turns off this mode
and asks the same question.

The mode is saved in `~/.fireplace/controller.tsv` and the token in `~/.fireplace/controller.token`, readable only for the user that runs
Fireplace. The interface is described in [Building and debugging](development.md#controller-mode).

#### Sound, closing and keyboard

While the casino is open, the fire waits as it does for a video. Music continues and gets quieter during a game. It pauses
during the chicken choir and the chicken overrun, and then continues at the same place.
**Back to the fire** closes the casino, and so do five minutes without input. Starting a video closes it too. During a
video, close the video first.

With a keyboard on the fireplace computer:

| Key | In the casino |
| --- | --- |
| **1**–**5** | Pick or remove lemon, grapes, melon, strawberry or bell |
| **1**–**3** | While the reels wait: hold or release a reel |
| **1**–**4** | At the slingshot: less or more force, lower or higher. In the egg panic and the quick games: run to a lane, hit, bet, lift a bucket or sing. **←** and **→** also run and bet |
| **←** or **→** | Lower or raise the bet, or change the angle of the slingshot |
| **↑** or **↓** | Change the force of the slingshot |
| **Space** | Spin, shoo, take him out, throw, push, cluck, cheer, hop, drop or chop |
| **1**–**5**, **←**, **→** | At the roulette table: 100 C on red, black, odd, even or 1 – 18, no bets, the same bets. With personal accounts, only **Space** works and asks for the last bets |
| **S** | Return to the fire |

The credits, the accounts, the pot and the egg basket are saved in `~/.fireplace/slot.tsv`, and those of the
[controller mode](#controller-mode) in a file of their own.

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

### Admins

Without an admin PIN, everybody who is paired can do everything. For a party, you can keep a few things to yourself:

1. Open **HTTP endpoints** and tap **Turn on admin PIN**.
2. Enter four digits twice and tap **Save PIN**. This device is now an admin.
3. On other devices, tap **Log in as admin** at the top of the remote and enter the PIN.

From then on, only admins can

- add credits in the casino or set them to zero,
- see all [accounts](#accounts), turn personal accounts on or off and set up [cashing out](#cash-out),
- let the casino play with the [game master controller](#controller-mode), and then start a video, close the casino or restart Fireplace while somebody plays,
- use the [debug mode](#slot-machine) of the slot machine,
- delete music,
- see **HTTP endpoints** and change the PIN there.

In the casino, all admins [share one account](#accounts).

Everything else stays open to all paired devices. The URLs you have created keep working without a PIN, including the
one that adds credits.

An admin stays logged in until **Log out as admin** or **Sign out**, also after a restart of the browser or Fireplace.
Changing the PIN logs out all other admins. After five wrong PINs, nobody can log in as admin for 30 seconds.

If you forget the PIN, delete the file `~/.fireplace/admin` on the fireplace computer. This turns the admin PIN off. The file
holds only a salted hash, but four digits are quickly guessed by somebody who can read it, so don't reuse a PIN that matters.

### Raspberry Pi startup

On a Raspberry Pi, open the paired remote and turn on **Open after reboot** below **Daily schedule**.
The switch starts off. Fireplace opens whenever the current user signs in to the graphical desktop.
Turning the switch off leaves the current fire running and removes the startup entry.

For unattended restarts, the Pi must boot to the desktop with desktop auto-login enabled.
Fireplace leaves these [Raspberry Pi OS settings](https://www.raspberrypi.com/documentation/computers/configuration.html)
unchanged. With auto-login enabled, anyone with physical access can use that account.

The switch manages `~/.config/autostart/local.fireplace.app.desktop` (or the equivalent under
`$XDG_CONFIG_HOME`). The launcher uses the current executable and retains the configured web port and
`--local-only` setting. Turn the switch off before moving a portable installation, then enable it again
from the new location.

### Restart and update

The bottom of the fire controls shows the running version and a **Restart** button. It starts the program that is
installed now, so you can update the Pi while the fire burns:

1. Install the new package, for example with `sudo apt install ./fireplace-arm64.deb`.
2. The remote shows **An update is installed. Restart to use it.**
3. Tap **Restart** and confirm. The fire returns after a few seconds, and open remotes load the new version’s page.

The web address, startup options, display mode and paired devices stay. Music, videos and games stop, messages disappear
and the fire controls return to their defaults. An interrupted game adds its prize as described under
[Slot machine](#slot-machine). Before stopping, Fireplace checks that the installed program starts. If it doesn’t, the
current fire keeps burning and the remote says so.

The button is available from version 1.1.21. After updating from an older version, quit Fireplace and open it again,
or reboot the Pi.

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

The mouse pointer stays hidden over Fireplace on the Pi, in fullscreen and in a window. Elsewhere it is hidden in
fullscreen only.

### Network and privacy

The remote listens on all IPv4 interfaces at `0.0.0.0:8080` by default. It accepts private IPv4, link-local and
loopback clients. Use the numeric address shown on the display or `http://localhost:8080` on the same computer.
If the preferred port is busy, the app chooses an available port and shows it in the address.

**Use a trusted network.** HTTP traffic includes the PIN, pairing cookie, messages and MP3 transfers in clear text. Anyone on the
local network can request a PIN on the display. Keep the port off the public internet. The token of the
[game master controller](#controller-mode) and the links for its players also travel in clear text.

Fireplace connects to the internet only for [yt-dlp downloads](#yt-dlp-downloads): to GitHub when you install yt-dlp
or check for updates, and to the sites in the URLs you queue. Until you confirm a yt-dlp address, the app makes no
outbound connections. Every paired device can queue downloads and read their output.

| Option | Effect |
| --- | --- |
| `--port 8888` | Request a different port between 1024 and 65535 |
| `--local-only` | Accept connections only from the fireplace computer |
| `--no-web` | Disable the remote and Pi screen scheduler |
