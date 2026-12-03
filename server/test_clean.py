"""python -m unittest test_clean  (needs numpy)"""
import unittest

import numpy

import clean

RATE = 48000


def level(samples):
    return 20 * numpy.log10(float(numpy.sqrt(numpy.mean(numpy.square(samples)))) + 1e-12)


class CleanTest(unittest.TestCase):
    def setUp(self):
        rng = numpy.random.default_rng(1)
        t = numpy.arange(RATE * 3) / RATE
        self.hiss = (rng.standard_normal(t.size) * 0.02).astype(numpy.float32)
        self.call = numpy.zeros(t.size, dtype=numpy.float32)
        burst = slice(RATE, RATE + RATE // 2)                       # a half-second whistle at 4 kHz
        self.call[burst] = 0.5 * numpy.sin(2 * numpy.pi * 4000 * t[burst])
        self.rumble = (0.2 * numpy.sin(2 * numpy.pi * 120 * t)).astype(numpy.float32)
        self.burst, self.quiet = burst, slice(0, RATE // 2)

    def test_hiss_drops_and_the_call_stays(self):
        mixed = self.hiss + self.call
        for strength, least in (("gentle", 6), ("medium", 10), ("strong", 15)):
            out = clean.denoise(mixed, RATE, strength)
            self.assertEqual(out.shape, mixed.shape)
            self.assertGreater(level(mixed[self.quiet]) - level(out[self.quiet]), least, strength)
            self.assertLess(abs(level(mixed[self.burst]) - level(out[self.burst])), 1.0, strength)

    def test_stronger_removes_more(self):
        mixed = self.hiss + self.call
        left = [level(clean.denoise(mixed, RATE, s)[self.quiet]) for s in ("gentle", "medium", "strong")]
        self.assertEqual(left, sorted(left, reverse=True))

    def test_rumble_is_removed(self):
        out = clean.denoise(self.rumble + self.call, RATE, "gentle")
        self.assertGreater(level(self.rumble[self.quiet]) - level(out[self.quiet]), 25)

    def test_short_clips_pass_through(self):
        tiny = self.hiss[:1000]
        self.assertTrue(numpy.array_equal(clean.denoise(tiny, RATE), tiny))


if __name__ == "__main__":
    unittest.main()
