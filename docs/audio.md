# Music and Bluetooth audio

The Metalio E-Ink 4 (`metalio_eink4` builds) can play MP3 files from the SD card
and send audio to a Bluetooth speaker or headset. [Read Aloud](read-aloud.md)
uses the same output. Other builds do not show these features.

> **Status:** this compiles and its pure logic is covered by host tests, but it
> has not been run on a device. The Bluetooth commands follow the vendor's
> published firmware. See [Checking a new build](#checking-a-new-build).

## Music

Copy MP3 files into a `/music` folder on the SD card. Up to 100 files are
listed, in name order. Subfolders, hidden files (names starting with `.`) and
file names of 96 bytes or more are left out. With more than 100 files, which
100 are listed is not defined.

Open **Music** from the reader menu while a book is open, or from
**Settings → System → Music**.

- **Play / Pause** starts the first track, or pauses and resumes.
- **Next Track** skips ahead and wraps to the first track after the last.
- Tap a track to play it. The track that is playing is shown in bold.
- **Volume:** tap the row to step up (it wraps from 100% to 10%), or use the
  volume keys while this screen is open.
- Tracks play one after another and stop after the last.

Music keeps playing after the screen closes, so it can run while you read. In
the reader the volume keys turn pages as usual. The device does not auto-sleep
while music plays; pressing sleep stops it. Starting Read Aloud stops music,
and starting music stops Read Aloud.

### Sound quality

The audio module is driven at 16 kHz mono, so music is reduced to that: nothing
above 8 kHz survives and stereo is mixed down. It is speech-quality audio.
Higher rates are not supported.

## Bluetooth speakers and headphones

Open **Audio Output** from the Music screen or **Settings → System**.

1. Turn on **Send Audio to Bluetooth**.
2. Put the speaker or headset in pairing mode and choose **Scan for Speakers
   and Headphones**. Found devices are listed below.
3. Tap a device. The scan row shows **Connected!** when it is ready.

If a scan finds nothing, the scan row shows **No speakers or headphones
found**. Devices cannot be chosen while a scan is running.

The module should remember the device and rejoin it the next time Bluetooth
output is used. Changing the output stops music; Read Aloud starts again from
the current page on the new output. While a device is connected the module
stays on until the device sleeps. Otherwise it is powered down as soon as
playback stops or this screen closes.

Starting USB Drive stops all audio, because the computer takes over the SD
card.

## Checking a new build

Nothing below has been confirmed on hardware. In order:

1. Speaker: put an MP3 in `/music`, open **Music** and tap it. Expect sound from
   the speaker within a second, and the volume row and keys to change loudness.
2. Let a track end and check the next one starts; open a book and check the
   music continues and pages still turn.
3. Bluetooth: follow the pairing steps above with a headset in pairing mode.
   Expect it in the list within 30 seconds and **Connected!** after tapping it.
   Then play a track: sound should come from the headset and not the speaker.
4. Sleep and wake the device, play again, and check the headset rejoins.
5. Read Aloud with Bluetooth output selected should speak through the headset.
6. With music playing, open **File Transfer → USB Drive**: the music should
   stop before the computer sees the card.
7. Select Bluetooth with no headset switched on and start Read Aloud. Expect
   silence, pages turning every three seconds, and Read Aloud switching itself
   off after five pages. The device must still go to sleep afterwards.

The firmware sends the module's control commands itself (`lib/hal/HalAudio.cpp`),
following the vendor firmware. They repeat the speaker-mode sequence in the
FreeInk SDK's `MetalioAudio.h` and must follow any SDK change to it.

Likely failure signs: no devices listed (the scan reply format differs from the
vendor's notes), sound from the speaker in Bluetooth mode, stutter during page
refreshes, or silence at the start of a track while the headset rejoins.
