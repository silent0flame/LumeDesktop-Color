"""Generate the Homeward reminder. No samples, vocals or music. Python 3."""
from math import exp, pi, sin
from pathlib import Path
from struct import pack
from wave import open as wave_open

rate = 44100
audio = bytearray()
for index in range(13 * rate // 2):
    # Five short water clicks, followed by one longer, lower droplet at 5 s.
    tick = min(5, index // rate)
    t = index / rate - tick
    end = tick == 5
    phase = 2 * pi * ((480 if end else 760) * t + 4 * (1 - exp(-55 * t)))
    envelope = (1 - exp(-520 * t)) * exp(-(6 if end else 28) * t)
    sample = int(7450 * envelope * (sin(phase) + .19 * sin(2.35 * phase)))
    audio.extend(pack('<hh', sample, sample))
file = Path(__file__).resolve().parents[1] / 'assets/notifications/off-work-squidward.wav'
with wave_open(str(file), 'wb') as stream:
    stream.setparams((2, 2, rate, 0, 'NONE', 'not compressed'))
    stream.writeframes(audio)
