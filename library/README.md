# Fixture library

Lights from the fixture definitions of [QLC+](https://github.com/mcallegari/qlcplus), converted for Uniglow. The interface offers them when you [add a light](../docs/usage.md#add-a-light).

- **Source:** QLC+, commit `3fef050` from January 1, 2027, folder `resources/fixtures`
- **License:** [Apache 2.0](LICENSE), unlike the rest of Uniglow
- **Authors:** everyone who wrote one of the definitions is listed in [AUTHORS](AUTHORS)
- **Changes:** `scripts/import_fixtures.py` converted the definitions into another format, and left out everything that Uniglow does not support or that was not clear

> **Not checked with real lights:** the definitions come from many people, and a script converted them. Compare the channels with the manual of your light.

## What is included

Only modes in which Uniglow can use every function that it knows, from the dimmer to the prism. If a light has another mode that does not fit, only that mode is missing. These functions are not used and do not count as missing: built-in programs, color programs of lights that mix colors, strobes, speeds, the position of a gobo or prism, and special effects such as an animation wheel.

A mode is left out if:

- it has a light that Uniglow does not know, for example lime, or hue and saturation
- it has a second wheel or prism, blades, or endless pan and tilt
- it has more than 16 sections or 16 gobos
- the definition does not say clearly which value keeps a channel from doing anything
- it belongs to a laser, a fan or a machine for fog or haze

`scripts/import_fixtures.py QLC_DIRECTORY --report` lists all of them with the reason.

## Format

`fixtures.json` has one light per line: manufacturer, model, type and modes, sorted by the number of channels. A mode has a name, its channels, and the other members of a fixture if they differ from the usual ones:

```json
["Maker","Spot","Moving Head",[["8 Channel","pan tilt - =255 shutter dimmer gobo =12",{"shutterOpen":47,"shutterClosed":0,"gobos":[["Open",0],["Stars",14]]}]]]
```

| Channel | Meaning |
|---|---|
| `dimmer`, `red`, ... | the type from the [format of a show](../docs/show-format.md#fixtures) |
| `dimmer.fine` | the lower 8 bits |
| `red@2` | belongs to the second section |
| `=255` | always sends this value |
| `-` | not used, sends 0 |

The other members are also those of a show, with two differences: `gobos` contains pairs of a name and a value, and `sections` is the number of sections.

## Update

Never edit the files by hand. To take over a newer version of QLC+:

1. Enter its commit in `scripts/import_fixtures.py`, in this file and in [DEPENDENCIES.md](../DEPENDENCIES.md).
2. Run the import with a checkout of this commit, and look through the changes in `fixtures.json`.
3. Run `test/library/run.py`. It sends every mode to Uniglow and checks that the file stays below 60 KB with gzip.
