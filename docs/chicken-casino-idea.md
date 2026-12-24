# Idea: Carmelo's Chicken Casino

Status: **steps 1 to 4 and the fox are implemented in Fireplace 1.1.20** · 2026-12-23 · Internal planning document (not packaged)

In 1.1.22: four quick games, small prizes for pairs, and surprises during spins. Chicken Road became one of the quick
games, without doubling anything. Fruit pays 2.5×, the other prizes shrank a little, and the measured payback is 92.7%
perfect, 84.9% typical and 68.8% careless.

In 1.1.23: a wheel decides on 3 to 12 free spins in the chicken overrun, with half as many chickens. Each free spin pays
about a third less, and the measured payback is 91.9% perfect, 84.5% typical and 68.4% careless.

In 1.1.24: credits ("C") instead of francs, 100 for each franc. Two more quick games, the chicken tower and the chicken
choir, but 20% fewer quick games overall and never the same one three times in a row. The overrun ends with a coronation to
one of four songs instead of a joke about the prize. Admins have a debug mode.

In 1.1.25: the slaughterhouse as the seventh quick game, credits instead of factors on the screen, and "bet" instead of
"price". Roulette with a double zero as a second machine, pockets to pay out and in, personal accounts, and signed codes to cash out into another system. Music pauses for the
choir and the overrun. The measured payback is 91.9% perfect, 84.8% typical and 66.6% careless.

In 1.1.26: a triumph of about 20 seconds for the golden egg, from the Alps to the end of the universe, to one of four songs. Chances
and prizes are unchanged.

In 1.1.27: several people play roulette at the same time, each with their own account, chips and color. Two devices can share an account
with a QR code, and all admins share one by default. Chances and prizes are unchanged.

In 1.1.28: the triumph of the golden egg has no flames any more.

Still open: party mode, your own recorded shouts, and the bandage, wool jumper, costumes, hen visits and
"union" sign from section 5. What differed from the idea in 1.1.20:

- You have 2.5 seconds instead of two to shoo the fox, because a tap needs time to arrive.
- The chicken recordings are public domain rather than CC0. See [artwork.md](artwork.md).
- Free spins from the first version were converted to money.
- Added after the first try: the **chicken overrun** (three hens), the **egg basket** with its **egg panic** after 40 eggs,
  and one big button on the phone that never moves. Frying and pushing became easier, with smoke as a warning.
- A picked fruit pays 3× instead of 4×. That pays for the new games.
- Measured through the finished machine with 200,000 games each: 91.1% perfect, 84.4% typical (also with two fruits),
  68.2% careless.

[Current slot machine](slot-machine-plan.md) · [Features in detail](features.md)

## 1. The idea in short

Carmelo stops being decoration. He is the star, the prize and the victim of the machine.

- The **three reels really work**. Three of a kind start one of three party games:
  **Fry the Chicken**, **Throw the Chicken** or **Lay THE GOLDEN EGG**.
- The **player decides something in every game**: which reels to hold, when to stop, how far to throw, how hard to push.
- The machine **pays back 85%** instead of 96%. Good players get a little more, careless ones less.
- It is loud, silly and made for a room full of people. Several phones can play together.

Carmelo always survives. He gets singed, launched and embarrassed, then walks back into the picture, complaining.

## 2. One game, about seven seconds

```text
        ring of 20 fields, the light runs            0 s   Spin: the light and all three reels start
   ┌──────────────────────────────────────┐          2 s   The reels stop one by one: clack, clack, CLACK
   │            Carmelo comments          │          2–5 s HOLD! Tap the reels you want to keep
   │      ┌──────┐ ┌──────┐ ┌──────┐      │          5 s   The other reels spin once more
   │      │ egg  │ │ egg  │ │ pan  │      │          6 s   The light stops: ring win
   │      └──────┘ └──────┘ └──────┘      │          7 s   Three of a kind: the lights go out, a party game starts
   │        HOLD     HOLD                 │
   └──────────────────────────────────────┘
```

The hold decision happens while the light is still running, so nobody waits. If nobody taps, the machine holds a pair by itself.

### The ring becomes honest

Today the result is drawn first and the light is sent there. In the new version all 20 fields are equally likely. What you
see is what you get.

| Fields | What | Result |
| --- | --- | --- |
| 15 | Five fruits, three times each | 4 × the stake if you picked it, as today |
| 1 | Cherry | Your money back |
| 1 | **Fox** | He sneaks towards Carmelo. Tap **SHOO!** within two seconds and get half your money back |
| 2 | **Carmelo** | He sits down on the middle reel in the next game and counts as any symbol |
| 1 | Rotten egg | Nothing, but it stinks. It replaces the radioactive sign |

### The reels

Each reel has 20 positions: 3 eggs, 3 pans, 3 slingshots, 3 corn cobs and 8 feathers.

| Three of a kind | Result | How often, with good holding |
| --- | --- | --- |
| Pan | **Fry the Chicken** | 1 in 54 games |
| Slingshot | **Throw the Chicken** | 1 in 43 games |
| Egg | **Lay THE GOLDEN EGG** | 1 in 49 games |
| Corn | 1.5 × the price. Carmelo eats it noisily | 1 in 60 games |
| Feathers | Nothing. Carmelo is naked for the next game | |

Together that is **one party game in about 16 spins**, or roughly every two to three minutes. The real decision: with an egg,
a pan and a slingshot showing, *you* choose which game to chase.

## 3. The three party games

All prizes are multiples of the price of the spin. No party game ends with nothing.

### Fry the Chicken: how greedy are you?

Carmelo lies in a pan with sunglasses and a cocktail, over **the real Fireplace fire**. He thinks it's a spa.

- The prize climbs from 1× to 20×. The fire gets hotter, and he turns from pale to golden to crispy.
- **Your move:** tap **TAKE HIM OUT!** at the right moment.
- Too late: *FOOMP*. Black smoke, two blinking eyes, one falling feather. You still get 0.5×.

| You wait for | Chance he makes it |
| --- | --- |
| 2× | 100% |
| 3.5× | 50% |
| 8× | 20% |
| 20× | 8% |

Every plan pays 2× on average. It's a pure test of nerves, and the whole room will shout "WAIT!".

### Throw the Chicken: aim!

Carmelo sits in a giant slingshot, wearing a helmet and flying goggles.

- **Your move:** pull back on the phone and let go, twice. The angle and distance are yours. A flag shows the wind, and Carmelo
  adds a small wobble because he flaps.
- He flies across the whole TV, screaming, and lands on something:

| Distance | Lands on | Prize per throw |
| --- | --- | --- |
| Up to 30 m | Puddle. *Splat* | 0 |
| 30–50 m | Hay | 0.3× |
| 50–68 m | Dung heap | 0.6× |
| 68–80 m | Scarecrow, who hugs him | 1× |
| 80–90 m | Henhouse. The hens applaud | 1.7× |
| 90–96 m | The neighbour's window. *Crash*, "MY SOUP!" | 0 |
| 96–104 m | Church tower. *Ding dong* | 2.6× |
| Beyond | He passes an aeroplane and comes back with a parachute | 0 |

If both throws bring nothing, the scarecrow lends you 0.5×. The best-paying spot is right behind the window, so greed is risky.

### Lay THE GOLDEN EGG: everybody push!

A drum roll. Carmelo sits on a golden nest, red in the face.

- **Your move:** tap **PUSH!** to keep the pressure in the green zone for eight seconds. Too little and nothing moves. Too
  much and he pops all his feathers.
- **Everyone can help.** Each paired phone gets the PUSH button, and the taps add up.
- The longer you stay in the green zone, the better the egg:

| Egg | Prize | Pushed badly | Pushed perfectly |
| --- | --- | --- | --- |
| Lands as a fried egg | 0.5× | 55% | 23% |
| Boiled egg, with a spoon | 1.5× | 32% | 37% |
| Easter egg | 3× | 10% | 25% |
| **THE GOLDEN EGG** | **10× and the whole pot** | **3%** | **15%** |

**The pot:** 2% of every price goes into a golden nest that is always visible on the TV. A typical group wins it about once in
480 games. Then the room gets the full show: choir, fanfare, golden rain, and after returning to the fire, two minutes of
**golden flames** using the existing flame colors.

## 4. Chicken Road: double it?

> Why did the chicken cross the road? To increase your winnings.

After every win you may send Carmelo across the road, up to five lanes. Each lane shows three gaps in the traffic, and one hides a
tractor. **You pick the gap.** Each lane multiplies the win by 1.5: 1.5× · 2.2× · 3.4× · 5× · 7.6×. Stop whenever you like.
If the tractor comes, the win is gone and Carmelo is flat as a pizza until he re-inflates himself with a *plop*.

Two of three gaps are safe, so this is exactly fair and doesn't change the 85%.

## 5. Chicken humor

- **He comments on everything** in speech bubbles: "I have a family." · "Not the pan again." · "I studied law for this." ·
  "Feather-light, he said." · "That was the good wing." · "You can do this without me, right?"
- **He remembers.** After Fry he has a tan for three games. After Throw he wears a bandage. After losing his feathers he plays in
  a wool jumper.
- **He has a mood.** After ten games without a win he holds a sign: "I need a union." After a big win he moonwalks.
- **When nobody plays,** he knocks on the inside of the TV, sunbathes at the fire, or a hen walks by and he pretends to lift
  weights.
- **The fox** is his nemesis, in worse disguises each time: moustache, pizza courier, "Definitely A Chicken" costume.

## 6. Sounds

| Moment | Sound |
| --- | --- |
| Reels | Mechanical whirr, three heavy clacks. A pair makes the third reel rise in pitch |
| Two of a kind | A nervous "bok… bok… bok…" that gets faster |
| Party game starts | Lights out, siren cluck, big shout: **"FRY! THE! CHICKEN!"** |
| Fry | Sizzling that grows, a rising tone, heartbeat, then *ding* or *FOOMP* |
| Throw | Rubber stretch, *TWANG*, long falling scream, a different landing for each target |
| Golden egg | Drum roll, straining "bo-bo-bo-BOOOOK", *plop*, silence… then the choir |
| Road | Traffic, a horn, *splat*, *plop* |
| Small win, loss | Happy cluck, sad trombone played by a chicken |

- **Arcade sounds and short tunes** are calculated in the app, like today's sounds. No files or licenses needed.
- **Real chickens** come from freely licensed recordings (CC0). Calculated clucks tend to sound like a broken radio.
- **The shouts are yours.** Record "Fry the chicken!" on a phone with friends and upload it as an MP3. Until then, big letters
  and a fanfare do the job. Nothing will be funnier at the party than hearing yourselves.
- Music from the library gets quieter during a party game and comes back afterwards.

## 7. Party mode (optional)

- Enter up to eight names. The TV says whose turn it is: "Next victim: **Anna**".
- A scoreboard with honours: **Golden Hen** (most won), **Roast of the Evening** (most burned chickens), **Chicken Thrower**
  (longest flight) and **Fox Friend** (never tapped SHOO).
- **Cluck cards:** sometimes a loss shows a harmless task, such as "Cluck the national anthem". You can add your own.

## 8. Do the numbers work?

Yes. I simulated 1.5 million games for each case, without Chicken Road because it is neutral. The 0.5× consolation after two bad throws is not included and adds at most 0.3 points.

| Player | Payback | Wins something | Party game |
| --- | --- | --- | --- |
| Perfect: always holds well, best aim, perfect pushing | 89% | 31% of games | 1 in 16 |
| **Typical** | **85%** | 30% of games | 1 in 16 |
| Careless: lets the machine hold, throws anywhere, hardly pushes | 78% | 27% of games | 1 in 21 |

This is with one fruit. With two fruits the payback is the same, and 41–45% of games win something. "Typical" is my assumption: it
misses the aim by about 7 m and keeps 60% of the pressure. After a test evening the prizes can be adjusted to land on 85%.

So the player really influences the result, but nobody can beat the machine.

## 9. What it takes

- **Phone as controller:** drag, tap and hold work in every browser. Shaking or tilting the phone doesn't, because browsers allow it
  only over HTTPS and Fireplace uses HTTP.
- **Reaction time:** a tap needs a moment to reach the Pi. All moments that count are therefore at least half a second long.
- **Pictures:** Carmelo needs about ten poses (sunglasses, crispy, flying, flat, pushing, naked, jumper), plus fox, pan,
  slingshot, eggs and landscape. They can be drawn in the same simple style as today.
- **The fire under the pan** uses the existing fire. Fire and game together must still run smoothly on the Pi 4, so this is
  tested first. If it doesn't, the pan gets a simple drawn flame.
- **Money stays safe** as today: every step is saved before it is shown. If the power fails during a party game, you get its
  average prize.

### Suggested order

Each step is playable by itself.

1. **Working reels**, hold, honest ring, 85%, new reel sounds, Carmelo's comments.
2. **Fry the Chicken.** The simplest game with the biggest effect.
3. **Throw the Chicken.**
4. **Lay THE GOLDEN EGG** with the pot and several phones.
5. **Chicken Road**, fox and running gags.
6. **Party mode** and your own shouts.

## 10. Please decide

| # | Question | My suggestion |
| --- | --- | --- |
| Q1 | Build everything or start small? | Steps 1 to 4 first. They contain everything you asked for |
| Q2 | Is 85% the average payback? | Yes. "Wins something" is separate, at about 30% of games with one fruit |
| Q3 | How dark may the humor be? | Cartoon style: he suffers loudly and always survives |
| Q4 | Language of the jokes and shouts? | English like the rest of the app. Swiss German would be funnier at your party |
| Q5 | Real chicken recordings? | Yes, CC0 only, listed in [artwork.md](artwork.md) |
| Q6 | Keep the free spins? | No. The party games replace them. Existing ones can still be used |
