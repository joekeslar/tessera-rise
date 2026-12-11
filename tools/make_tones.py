"""Makes Rise's alarm tones: components/rise/sounds/*.wav, 16-bit mono at 16 kHz, generated here so they are our own.

Each file is one short sound; the gap after it is silence the player adds (tessera::SoundPlayer::add with a span, see
TONES in rise.cpp), so a tone that repeats every second or two costs only its own fraction of a second of flash.

    python3 tools/make_tones.py
"""
import math
import struct
import wave
from pathlib import Path

RATE = 16000
LEVEL = 0.6   # of full scale: loud enough to wake, with room for the overtones of the chime
OUT = Path(__file__).resolve().parent.parent / "components" / "rise" / "sounds"


def ramp(i, n, edge):
    """0..1 at both ends over `edge` samples, so a tone starts and stops without a click."""
    return min(1.0, i / edge, (n - 1 - i) / edge) if edge else 1.0


def beeps():
    """The classic: two short high beeps."""
    out = []
    for part, hz in ((0.11, 2000), (0.07, 0), (0.11, 2000)):
        n = int(RATE * part)
        for i in range(n):
            out.append(math.sin(2 * math.pi * hz * i / RATE) * ramp(i, n, 80) if hz else 0.0)
    return out


def chime():
    """A soft bell: a fundamental and two overtones that die away."""
    n = int(RATE * 0.55)
    out = []
    for i in range(n):
        t = i / RATE
        bell = (math.sin(2 * math.pi * 880 * t) + 0.5 * math.sin(2 * math.pi * 1760 * t) * math.exp(-t * 6)
                + 0.25 * math.sin(2 * math.pi * 2640 * t) * math.exp(-t * 9)) / 1.75
        out.append(bell * math.exp(-t * 4.5) * ramp(i, n, 40))
    return out


def gentle():
    """A low, slow pulse that swells and fades."""
    n = int(RATE * 0.5)
    return [math.sin(2 * math.pi * 523.25 * i / RATE) * math.sin(math.pi * i / n) ** 2 for i in range(n)]


def write(name, samples):
    path = OUT / f"{name}.wav"
    with wave.open(str(path), "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(RATE)
        f.writeframes(b"".join(struct.pack("<h", int(max(-1.0, min(1.0, s)) * LEVEL * 32767)) for s in samples))
    print(f"{path.name}: {len(samples) / RATE:.2f} s, {len(samples) * 2 // 1024} KB")


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    write("beeps", beeps())
    write("chime", chime())
    write("gentle", gentle())
