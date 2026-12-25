"""Finds the sites the auto-target mod needs, by their shape.

  target_auto     (wraps) GetTargetAuto(take, skip): the nearest thing in
                  front of the camera that the target cursor takes
  target_check    the target cursor's test of one actor
  target_subject  what that test compares each actor with
  target_left     the next actor left of one, for the cursor's cycling
  target_right    and right of it

GetTargetAuto must call the test in its loop. The cursor's cycling must
call left, then right, then GetTargetAuto when both find nothing.
"""
import re
import sys

AUTO = ('83 EC 54 B9 ? ? ? ? E8 ? ? ? ? 85 C0 75 04 83 C4 54 C3 56 57 '
        '8D 4C 24 1C E8')
CYCLE = ('8B 4E 64 8B 56 60 51 52 57 E8 ? ? ? ? 83 C4 0C 85 C0 74 ? '
         '8B 4E 64 8B 56 60 51 52 50 8B F8 E8')
# offsets into GetTargetAuto and the cycling of their calls
AUTO_SUBJECT = 0x81
AUTO_CHECK = 0xa2
CYCLE_LEFT = 0x9
CYCLE_RIGHT = 0x37
CYCLE_AUTO = 0x66


def pat(text):
    """A byte pattern from hex: ? is any byte."""
    out = b''
    for tok in text.split():
        out += b'.' if tok == '?' else re.escape(bytes.fromhex(tok))
    return out


def find(image):
    """The sites, each found once and agreeing as one cursor's code."""
    auto = image.one(pat(AUTO), 'GetTargetAuto')
    cycle = image.one(pat(CYCLE), 'target cycling')
    if image.call_target(cycle + CYCLE_AUTO) != auto:
        sys.exit('autotarget: the cycling does not fall back to '
                 'GetTargetAuto')
    return {
        'wraps': {'target_auto': auto},
        'addresses': {
            'target_check': image.call_target(auto + AUTO_CHECK),
            'target_subject': image.call_target(auto + AUTO_SUBJECT),
            'target_left': image.call_target(cycle + CYCLE_LEFT),
            'target_right': image.call_target(cycle + CYCLE_RIGHT),
        },
    }
