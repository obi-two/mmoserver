#!/usr/bin/env python3
"""Tests for stressbot's walk map, on scenery files written here.

    python3 -I tools/stressbot/test_walkmap.py
"""

import math
import os
import random
import sys
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "client"))
import scenery  # noqa: E402
import stressbot  # noqa: E402


def wall(length, height=4.0, thickness=0.4):
    """A wall's triangles: a box along x, centred on its origin."""
    hx, hz = length / 2, thickness / 2
    return scenery.box_triangles((hx, height, hz), (-hx, 0.0, -hz))


class Flat:
    def height(self, x, z):
        return 5.0


def write_scenery(folder, shapes, objects):
    path = os.path.join(folder, "scenery_tatooine.txt")
    scenery.write(path, "tatooine", shapes, objects)
    return path


def crosses(walkmap, points, start):
    """Whether the walk from start through points enters a wall cell."""
    x, z = start
    for px, pz in points:
        steps = int(math.hypot(px - x, pz - z) / 0.1) + 1
        for k in range(1, steps + 1):
            t = k / steps
            c = walkmap.cell_of(x + (px - x) * t, z + (pz - z) * t)
            if c is not None and walkmap.blocked[c]:
                # The thin clearance cells next to a corner may be grazed;
                # the wall itself (two cells in) must not be.
                return True
        x, z = px, pz
    return False


class WalkMapTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def test_goes_round_a_wall(self):
        # A 30 m wall 10 m north of the spawn (z grows north), on the ground.
        path = write_scenery(self.tmp.name, [wall(30)], [(1, 0, (0.0, 5.0, 10.0), (0.0, 0.0, 0.0, 1.0), "w.iff")])
        m = stressbot.WalkMap(path, (0.0, 5.0, 0.0), 40, Flat())
        self.assertGreater(m.walls, 0)
        self.assertTrue(m.blocked[m.cell_of(0.0, 10.0)])
        self.assertFalse(m.blocked[m.cell_of(0.0, 0.0)])
        goal = m.cell_of(0.0, 20.0)
        points = m.path(0.0, 0.0, goal)
        self.assertTrue(points)
        self.assertFalse(crosses(m, points, (0.0, 0.0)))
        # Round the end of the wall, at least 15 m out.
        self.assertTrue(any(abs(x) >= 15.0 for x, _ in points))
        self.assertLess(len(points), 10)  # corners only

    def test_rotation(self):
        # The same wall turned 90 degrees about y runs north-south.
        half = math.sqrt(0.5)
        path = write_scenery(self.tmp.name, [wall(30)], [(1, 0, (10.0, 5.0, 0.0), (0.0, half, 0.0, half), "w.iff")])
        m = stressbot.WalkMap(path, (0.0, 5.0, 0.0), 40, Flat())
        self.assertTrue(m.blocked[m.cell_of(10.0, 12.0)])
        self.assertFalse(m.blocked[m.cell_of(14.0, 10.0)])

    def test_ignores_high_and_low_and_flat(self):
        shapes = [
            wall(30, height=0.2),  # a kerb: stepped over
            [tuple((x, y + 3.0, z) for x, y, z in t) for t in wall(30)],  # an arch's top: walked under
            scenery.box_triangles((15, 0.1, 15), (-15, 0.0, -15)),  # a floor: its sides are 0.1 m high
        ]
        objects = [(1, 0, (0.0, 5.0, 10.0), (0, 0, 0, 1), "a"),
                   (2, 1, (0.0, 5.0, -10.0), (0, 0, 0, 1), "b"),
                   (3, 2, (0.0, 5.0, 30.0), (0, 0, 0, 1), "c")]
        path = write_scenery(self.tmp.name, shapes, objects)
        m = stressbot.WalkMap(path, (0.0, 5.0, 0.0), 40, Flat())
        self.assertEqual(m.walls, 0)

    def test_walled_in_spawn_and_targets(self):
        # A 10 m square pen round the spawn: nothing outside is reachable.
        shapes = [wall(10)]
        half = math.sqrt(0.5)
        objects = [(1, 0, (0.0, 5.0, 5.0), (0, 0, 0, 1), "n"), (2, 0, (0.0, 5.0, -5.0), (0, 0, 0, 1), "s"),
                   (3, 0, (5.0, 5.0, 0.0), (0, half, 0, half), "e"), (4, 0, (-5.0, 5.0, 0.0), (0, half, 0, half), "w")]
        path = write_scenery(self.tmp.name, shapes, objects)
        m = stressbot.WalkMap(path, (0.0, 5.0, 0.0), 30, Flat())
        rng = random.Random(1)
        for _ in range(50):
            x, z = m.centre(m.random_target(rng, (0.0, 5.0, 0.0), 30))
            self.assertLess(max(abs(x), abs(z)), 5.0)
        self.assertEqual(m.path(0.0, 0.0, m.cell_of(20.0, 20.0)), [])

    def test_speed(self):
        # A town's worth of walls: 200 random 10 m walls within 100 m.
        rng = random.Random(2)
        objects = []
        for k in range(200):
            a = rng.uniform(0, math.pi)
            objects.append((k, 0, (rng.uniform(-100, 100), 5.0, rng.uniform(-100, 100)),
                            (0.0, math.sin(a / 2), 0.0, math.cos(a / 2)), "w"))
        path = write_scenery(self.tmp.name, [wall(10)], objects)
        started = time.monotonic()
        m = stressbot.WalkMap(path, (0.0, 5.0, 0.0), 100, Flat())
        built = time.monotonic() - started
        started = time.monotonic()
        for _ in range(20):
            m.path(0.0, 0.0, m.random_target(rng, (0.0, 5.0, 0.0), 100))
        per_path = (time.monotonic() - started) / 20
        print("\nbuilt in %.2f s, %.0f ms a path" % (built, per_path * 1000))
        self.assertLess(built, 20)
        self.assertLess(per_path, 1.0)


if __name__ == "__main__":
    unittest.main()
