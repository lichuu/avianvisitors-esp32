"""Noise reduction for quiet station recordings: numpy only.

Aimed at what a backyard microphone adds rather than at the birds: a spectral
gate that learns each clip's steady noise at every pitch and turns that down,
leaving anything that rises above it; and a band limit that drops rumble below
where birds call and hash above it.

What is left of the noise is levelled across pitch. Rumble is far louder than
hiss, so turning both down by the same amount leaves a band of it just above
the high-pass, and that is heard as a drone.
"""
from __future__ import annotations

import numpy

FRAME, HOP = 1024, 256
HIGH_PASS_HZ = 800        # wind, traffic and handling noise sit below this
LOW_PASS_HZ = 12000       # nothing a bird sings is up here; a lot of hiss is
# strength: (how far above the hiss a sound must be to pass untouched, how much hiss is left)
STRENGTHS = {
    "gentle": (1.6, 0.30),
    "medium": (2.2, 0.15),
    "strong": (3.0, 0.06),
}


def _smooth(mask, time, pitch):
    """A moving average over the mask, so lone bins don't flicker on and off
    (that flicker is the watery sound over-eager noise reduction makes)."""
    for axis, width in ((0, time), (1, pitch)):
        kernel = numpy.ones(width, dtype=mask.dtype) / width
        mask = numpy.apply_along_axis(lambda row: numpy.convolve(row, kernel, mode="same"), axis, mask)
    return mask


def denoise(samples, rate, strength="medium"):
    """samples: float array, mono. Returns the cleaned samples, same length."""
    threshold, floor = STRENGTHS[strength]
    samples = numpy.asarray(samples, dtype=numpy.float32)
    if samples.size < FRAME * 4:
        return samples
    window = numpy.hanning(FRAME + 1)[:-1].astype(numpy.float32)
    padded = numpy.pad(samples, (FRAME, FRAME))
    count = 1 + (padded.size - FRAME) // HOP
    index = numpy.arange(FRAME)[None, :] + HOP * numpy.arange(count)[:, None]
    spectrum = numpy.fft.rfft(padded[index] * window, axis=1)
    level = numpy.abs(spectrum)

    # The hiss at each pitch: the level it sits at in the clip's quieter moments.
    hiss = numpy.percentile(level, 25, axis=0, keepdims=True) + 1e-12
    over = level / (hiss * threshold)
    mask = numpy.clip((over - 1.0) / 1.0, 0.0, 1.0)          # 0 at the threshold, 1 at twice it
    mask = _smooth(mask.astype(numpy.float32), 5, 3)
    # Level what is left: where the noise is louder than the clip's ordinary
    # hiss (the rumble's skirt, a hum), leave proportionally less of it.
    pitch = numpy.fft.rfftfreq(FRAME, 1.0 / rate)
    ordinary = numpy.percentile(hiss[0, (pitch >= 1500) & (pitch <= 9000)], 25)
    floors = floor * numpy.clip(ordinary / hiss, 0.03, 1.0)
    mask = (floors + (1.0 - floors) * mask).astype(numpy.float32)
    # Rumble gusts, so some of it clears the gate. Where a pitch is noisier than
    # the ordinary hiss, turn everything there down by half that excess (in dB):
    # a call in a noisy band gives up a little so the band stops droning.
    mask *= numpy.clip(ordinary / hiss, 0.06, 1.0) ** 0.5

    # Band limit: raised-cosine roll-offs, an octave below the low corner and 1 kHz above the high one.
    rise = numpy.clip((pitch - HIGH_PASS_HZ / 2) / (HIGH_PASS_HZ / 2), 0.0, 1.0)
    fall = numpy.clip((LOW_PASS_HZ + 1000 - pitch) / 1000, 0.0, 1.0)
    mask *= ((0.5 - 0.5 * numpy.cos(numpy.pi * rise)) * (0.5 - 0.5 * numpy.cos(numpy.pi * fall)))[None, :].astype(numpy.float32)

    frames = numpy.fft.irfft(spectrum * mask, n=FRAME, axis=1).astype(numpy.float32) * window
    out = numpy.zeros(padded.size, dtype=numpy.float32)
    weight = numpy.zeros(padded.size, dtype=numpy.float32)
    numpy.add.at(out, index, frames)
    numpy.add.at(weight, index, numpy.broadcast_to(window * window, frames.shape))
    return (out / numpy.maximum(weight, 1e-6))[FRAME:FRAME + samples.size]
