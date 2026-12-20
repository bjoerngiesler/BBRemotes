# Making your own Monaco Deck skin

A skin changes how Monaco Deck looks: the colours of the main screen, four colours for the settings windows, a
background image and the font. Each droid setup can have its own skin, so every droid brings its own look.

A skin is a folder with a text file, `skin.txt`, and maybe an image and a font. Deck reads it while it runs, so
you need no compiler and no restart. Deck shows every change as soon as you save the file.

## Quick start

1. In Monaco Deck, open the settings (View button), tab **Display**, section **Skin**, and click **Open the skins
   folder**.
2. Make a folder in there, e.g. `my-droid`, with a `skin.txt`:

   ```
   name=My droid
   base=rebel
   accent=#2E7DD7
   ```

   This is the Rebel skin with a blue accent instead of orange. Everything you don't set comes from the base.
3. Choose **My droid** in the Skin section: as the skin of the droid in use, or as your default skin.
4. Change `skin.txt` and save it: Deck shows the change within a second.

To start from a whole skin instead, copy the `rebel` or `imperial` folder from the skins that come with Deck
(see "Where skins live") and change its copy.

## What a skin can change

| | Main screen | Settings, Channels and About windows |
|---|---|---|
| Colours | about 30, by role (below) | four: background, foreground, contour, highlight |
| Background image | yes, with darkening | no: they keep a solid background |
| Font | yes, one, with a size factor | the same font and size |

What a skin can't change:

- **The layout:** positions, sizes and which elements show.
- **The E-stop:** the E-STOP button and the "E-STOP LATCHED" and "NOT ACTIVE" banners keep their colours and the
  system font, whatever the skin says.
- **The droid model:** its colours come from the model (see [apps/models](../../models/README.md)). A skin sets only
  the floor disc under it and the trail.
- **Images on buttons and frames,** icon sets, sounds.

## Where skins live

- **Your skins** go in the `skins` folder in Deck's settings folder. **Open the skins folder** in Settings >
  Display opens it:
  - macOS: `~/Library/Application Support/Bavarian Builders/MonacoDeck/skins`
  - Windows: `%APPDATA%\Bavarian Builders\MonacoDeck\skins`
  - Linux and SteamOS: `~/.local/share/Bavarian Builders/MonacoDeck/skins`
- **The skins that come with Deck** are inside the app on macOS (`Monaco Deck.app/Contents/Resources/skins`), in
  the `skins` folder next to the program on Windows and Linux, and in
  [`apps/MonacoDeck/skins`](../skins) in the source.
- A skin is known by its **folder's name**. One of yours with the same folder name as one that comes with Deck
  replaces it.
- **Sharing** a skin means copying its folder. All paths in a skin are relative to its folder, so it works
  wherever it is copied to.

## Which skin Deck uses

Deck uses the first of these that is set and found:

1. **the droid's skin:** Settings > Display, "Skin for <droid>", kept with the droid's setup;
2. **your default skin:** Settings > Display, "Your default skin", kept in Deck's settings;
3. **Default,** Deck's own skin, built in.

Choosing "Your default skin" for a droid, or "Deck's own" as your default skin, means "use the next one". Without
a droid, and at start before one is chosen, Deck uses your default skin, never the last droid's. A skin whose
folder is gone counts as not set: Deck goes on to the next one, and the Display tab says so.

Switching droids switches the skin on the next frame. It's only the look: the link to the droid isn't touched,
so it can happen while driving.

`--skin <folder>` on the command line uses a skin for every droid until Deck is started again, without saving.

## skin.txt

One setting per line, `key=value`, in the same format as Deck's other settings files:

```
# Rebel, in blue -- a comment line
name=Rebel blue
author=Your name
base=rebel                   # everything not set here comes from this skin
accent=#2E7DD7               # #RRGGBB, or #RRGGBBAA with opacity
panel=#FFFFFFD9              # a panel that lets the background image show through a little
image=background.jpg
image.dim=0.2
font=fonts/Inter-Regular.ttf
font.scale=1.1
```

- **Colours** are `#RRGGBB`, or `#RRGGBBAA` where `AA` is the opacity (`FF` opaque, `00` invisible).
- **Comments:** a line starting with `#`, or ` #` after a value (with a space before it).
- **`base=`** names another skin's folder to start from; without it, the base is Default. A base can have a base
  of its own.
- **Paths** (`image`, `font`) are relative to the skin's folder. Absolute paths and `..` aren't allowed, so a skin
  works wherever its folder is copied.
- **Mistakes** don't stop Deck: an unknown key, a value it can't read or a missing file is skipped (the base's
  value is used instead) and listed under the skin in Settings > Display, and in the log.

### Main screen colours

Every colour on the main screen has a role. Default's values are given so you can see what each is like.

**Surfaces**

| Key | Where | Default |
|---|---|---|
| `background` | behind everything; the pots' tracks and the stick rings' inside | `#0E1218` |
| `panel` | the stick cards, the button chips, the telemetry boxes, the camera view; the plate behind "No input" over an image | `#141A22` |
| `panel2` | the value boxes in the stick cards (mouse layout) | `#0F141B` |
| `pill` | the droid box at the top left, the info button, the action buttons and the P1–S4 buttons | `#161C25` |
| `raised` | the D-pad badges, the droid icon's disc, the paddle badge on an action button | `#222A36` |
| `border` | card frames, the lines under the top bar and above the buttons, the stick crosses | `#1D2430` |
| `track` | the stick rings, the pots' and buttons' frames, the droid box's frame | `#263040` |
| `stageFloor` | the disc on the floor under the droid | `#181F2A` |
| `stageTrail` | the line on the floor where the droid went | `#FF8A3DBE` |

**Text**

| Key | Where | Default |
|---|---|---|
| `text` | names, values, card titles | `#E9EDF3` |
| `muted` | secondary text: the droid's state, the link, labels in the cards | `#93A0B4` |
| `faint` | the least important text: the input device, "No IMU", hints | `#6E7A8C` |
| `label` | text on the buttons and chips | `#C9D2DE` |

**Accent**

| Key | Where | Default |
|---|---|---|
| `accent` | the primary half (its stick knob and pots), the frame of a lit button, the droid icon's dot | `#FF8A3D` |
| `accentLit` | the face of a lit (pressed, switched on) button | `#2A1D12` |
| `info` | the secondary half (its stick knob and pots) | `#6FB6FF` |
| `shell` | the droid icon in the droid box | `#D7DBE1` |

**Status.** These say something about the droid; see "Guidelines" before you change them.

| Key | Where | Default |
|---|---|---|
| `statusOk` | battery OK, the link's dot when live | `#4FD1A1` |
| `statusLow` | battery low; warnings in the settings | `#FF8A3D` |
| `statusCritical` | battery critical, a link error or weak link; errors in the settings | `#E2685A` |
| `statusCharging` | battery charging | `#6FB6FF` |
| `statusNotice` | "No input: sending neutral values", "Menu open: …" | `#E2685A` |

**Face buttons.** The badges on the A, B, X and Y buttons, for a gamepad with other colours:
`badgeA.bg`, `badgeA.fg`, and the same for `badgeB`, `badgeX`, `badgeY`. Default: A `#1F3A2E` / `#6FE0A8`,
B `#47261A` / `#FF9A8A`, X `#1B2C47` / `#8CBCFF`, Y `#3A3418` / `#F2D36B`.

**For the windows** (see the next section): `raised` (buttons, tabs), `raisedHover` (`#303A4A`), `well` (input
fields, `#0B0F14`), `accentSelected` (the selected tab, `#4A3220`), `buttonHover` (`#3C2E22`). They're only used
when the skin sets none of the four window colours.

The Actions box along the bottom is the background, a little darker (less so on a light background); it has no
key of its own.

### The settings, Channels and About windows: four colours

The windows are where people read, compare and look for things, so a skin gets four colours there:

| Key | Meaning |
|---|---|
| `window.background` | the windows' background |
| `window.foreground` | their text |
| `window.contour` | borders, separators, the frames of input fields |
| `window.highlight` | the selected tab's line, sliders, check marks, the gamepad focus frame, the droid in use |

Deck works out the rest from these four:

- buttons and tabs: the background mixed 8% towards the foreground; hovered: 14%;
- input fields and check boxes: the background mixed 30% towards black, only 5% on a light background (white
  fields on an off-white window would disappear);
- dimmed text (hints, labels): halfway between foreground and background;
- the selected tab: the highlight at 30% over the background;
- scroll bars: the background mixed 25% towards the foreground (40% when hovered), the highlight while dragged;
- the title bar: the background a little darker.

If you set one of the four, the others follow the main screen: `panel`, `text`, `border`, `accent`. If you set
none, the windows use the main screen's colours as Default does: `panel`, `text`, `border`, `accent`, `raised`,
`raisedHover`, `well`, `accentSelected`, `buttonHover`, `panel2` (title bar) and `muted` (dimmed text). For a skin
that only recolours a little, that's enough; for a light skin, set the four.

The status colours in the windows (the Telemetry tab, warnings) are the status keys above.

### Background image

```
image=background.png        # PNG or JPEG, in the skin's folder
image.fit=cover             # cover (fills the window, cuts off what doesn't fit), contain (all of it shows), stretch
image.dim=0.3               # 0 to 0.9: black laid over the image, so text stays readable
```

- **Size:** 1920 × 1080 is right for the handhelds (ROG Ally) and most monitors. The Steam Deck's screen is 16:10:
  with `cover`, a little is cut off left and right.
- **Where things are:** the screen is laid out at 1280 × 720 and scaled to the window. In a 1920 × 1080 image,
  that's a factor of 1.5:
  - the top bar is the top 144 pixels; its middle (from about x 540 to 1500) is free. Lettering there, centred,
    sits above everything (the bundled examples put Aurebesh there);
  - the droid stands in the middle, around x 960, y 470; a logo centred there shows behind it;
  - the stick cards take the left and right 500 pixels or so, the buttons and the Actions box the bottom 230.
- **Decorative lettering** (Aurebesh, a droid's name, a logo) belongs in the image, not in the font: in the image
  it can't make anything you need to read unreadable.
- **Panels** may be partly transparent (`panel=#…CC`), so the image shows through them.
- **The settings windows** keep their solid background.
- Messages drawn straight onto the stage ("No input: sending neutral values") get a `panel`-coloured plate behind
  them while there is an image.

### Font

```
font=fonts/MyFont-Regular.ttf   # TTF or OTF in the skin's folder
font.scale=1.1                   # 0.85 to 1.25
```

- **One font** for everything, main screen and windows. Without `font`, Deck uses the system font.
- **It must have Latin letters, digits and punctuation.** A font that draws other glyphs for Latin letters (an
  Aurebesh font, say) makes every label unreadable. Put such lettering in the background image instead.
- **`font.scale`** makes all text larger or smaller. It's limited to 0.85–1.25 because the main screen's boxes have
  fixed sizes; larger text would be clipped.
- **Licences:** a font you pass on with a skin must allow that. Fonts under the SIL Open Font License do; put its
  licence file in the skin's folder.
- If the font can't be loaded, Deck uses the system font and says so.

## Guidelines

Deck doesn't check skins for readability: it's your droid, and your skin. What follows is how to keep the screen
usable while driving. The skins that come with Deck follow it.

- **Text contrast.** `text` should stand out clearly from every surface it's on (`panel`, `panel2`, `pill`,
  `background`): a contrast ratio of 4.5:1 or more ([WCAG](https://webaim.org/resources/contrastchecker/)).
  `muted` and `faint` at least 3:1. In the windows, `window.foreground` against `window.background` 4.5:1.
- **Status colours keep their meaning.** `statusCritical` red (hue about 345–15°), `statusLow` amber (20–50°),
  `statusOk` green (90–170°), `statusCharging` blue (190–250°). They should be opaque, reach 4.5:1 against
  `pill` and `panel`, and low and critical should be clearly different.
- **The accent isn't an alarm.** Keep `accent` and `window.highlight` out of the red band (345–15°), so a
  highlighted button never looks like a warning. Default's orange (24°) is fine; that's why Imperial uses silver,
  not red.
- **The gamepad focus frame** is `window.highlight`: it should reach 3:1 against `window.background`.
- **Background images:** keep them calm where text sits, and raise `image.dim` until `text` and the status colours
  read well over the image's darkest and brightest parts.
- **A light skin** (light `background`) needs its status colours darkened too: Default's are made for a dark
  screen. Rebel shows how.

## Trying a skin

- **While you edit,** keep Deck open: it reads the skin's files again within a second of a change. **Reload** in
  the Display tab reads all skins again.
- **Problems** are listed under the skin in Settings > Display, and printed to the log.
- **From the command line**, `--skin-check <folder>` reads a skin and prints its problems, without a window; it
  ends with an error code if there are any. `<folder>` is a skin's folder name or a path to a skin folder.
- **Previews:** `--skin <folder> --demo --screenshot shot.bmp --windowed` starts Deck with the skin and a moving
  test input and saves a screenshot after 5 s. Add `--layout gamepad` or `--layout mouse` for the two layouts, and
  `--settings display` to show the settings window.

## Example: Rebel

The bundled Rebel skin ([`skins/rebel/skin.txt`](../skins/rebel/skin.txt)) is a light skin: off-white panels,
black text, the orange of the Ally X cover as its accent. What it does, in short:

- `background`, `panel`, `panel2`, `pill`, `raised`, `border`, `track`: light, warm greys, the panels a little
  transparent;
- `text` near-black; `muted` and `faint` darker than Default's, since they're on light ground now;
- `accentLit` a pale orange, so a lit button stays readable;
- the status colours darker than Default's, for contrast on white;
- the four window colours, so the settings windows are light too.

The bundled skins have no background image or font of their own. A skin with a large emblem in the background
and lettering across the top bar is a matter of adding `image=` to a copy, or a skin of your own with
`base=rebel`.
