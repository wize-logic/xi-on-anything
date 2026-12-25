"""tools/wii_play_profile.py on a made-up log."""
import os
import sys
import unittest

sys.path.insert(
    0, os.path.join(os.path.dirname(__file__), '..', '..', 'tools'))
import wii_play_profile as pp  # pylint: disable=wrong-import-position

LOG = """[pc] play profile: 100 samples a second; thread a 80500000, the game's
[beat] 5s: 100 frames (+100); mmu
[zone-fps] visit=1 zone=230 frames=50 us=1 max_us=1 over50ms=0 chars=1
[pc] a001000002000 a001001002000 b800010001000
[beat] 10s: 150 frames (+50); mmu
[pc] a001000002000
[pc] a002000001000
[beat] 15s: 150 frames (+0); mmu
"""


class Fixed(pp.Names):
    """Three functions without an ELF."""

    def __init__(self):  # pylint: disable=super-init-not-called
        self.at = [0x80004000, 0x80008000, 0x7F000000]
        self.at, self.name = zip(
            *sorted(zip(self.at, ['draw', 'walk', 'rare'])))


class PlayProfile(unittest.TestCase):
    """The windows, the addresses and the milliseconds."""

    def test_addresses(self):
        self.assertEqual(pp.address(0x001000), 0x80004000)
        self.assertEqual(pp.address(0x800010), 0x7F000040)

    def test_windows(self):
        wins, hz = pp.windows(LOG.splitlines())
        self.assertEqual(hz, 100)
        self.assertEqual([(w['t'], w['frames'], w['zone'], len(w['pc']))
                          for w in wins], [(5, 100, 0, 3), (10, 50, 230, 2)])

    def test_milliseconds(self):
        wins, hz = pp.windows(LOG.splitlines())
        ms = pp.table(wins, hz, Fixed())
        self.assertAlmostEqual(ms['draw'], 3 * 10 / 150)
        self.assertAlmostEqual(ms['walk'], 10 / 150)
        self.assertAlmostEqual(ms['rare'], 10 / 150)
        self.assertIn('draw', '\n'.join(pp.report(wins, hz, Fixed(), 5)))
        self.assertEqual(pp.callers(wins, hz, Fixed(), 'walk'),
                         ['   0.07  draw'])


if __name__ == '__main__':
    unittest.main()
