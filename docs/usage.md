# Use Uniglow

How to add lights, combine scenes, move heads and control special functions. The [documentation for music](music.md) explains automatic scene changes and the music sources.

## Add a light

<img src="images/light-search.png" alt="The search for a light with the text par 64 and the lights found, each with its manufacturer and number of channels." width="480">

Choose **New fixture** under **Fixtures** and type the manufacturer or model of your light. Uniglow knows about 1000 lights with their channels. Small typing mistakes do not matter.

1. Choose your light. If it has several modes, choose the number of channels that is set on the light.
2. Uniglow shows the mode and a free address. Set both on the light, or enter the address that it already has.
3. Save. You rarely need the channel layout below.

- **Like one in your show:** copies the channels and settings of a light that you already have, for example for the second of two equal ones.
- **Not in the list:** start with a **general template**, or choose the function of each channel **by hand** with the manual of the light. Lights are also missing if Uniglow does not support all of their important functions.
- **Change a light that is already in the show:** open it and choose **Find the light …**. Its name and address stay, and only its channels are replaced when you save.

The channel layout shows the function of each channel. Here you can correct it or describe a light by hand:

<img src="images/fixture.png" alt="The channel layout of a moving head with the button to find the light, a template, and the channels pan, tilt, dimmer and shutter." width="480">

> **Compare with the manual if something is wrong:** the list comes from [QLC+](https://github.com/mcallegari/qlcplus) and was converted automatically. It was not checked with real lights, see [its README](../library/README.md).

## Combine scenes

<img src="images/scenes.png" alt="Buttons for scenes, sorted by color, brightness and movement. Ocean, Wave and Circle are active." width="480">

A scene says which properties it controls and for which groups or single fixtures. When you start it, it takes over exactly these. Everything else keeps running, so you can change the movement and keep the color.

- **The last one wins,** for each fixture and property. Only what changes is faded.
- **Partly active:** a scene that has lost some of its fixtures or properties to another one has a dashed button. Tap it to take everything back.
- **Choose a group** in the live view, and all buttons only act on that group.
- **Off** makes the light dark until you start a scene for the brightness. Without a color scene the light is white, without a movement the head stays in the center, and without a beam scene zoom, gobo and the like are in their normal position.
- **Music changes the speed** of effects, and scenes only in the [automatic mode](music.md#automatic-scene-changes). For each effect, choose whether it runs on the beats, follows the tempo or ignores the music.

## Movements

<img src="images/movement.png" alt="The editor for movements with a preview of a star and sliders for its position." width="480">

You choose the center and the size of a movement in degrees, and Uniglow computes pan and tilt for each head. So a circle looks like a circle, and different heads draw the same shape.

- **Range of the head:** enter in the fixture how far pan and tilt turn in total, for example 540° and 270°. The manual of the light says it. Without the right values, shapes are distorted.
- **Center pan** counts from the middle of the pan range, **center tilt** from the pan axis: 0° points straight away from the base, 90° at a right angle to it. Uniglow assumes that the light points along the pan axis in the middle of the tilt range.
- **Around the pan axis:** a circle with a center tilt of 0° goes around the point straight above the base. Pan cannot turn on forever, so such a shape goes one round forwards and one back. This needs a pan range of 360° or more, a rectangle or an off-center shape up to 540°.
- **Next to the pan axis,** pan would have to turn around at once. Shapes that come too close get smaller, and small ones move onto the axis. The editor says so.
- **On a wall or ceiling,** a circle only looks round if the light hits it straight on. With a slanted center, it gets oval, like with a flashlight.
- **At the end of the range,** a head stops. With 180° of tilt, it does not get beyond 90°.
- **Your own points** are shares of the pan and tilt range instead, so they depend on the head.

Earlier versions stored the center and size of movements as shares of the range. These cannot be converted: such movements now start with a center tilt of 0° and a size of ±15°. Everything else stays.

The live view shows where each head points, seen along the pan axis: in the center, the light points straight away from the base, and the ring is the end of the tilt range. It is computed only from the pan and tilt values that are sent. Uniglow does not know where the head really is, for example while it still turns.

## Fixtures with sections

Some lights have parts that can be controlled separately, for example the four sections of an LED bar or the ring around a moving head. Patch such a light once and enter the number of its sections. Groups, scenes and effects then treat each section like a fixture, so a chase can run through the bar.

- **Channels:** choose the section for each channel, or let a template fill them in. Sections can differ from each other and have names.
- **Shared dimmer or shutter:** choose **All together** as the section. The dimmer follows the brightest section, and the others get darker with their own color channels. A section without a dimmer or colors of its own, for example a lamp with a color wheel, cannot do that: it lights up with the brightest one.
- **Effects:** choose for each effect whether every section counts separately or the whole fixture moves as one.

## Switches

Switches trigger special functions by hand, for example a fog machine or the strobe program of a light. You can create up to five of them. Their buttons are in the live view, right below the preview of the lights.

1. Add the device under **Fixtures** if it is not there yet. A fog machine needs no function: just enter its address and the number of its channels, and leave them unused.
2. Create a switch under **Fixtures** and choose its type:
   - **On/off switch:** stays on until you press it again.
   - **Push button:** is only on while you hold it.
3. Add the channels that it controls: choose the fixture and the channel, and enter the value that is sent while the switch is on. For several equal lights, **Add channel** suggests the same channel of the next one.

- **While it is off,** the channel does what it usually does. A channel without a function then sends 0. If the device needs another value, choose **Fixed value** for this channel in the fixture.
- **Several channels:** a switch can control up to 32 channels, also of different fixtures. If several switches use the same channel, the one that was switched on last counts.
- **Only switches:** scenes and groups do not list a fixture without functions.
- **Blackout** suppresses all switches. Those that are still on work again when it ends. The master dimmer does not affect them.
- **Only by hand:** scenes, the music and the automation never operate a switch.
- **Lost connection:** a push button goes off after about 1.5 seconds if the browser no longer reports that you hold it. An on/off switch stays on.
- **After a restart,** all switches are off.

> **Strobes:** the flash limit of Uniglow does not cover switches, see [Safety](#safety).

## Lights that mix cyan, magenta and yellow

Some lights mix colors with filters in front of a white lamp. Choose **Cyan**, **Magenta** and **Yellow** for these channels in the fixture. In scenes, you choose colors like for any other light, and Uniglow converts them. Fixed colors and gradients work the same.

- **Dimmer and shutter:** set these channels too if the light has them. Filters alone usually let some light through, so the light may not get completely dark.
- **In the dark,** the filters stay where they are during a blackout, and open when no scene controls the color. Without a dimmer and a shutter, they close instead.
- **Either or:** a fixture, or each of its sections, has red, green and blue or cyan, magenta and yellow.

## Zoom, focus, prism and other beam functions

Moving heads and spotlights often have more channels than light, color and movement. Choose the function for each of these channels in the fixture. The line below the channel shows its DMX values. Open it to enter the ones from the manual.

<img src="images/beam.png" alt="The channels of a spotlight: gobo rotation, prism and zoom, each with a line for its DMX values. Those of the zoom are open: narrow 0, wide 255 and a normal position of 30 percent." width="480">

| Function | Values | Without a scene |
|---|---|---|
| Zoom | narrow, wide | the normal position that you set |
| Focus | near, far | the normal position that you set |
| Color temperature | warm, cold | the normal position that you set |
| Iris | closed, open | open |
| Frost | clear, soft | clear |
| Prism | off, on | off |
| Gobo rotation, prism rotation | stopped, slow, fast | stopped |

A blackout does not change these functions.

### Change the beam in scenes

<img src="images/beam-scene.png" alt="A scene for the beam: zoom at 15 percent between narrow and wide, the gobo “Stars” and the prism switched on. Below is a button to add a setting." width="480">

Choose **Beam** in a scene. It starts empty, and **Add a setting** offers what the chosen lights can do. Everything that you do not add stays in the normal position of each light.

- **One slider for all:** a setting applies to all chosen groups and fixtures that have this function, even if they use different DMX values. Open **Separately for each group and fixture** for exceptions.
- **Combine freely:** start a beam scene with any color, brightness and movement. Without one, the beam is normal again.
- **Fading:** zoom, focus, iris, frost and rotations fade, gobo and prism switch in the middle of it.
- **Gobos** have a button for each [name that you gave them](#name-the-gobos). Without names, there is a slider for the DMX value from 0 to 255.
- **Color temperature** belongs to the color. Set it in a scene for the color, under the settings for each group and fixture.
- **Only where it is useful:** if no light has such a function, Uniglow does not show the beam in scenes.

In earlier versions, the gobo belonged to the color. Scenes that have both now control color and beam, and look the same as before. Color scenes without a gobo no longer remove it: use **None** under **Beam**, or a scene for the beam.

### Effects for the beam

<img src="images/beam-effect.png" alt="The effect for the gobo in a scene: Stars, Rings and Leaves, with buttons for more or fewer gobos and the order “In a row”. At the top, buttons switch between a fixed value and the effect." width="480">

Each setting of the beam is either **Fixed** or an **Effect**:

- **Zoom, focus, iris, frost and rotations** move between two values: as a sine, as a triangle, rising or falling.
- **Gobos** change one after the other. Choose two to eight, and whether they come in a row, there and back, or at random.
- **The prism** switches on and off.

Good to know:

- **Speed:** effects follow the beats, the tempo or their own time, like those for color and movement.
- **Several at once:** one scene can have an effect for each function, for example a focus wave and changing gobos.
- **Spread across the fixtures:** the lights can do the same, or one after the other. With gobos and prisms, each light is then whole steps behind, so that all changes stay on the beat.
- **Different lights:** each light does what it can. Without a focus, it ignores the focus. Where a gobo is missing, the one before stays.
- **Gobos and prisms are mechanical,** so they change at most twice per second. With fast music, a step takes twice as many beats. Your lights may need even more time: then choose more beats.

### Name the gobos

<img src="images/gobos.png" alt="The gobo channel of a spotlight is open: a list with the names Open, Stars, Rings and Leaves and their DMX values, and a button to add a gobo." width="480">

Open the line below the gobo channel in the fixture, and enter a name and the DMX value from the manual for each gobo that you use. Up to 16 are possible. Scenes then offer these names as buttons.

- **The same name for the same gobo:** lights with different gobo wheels can share a scene. If both have “Stars”, one button chooses the right value for each of them.
- **Several lights of the same type:** enter the names once. In the others, choose **Use the gobos of …** and save.
- **Lights without this gobo** stay at DMX value 0. The scene tells you if that applies to some of them.
- **After renaming a gobo,** choose it again in the scenes that use it. Changing only its DMX value needs nothing else.
- **Scenes with a number** keep it. Choose a name there whenever you like.

### Set up the channels

- **Only one range:** if a channel can do more, for example pulse or rotate in both directions, enter the range that you want to use. Uniglow never sends values outside of it.
- **Reversed channels:** the first value may be higher than the second one, for example if 255 is narrow and 0 is wide.
- **16 bits:** zoom and focus can have a fine channel.
- **Several channels:** the values apply to all channels of the fixture with the same function. In a fixture with sections, each of these channels belongs to one section.

## Dimmers that can also strobe

Some lights have a single channel for dimming and strobing, for example 0–7 closed, 8–134 dimmer, 135–239 strobe and 240–255 open. Open the fixture, choose **Dimmer** for this channel and enter the values from the manual under **Dimmer range**. In this example, these are 0 for off, 8 for the darkest and 134 for the brightest light. Uniglow then never sends the other values to dim the light.

- **Reversed dimmers:** the value for the brightest light may be lower than the one for the darkest.
- **Several dimmers:** the range applies to all dimmer channels of the fixture.
- **16 bits:** a dimmer with a fine channel always uses the full range.

> **Strobes:** without the right range, such a light can strobe while it only gets brighter. The flash limit of Uniglow does not cover it, see [Safety](#safety).

## Channels with a fixed value

Many lights choose their mode with a DMX channel, and only obey the other channels in the right one. Look up the value in the manual, open the fixture, choose **Fixed value** for this channel and enter it. A fixture can have up to 64 of these channels.

Uniglow always sends the value, even without a scene and during a blackout. Scenes cannot change it.

> **Strobe programs:** a fixed value can start a program in the light. The flash limit of Uniglow does not cover it, see [Safety](#safety).

## Back up and move a show

Open **Advanced** in the menu. **Export the show** collects all fixtures, groups, scenes, switches and settings. Then choose **Download** for a file, or **Copy** for the text.

To import a show, choose a file or paste its text and press **Check**. Uniglow checks everything before it changes anything, and shows what the show contains: the address of each light with its DIP switches, channels with a fixed value, and the names of everything else. Then choose:

- **Add:** the current show stays. The new lights need free channels.
- **Replace the show:** deletes all fixtures, groups, scenes and switches first. Export the current show before, because nothing else can bring it back. The lights go dark until you start a scene.
- **Settings** such as the flash limit only change if you tick the box.

Keep the page open until the import is done. If the connection breaks, Uniglow lists what is missing. Imported scenes do not start on their own, except in the [automatic mode](music.md#automatic-scene-changes) if they allow it.

Uniglow only imports files in exactly its own format. An update can change it, and older exports then no longer work. The [description of the format](show-format.md) helps if you want to write or change a file yourself.

## Set up with an AI

An AI app such as Claude or ChatGPT can write a show with your lights, groups and first scenes. Uniglow itself does not use any AI and sends nothing to one.

1. Open **Advanced** in the menu, choose **Show the instruction** under **Set up with an AI**, and then **Copy**.
2. Paste it into a new chat with the AI. Name your lights and add the channel tables from their manuals, for example as photos. To change an existing show, also add its export.
3. Copy the JSON from the answer, without any text around it, or save it as a file. Then [import it](#back-up-and-move-a-show).

- **On the ESP32,** the phone has no internet while it is in the Wi-Fi of Uniglow. Copy the instruction first, leave the Wi-Fi for the chat, and come back for the import.
- **Instead of copying:** some AI apps can install the instruction as a skill, depending on the app and your plan. The file `uniglow-<version>-setup-skill.zip` is part of each [release](https://github.com/tschechniker/Uniglow/releases), its source is in [skills/uniglow-setup](../skills/uniglow-setup/SKILL.md). Use the one for your version of Uniglow.
- **If the import reports a problem,** give the message to the AI and let it write the whole show again.

> **Check every channel:** an AI can be wrong, even if the import finds no problem. Compare the channels with the manual, above all those with a [fixed value](#channels-with-a-fixed-value), the shutter and [dimmers that can also strobe](#dimmers-that-can-also-strobe). Wrong values can start a strobe program, which the flash limit does not cover.

## Safety

Effects for color, brightness and iris are limited to three flashes per second by default. If several of them act on the same fixture, they share the limit equally, even if they come from different scenes. Effects never use the strobe channels of fixtures, because the limit does not cover them. Three things are not checked and can start a strobe program in the light: a [dimmer that can also strobe](#dimmers-that-can-also-strobe) without the right range, channels with a [fixed value](#channels-with-a-fixed-value) and [switches](#switches). Switches are a deliberate exception, because only a person can operate them, and a blackout stops them. This reduces the risk for people with photosensitive epilepsy, but does not remove it.
