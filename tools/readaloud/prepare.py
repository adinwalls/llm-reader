#!/usr/bin/env python3
"""Prepare read-aloud audio for an EPUB.

Runs a text-to-speech voice over every chapter on this computer and writes, for
each chapter, the audio and a timing index the reader uses to keep the page in
step with the voice:

    <out>/readaloud/<book file name>/0007.wav   16 kHz mono 16-bit PCM
    <out>/readaloud/<book file name>/0007.idx   sentence -> audio position

Point --out at the SD card (or a folder you copy to the card's root). The book
file name on the card must match the name given here.

Nothing leaves this computer: the voice model runs locally.

Usage:
    prepare.py book.epub --out /Volumes/SDCARD --voice en_US-lessac-medium.onnx
"""

from __future__ import annotations

import argparse
import html.entities
import posixpath
import re
import struct
import sys
import wave
import zipfile
from dataclasses import dataclass, field
from pathlib import Path
from urllib.parse import unquote
from xml.parsers import expat

import numpy as np

SAMPLE_RATE = 16000
INDEX_MAGIC = b"RAIX"
INDEX_VERSION = 1
SENTENCE_PAUSE_S = 0.25
PARAGRAPH_PAUSE_S = 0.55
MAX_SENTENCE_CHARS = 400

# Mirrors VisibleTextUtils::isNonVisibleElement in the firmware.
NON_VISIBLE_TAGS = {"head", "style", "script", "title", "rp"}
# Elements that end a sentence even without punctuation.
BLOCK_TAGS = {
    "p", "div", "h1", "h2", "h3", "h4", "h5", "h6", "li", "blockquote", "br", "hr", "tr", "td", "th",
    "section", "article", "aside", "header", "footer", "figure", "figcaption", "pre", "dt", "dd", "table",
}  # fmt: skip
# Spoken text is skipped here; the reader still counts it as visible.
UNSPOKEN_TAGS = {"rt", "sup"}


def local_name(name: str) -> str:
    return name.rsplit(":", 1)[-1].lower()


# --- EPUB structure -----------------------------------------------------------


def spine_documents(book: zipfile.ZipFile) -> list[str]:
    """Archive paths of the spine items, in the order the reader numbers them."""
    container = _parse_elements(book.read("META-INF/container.xml"))
    opf_path = next(attrs["full-path"] for name, attrs in container if local_name(name) == "rootfile")
    base = posixpath.dirname(opf_path)
    manifest: dict[str, str] = {}
    spine: list[str] = []
    for name, attrs in _parse_elements(book.read(opf_path)):
        tag = local_name(name)
        if tag == "item" and "id" in attrs and "href" in attrs:
            manifest[attrs["id"]] = attrs["href"]
        elif tag == "itemref" and attrs.get("idref") in manifest:
            # The firmware adds one spine entry per itemref it can resolve.
            href = unquote(manifest[attrs["idref"]])
            spine.append(posixpath.normpath(posixpath.join(base, href)))
    return spine


def _parse_elements(data: bytes) -> list[tuple[str, dict[str, str]]]:
    elements: list[tuple[str, dict[str, str]]] = []
    parser = expat.ParserCreate()
    parser.StartElementHandler = lambda name, attrs: elements.append((name, attrs))
    parser.Parse(data, True)
    return elements


# --- Visible text with reader offsets -----------------------------------------


@dataclass
class ChapterText:
    """Visible chapter text. An index into `chars` is the reader's visible text
    offset: the firmware counts every codepoint of character data inside <body>
    except within NON_VISIBLE_TAGS."""

    chars: list[str] = field(default_factory=list)
    spoken: list[bool] = field(default_factory=list)
    breaks: set[int] = field(default_factory=set)  # offsets where a block starts or ends

    def length(self) -> int:
        return len(self.chars)


def extract_text(xhtml: bytes) -> ChapterText:
    text = ChapterText()
    state = {"in_body": False, "non_visible": 0, "unspoken": 0}

    def add(data: str) -> None:
        if not state["in_body"] or state["non_visible"] > 0:
            return
        text.chars.extend(data)
        text.spoken.extend([state["unspoken"] == 0] * len(data))

    def start(name: str, _attrs: dict[str, str]) -> None:
        tag = local_name(name)
        if tag == "body":
            state["in_body"] = True
        if state["in_body"] and (state["non_visible"] > 0 or tag in NON_VISIBLE_TAGS):
            state["non_visible"] += 1
        if state["unspoken"] > 0 or tag in UNSPOKEN_TAGS:
            state["unspoken"] += 1
        if tag in BLOCK_TAGS:
            text.breaks.add(text.length())

    def end(name: str) -> None:
        tag = local_name(name)
        if state["non_visible"] > 0:
            state["non_visible"] -= 1
        if state["unspoken"] > 0:
            state["unspoken"] -= 1
        if tag in BLOCK_TAGS:
            text.breaks.add(text.length())
        if tag == "body":
            state["in_body"] = False

    def default(data: str) -> None:
        # Entities with no XML definition (&nbsp; ...): the firmware expands the
        # HTML ones it knows and keeps the rest as written.
        if len(data) >= 3 and data[0] == "&" and data[-1] == ";":
            add(html.entities.html5.get(data[1:], data))

    parser = expat.ParserCreate()
    parser.StartElementHandler = start
    parser.EndElementHandler = end
    parser.CharacterDataHandler = add
    parser.DefaultHandlerExpand = default
    try:
        parser.Parse(xhtml, True)
    except expat.ExpatError as error:
        print(f"  warning: chapter is not well-formed XML ({error}); using the text before the error")
    return text


# --- Sentences ----------------------------------------------------------------


@dataclass
class Sentence:
    offset: int  # reader offset of the first spoken character
    text: str
    ends_paragraph: bool


_SENTENCE_END = re.compile(r"[.!?…]+[\"'”’)\]]*\s+")
_SPEAKABLE = re.compile(r"\w")


def split_sentences(text: ChapterText) -> list[Sentence]:
    sentences: list[Sentence] = []
    bounds = sorted(text.breaks | {0, text.length()})
    for block_start, block_end in zip(bounds, bounds[1:]):
        block = "".join(
            char if spoken else " "
            for char, spoken in zip(text.chars[block_start:block_end], text.spoken[block_start:block_end])
        )
        first_in_block = len(sentences)
        start = 0
        for match in list(_SENTENCE_END.finditer(block)) + [None]:
            end = match.end() if match else len(block)
            _append_pieces(sentences, block[start:end], block_start + start)
            start = end
        if len(sentences) > first_in_block:
            sentences[-1].ends_paragraph = True
    return sentences


def _append_pieces(sentences: list[Sentence], piece: str, base: int) -> None:
    """Adds the sentence, cut at spaces if it is too long for one synthesis call."""
    position = 0
    while position < len(piece):
        end = len(piece)
        if end - position > MAX_SENTENCE_CHARS:
            cut = piece.rfind(" ", position, position + MAX_SENTENCE_CHARS)
            end = cut + 1 if cut > position else position + MAX_SENTENCE_CHARS
        part = piece[position:end]
        stripped = part.lstrip()
        if _SPEAKABLE.search(stripped):
            spoken = " ".join(stripped.split())
            sentences.append(Sentence(base + position + len(part) - len(stripped), spoken, False))
        position = end


# --- Speech engines -----------------------------------------------------------


class PiperEngine:
    """Local neural voice through the piper-tts package (pip install piper-tts)."""

    def __init__(self, voice_path: str) -> None:
        try:
            from piper import PiperVoice
        except ImportError:
            sys.exit("The piper engine needs the piper-tts package: pip install piper-tts")
        self.voice = PiperVoice.load(voice_path)
        self.rate = self.voice.config.sample_rate

    def speak(self, sentence: str) -> np.ndarray:
        result = self.voice.synthesize(sentence)
        chunks = []
        for chunk in result:
            # piper-tts 1.3+ yields AudioChunk objects; older releases yield bytes.
            raw = getattr(chunk, "audio_int16_bytes", chunk)
            chunks.append(np.frombuffer(raw, dtype=np.int16))
        audio = np.concatenate(chunks) if chunks else np.zeros(0, dtype=np.int16)
        return resample(audio, self.rate)


class ToneEngine:
    """No voice: a short beep per sentence, as long as the sentence would take to
    read. For checking page following on the device without a voice model."""

    def speak(self, sentence: str) -> np.ndarray:
        seconds = max(0.4, len(sentence) / 15.0)
        t = np.arange(int(seconds * SAMPLE_RATE)) / SAMPLE_RATE
        beep = np.sin(2 * np.pi * 440 * t) * np.exp(-t * 6.0)
        return (beep * 9000).astype(np.int16)


def resample(audio: np.ndarray, rate: int) -> np.ndarray:
    """Converts int16 mono audio to SAMPLE_RATE with a windowed-sinc low-pass."""
    if rate == SAMPLE_RATE or audio.size == 0:
        return audio.astype(np.int16)
    samples = audio.astype(np.float64)
    if rate > SAMPLE_RATE:
        taps = 63
        cutoff = 0.5 * SAMPLE_RATE / rate * 0.95
        n = np.arange(taps) - (taps - 1) / 2
        kernel = 2 * cutoff * np.sinc(2 * cutoff * n) * np.hamming(taps)
        samples = np.convolve(samples, kernel / kernel.sum(), mode="same")
    count = int(round(samples.size * SAMPLE_RATE / rate))
    positions = np.arange(count) * (rate / SAMPLE_RATE)
    out = np.interp(positions, np.arange(samples.size), samples)
    return np.clip(out, -32768, 32767).astype(np.int16)


# --- Output -------------------------------------------------------------------


def write_chapter(directory: Path, spine_index: int, text: ChapterText, sentences: list[Sentence], engine) -> float:
    """Writes one chapter's audio and index. Returns the audio length in seconds."""
    cues: list[tuple[int, int]] = []
    total_samples = 0
    wav_path = directory / f"{spine_index:04d}.wav"
    with wave.open(str(wav_path), "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(SAMPLE_RATE)
        for sentence in sentences:
            audio = engine.speak(sentence.text)
            if audio.size == 0:
                continue
            pause = PARAGRAPH_PAUSE_S if sentence.ends_paragraph else SENTENCE_PAUSE_S
            silence = np.zeros(int(pause * SAMPLE_RATE), dtype=np.int16)
            cues.append((sentence.offset, total_samples))
            wav.writeframes(audio.astype("<i2").tobytes())
            wav.writeframes(silence.tobytes())
            total_samples += audio.size + silence.size
    if not cues:
        wav_path.unlink()
        return 0.0
    with open(directory / f"{spine_index:04d}.idx", "wb") as idx:
        idx.write(INDEX_MAGIC)
        idx.write(struct.pack("<HHIIII", INDEX_VERSION, 0, SAMPLE_RATE, total_samples, text.length(), len(cues)))
        for offset, sample in cues:
            idx.write(struct.pack("<II", offset, sample))
    return total_samples / SAMPLE_RATE


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("epub", type=Path, help="the book, named as it is on the SD card")
    parser.add_argument("--out", type=Path, default=Path("."), help="SD card root, or a folder to copy there")
    parser.add_argument("--engine", choices=["piper", "tone"], default="piper")
    parser.add_argument("--voice", help="piper voice model (.onnx) with its .onnx.json beside it")
    parser.add_argument("--chapters", help="only these spine items, e.g. 3-10 (default: all)")
    args = parser.parse_args()

    if args.engine == "piper":
        if not args.voice:
            parser.error("--voice is required with the piper engine")
        engine = PiperEngine(args.voice)
    else:
        engine = ToneEngine()

    first, last = 0, None
    if args.chapters:
        low, _, high = args.chapters.partition("-")
        first, last = int(low), int(high or low)

    directory = args.out / "readaloud" / args.epub.name
    directory.mkdir(parents=True, exist_ok=True)
    total_seconds = 0.0
    with zipfile.ZipFile(args.epub) as book:
        documents = spine_documents(book)
        for spine_index, document in enumerate(documents):
            if spine_index < first or (last is not None and spine_index > last):
                continue
            try:
                text = extract_text(book.read(document))
            except KeyError:
                print(f"[{spine_index}/{len(documents) - 1}] {document}: missing from the archive, skipped")
                continue
            sentences = split_sentences(text)
            print(f"[{spine_index}/{len(documents) - 1}] {document}: {len(sentences)} sentences", flush=True)
            if sentences:
                total_seconds += write_chapter(directory, spine_index, text, sentences, engine)
    megabytes = sum(f.stat().st_size for f in directory.iterdir()) / 1e6
    print(f"Done: {total_seconds / 3600:.1f} hours of audio, {megabytes:.0f} MB in {directory}")


if __name__ == "__main__":
    main()
