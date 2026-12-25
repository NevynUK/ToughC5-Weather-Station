#!/usr/bin/env python3
#
#   test_scenario.py -- unit tests of the scenario generator.
#
#       python3 Tests/Runner/test_scenario.py
#
import unittest

import scenario


class ScenarioTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.fast = scenario.make(seed=1, speed_up=60)

    def test_same_seed_same_scenario(self):
        self.assertEqual(self.fast, scenario.make(seed=1, speed_up=60))
        self.assertNotEqual(self.fast.wind, scenario.make(seed=2, speed_up=60).wind)

    def test_csv_is_unchanged(self):
        for made, original in zip(self.fast.readings, scenario.load_readings(), strict=True):
            self.assertEqual((made.timestamp, made.temperature, made.humidity, made.pressure, made.light),
                             (original.timestamp, original.temperature, original.humidity, original.pressure, original.light))

    def test_wind_is_in_range(self):
        for speed in self.fast.wind:
            self.assertTrue(speed == 0 or scenario.CUPS_START_KMH <= speed <= scenario.MAX_WIND_KMH)

    def test_there_are_gusts_and_calms(self):
        for seed in range(1, 6):
            made = scenario.make(seed=seed, speed_up=10)
            self.assertGreater(len(made.gusts), 5)
            self.assertIn(0, made.wind)
            self.assertGreater(made.gust(), 1.5 * sum(made.wind) / made.duration)

    def test_rain_is_kept_when_faster(self):
        slow = scenario.make(seed=1, speed_up=1)
        self.assertGreater(len(slow.tips), 0)
        self.assertEqual(len(slow.tips), len(self.fast.tips))
        for made in (slow, self.fast):
            gaps = [later - earlier for earlier, later in zip(made.tips, made.tips[1:])]
            self.assertGreaterEqual(min(gaps), scenario.MIN_TIP_INTERVAL - 1e-6)
            self.assertLess(made.tips[-1], made.duration)

    def test_expected_values(self):
        made = scenario.Scenario(0, 1, [], [24.0] * 10 + [48.0] * 3 + [0.0] * 7, [1.0, 2.0, 5.0], [])
        self.assertAlmostEqual(made.pulses(), 160)
        self.assertAlmostEqual(made.pulses(10, 13), 60)
        self.assertAlmostEqual(made.gust(), 48)
        self.assertEqual(made.tips_between(1, 5), 2)

    def test_vane_voltages_can_be_told_apart(self):
        volts = sorted(scenario.vane_volts(position) for position in range(16))
        self.assertGreater(min(high - low for low, high in zip(volts, volts[1:])), 0.025)


if __name__ == '__main__':
    unittest.main()
