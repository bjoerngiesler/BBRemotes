# Monaco Deck skins

Status: design, not started (2026-12-14).

## Goal

Let people change how Monaco Deck looks without building it: a skin is a folder with a text file, a font and an
image that Deck reads at runtime. **Each droid setup has its own skin**, so every droid can bring its own look.

**Stage 1** (this document in detail) covers:

- the colours of the main screen;
- four colours for the settings, Channels and About windows: background, foreground, contour and highlight;
- the font and an overall text size;
- a background image behind the main screen, with darkening. Decorative lettering such as Aurebesh belongs in
  this image, not in a font.

Deck comes with three skins: **Default** (today's look, unchanged), **Rebel** (white, orange and black, a light
skin) and **Imperial** (black and silver).

**Not goals of stage 1:**

- other layouts;
- images on buttons and frames;
- icon sets, animations or sounds;
- code of any kind.

**Never a goal:** making the safety displays (E-stop, failsafe, link and battery state) harder to see. See
"Safety".

## Today

- **Main screen.** It is drawn by Deck itself, not with ImGui widgets. The `Canvas` struct in
  [`main.cpp`](../../apps/MonacoDeck/src/main.cpp) draws at 1280×720 and scales to the window (1.5× on a
  1920×1080 handheld). Its colours are the 14 constants in `namespace ui`, plus about 35 colours written out where
  they are used, e.g. the lit action button `IM_COL32(42, 29, 18, 255)`, the "faint" grey `(110, 122, 140)`,
  the A/B/X/Y badge colours and the E-stop.
- **Settings window.** It uses ImGui widgets. Its style is `StyleColorsDark()`, overridden by about 30 lines in
  `main.cpp` that build on `ui::`.
- **Other windows.** [`SettingsUI.cpp`](../../apps/MonacoDeck/src/SettingsUI.cpp) and
  [`ChannelsUI.cpp`](../../apps/MonacoDeck/src/ChannelsUI.cpp) each keep their own copies of `ACCENT` and
  `BLUE`. [`About.cpp`](../../apps/MonacoDeck/src/About.cpp) has its own greys. `SettingsUI.cpp` also has its own `MUTED`
  (`ImVec4(0.58, 0.63, 0.71)`) for hints and labels: pale blue-grey, unreadable on a light window. It becomes
  the derived dimmed text.
- **Colours mix brand and meaning.** `ui::ACCENT` is the brand orange (the selected tab, sliders, the gamepad
  focus frame) and also "battery low". `ui::WARN` is both "battery critical" and the "No input: sending neutral
  values" text. If a skin changed the accent, it would change a warning without knowing it.
- **Fonts.** There is one system font ([`SystemFont.h`](../../apps/MonacoDeck/src/SystemFont.h)), drawn at any
  size with `PushFont(font, size)`. Deck has ImGui 1.93.1, with its dynamic font atlas, and the SDL renderer
  backend supports `RendererHasTextures`. So fonts can be loaded and dropped while Deck runs, with no restart,
  which is what switching droids needs.
- **Images.** PNG loads through `SDL_LoadPNG` (the About logos), JPEG through stb_image (the camera). A
  background image needs nothing new.
- **Settings files.** They are `key=value` text (`settings.txt`, `setups/<id>.txt`). Deck has no JSON parser.
  The droid model and the camera are already kept per setup; the skin joins them.

## Decisions

### Colours by role

All colours move into one `Palette` struct, and every drawing call names a role instead of a value. The Default
palette is exactly today's colours. Three kinds of roles are needed for the main screen.

**Free roles.** The skin chooses these, and only the general contrast rules below apply:

| Group | Roles |
|---|---|
| Surfaces | `background`, `panel`, `panel2`, `raised`, `raisedHover`, `well`, `border`, `track`, `stageFloor` |
| Text | `text`, `muted`, `faint` |
| Accent | `accent`, `accentLit` (a lit button's face), `accentSelected` (a selected tab), `info` (today's blue) |
| Droid icon | `shell`, `shellHi`, `dark` |
| Face buttons | `badgeA`, `badgeB`, `badgeX`, `badgeY`, each with `.bg` and `.fg`, for gamepads with other colours |

**Checked roles.** The skin may change their shade, and Deck checks the result (see "Safety"):

| Role | Used for |
|---|---|
| `statusOk` | battery OK, link live |
| `statusLow` | battery low |
| `statusCritical` | battery critical, link error or weak |
| `statusCharging` | battery charging |
| `statusNotice` | "No input" and "Menu open" messages |

**Fixed roles.** A skin can't change these:

- the E-stop button: idle, sent, latched, its frame and its text;
- the "E-STOP LATCHED" banner;
- the "NOT ACTIVE: another remote drives" banner.

The palette change is step 1 on its own: Deck looks exactly the same afterwards (see "Steps").

### The settings, Channels and About windows: four colours

These windows are where people read, compare and get stuck, so a skin gets only four colours there:

| Key | Meaning | Today |
|---|---|---|
| `window.background` | window and panel background | `PANEL` |
| `window.foreground` | text | `TEXT` |
| `window.contour` | borders, separators, frames of input fields | `BORDER` |
| `window.highlight` | the selected tab, sliders, check marks, the gamepad focus frame | `ACCENT` |

Deck derives everything else from these four:

- `raised` (buttons, tabs) and `raisedHover`: the background mixed 8% and 14% towards the foreground;
- `well` (input fields, check boxes): the background mixed 30% towards black, only 5% on a light background (a
  white well on an off-white window disappears; the prototype showed it);
- the dimmed text: the foreground mixed halfway towards the background;
- the selected tab's fill: the highlight at 30% over the background.
- the scroll bars: the background mixed 25% (40% when hovered) towards the foreground, the highlight while
  dragged.

Rounding, padding and spacing stay Deck's. The status colours in these windows (the Telemetry tab, the Channels
bars) are the checked roles above, not window colours.

If a skin sets none of the four, they follow the main screen: `panel`, `text`, `border`, `accent`. A skin
that only recolours the main screen still gets matching windows.

### The skin file: key=value

Each skin has a `skin.txt` in the same format as Deck's other settings:

```
name=Rebel
author=Bavarian Builders
base=default                 # inherit everything not set here
background=#F2F0EB
panel=#FFFFFFE6              # #RRGGBB or #RRGGBBAA
text=#16181C
accent=#FF7A1A
statusLow=#E08A00
window.background=#FAF8F4
window.foreground=#16181C
window.contour=#C9C4BA
window.highlight=#FF7A1A
font=fonts/Inter-Regular.ttf
font.scale=1.1
image=background.jpg         # e.g. with Aurebesh lettering in the artwork
image.fit=cover              # cover | contain | stretch
image.dim=0.4                # 0..0.9: black over the image
```

The rules:

- `base=` names another skin to inherit from; without it, Default is the base. A skin that only recolours fits in
  five lines.
- Unknown keys and bad values are warnings, not errors: Deck uses the inherited value and lists the problem (see
  "Choosing a skin" below).
- Paths are relative to the skin's folder. Absolute paths and `..` are refused, so a skin folder can be copied as
  it is.

### Where skins live

- **Bundled skins** go in `skins/` in the app (`Monaco Deck.app/Contents/Resources/skins`, next to the binary on
  Linux and Windows), the same way the droid models ship.
- **Your own skins** go in `<settings>/skins/<folder>/`. Like models, your own folder is searched first, so a
  copy of a bundled skin replaces it.
- **Installing** a skin means copying its folder there. Deck has no import function: on the handhelds it runs in
  Desktop Mode, where a file manager is at hand.

### Choosing a skin: per droid setup

- **Per setup.** Settings, tab "Display", "Skin" chooses the skin of the setup in use, next to its droid model
  and camera. It is saved as `skin=<folder>` in `setups/<id>.txt`.
- **The app's skin.** `skin=` in `settings.txt` is the skin for a setup that names none, and for the screen
  without a droid setup (also at start before a droid is chosen: not the last droid's skin). "App skin" in the setup's list means "use that one". New setups start with it.
- **The list** shows a small colour strip for each skin, a **Reload** button, and the chosen skin's warnings
  below it.
- **Switching droids switches the skin** on the next frame: colours, font and image. This is wanted: each droid
  brings its look. The switch is only visual and can happen while driving; nothing about the link changes.
- **A missing skin.** A setup whose skin folder is gone uses the app skin and says so in the Display tab. The
  setup keeps the name, so the skin comes back when its folder does.
- **Command line.** `--skin <folder>` uses a skin for this run, for every setup, without saving. Together with
  `--demo` and `--screenshot` it makes previews and test images.
- **While designing.** Deck checks the time stamps of `skin.txt` and its files once a second and reloads when they
  change. Edit on the PC, look at the Deck.

### Font: one, readable, a bounded size

- **One font** for everything. There is no separate display font: decorative lettering (Aurebesh, logos)
  belongs in the background image, where it can't hide what you need to read.
- **Missing glyphs.** The font must have the digits, `A-Z`, `a-z` and the punctuation Deck uses. Deck checks
  this when it loads the font; if any are missing, it uses the system font and warns. A font that maps Latin
  letters to other glyphs (Aurebesh does) passes that check, so the bundled skins never use one, and the README
  says why.
- **Size.** `font.scale` is limited to 0.85–1.25. The main screen's boxes have fixed sizes at 1280×720, so larger
  text would be clipped. The bundled skins are checked at 1.25 by screenshot.
- **If the font fails to load,** Deck uses the system font and warns.
- **Licences.** A skin carries its font's licence file. The bundled skins use only the system font or fonts under
  the SIL Open Font License.

### Background image

- **Format and loading.** PNG or JPEG, scaled down once on load to the window's size, as one SDL texture. Each
  skin's image is loaded when its skin is first used and kept, so switching between droids doesn't load again.
- **Drawing order.** The image is drawn first on the main screen, then a black layer with `image.dim` alpha, then
  everything else. Panels may be partly transparent (`panel=#…CC`) so the image shows through them.
- **Unchanged.** The camera view and the 3D droid model draw over it as they do today.
- **Main screen only.** The settings windows keep their solid background.

### Safety

Skins are data: they can't change what Deck sends, the input timeout or the E-stop. What they could do is make
the screen harder to read. Deck checks every skin when it loads and fixes what fails. Each fix is listed in the
Display tab and the log.

- **Fixed roles** (the E-stop and its banners) keep Deck's colours and the system font, whatever the skin says.
- **Text contrast.**
  - On the main screen, `text` against every surface it's drawn on (`panel`, `panel2`, `raised`, `well`,
    `background`) must reach 4.5:1 (WCAG AA). `muted` and `faint` must reach 3:1.
  - In the settings windows, `window.foreground` against `window.background` and against the derived `raised`
    and `well` must reach 4.5:1.

  If one fails, Deck uses the base skin's value for that role.
- **Status colours** must:
  - reach 4.5:1 against the pill and panel colours;
  - be fully opaque;
  - keep a hue that means what it says: `statusCritical` red (hue 345–15°), `statusLow` amber (20–50°),
    `statusOk` green (90–170°), `statusCharging` blue (190–250°).

  Any that fail fall back to Default's colour. `statusLow` and `statusCritical` must also stay apart: if they're
  too close, both fall back.
- **Accent vs. warning.** `accent` and `window.highlight` may not fall in `statusCritical`'s red band (hue
  345–15°), so a highlighted item never looks like an alarm. Default's orange (24°) passes. The Imperial skin
  therefore uses silver as its accent, not red.
- **Gamepad focus frame.** It uses `window.highlight` and must reach 3:1 against `window.background` and the
  derived `raised`.
- **Background image.** When the image loads, Deck measures its darkest and brightest areas (the 5th and 95th
  percentile of brightness) after darkening. It checks `text` and the status colours against both. If either
  fails, Deck raises `image.dim` until both pass, and says so. Messages drawn straight onto the stage ("No input:
  sending neutral values") get a panel-coloured plate behind them while there is an image.

### What skins don't do (yet)

- **Layout:** positions, sizes and which elements show stay Deck's.
- **Images on elements:** button faces, frames or icon sets. Because the main screen is Deck's own canvas,
  image-based buttons (9-slice) can come later without working against ImGui: `button.image=` and the like, a
  stage 2. The settings windows stay at four colours.
- **The droid model's colours** come from its `.mtl` file. A skin sets only `stageFloor`, the floor ellipse under
  the model.

## The bundled skins

- **Default:** today's colours, exactly.
- **Rebel:** off-white panels, black text, orange accent, after the Ally X cover. It's light on purpose. Today's
  code assumes a dark screen in places (the white, 35%-alpha stick knobs, the dark pill), and this skin shows
  where.
- **Imperial:** black and dark grey, with silver for the accent.

## Changes in Deck

- **New `src/Skin.h`, `src/Skin.cpp`:**
  - `Palette` and the Default palette;
  - reading `skin.txt` with `base=`;
  - the four window colours and what's derived from them;
  - the checks;
  - applying a skin to `ImGuiStyle`;
  - the font and the background texture;
  - a cache of loaded skins, so switching droids is instant.
- **`main.cpp`:**
  - `ui::` and the colours written out become palette roles;
  - the style block becomes `Skin::apply()`, called again when the setup in use changes;
  - the canvas draws the background;
  - the reload check, once a second.
- **`SettingsUI.cpp`, `ChannelsUI.cpp`, `About.cpp`:** their own colour constants become roles. The Display tab
  gets the skin list for the setup, Reload and the warnings.
- **`Setups.cpp` and the prefs:** `skin=` per setup, and `skin=` for the app.
- **Makefile:** copy `skins/` into the app bundle and next to the binary, like the models.
- **Docs:** [`doc/menu-structure.md`](../../apps/MonacoDeck/doc/menu-structure.md) and the README.

## Steps

1. Palette roles and the Default palette, with no visible change. Verify with screenshots before and after
   (`--demo --screenshot`, `MONACO_PREF_DIR` with a fixed setup): they must match pixel for pixel, in all three
   main screen layouts and every settings tab.
2. The four window colours and what's derived from them. With Default's values the windows must look as before.
3. `skin.txt`, `base=`, `--skin`, the skin per setup and for the app, the Display tab, Reload and the time-stamp
   check.
4. The checks and the warnings list.
5. The font and `font.scale`.
6. The background image, with its darkening and the automatic dim.
7. The Rebel and Imperial skins, and screenshots of them for the README.

**Verify:**

- `make check` is unchanged.
- A new `--skin-check <folder>` (headless) prints a skin's warnings and returns an error code if it had to fix
  anything. `make check` runs it on every bundled skin, which must pass without fixes. It also runs it on a
  deliberately bad test skin: green "critical", grey text on grey panels, a highlight the colour of the alarm, a
  bright background with no darkening. Each of these must be fixed and reported.
- Two setups with different skins: switching between them changes the look on the next frame, with no reload of
  files after the first time.
