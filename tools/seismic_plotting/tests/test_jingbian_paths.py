from pathlib import Path
import json
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from seisplot import core


class JingbianPathTests(unittest.TestCase):
    def setUp(self):
        test_root = Path(__file__).resolve().parents[4] / 'out' / 'validation'
        test_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(prefix='jingbian-paths-', dir=test_root)
        self.root = Path(self.temp.name)
        self.workspace = self.root / 'workspace'
        (self.workspace / 'out').mkdir(parents=True)
        self.external = self.root / 'external'
        self.external.mkdir()
        self.workspace_patch = mock.patch.object(core, 'WORKSPACE', self.workspace)
        self.workspace_patch.start()
        self.env_patch = mock.patch.dict(os.environ, {'SEISWAVE_JINGBIAN_ROOT': ''})
        self.env_patch.start()

    def tearDown(self):
        self.env_patch.stop()
        self.workspace_patch.stop()
        self.temp.cleanup()

    def configure(self):
        (self.workspace / 'out' / 'jingbian_data_location.json').write_text(
            json.dumps({'jingbian_root': str(self.external)}), encoding='utf-8')

    def test_inputs_redirect_and_other_paths_stay_in_workspace(self):
        self.configure()
        path = core.resolve('out/jingbian_15Hz_2m/case/model.vts')
        self.assertEqual(path, (self.external / 'jingbian_15Hz_2m/case/model.vts').resolve())
        self.assertEqual(core.resolve('out/replots/example'), (self.workspace / 'out/replots/example').resolve())

    def test_absent_configuration_keeps_legacy_location(self):
        self.assertEqual(core.resolve('out/jingbian_30Hz_2m'), (self.workspace / 'out/jingbian_30Hz_2m').resolve())

    def test_override_precedes_local_configuration(self):
        self.configure()
        override = self.root / 'override'
        override.mkdir()
        with mock.patch.dict(os.environ, {'SEISWAVE_JINGBIAN_ROOT': str(override)}):
            self.assertEqual(core.resolve('out/jingbian_30Hz_2m'), (override / 'jingbian_30Hz_2m').resolve())

    def test_output_limits_and_input_protection(self):
        self.configure()
        root = core.setup({'output_dir': 'out/jingbian_15Hz_2m_analysis/test', 'font_family': ['DejaVu Sans']})
        self.assertEqual(root, (self.external / 'jingbian_15Hz_2m_analysis/test').resolve())
        self.assertTrue((root / 'data/config_used.json').is_file())
        with self.assertRaises(ValueError):
            core.setup({'output_dir': str(self.external / 'unrelated')})
        with self.assertRaises(ValueError):
            core.setup({'output_dir': 'out/jingbian_15Hz_2m/case'})

    def test_q_and_surface_paths_redirect_and_allow_analysis(self):
        q = self.external / 'Q'
        surface = self.external / 'surface'
        q.mkdir()
        surface.mkdir()
        (self.workspace / 'out/jingbian_data_location.json').write_text(
            json.dumps({'jingbian_root': str(self.external), 'q_root': str(q), 'surface_wave_root': str(surface)}), encoding='utf-8')
        self.assertEqual(core.resolve('out/research/qp-qs-2d/model.vts'), (q / 'qp-qs-2d/model.vts').resolve())
        self.assertEqual(core.resolve('out/surface_wave_masw/runs/a'), (surface / 'runs/a').resolve())
        output = core.setup({'output_dir': 'out/surface_wave_masw/analysis/test', 'font_family': ['DejaVu Sans']})
        self.assertEqual(output, (surface / 'analysis/test').resolve())
        with self.assertRaises(ValueError):
            core.setup({'output_dir': 'out/research/qp-qs-2d/case', 'input_dir': 'out/research/qp-qs-2d/case'})

    def test_missing_external_drive_does_not_block_unrelated_output(self):
        (self.workspace / 'out/jingbian_data_location.json').write_text(
            json.dumps({'jingbian_root': str(self.root / 'unavailable')}), encoding='utf-8')
        output = core.setup({'output_dir': 'out/replots/check', 'font_family': ['DejaVu Sans']})
        self.assertEqual(output, (self.workspace / 'out/replots/check').resolve())
        with self.assertRaises(ValueError):
            core.resolve('out/jingbian_15Hz_2m')


if __name__ == '__main__':
    unittest.main()
