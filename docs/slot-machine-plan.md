# Plan: Slot machine

Status: implemented in Fireplace 1.1.19, replaced in 1.1.20 by [Carmelo's Chicken Casino](chicken-casino-idea.md) · 2026-12-22 · Internal planning document (not packaged)

[Features in detail](features.md) · [Development](development.md) · [Video plan](video-plan.md)

## 1. Goals

1. Bring the **Mini Slot** from `mi-carmelo` to the fireplace display: the ring of fruits, the running light, the
   chicken, the effects and the sounds.
2. Add money in the web remote.
3. Play from the phone, which becomes the control panel, or with a keyboard at the display. The fire returns afterwards.

### Non-goals

- Real money, payments, or exchanging the credit for anything.
- A connection to `mi-carmelo`: no shared accounts, coins, points or trophies.
- Player accounts, rankings, a jackpot, other games, and playing in the browser without the display.

## 2. Decisions

| # | Question | Decision | Not chosen |
| --- | --- | --- | --- |
| Q1 | What is the money? | CHF, as play money. The 100 coins of a game in `mi-carmelo` became CHF 1.00 | Coins |
| Q2 | Whose money is it? | One balance in the machine, shared by everyone, like a real one | A balance per paired phone |
| Q3 | Who can add money? | Every paired device | Ask for a code shown on the display first |
| Q4 | How much does the machine pay back? | About 96%, close to the `mi-carmelo` code today | 80%, as first written in `minislot.md` |
| Q5 | Which fruit pictures? | Google's Noto Emoji, packed into one image (release `v2.042`, Apache 2.0, notice included) | New artwork that you generate, like the wood and embers |
| Q6 | Keep the chicken in the middle? | Yes, rocking during a spin as in `mi-carmelo` | A flame as the mascot |
| Q7 | When does the fire return by itself? | After 5 minutes without input | Only when someone closes the machine |

## 3. The original game

Source: `api/slot.php`, `js/app.js` (lines 693–1287) and `css/style.css` (from line 939) in `mi-carmelo`. The code is yours
and MIT-licensed, so it can be reused here.

- A 6×6 board with 20 fields around the edge: 🍒 🍋 🍇 🍉 🍓 🔔 repeated, with ☢️ replacing one random field.
- The player picks one or two of 🍋 🍇 🍉 🍓 🔔 and a stake of 1×, 2× or 5×. Each fruit costs 100 coins × stake.
- The result is drawn first. The light then runs for about five seconds and stops on a matching field.

| Result | One fruit | Two fruits | Payout |
| --- | --- | --- | --- |
| Win: the light stops on a picked fruit | 21% | 44% | 400 coins × stake |
| 🍒 Cherry | 7.9% | 5.6% | The money back |
| ☢️ Nuke | 9.5% | 6.7% | Nothing, but a loud explosion |
| Another fruit | 61.6% | 43.7% | Nothing |
| 🤩 Free spin, on top of any result except a win | 4.0% | 2.8% | One free spin |

### Two mistakes not to copy

1. **Free spins can beat the machine.** A free spin won with a 100-coin game can be played with two fruits at 5×.
   Playing one fruit at 1× and using free spins that way pays back about **128%**, so the balance grows forever.
   Here a free spin keeps the stake and number of fruits it was won with.
2. **The light speeds up instead of slowing down.** Its steps start at about 165 ms and end at 20 ms. `minislot.md` asks for
   the opposite. Here it starts at about 28 ms per field, and the last field takes about half a second.

`mi-carmelo` still has both. This plan doesn't change that project.

## 4. Rules in Fireplace

- Same odds as in the table above. 100 coins are CHF 1.00, so a win pays CHF 4.00 × stake.
- Free spins are used first. The player may change the fruits but not their number or the stake.
- A cherry on a free spin gives the free spin back. In `mi-carmelo` it pays nothing.
- Payback, calculated exactly: **95.7%** with one fruit, **96.3%** with two.
- Random numbers come from the operating system. The picked fruits never influence the odds.
- The balance is between CHF 0 and CHF 10’000. Without enough money, **Spin** is disabled and the display says
  "Add money on your phone".
- A win that would exceed the maximum is capped there.

## 5. On the display

```text
┌──────────────────────────────────────────────────────────────┐
│                     🍒 🍋 🍇 🍉 🍓 🔔                        │
│   CREDIT            🍓             🍒        YOUR FRUITS     │
│   CHF 24.00         🍉   chicken   🍋          🍋  🔔        │
│                     🍇  ▒▒ ▒▒ ▒▒   🍇                        │
│   1 free spin       🍋   ● ● ● ●   ☢️        STAKE  2×       │
│                     🍒 🔔 🍓 🍉 🍇 🍋        PRICE CHF 4.00  │
│                      You win CHF 8.00!                       │
└──────────────────────────────────────────────────────────────┘
```

- The board uses the display height. Credit and bet sit left and right of it. On narrow or upright windows they move
  above and below.
- The background is the existing picture of the embers, dimmed. The fire itself is held, so the Pi only draws
  about 100 small pictures per frame.
- The running light leaves a short trail, so it also looks smooth at 30 frames per second on the Pi.
- Win: the field pulses, three fruits appear in the middle and stars fall across the whole display. Cherry, nuke and
  free spin get their own effects, as in `mi-carmelo`. Nothing flashes more than three times per second.
- A pairing PIN stays visible on top.

| While the machine is open | |
| --- | --- |
| Fire, wood, flame colors, message timers | Held, as during a video |
| Crackle | Silent |
| Music | Continues. The machine's sounds play over it |
| Sleeping Pi display | Wakes when the machine is opened |
| Video | Only one at a time. Starting a video closes the machine. The machine can't open during a video |

### Keyboard

| Key | While the machine is open |
| --- | --- |
| **S** | Open or close the machine (also works from the fire) |
| **1**–**5** | Pick or remove a fruit, instead of throwing chemicals |
| **←** **→** | Change the stake |
| **Space** | Spin, instead of pausing the fire |

All other keys keep their function. Money can only be added in the web remote.

## 6. In the web remote

A new **Slot machine** card below **Videos**, in English like the rest of the remote:

- **Closed:** the credit, **Add money** and **Play on the fireplace**.
- **Open:** five fruit buttons, the stake 1× / 2× / 5×, a large **Spin · CHF 4.00** button, the result, the sound volume and
  **Back to the fire** at the same size as in **Videos**.
- **Add money** opens a small window: **+ CHF 5**, **10** and **50**, a field for another amount in whole francs, and **Set to
  zero** with a confirmation. One line shows the number of games and the money played and won.
- The fruits and stake are shared. Every paired phone and the display show the same selection.
- The phone doesn't reveal the result early. Credit and result change once the light has stopped on the display.

## 7. How it works

```text
phone / keyboard ─▶ SlotMachine ─▶ draw result ─▶ save new balance ─▶ start the spin
                        │
                        ├─ view()  ─▶ Renderer::drawSlot()    light, chicken, effects, texts
                        ├─ mix()   ─▶ FireAudio callback       ticks, win, cherry, nuke
                        └─ status() ─▶ web remote              result only after the light stops
```

- **Money is safe.** The final balance is saved before the light starts. A crash or power cut during a spin loses only
  the animation. If saving fails, the spin doesn't happen and no money is taken.
- **One spin at a time.** A second tap, or a second phone, gets "already spinning". Closing the machine during a spin
  keeps the result.
- **Picture and ticks match.** Both follow the same precalculated timetable for the spin.
- **Sounds** are calculated once when the machine first opens, from the same tones and noise as in `mi-carmelo`. No
  sound files are needed.
- **Locks.** The machine has its own lock and never writes the file while holding it. The render loop reads a copy. The
  audio callback only try-locks and otherwise continues with its previous copy.

### Files

| File | Change |
| --- | --- |
| `src/slot.{hpp,cpp}` | New: rules, balance, spin timetable, sounds |
| `src/renderer.{hpp,cpp}` | `drawSlot()` with one shader for pictures, rounded fields and glow |
| `src/lettering.{hpp,cpp}` | A function for short texts at a fixed size. Today every text is stretched to fill its area |
| `src/audio.{hpp,cpp}` | Mixes the machine's sounds over the music |
| `src/remote.{hpp,cpp}` | `POST /api/slot`, a `slot` object in the status, the `slotVolume` setting, held fire |
| `src/main.cpp` | Shows the machine, keys, `--slot` for test snapshots |
| `assets/slot.png` | New: fruits, bell, nuke, stars and chicken in one image, used by the display and the remote |
| `assets/index.html`, `remote.js`, `remote.css` | The **Slot machine** card and **Add money** window |
| `Makefile` | New source, test and asset, plus the Noto license notice in the packages |
| `README.md`, `docs/features.md`, `docs/development.md`, `docs/artwork.md` | Description, keys and picture source |

`~/.fireplace/slot.tsv` holds the balance, free spins with their stake, last selection and the three totals.

### HTTP API

Only for paired devices, like the other controls. Amounts are in Rappen.

| `POST /api/slot` | Result |
| --- | --- |
| `action=open` · `close` | 204, 409 while a video is open |
| `action=select&fruits=lemon,bell&stake=2` | 204, 400 for an invalid selection, 409 during a spin or when a free spin fixes the bet |
| `action=spin&fruits=lemon,bell&stake=2` | 204, 402 not enough money, 409 closed or already spinning, 500 can't save |
| `action=credit&amount=1000` | 204, 400 unless 100–100,000 in steps of 100, 409 above the maximum |
| `action=reset` | 204, 409 during a spin. Sets the balance to zero and removes free spins |

`/api/state` and `/api/messages` add a `slot` object: open, spinning, time left, credit, free spins, selection, last result
and totals. The automation URLs under `/button/` don't get slot machine controls.

## 8. Checks

- `tests/test_slot.cpp`: every result with fixed random numbers, prices and payouts, the exact payback of 95.7% and 96.3%,
  800,000 simulated games, free spins that can't change their stake, the balance limits, a failed save, a
  damaged file, a restart during a spin, two spins at once, sounds that stay within range, and a light that always stops on the right field and
  never speeds up.
- `tests/test_remote.cpp`: pairing required, invalid values, no early result in the status, held fire, video and machine
  excluding each other.
- Snapshots of the machine at 1434×600, 1280×720 and an upright size. The fire snapshots must stay byte-identical.
- The web remote in a headless browser at desktop and phone size, plus sanitizer and Debian ARM64 builds.
- **Open:** smoothness, readability from the sofa and sound on the real Pi 4 and TV.

## 9. Risks

| Risk | Answer |
| --- | --- |
| The Pi 4 can't keep 30 frames per second | The fire is held and all pictures come from one image. If needed, fewer stars |
| Texts look different on Mac and Pi because of the fonts | Snapshots on both. Sizes follow the measured text, not a fixed width |
| Children add unlimited money | It is play money. A code on the display could be added later |
