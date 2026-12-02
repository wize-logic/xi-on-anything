"""Check Wii and desktop build routing without running any compiler."""

import importlib
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))


class RoutingTest(unittest.TestCase):
    """Run each route with a fresh module cache."""

    def run_probe(self, name):
        env = {key: value for key, value in os.environ.items()
               if not key.startswith(('XI_', 'DEVKIT'))}
        result = subprocess.run(
            [sys.executable, '-B', __file__, f'RoutingProbe.{name}'],
            cwd=ROOT, env=env, capture_output=True, text=True, check=False,
            timeout=5)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_wii_translation_then_dependencies(self):
        self.run_probe('test_wii')

    def test_ordinary_host_dependencies(self):
        self.run_probe('test_host')


class RoutingProbe(unittest.TestCase):
    """Exercise the build functions in the child interpreter."""

    def check_dependencies(self, tp, scratch, tools, output, flags):
        cc, cxx, ar = tools
        self.assertEqual((tp.CC, tp.CXX, tp.AR), ([cc], [cxx], [ar]))
        self.assertEqual(Path(tp.OUT), output)
        source = scratch / 'third_party' / 'testdep'
        obj = output / 'testdep'
        archive = output / 'testdep.a'
        manifest = {'groups': [{'sources': ['one.c', 'two.cpp'], 'flags': [],
                                'include': [], 'idirafter': []}]}
        result = subprocess.CompletedProcess([], 0)
        with (mock.patch.object(tp, 'ROOT', str(scratch)),
              mock.patch.object(tp, 'manifest', return_value=manifest),
              mock.patch.object(tp.subprocess, 'run', return_value=result)
              as run):
            self.assertEqual(tp.build('testdep'), str(archive))
        pie = ['-fPIE'] if sys.platform.startswith('linux') else []
        common = pie + ['-O2', '-DNDEBUG', '-w'] + flags
        self.assertCountEqual(
            run.call_args_list[:-1],
            [mock.call([tool] + common + [
                '-c', str(source / name), '-o', str(obj / ('0_' + name + '.o'))
            ], capture_output=True, text=True)
             for tool, name in ((cc, 'one.c'), (cxx, 'two.cpp'))])
        self.assertEqual(run.call_args, mock.call(
            [ar, 'rcs', str(archive), str(obj / '0_one.c.o'),
             str(obj / '0_two.cpp.o')], check=True))

    def test_wii(self):
        build = importlib.import_module('build')

        with tempfile.TemporaryDirectory() as tmp:
            scratch = Path(tmp).resolve()
            dkp = scratch / 'devkitpro'
            bin_dir = dkp / 'devkitPPC/bin'
            ogc_archive = dkp / 'libogc/lib/wii/libogc.a'
            exe = '.exe' if sys.platform == 'win32' else ''
            tools = [(bin_dir / ('powerpc-eabi-' + name + exe)).as_posix()
                     for name in ('gcc', 'g++', 'ar')]
            bin_dir.mkdir(parents=True)
            Path(tools[0]).touch()
            ogc_archive.parent.mkdir(parents=True)
            ogc_archive.touch()
            os.environ['DEVKITPRO'] = str(dkp)
            os.environ['XI_WII_BUILD_DIR'] = str(scratch / 'out')
            build_wii = importlib.import_module('build_wii')

            meta = str(scratch / 'meta.json')
            with (mock.patch.object(build, 'BUILD', {}),
                  mock.patch.object(build, 'FFXI_META', meta),
                  mock.patch.object(build, 'write_build_h') as header,
                  mock.patch.object(build, 'recomp') as recomp,
                  mock.patch.object(subprocess, 'check_call') as recompile):
                build_wii.translate()
            header.assert_called_once_with()
            recomp.assert_called_once_with('generated/wii-all', ['--all'])
            self.assertEqual(os.environ['XI_TRANSLATE_WII'], '1')
            recompile.assert_called_once_with([
                sys.executable, 'recomp/recomp.py', '--meta', meta,
                '--image', build.FFXI_IMAGE, '--retail', build.FFXI_RETAIL,
                '--module', 'ffxi', '--out', 'generated/wii-ffxi', '--all',
            ], cwd=build.ROOT, env=None)
            self.assertNotIn('thirdparty', sys.modules)
            self.assertNotIn('build_posix', sys.modules)

            _, tp = build_wii.desktop_tools()
            flags = [
                '-DGEKKO', '-mrvl', '-mcpu=750', '-meabi', '-mhard-float',
                '-O2', '-ffunction-sections',
                '-I' + (dkp / 'libogc/include').as_posix(),
                '-I' + (ROOT / 'platforms/wii').as_posix(),
                '-DTF_PSA_CRYPTO_USER_CONFIG_FILE=<mbedtls_config.h>',
                '-DMBEDTLS_USER_CONFIG_FILE=<mbedtls_config.h>',
            ]
            if sys.platform == 'darwin':
                flags.insert(0, '-mmacosx-version-min=12.0')
            self.check_dependencies(
                tp, scratch, tools, scratch / 'out/third_party', flags)

    def test_host(self):
        with tempfile.TemporaryDirectory() as tmp:
            scratch = Path(tmp).resolve()
            output = scratch / 'host-deps'
            os.environ['XI_TP_DIR'] = str(output)
            os.environ['XI_TP_CFLAGS'] = '-DHOST_FIXTURE'
            build_posix = importlib.import_module('build_posix')

            tp = build_posix.thirdparty
            self.assertEqual((build_posix.CC, build_posix.CXX),
                             (['clang'], ['clang++']))
            flags = []
            if sys.platform == 'darwin':
                flags += ['-mmacosx-version-min=12.0']
            self.check_dependencies(tp, scratch, ('clang', 'clang++', 'ar'),
                                    output, flags + ['-DHOST_FIXTURE'])


if __name__ == '__main__':
    unittest.main(defaultTest='RoutingTest')
