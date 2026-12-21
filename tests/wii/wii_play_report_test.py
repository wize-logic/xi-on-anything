"""Tests tools/wii_play_report.py on a short made-up game log.

  python3 tests/wii/wii_play_report_test.py
"""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
import wii_play_report  # pylint: disable=wrong-import-position

LOG = """\
[beat] 5s: 0 frames (+0); swap: 0 faults read in 0 ms, slow 0 ms (longest 0)
[zone-time] visit=1 zone=231 receipt_ms=10000
[beat] 10s: 20 frames (+20); swap: 1 faults read in 5 ms, slow 9 ms (longest 9)
[zone-time] visit=1 zone=231 frame=30 first_zonegx_ms=4000
[heap] zone-in: data 20.00 used 8.00 free 6.50 largest; elem 0.30 used
[zone-fps] visit=1 zone=231 frames=60 us=2000000 max_us=90000 over50ms=2 chars=0
[zone-fps] visit=1 zone=231 frames=30 us=2000000 max_us=400000 over50ms=9 chars=0
[beat] 15s: 120 frames (+100); swap: 1 faults read in 5 ms, slow 9 ms (longest 9)
[beat] 20s: 121 frames (+1); swap: 400 faults read in 3000 ms, slow 4200 ms (longest 40)
[zone-out] zone=231 receipt_ms=30000
[ps2] the Data heap had no room for 7.36 MB: taken from the Elem heap (1 to the Elem heap, 0 found no room)
[zone-time] visit=2 zone=230 receipt_ms=31000
[zone-time] visit=2 zone=230 frame=300 first_zonegx_ms=5500
[zone-fps] visit=2 zone=230 frames=60 us=2000000 max_us=40000 over50ms=0 chars=0
[beat] 40s: 300 frames (+150); swap: 0 faults read in 0 ms, slow 0 ms (longest 0)
done: exit 0
"""


class PlayReportTest(unittest.TestCase):
    """The report's zones, problems and ending."""

    def setUp(self):
        self.session = wii_play_report.Session().read(LOG.splitlines(True))
        self.text = '\n'.join(wii_play_report.report('log', self.session))

    def test_visits(self):
        visits = self.session.visits
        self.assertEqual(len(visits), 2)
        first, second = visits[0], visits[1]
        self.assertEqual((first['zone'], first['load_ms']), (231, 4000))
        self.assertEqual(first['heap'], (20.0, 8.0, 6.5))
        self.assertAlmostEqual(first['low'], 15.0)
        # From the zone-out at 30.0 s to terrain 5.5 s after the zone-in.
        self.assertEqual((second['zone'], second['load_ms']), (230, 6500))

    def test_problems(self):
        self.assertIn("231 (Northern San d'Oria): frame rate fell to 15.0",
                      self.text)
        self.assertIn('1 stalls of 5 s', self.text)
        self.assertIn('0:20 (1 frame, swap 4.2 s)', self.text)
        self.assertIn('1 Data blocks went to the Elem heap (largest 7.36 MB)',
                      self.text)
        self.assertNotIn('stuck waiting', self.text)

    def test_ending(self):
        self.assertIn('End: the game exited (code 0).', self.text)

    def test_hang(self):
        lines = LOG.replace('done: exit 0\n', '').splitlines(True)
        lines += ["[ps2] the game's error 0x7d2 (1 so far, 1 of them 0x7d2)\n",
                  '[ps2] the cache found nothing to free (1000 times)\n']
        text = '\n'.join(wii_play_report.report(
            'log', wii_play_report.Session().read(lines)))
        self.assertIn('nothing to free 1,000 times', text)
        self.assertIn('the log stops while the game waits for memory', text)


if __name__ == '__main__':
    unittest.main()
