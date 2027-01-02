# The format of a show

An [export](usage.md#back-up-and-move-a-show) is a JSON file with the whole show. You can also write one yourself, or [let an AI do it](usage.md#set-up-with-an-ai). Uniglow only imports valid JSON without any text around it, and only in exactly the format that it uses itself.

> **No conversion yet:** Uniglow is at an early stage. If an update changes the format, it no longer imports older files. The show on the device itself is not affected.

## Example

One RGB light with a dimmer, a group and two scenes:

```json
{
  "uniglow": 17,
  "fixtures": [
    {
      "id": 1,
      "name": "PAR left",
      "address": 1,
      "footprint": 4,
      "channels": [
        { "type": "dimmer", "channel": 1 },
        { "type": "red", "channel": 2 },
        { "type": "green", "channel": 3 },
        { "type": "blue", "channel": 4 }
      ]
    }
  ],
  "groups": [{ "id": 1, "name": "All", "fixtures": [1] }],
  "scenes": [
    {
      "name": "Sunset",
      "parts": ["color"],
      "gradients": [{ "colors": ["#ff8400", "#ff1800"] }],
      "targets": [{ "group": 1, "gradient": 0 }]
    },
    {
      "name": "Full",
      "parts": ["brightness"],
      "targets": [{ "group": 1, "base": { "dimmer": 1 } }]
    }
  ]
}
```

## The file

| Member | Content | Limit |
|---|---|---|
| `uniglow` | number of the format, always needed | |
| `fixtures` | the lights | 64, each section counts as one |
| `groups` | groups of fixtures | 16 |
| `scenes` | the scenes | 64 |
| `switches` | the switches | 5 |
| `settings` | flash limit, tempo and automatic scene changes | |

- **Parts can be missing,** but unknown members are errors, here and everywhere else.
- **Ids** are whole numbers above 0. They only connect the entries of the file, and Uniglow creates new ones when it imports them. Fixtures and their sections share one range, groups have their own. Scenes and switches need none.
- **Names** have up to 32 bytes in UTF-8.
- **Shares** are numbers from 0 to 1.
- **The order counts:** chases and spreads follow the order of the targets and of the fixtures in the groups.

## Fixtures

| Member | Meaning | If it is missing |
|---|---|---|
| `id` | needed if something refers to the fixture | |
| `name`, `address`, `footprint` | name, start address from 1 to 512 and number of channels | error |
| `channels` | what the channels do, see below | no functions |
| `shutterOpen`, `shutterClosed` | DMX values of the shutter | 255 and 0 |
| `dimmerOff`, `dimmerLow`, `dimmerHigh` | [range of the dimmer](usage.md#dimmers-that-can-also-strobe) | 0, 0 and 255 |
| `panRange`, `tiltRange` | how far the head turns, from 10 to 1080 degrees | 540 and 270 |
| `beam` | DMX values for functions of the beam, see below | usual ones |
| `gobos` | up to 16 names with up to 24 bytes, for example `{ "name": "Stars", "value": 42 }` | none |
| `sections` | 2 to 16 [sections](usage.md#fixtures-with-sections), for example `{ "id": 2, "name": "Left" }` | one light without sections |

The first section has the same id as the fixture.

Each entry in `channels` has a `type` and a `channel`, which counts from 1. Leave out channels that you do not know or need: Uniglow then sends 0.

| Type | Notes |
|---|---|
| `dimmer` | `fine` is the channel with the lower 8 bits, if there is one |
| `red`, `green`, `blue`, `white`, `amber`, `uv` | `fine` is possible |
| `cyan`, `magenta`, `yellow` | instead of red, green and blue, `fine` is possible |
| `pan`, `tilt` | `fine` is possible |
| `zoom`, `focus` | `fine` is possible |
| `shutter`, `colorWheel`, `gobo`, `iris`, `frost`, `goboRotation`, `prism`, `prismRotation`, `colorTemperature` | always 8 bits |
| `fixed` | always sends `value`, from 0 to 255 |

- **Once per section:** each type except `fixed` can only appear once in a fixture or section.
- **Sections:** `section` is the number of the section, from 1. Only a dimmer or a shutter can leave it out and then acts on all of them.
- **`beam`** has an entry for each function of the beam with other values than usual, for example `"zoom": { "low": 200, "high": 10, "rest": 0.3 }`. `low` is narrow, near, closed, clear, slow, out or warm. `rest`, the normal position as a share, only exists for zoom, focus and color temperature, and `stop` only for rotations.

> **Fixed values** can start a strobe program or reset the light, and the flash limit does not cover them. Only use values from the manual.

## Groups

`name` and `fixtures`, a list of ids of fixtures or sections. Fixtures without a function other than `fixed` cannot be in groups or scenes.

## Scenes

| Member | Meaning | If it is missing |
|---|---|---|
| `name` | name | error |
| `parts` | what the scene controls: `color`, `brightness`, `movement`, `beam` | error |
| `targets` | what each group or fixture does | nothing |
| `gradients`, `dimmers`, `movements` | up to 8 effects each for color, brightness and movement | none |
| `beams` | effects for the beam, at most one for each function | none |
| `fadeBeats` | fades for this many beats, up to 64, or 0 for `fadeMs` | 4 |
| `fadeMs` | length of the fade in milliseconds, up to 60000 | 2000 |
| `automation` | `enabled`, and `energy` with the music that fits: `calm`, `normal`, `strong` | not enabled, all music |

### Targets

Up to 64 entries, each with a `group` or a `fixture`:

- **`base`** contains fixed values. `dimmer`, colors, `pan`, `tilt`, `zoom`, `focus`, `iris`, `frost`, rotations and `colorTemperature` are shares. `shutter` and `prism` are 0 or 1. `colorWheel` is a DMX value, and `gobo` is a name or a DMX value.
- **`gradient`, `dimmer` and `movement`** are the place of an effect in its list, from 0, or `null`.
- **`gradientOffset`, `dimmerOffset` and `movementOffset`** shift the target within the effect, as a share of a cycle.

A scene for the brightness needs `dimmer` in `base`, also with an effect, because the effect scales it. A scene for the color needs an effect or colors in `base`. Otherwise, the light stays dark.

### Effects

All effects have these members:

| Member | Meaning |
|---|---|
| `cyclesPerSecond` | speed from -5 to 5, negative is backwards |
| `beatsPerColor` for gradients, otherwise `beatsPerCycle` | beats for each color, up to 64, or for each cycle, step, point or gobo, up to 256. With 0, only `cyclesPerSecond` counts |
| `followsTempo` | without beats: whether the music changes the speed |
| `spread` | `same`, `row`, `center`, `alternate` or `random` |
| `wholeFixtures` | whether all sections of a fixture do the same |

- **Gradients** need `colors`, one to four like `"#ff8400"`.
- **Dimmers** need a `shape`: `sine`, `triangle`, `rampUp`, `rampDown`, `pulse` or `chase`. `low` and `high` are shares. For a pulse, `hold` is the share of the time with light, up to 0.9. `fade` makes the edges of a pulse or chase softer. A chase has a `pattern` (`forward`, `bounce`, `center`, `alternate` or `fill`) and a `width`, the number of lights that are on together.
- **Movements** need a `shape`: `circle`, `line`, `eight`, `rectangle`, `star`, `random` or `points`. `center` is pan from -180 to 180 and tilt from 0 to 135 degrees, `size` is the width and height from 0 to 60 degrees, and `rotation` is a share of a turn. `seed` selects the path of `random`. With `points`, the head goes through two to eight pairs in `points`, which are shares of the pan and tilt range, and rests at each for the share `hold`, up to 0.9.
- **Effects for the beam** need a `function` and apply to all targets that have it. They replace a fixed value in `base`.
  - `zoom`, `focus`, `iris`, `frost`, `goboRotation` and `prismRotation` need a `shape`: `sine`, `triangle`, `rampUp` or `rampDown`. They move between the shares `low` and `high`.
  - `gobo` needs `gobos`, two to eight names or DMX values. `order` is `forward`, `bounce` or `random`, and `seed` selects the order of `random`.
  - `prism` switches on and off and has no other members.

Everything else that is missing gets the value of a new effect in the interface.

## Switches

`name`, `mode` (`toggle` or `momentary`) and `channels`, up to 32 entries like `{ "fixture": 1, "channel": 5, "value": 255 }`.

## Settings

An export contains all settings. They cannot be left out one by one. Uniglow only takes them if you choose so during the import.
