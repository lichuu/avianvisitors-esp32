"""Noise reduction for quiet station recordings: numpy only.

Two things, both aimed at what a backyard microphone adds rather than at the
birds: a high-pass that drops rumble below where birds call, and a spectral
gate that learns each clip's steady hiss and turns that down, leaving anything
that rises above it.
"""
from __future__ import annotations

import numpy

FRAME, HOP = 1024, 256
HIGH_PASS_HZ = 800        # wind, traffic and handling noise sit below this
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
    mask = floor + (1.0 - floor) * mask

    # High-pass: a raised-cosine roll-off over the octave below the corner.
    pitch = numpy.fft.rfftfreq(FRAME, 1.0 / rate)
    ramp = numpy.clip((pitch - HIGH_PASS_HZ / 2) / (HIGH_PASS_HZ / 2), 0.0, 1.0)
    mask *= (0.5 - 0.5 * numpy.cos(numpy.pi * ramp))[None, :].astype(numpy.float32)

    frames = numpy.fft.irfft(spectrum * mask, n=FRAME, axis=1).astype(numpy.float32) * window
    out = numpy.zeros(padded.size, dtype=numpy.float32)
    weight = numpy.zeros(padded.size, dtype=numpy.float32)
    numpy.add.at(out, index, frames)
    numpy.add.at(weight, index, numpy.broadcast_to(window * window, frames.shape))
    return (out / numpy.maximum(weight, 1e-6))[FRAME:FRAME + samples.size]
