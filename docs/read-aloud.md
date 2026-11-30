# Read Aloud

Read Aloud speaks an EPUB through the device speaker and turns the page as the
voice moves on. The voice is a neural text-to-speech model that runs on your own
computer; the reader only plays the audio it produced, so no network is needed
while reading.

Supported hardware: Metalio E-Ink 4 (`metalio_eink4` builds). Other builds do not
show the feature.

> **Status:** the firmware side compiles and its timing logic is covered by host
> tests, but it has not yet been run on a device. See [Checking a new build](#checking-a-new-build).

## Preparing a book

Audio is prepared once per book with `tools/readaloud/prepare.py`.

```sh
pip install numpy piper-tts
python tools/readaloud/prepare.py "My Book.epub" --out /path/to/sdcard --voice en_US-lessac-medium.onnx
```

- `--out` is the SD card root (or a folder whose `readaloud` directory you copy
  to the card root afterwards).
- `--voice` is a [Piper](https://github.com/OHF-Voice/piper1-gpl) voice model
  (`.onnx`, with its `.onnx.json` beside it).
- `--chapters 3-10` prepares only those spine items, to try a voice quickly.
- `--engine tone` writes a beep per sentence instead of speech. It needs no voice
  model and is enough to check page following on a device.

The EPUB on the card must have the same file name as the one given to the tool.
Uncompressed audio takes about 115 MB per hour of speech.

### What is written

```
/readaloud/<book file name>/
    0007.wav    spine item 7: 16 kHz, mono, 16-bit PCM
    0007.idx    timing index
```

The index is little-endian: a 24-byte header (`"RAIX"`, `u16` version = 1, `u16`
reserved, `u32` sample rate, `u32` total samples, `u32` chapter text length,
`u32` cue count) followed by one `{u32 textOffset, u32 sample}` cue per
sentence. `textOffset` is the reader's visible text offset: the count of Unicode
codepoints of character data inside `<body>`, excluding `head`, `style`,
`script`, `title` and `rp` elements. The tool and
`ChapterHtmlSlimParser::characterData` must agree on that count.

## Using it

- **Start or stop:** open the reader menu and choose **Read Aloud**, or assign
  **Read Aloud** to the power button under **Settings → Controls → Power button**
  (**Short click** or **Double click**).
- **Volume:** the volume keys change the volume while Read Aloud is on. They
  turn pages again once you turn it off.
- **Headphones:** the voice follows the output chosen under
  **Settings → System → Audio Output**; see [Music and Bluetooth audio](audio.md).
- **Following along:** the page turns when the voice reaches the next page.
  Turning a page yourself moves the voice to the page you turned to.
- The status bar shows **Reading aloud** while it is on, and the device does not
  auto-sleep.

Starting Read Aloud stops music, and starting music stops Read Aloud.

Reading starts at the sentence that begins the current page, or the sentence
running onto it. It stops at the end of the book, when the device sleeps, or
after it has turned five pages in a row with no prepared audio.

## Checking a new build

Nothing below has been confirmed on hardware yet. In order:

1. Prepare a book with `--engine tone`, copy it over, open the book and choose
   **Read Aloud**. Beeps from the speaker confirm the audio path.
2. Check the volume keys change loudness, and that the power button shortcut
   starts and stops playback.
3. Watch a few page turns: the page should change about when the beep for the
   first sentence of the next page starts.
4. Listen across a chapter change and during a page refresh for gaps or
   stutter. Audio is read from the SD card while the reader also uses it, and
   the output holds only about 100 ms of audio in reserve.

## Not done yet

- Speech streamed live from a computer on the home network, for books that
  were not prepared.
- Compressed audio.
- TXT and XTC books.
