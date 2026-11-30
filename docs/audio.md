# Music and Bluetooth audio

The Metalio E-Ink 4 (`metalio_eink4` builds) can play MP3 files from the SD card
and send audio to a Bluetooth speaker or headset. [Read Aloud](read-aloud.md)
uses the same output. Other builds do not show these features.

> **Status:** this compiles and its pure logic is covered by host tests, but it
> has not been run on a device. The Bluetooth commands follow the vendor's
> published firmware. See [Checking a new build](#checking-a-new-build).

## Music

Copy MP3 files into a `/music` folder on the SD card. Up to 100 files are
listed, in name order; subfolders and file names of 96 bytes or more are left
out.

Open **Music** from the reader menu while a book is open, or from
**Settings → General → Music**.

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
above 8 kHz survives and stereo is mixed down. It is speech-quality audio. The
module documents a command for higher rates, but its behaviour is not defined
and it is not used.

## Bluetooth speakers and headphones

Open **Audio Output** from the Music screen or **Settings → General**.

1. Turn on **Send Audio to Bluetooth**.
2. Put the speaker or headset in pairing mode and choose **Scan for Speakers
   and Headphones**. Found devices are listed below.
3. Tap a device. The scan row shows **Connected!** when it is ready.

The module remembers the device and tries to rejoin it the next time Bluetooth
output is used. Changing the output stops whatever is playing. A Bluetooth
link is kept until the device sleeps; with the speaker selected the module is
powered down as soon as playback stops.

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

Likely failure signs: no devices listed (the scan reply format differs from the
vendor's notes), sound from the speaker in Bluetooth mode, stutter during page
refreshes, or silence at the start of a track while the headset rejoins.
