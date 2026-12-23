# Artwork

The photographic PNGs and the app icon were created with the built-in image generation tool. The prompts below are recorded verbatim. The app renders the flames and moving wood at runtime.

## `assets/slot.png`

A 2048×3072 sheet for the slot machine, in the order of the enums in `src/slot.hpp` and `src/casino.cpp`: three rows of eight 256-pixel pictures, eight 512-pixel poses of Carmelo, one row of 256-pixel landscape pictures, four more poses for the chicken overrun, and two rows of small pictures for the overrun and the egg basket.

- These small pictures come from [Noto Emoji](https://github.com/googlefonts/noto-emoji) release `v2.042`, resized to 232 pixels, under the Apache License 2.0 in `src/vendor/noto-emoji.LICENSE`: `1f352 1f34b 1f347 1f349 1f353 1f514 1f98a 1f373 1f33d 1fab6 2b50 2728 1f31f 1f4ab 1f389 1f38a`.
- Carmelo comes from the author's `mi-carmelo` project. His poses, the eggs, the slingshot, the landscape and everything in the last four rows were drawn as SVG for Fireplace in the same style.

## `assets/chicken.wav`

Nine short clips, 24 kHz mono, cut from four recordings by “alys” from May 6, 2008. PDSounds.org published them as public domain, and Wikimedia Commons hosts them with the templates `PD-author` and `PD-pdsounds.org`. The clips were high-pass filtered, faded and brought to the same level. Their positions are in `src/slot_sound.cpp`.

| Clips | Recording on Wikimedia Commons |
| --- | --- |
| Three clucks and the long cackle | `Hen announcing shes lain an egg.ogg` |
| One cluck and the chatter | `Chickens demanding food.ogg` |
| The panic and the applause | `Hens leaving coop.ogg` |
| The crow | `Medium rooster crowing.ogg` |

## `assets/king-1.mp3` to `king-4.mp3`

Four songs of about 20 seconds for the winner of a chicken overrun: two versions each of “Long Live the King” and “The Chicken
King”. The author provided them. They were made with the AI Music Generator of aimusic.so. The files are unchanged.

## `assets/eternal-1.mp3` to `eternal-4.mp3`

Four versions of “Supreme Galactic Chicken”, 19 to 21 seconds long, for the golden egg. The author provided them, made with the
AI Music Generator of aimusic.so. The files are unchanged. The times in `src/triumph.hpp` come from a transcription with
word timestamps by the speech recognition model Whisper.

All other sounds and tunes are calculated by the app.

## `assets/space/`

Photographs and maps from NASA, for the triumph after the golden egg. `assets/space/CREDITS.txt` names every source and ships with the
app.

| File | Content |
| --- | --- |
| `alps.jpg` | The Aletsch glacier and 80 km around it on September 7, 2025, seen by Sentinel-2. 2048 pixels, straight from above |
| `alps-wide.jpg` | 350 km around it, combined from 168 pictures of July to September 2025. Each pixel is one of its darker ones, so the clouds are gone |
| `europe.jpg` | 2100 km around it, from the Blue Marble, in the colors of the pictures above |
| `earth.jpg` | The Blue Marble, 4096×2048 |
| `earth-maps.jpg` | Red: clouds of one day. Green: lights at night. Blue: the sea |
| `moon.jpg`, `milkyway.jpg` | The Moon, and the glow of the Milky Way around us without its bright stars |
| `galaxy.jpg` | The Milky Way from outside. Nobody has been there, so it is an artist's concept |
| `galaxies.jpg` | The Hubble Ultra Deep Field. Almost every dot is a galaxy |

## `assets/embers.png`

```text
Use case: photorealistic-natural
Asset type: background environment for a cozy real-time fireplace. Very wide panorama in 2.39:1 aspect ratio. A quiet intimate straight-on photograph looking into the inside of a small historic firebox. We will add the wood and the flames in the software, so here we ONLY need the soft little glowing embers and the back wall. The upper 78% is empty dark shadow, soot-stained old firebricks faintly illuminated in warm chocolate brown immediately above the coal bed at the center, disappearing into near-black towards top and sides. A softly lit suggestion of the receding side walls at the far edges. Bottom 22% of image: a low uneven horizontal bed of tiny partly spent embers in fine fluffy grey wood ash, like a miniature landscape of little warm glowing gold-orange coals partially covered in grey ash, brightest and densest near center fading to black at sides. Quiet restrained low-key warm ember light, lovely gentle gradients, slightly soft filmic look, natural optical depth. No harsh bright red, no harsh contrast. No large objects, NO LOGS, NO WOOD, no big lumps. Absolutely no flames or sparks. No grate or tools, no frame or fireplace surround, no text.
```

## `assets/wood.png`

```text
Use case: photorealistic-natural
Asset type: a transparent PNG texture sheet, wide landscape 3:2 framing, for a fireplace simulation. Four separate individual slender pieces of real, partially burnt firewood stacked as a catalog on a TRANSPARENT BACKGROUND. Exactly FOUR 100% separate horizontal rows equally spaced, one single piece in each row, all fully in frame. Keep clear gaps between rows with absolutely nothing touching. Each piece is horizontal, long and slender, around eight times as long as it is thick, fills almost the whole width. All pieces parallel and straight horizontal.
These are the gently rounded smaller pieces of smoky birch and beech wood found in a small cottage hearth. Each piece looks different. Beautifully irregular and understated, with streaks of peeling soft ashy bark, delicate lengthwise grain, edges softened by the heat. Worn dark velvety brown charcoal with dusty grey ash in patches, some fine warm amber lines in small cracks, and some natural warm brown surface remaining. No garish red, no bright patches. One has silvery peeling bark, one more burnt with fine delicate fissures and one is thin split wood, one very dark and well burned away with wisps of pale ash. Ends are old, rounded, partly crumbled, no clear sharp saw cuts. Camera side on, with a very small glimpse of end grain. Realistic photographed hearth objects, warm subtle diffuse firelight from above and below, shadow on the front faces. No dramatic lighting, no oversharpening. No flames, no smoke, no background, no cast shadows or ground, no sparks, no labels or text. Genuine transparent background between and around each separate piece.
```

## `macos/icon.png`

```text
Use case: stylized-concept
Asset type: Mac desktop app icon, 1024×1024 transparent PNG.
A single elegant, beautifully finished macOS app icon for a realistic fireplace app. A softly rounded-square near-black polished obsidian tile occupies about 87% of the canvas. Exactly front facing. At its center a single iconic sculptural flame, asymmetrical and curving slightly, made of two or three layers of luminous, subtly translucent glowing amber-orange and honey-yellow glass, and a smaller warm pale yellow core. Crisp smooth silhouettes and silky gradients, beautiful warm orange light softly reflected on the surrounding obsidian. A refined, minimal, premium macOS icon with soft bevels. Use a dark reddish brown to warm charcoal-black background inside the tile. The tile is opaque. Transparent area outside the rounded square tile on all sides. No text, no marks, no border, no extra objects, no perspective, no white highlights on the outer tile.
```
