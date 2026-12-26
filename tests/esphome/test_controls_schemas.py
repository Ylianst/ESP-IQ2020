"""Validate actual external-component schemas with the pinned ESPHome install."""
import importlib
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'components'))
from esphome import config_validation as cv
from esphome.core import CORE


DATAPOINT_LIMITS = {'number': 12, 'switch': 11, 'select': 5, 'fan': 2, 'text': 1, 'button': 3}


class ControlsSchemaTests(unittest.TestCase):
    def schema(self, platform):
        CORE.reset()
        return importlib.import_module('iq2020.' + platform).CONFIG_SCHEMA

    def config(self, platform, value):
        result = {'name': 'Test', 'datapoint': value}
        if platform == 'fan':
            result['speeds'] = 2
        if platform == 'text':
            result['mode'] = 'text'
        return result

    def test_supported_datapoint_boundaries(self):
        for platform, maximum in DATAPOINT_LIMITS.items():
            for value in [0, maximum]:
                with self.subTest(platform=platform, value=value):
                    self.schema(platform)(self.config(platform, value))

    def test_invalid_datapoints_fail_at_the_field(self):
        for platform, maximum in DATAPOINT_LIMITS.items():
            for value in [-1, maximum + 1, 999]:
                with self.subTest(platform=platform, value=value):
                    with self.assertRaisesRegex(cv.Invalid, 'datapoint'):
                        self.schema(platform)(self.config(platform, value))

    def test_number_maximum_accepts_native_ranges_and_custom_caps(self):
        for datapoint, limit in enumerate((100, 5, 5, 5, 11, 10, 7, 5, 5, 5, 5, 360, 360)):
            for maximum in (0, 120 if datapoint in (11, 12) else 3, limit):
                with self.subTest(datapoint=datapoint, maximum=maximum):
                    config = self.schema('number')(dict(self.config('number', datapoint), maximum=maximum))
                    self.assertEqual(config['maximum'], maximum)
            with self.subTest(datapoint=datapoint), self.assertRaisesRegex(cv.Invalid, 'maximum'):
                self.schema('number')(dict(self.config('number', datapoint), maximum=limit + 1))

    def test_number_maximum_rejects_invalid_caps(self):
        for datapoint, maximum in [(5, -1), (5, 4.5), (5, True), (11, 45), (12, 359)]:
            with self.subTest(datapoint=datapoint, maximum=maximum):
                with self.assertRaisesRegex(cv.Invalid, 'maximum'):
                    self.schema('number')(dict(self.config('number', datapoint), maximum=maximum))

    def test_fan_speed_counts(self):
        for value in [0, 3, 999]:
            with self.assertRaisesRegex(cv.Invalid, 'speeds'):
                self.schema('fan')({'name': 'Test', 'datapoint': 0, 'speeds': value})
        for value in [1, 2]:
            self.schema('fan')({'name': 'Test', 'datapoint': 0, 'speeds': value})

    def test_text_sensor_can_omit_version(self):
        config = self.schema('text_sensor')({'rtc_datetime': {'name': 'Clock'}})
        self.assertNotIn('versionstr', config)

if __name__ == '__main__':
    unittest.main()
