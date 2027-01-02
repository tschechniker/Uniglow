# Music and automatic scene changes

Uniglow can listen to real music on Linux. On the ESP32, the music is simulated until it has an audio input.

## Listen to music

<img src="images/music.png" alt="The music analysis shows 120 BPM and bars for level, bass, mids, treble and energy." width="480">

Choose the music source in the audio view. Uniglow finds everything that PipeWire or PulseAudio offer:

- **External input:** a line input, a microphone or a USB sound card. Set its recording level, and whether it uses the line input or the microphone, in the sound settings of your system.
- **Sound of this computer:** everything that goes to one of its outputs, for example from a browser or a music player.
- **Simulation:** no sound at all, you set the tempo yourself.

The level shows how loud the source really is. Bass, mids and treble adapt to it, so quiet and loud sources look alike.

Uniglow needs about four to eight seconds to find the tempo, also when a new song starts. Music with quiet drums can take longer. It then predicts the beats, so that the light changes on them and not after them. While the music has no clear beat, for example in a break, the last certain tempo stays; you can set how certain a tempo must be. After about two seconds of silence, and until a tempo is found, effects run at the base speed. The tempo is always between 80 and 160 BPM: slower music counts twice, and faster music half.

Uniglow keeps listening to the source you have chosen, also after a restart. If the source is unplugged, the light continues at the base speed until it is back. The sound is only analyzed in memory, never saved or transmitted.

The sound service must run for the same user as Uniglow. If its socket is somewhere else, for example in a container, set `PULSE_SERVER=unix:/path/to/socket`. Services on other computers are not supported.

### Without a sound service

On a computer without PipeWire and PulseAudio, for example a Raspberry Pi without a desktop, Uniglow listens to the sound cards directly. No other software is needed.

- **Only inputs:** the sound of the computer itself needs a sound service.
- **Access:** your user must be allowed to use the sound cards. On most systems, this command and a new login are enough: `sudo usermod -aG audio $USER`
- **One program at a time:** if another program records from the device, Uniglow waits until it is free. As soon as a sound service starts, Uniglow lets go of the device and offers the sources of the service instead. Choose yours again then.
- **Recording level:** Uniglow does not change it, or which input of the card is used. Set both with `alsamixer`, for example.

## Automatic scene changes

<img src="images/automatic.png" alt="The settings of a scene: use automatically, for strong music." width="480">

At the top of the live view, turn on **Automatic**, and Uniglow changes scenes for color, brightness, movement and beam on its own. It is off at first, then only you change scenes.

Allow it for each scene with **Use automatically**, and choose the music that it fits: **calm**, **normal**, **strong** or several of them. Among the scenes that fit, Uniglow takes the one that has not been visible for the longest time. If none fits, it takes the closest one.

| Time since the last look | What changes |
|---|---|
| less than 1:30 minutes | no new look |
| 1:30 to 5 minutes | a new look as soon as Uniglow notices a new song |
| 5 minutes | a new look when the beat stops or returns, at the latest after 30 seconds |
| every minute in between | the movement, the brightness or the beam in turn, the color stays |
| the music becomes calmer or stronger | movement, brightness and beam that no longer fit, after about 10 to 15 seconds and at most every 30 seconds |

You can change these times in the audio view.

- **A new song** is music after silence, another tempo that lasts for a while, or a different sound. This way, Uniglow also notices songs that a DJ blends with the same tempo.
- **It is a guess:** in computer-made mixes of 76 real songs, Uniglow noticed about three out of four transitions with the same tempo, on average half a minute after the middle of the blend. About every seven minutes, it took a different part of a song for a new one. If it misses a song, the longest time takes care of the change.
- **Sound change** in the audio view shows how much the last 40 seconds differ from the two minutes before. It needs almost two minutes of music first. Raise its limit if the look often changes within a song, lower it if Uniglow misses songs, or set it to 0 to ignore the sound.
- **Energy** in the audio view shows how powerful the music feels: calm up to 33 %, strong from 67 %. It rises with dense onsets and a strong bass, compared to the last five minutes. The volume does not matter, so it also works with inputs that keep the level constant. Calm music hardly ever counts as strong, even in its strongest moments. At the start, Uniglow needs a minute or two to know what is usual.
- **The three bars** next to the tempo show the level that Uniglow chooses scenes by right now. It only changes when the energy has been different for eight seconds.
- **Breaks and drops:** the light follows after some seconds, not exactly on the beat. You can turn this off in the audio view.
- **Single beats** never change a scene.
- **Silence:** the look stays, for example during an announcement.
- **Next look**, the arrow, changes everything at once, for example with a new song.
- **Keep a part** with the lock: the automation leaves the color, brightness, movement or beam alone if you say so. It then also ignores scenes that control this part together with others.
- **Your own choice** stays for at least the shortest time. The automation never turns on a light whose brightness is **Off**, and never ends a blackout.

Scenes that you made before this feature existed are not used automatically until you allow it. Earlier versions had a range of tempos for each scene. It is gone, and these scenes fit all music until you choose something else.

Uniglow can store 64 scenes, 64 fixtures and 16 groups. Each [section](usage.md#fixtures-with-sections) counts as a fixture.
