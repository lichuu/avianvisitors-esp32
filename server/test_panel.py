"""python -m unittest test_panel  (needs Pillow)"""
import unittest

from PIL import Image

import panel


class PanelTest(unittest.TestCase):
    def test_solid_inks_pack_to_controller_codes(self):
        inks = panel.palette(0.6)
        for i, code in enumerate(panel.CODES):
            img = Image.new("RGB", (panel.WIDTH, panel.HEIGHT), tuple(inks[3 * i:3 * i + 3]))
            self.assertEqual(panel.pack(img, 0.6), bytes([code << 4 | code]) * panel.FRAME_BYTES)

    def test_left_pixel_is_the_high_nibble_and_rows_run_top_down(self):
        img = Image.new("RGB", (panel.WIDTH, panel.HEIGHT), (255, 255, 255))
        img.putpixel((0, 0), (0, 0, 0))
        img.putpixel((1, 1), (0, 0, 0))
        data = panel.pack(img, 0.0)
        self.assertEqual(data[0], 0x01)
        self.assertEqual(data[panel.WIDTH // 2], 0x10)

    def test_unpack_reverses_pack(self):
        img = Image.radial_gradient("L").resize((panel.WIDTH, panel.HEIGHT)).convert("RGB")
        data = panel.pack(img, 0.6)
        self.assertEqual(len(data), panel.FRAME_BYTES)
        self.assertLessEqual({b >> 4 for b in data} | {b & 15 for b in data}, set(panel.CODES))
        preview = panel.unpack(data)
        self.assertEqual(preview.size, (panel.WIDTH, panel.HEIGHT))
        codes = bytes(panel.CODES)
        repacked = preview.tobytes().translate(codes + bytes(250))
        self.assertEqual(bytes(a << 4 | b for a, b in zip(repacked[0::2], repacked[1::2])), data)

    def test_wrong_size_is_rejected(self):
        with self.assertRaises(ValueError):
            panel.pack(Image.new("RGB", (800, 480)), 0.6)


if __name__ == "__main__":
    unittest.main()
