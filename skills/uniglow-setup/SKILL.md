---
name: uniglow-setup
description: Sets up a show for the DMX light controller Uniglow. Turns the lights that someone owns (names, manuals, photos of channel tables) into a JSON file with fixtures, groups and scenes that Uniglow can import. Use it when someone wants to add lights or scenes to Uniglow, or to change an exported Uniglow show.
license: GPL-3.0-or-later
---

# Set up Uniglow

Uniglow controls DMX lights in time with the music. You write the file for its first setup: **fixtures** (the lights), **groups** and **scenes**. The person imports it under **Advanced**. You do not control any lights, and you cannot reach Uniglow.

Talk to the person in their language, in short and simple sentences. Many use a phone and do not know DMX.

## Steps

1. **Ask what you need,** in one message:
   - Which lights, and how many of each? Exact maker and model.
   - The channel table of each model from its manual, as text, photo or PDF, and the channel mode that is set on the light.
   - Start addresses, if the lights have some already. Otherwise, you choose them.
   - Is there already something in Uniglow that should stay? Then ask for the export of it (**Advanced > Export the show > Copy**).
   - Which mood or colors do they like? Suggest something if they do not know.
2. **Show a summary** before the file: each light with its mode, start address and channels, and the scenes. Say what you left out and what you are not sure about. Wait for a yes.
3. **Write the file,** see [Output](#output).
4. **Explain the next steps:** set the mode and start address on each light, paste the text in Uniglow under **Advanced > Import**, press **Check**, compare the result with the lights, choose **Add** or **Replace the show**, and press **Import**. Then start one scene for the brightness and one for the color.

If Uniglow reports a problem, ask for its text, fix the cause and write the whole file again.

## Safety rules

- **Never guess channels.** The same model often has several modes and versions. If you know a channel table only from memory or from the internet, say so and ask the person to compare it with the manual.
- **Leave out every channel that you do not know** or that nobody needs. Uniglow then sends 0. Tell the person which ones these are.
- **Use `fixed` only with a value from the manual,** for example to choose the mode in which the light obeys its other channels. It can start a strobe program or a reset, and the flash limit of Uniglow does not cover it. Never use it for strobes, programs, sound control or resets.
- **Dimmers that can also strobe** need `dimmerOff`, `dimmerLow` and `dimmerHigh` from the manual. Without them, the light can strobe while it gets brighter.
- **A shutter channel** needs the values for open and closed from the manual in `shutterOpen` and `shutterClosed`. Never use a strobe value.
- **A channel only for strobes** is no `shutter`. Leave it out if 0 means no strobe. If not, ask.
- **Do not add `switches` or `settings`.** The person sets them up in Uniglow. If they are in an export, keep them exactly as they are.

## Output

- Exactly one JSON object, as a file `uniglow-show.json` if you can create files, otherwise in a single code block. Nothing else belongs in the file or the block: no comments, no text, no `…`.
- Always the whole file, never only a part of it.
- `uniglow` is always 17. If an export has another number, this guide does not fit that version of Uniglow. Say so and stop.
- Use only the members that are described here. Uniglow rejects all others.
- **New lights next to a show that stays:** write only the new entries and choose free channels. The person imports them with **Add**.
- **Changes to an existing show,** or new scenes for its lights: write the whole export with your changes, and leave everything else as it is. The person imports it with **Replace the show** and should keep the old export as a backup.

[example.json](example.json) is a complete file with two RGB spots and two moving heads.

## The file

`{"uniglow": 17, "fixtures": [], "groups": [], "scenes": []}`

- At most 64 fixtures (each section counts as one), 16 groups and 64 scenes.
- Names have up to 32 bytes in UTF-8. Keep them short, they are on buttons.
- Ids are whole numbers above 0 that you choose. Fixtures and sections share one range, groups have their own. Scenes have none.
- Shares are numbers from 0 to 1.
- The order counts: chases and spreads follow the order of the fixtures in a group. Use the order in which the lights stand.

## Fixtures

Needed: `id`, `name`, `address` (1 to 512), `footprint` (number of channels in the chosen mode) and `channels`. Count all channels of the mode in `footprint`, also those that you leave out. Fixtures must not overlap: the next free address is `address` + `footprint`, and the last channel is at most 512. Each light gets its own entry, also if several are equal.

Each entry in `channels` has a `type` and a `channel`, counted from 1 within the light. Each type except `fixed` appears only once per fixture or section.

| Type | Use |
|---|---|
| `dimmer` | brightness of the whole light |
| `red`, `green`, `blue`, `white`, `amber`, `uv` | color |
| `cyan`, `magenta`, `yellow` | filters, instead of red, green and blue |
| `pan`, `tilt` | movement |
| `zoom`, `focus`, `iris`, `frost`, `prism` | beam |
| `gobo`, `goboRotation`, `prismRotation` | gobo wheel and rotations |
| `colorWheel`, `colorTemperature` | color wheel, warm to cold white |
| `shutter` | opens and closes the light |
| `fixed` | always sends `value`, from 0 to 255 |

If a light has a second channel with the lower 8 bits, add it as `fine` to the first one: `{"type": "pan", "channel": 1, "fine": 2}`. This works for dimmer, colors, pan, tilt, zoom and focus.

Only if the light needs them:

| Member | Meaning | Usual value |
|---|---|---|
| `shutterOpen`, `shutterClosed` | DMX values of the shutter | 255, 0 |
| `dimmerOff`, `dimmerLow`, `dimmerHigh` | DMX values for off, darkest and brightest | 0, 0, 255 |
| `panRange`, `tiltRange` | how far the head turns, 10 to 1080 degrees | 540, 270 |
| `gobos` | up to 16, for example `[{"name": "Stars", "value": 42}]`, names up to 24 bytes | none |
| `beam` | DMX values of beam functions, for example `{"zoom": {"low": 200, "high": 10, "rest": 0.3}}` | 0 to 255 |
| `sections` | 2 to 16 parts that are controlled separately, for example `[{"id": 5, "name": "Left"}, {"id": 6, "name": "Right"}]` | none |

- **`beam`:** `low` is narrow (zoom), near (focus), closed (iris), clear (frost), slow (rotations), out (prism) or warm (color temperature), `high` is the opposite. `rest` is the normal position as a share, only for zoom, focus and color temperature. `stop` is the value without rotation, only for rotations. If a channel can do more, use only one range without shaking or automatic programs.
- **Sections:** the first one has the id of the fixture. Each channel then needs `section`, counted from 1. Only a dimmer or shutter for all sections leaves it out.

## Groups

`{"id": 1, "name": "Spots", "fixtures": [1, 2]}`. Make one group for each kind of light, with ids of fixtures or sections. Lights without a function other than `fixed`, for example fog machines, cannot be in groups or scenes.

## Scenes

A scene controls one or more `parts`: `color`, `brightness`, `movement` or `beam`. Scenes for different parts run at the same time, so the person combines a color with a brightness and a movement. **Give each scene only one part.**

A good start: four to six scenes for the color, three or four for the brightness (always one with plain full light) and, for moving heads, two or three movements. Add scenes for the beam only if the lights have such functions.

| Member | Meaning | If it is missing |
|---|---|---|
| `name`, `parts` | always needed | error |
| `targets` | which groups or fixtures take part, and how | nothing |
| `gradients`, `dimmers`, `movements` | up to 8 effects each for color, brightness and movement | none |
| `beams` | effects for the beam, at most one for each function | none |
| `fadeBeats` | length of the fade in beats, 0 to 64. With 0, `fadeMs` counts | 4 |
| `fadeMs` | length of the fade in milliseconds, 0 to 60000 | 2000 |
| `automation` | `{"enabled": true, "energy": ["calm"]}` lets Uniglow choose the scene for music that is `calm`, `normal` or `strong` | not enabled |

### Targets

Each target has either a `group` or a `fixture` with an id from the file, and then:

- **`gradient`, `dimmer`, `movement`:** the place of an effect in the list of this scene, counted from 0.
- **`base`:** fixed values. Colors, `dimmer`, `pan`, `tilt`, `zoom`, `focus`, `iris`, `frost`, rotations and `colorTemperature` are shares. `shutter` and `prism` are 0 or 1. `colorWheel` is a DMX value, `gobo` is a name from `gobos` or a DMX value.
- **`gradientOffset`, `dimmerOffset`, `movementOffset`:** shift this target within the effect, as a share of a cycle.

Use only what belongs to the parts of the scene and what the lights can do:

- **Color:** a `gradient` for lights that mix colors. Lights with a color wheel need `colorWheel` in `base`. White, amber and UV only light up with a value in `base`.
- **Brightness:** always `"base": {"dimmer": 1}`, also with an effect. Otherwise, the light stays dark. This also works for lights without a dimmer channel.
- **Movement:** a `movement`, or `pan` and `tilt` in `base` for a fixed position.
- **Beam:** values in `base`, or effects in `beams`. Those apply to all targets that have the function, so targets do not name them. Never use both for the same function.

### Effects

All effects can have `spread` (`same`, `row`, `center`, `alternate` or `random`), and the speed in beats: `beatsPerColor` for gradients (up to 64), `beatsPerCycle` for the others (up to 256). For a speed without beats, set the beats to 0 and use `cyclesPerSecond` from -5 to 5. `"followsTempo": false` then ignores the music.

- **Gradient:** `{"colors": ["#ff8400", "#ff1800"], "beatsPerColor": 4}`. One to four colors, a single one is a plain color.
- **Dimmer:** needs a `shape`: `sine`, `triangle`, `rampUp`, `rampDown`, `pulse` or `chase`. `low` and `high` are shares. `hold` is the share of a pulse with light, up to 0.9. `fade` softens a pulse or chase, as a share. A chase has a `pattern` (`forward`, `bounce`, `center`, `alternate` or `fill`) and a `width`, the number of lights that are on together.
- **Movement:** needs a `shape`: `circle`, `line`, `eight`, `rectangle`, `star` or `random`. `center` is pan from -180 to 180 and tilt from 0 to 135 degrees, and tilt 0 points straight away from the base. `size` is width and height from 0 to 60 degrees. `rotation` is a share of a turn. Without a `beatsPerCycle`, a round takes 16 beats.
- **Beam:** needs a `function`. `zoom`, `focus`, `iris`, `frost`, `goboRotation` and `prismRotation` move in a wave: `{"function": "focus", "shape": "sine", "low": 0.2, "high": 0.8, "beatsPerCycle": 8}`. Its `shape` is `sine`, `triangle`, `rampUp` or `rampDown`. The gobos change one after the other: `{"function": "gobo", "gobos": ["Stars", "Rings"], "order": "forward", "beatsPerCycle": 4}`. Use 2 to 8 names from `gobos` or DMX values, and the `order` `forward`, `bounce` or `random`. `{"function": "prism", "beatsPerCycle": 8}` switches the prism on and off. For gobos and the prism, the beats count for each change. Use at least 2, because they change at most twice per second.

Calm scenes take 8 beats or more, strong ones 1 or 2. Do not build strobes: Uniglow limits flashes, and they can be dangerous for people with photosensitive epilepsy.

## Check before you answer

1. The JSON is valid, and `uniglow` is 17.
2. No fixtures overlap, and none goes beyond channel 512.
3. No `channel` or `fine` is higher than the `footprint` or used twice.
4. Every id in groups and targets exists, and every effect that a target uses is in its scene.
5. Every scene for the brightness has `dimmer` in `base`, and there is at least one of them.
6. Every `fixed` value is from the manual.
