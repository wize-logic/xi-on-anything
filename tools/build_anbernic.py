#!/usr/bin/env python3
"""Builds the game for Anbernic's 64-bit Linux handhelds.

  python3 tools/build_anbernic.py [package] [--device rg-ds-plus]
        the game as a PortMaster port: a folder for the card's roms/ports,
        and the zip that PortMaster installs
  python3 tools/build_anbernic.py host [--device rg-ds-plus]
        the program alone
  python3 tools/build_anbernic.py gfxtest
        the graphics tests, for ARM64 (tests/gfx), without the game
  python3 tools/build_anbernic.py devices
        the devices this knows

Prepare the game first (tools/build_posix.py prepare). The build runs in a
container with its own compiler (platforms/anbernic/Dockerfile), so the PC
needs Docker and nothing else. With --no-container it uses the zig and the
headers this machine has.

The program draws with OpenGL ES 3.1 (gfx_gl.c with GFX_GLES): every driver
these devices come with has it, and Vulkan 1.3 is on none of them. It is the
Linux build otherwise, with the source lists of tools/build_posix.py.

Outputs go to build/anbernic. They hold code made from the game's files, so
they are for the player's own card only.
"""
import argparse
import dataclasses
import glob
import hashlib
import os
import shutil
import subprocess
import sys
import tarfile
import urllib.request
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

OUT = os.path.join(ROOT, 'build', 'anbernic')
PLATFORM = os.path.join(ROOT, 'platforms', 'anbernic')
IMAGE = 'xi-anbernic'
PORT = 'xionanything'  # the port's folder and zip, as PortMaster names them
# glibc 2.31 is older than any of these devices' systems have
TARGET = 'aarch64-linux-gnu.2.31'
SDL = '3.4.16'
SDL_SHA = '7322236cd12090c3eb40b9728be4d49c76f66ad17d04369584d4ecad5cf77c68'
GFX = ['runtime/portable/gfx/' + f
       for f in ('gfx_gl.c', 'gfx_msl.c', 'gfx_msl_shaders.c', 'gfx_fx.c')]
GFX_FLAGS = ['-DGFX_GL', '-DGFX_GLES']
# the touch controls on the second screen, for the game's own program
SCREEN = ['platforms/anbernic/' + f
          for f in ('second_screen.c', 'touch_ui.c', 'panel_draw.c',
                    'panel_game.c')]
SCREEN_FLAGS = ['-DXI_SECOND_SCREEN', '-I', 'platforms/anbernic', '-I', 'host']


@dataclasses.dataclass(frozen=True)
class Device:
    """One handheld.

    Attributes:
        title: its name, as the maker writes it.
        cpu: the processor, as zig's -mcpu names it.
    """
    title: str
    cpu: str


DEVICES = {
    'rg-ds-plus': Device('RG DS Plus', 'cortex_a55'),
}


def run(cmd, **kw):
    line = ' '.join(cmd)
    print('>', line if len(line) < 200 else line[:200] + ' ...', flush=True)
    subprocess.run(cmd, check=True, **kw)


def in_container(argv):
    """Runs this script again in the compiler's container."""
    run(['docker', 'build', '-q', '-t', IMAGE, PLATFORM])
    os.makedirs(OUT, exist_ok=True)
    run(['docker', 'run', '--rm', '--user', f'{os.getuid()}:{os.getgid()}',
         '-v', f'{ROOT}:{ROOT}', '-w', ROOT, '-e', 'HOME=/tmp',
         '-e', 'PYTHONUNBUFFERED=1', IMAGE,
         'python3', 'tools/build_anbernic.py', '--no-container'] + argv)


def compilers(device):
    """Writes the compiler commands and points the shared builders at them.

    Returns:
        The folder of this device's objects and libraries.
    """
    work = os.path.join(OUT, device.cpu)
    tools = os.path.join(work, 'bin')
    os.makedirs(tools, exist_ok=True)
    # zig searches no system folder for another machine's build. These
    # headers (EGL, DRM, Wayland, ALSA) are the same on every machine.
    system = ('-idirafter /usr/include '
              f'-idirafter /usr/include/{os.uname().machine}-linux-gnu')
    for name, tool in (('zcc', 'cc'), ('zcxx', 'c++')):
        path = os.path.join(tools, name)
        text = (f'#!/bin/sh\nexec zig {tool} -target {TARGET} '
                f'-mcpu={device.cpu} {system} "$@"\n')
        with open(path, 'w', encoding='utf-8') as f:
            f.write(text)
        os.chmod(path, 0o755)
    cache = os.path.join(OUT, 'zig-cache')
    os.environ.update({
        'XI_CC': os.path.join(tools, 'zcc'),
        'XI_CXX': os.path.join(tools, 'zcxx'),
        'XI_AR': 'aarch64-linux-gnu-ar',
        'XI_HOST_CC': 'clang',
        'XI_TP_DIR': os.path.join(work, 'third_party'),
        'XI_DEPS': os.path.join(work, 'deps'),
        'XI_STATIC': '1',
        'PKG_CONFIG_PATH': os.path.join(work, 'deps', 'lib', 'pkgconfig'),
        'ZIG_GLOBAL_CACHE_DIR': cache,
        'ZIG_LOCAL_CACHE_DIR': cache,
    })
    return work


def sdl(work):
    """SDL3, static. It opens the device's video and audio at run time."""
    deps = os.path.join(work, 'deps')
    mark = os.path.join(deps, '.sdl-' + SDL)
    if os.path.exists(mark):
        return
    src = os.path.join(OUT, 'src')
    os.makedirs(src, exist_ok=True)
    archive = os.path.join(src, f'SDL3-{SDL}.tar.gz')
    if not os.path.exists(archive):
        url = ('https://github.com/libsdl-org/SDL/releases/download/'
               f'release-{SDL}/SDL3-{SDL}.tar.gz')
        print('>', 'get', url, flush=True)
        urllib.request.urlretrieve(url, archive + '.part')
        os.replace(archive + '.part', archive)
    with open(archive, 'rb') as f:
        if hashlib.sha256(f.read()).hexdigest() != SDL_SHA:
            os.remove(archive)
            raise SystemExit('SDL3: the download is damaged. Run it again.')
    with tarfile.open(archive) as t:
        t.extractall(src, filter='data')
    build = os.path.join(work, 'sdl-build')
    on = ('STATIC', 'KMSDRM', 'WAYLAND', 'OPENGLES', 'DEPS_SHARED', 'ALSA',
          'PULSEAUDIO', 'PIPEWIRE')
    off = ('SHARED', 'TESTS', 'EXAMPLES', 'X11', 'OPENGL', 'VULKAN', 'CAMERA',
           'GPU', 'RENDER', 'DIALOG', 'TRAY')
    run(['cmake', '-S', os.path.join(src, f'SDL3-{SDL}'), '-B', build, '-G',
         'Ninja', '-DCMAKE_BUILD_TYPE=Release',
         '-DCMAKE_SYSTEM_NAME=Linux', '-DCMAKE_SYSTEM_PROCESSOR=aarch64',
         '-DCMAKE_C_COMPILER=' + os.environ['XI_CC'],
         '-DCMAKE_CXX_COMPILER=' + os.environ['XI_CXX'],
         '-DCMAKE_AR=/usr/bin/aarch64-linux-gnu-ar',
         '-DCMAKE_RANLIB=/usr/bin/aarch64-linux-gnu-ranlib',
         '-DCMAKE_POSITION_INDEPENDENT_CODE=ON',
         '-DCMAKE_INSTALL_PREFIX=' + deps,
         '-DCMAKE_LIBRARY_PATH=/usr/lib/' + os.uname().machine + '-linux-gnu']
        + [f'-DSDL_{o}=ON' for o in on] + [f'-DSDL_{o}=OFF' for o in off])
    config = os.path.join(build, 'include-config-release', 'build_config',
                          'SDL_build_config.h')
    with open(config, encoding='utf-8') as f:
        text = f.read()
    for need in ('SDL_VIDEO_DRIVER_KMSDRM', 'SDL_VIDEO_DRIVER_WAYLAND',
                 'SDL_VIDEO_OPENGL_ES2', 'SDL_AUDIO_DRIVER_ALSA'):
        if f'#define {need} 1' not in text:
            raise SystemExit(f'SDL3 was set up without {need}')
    run(['cmake', '--build', build])
    run(['cmake', '--install', build])
    with open(mark, 'w', encoding='utf-8'):
        pass


def posix():
    """tools/build_posix.py's module, set up for this compiler."""
    # pylint: disable=import-outside-toplevel
    import build
    import build_posix
    folder = os.path.join(OUT, 'generated')
    os.makedirs(folder, exist_ok=True)
    # our own build.h, found before generated/build.h: another port's may
    # be there
    build.BUILD_H = os.path.join(folder, 'build.h')
    build_posix.CFLAGS[:0] = ['-I', os.path.relpath(folder, ROOT)]
    return build_posix


def host(device, work):
    """The program. Returns its path."""
    sdl(work)
    p = posix()
    p.translate()
    run([sys.executable, 'recomp/recomp.py', '--meta', p.build.FFXI_META,
         '--image', p.GEN_FFXI_IMAGE, '--retail', p.build.FFXI_RETAIL,
         '--module', 'ffxi', '--out', 'generated/ffxi', '--all'], cwd=ROOT)
    rel = os.path.relpath(work, ROOT)
    sdl_flags, sdl_libs = p.sdl()
    tls_flags, tls_libs = p.tls()
    addon_flags, addon_libs = p.addons()
    objs = []
    for part in ('all', 'ffxi'):
        objs += p.compile_stale(p.generated(part), f'{rel}/obj/{part}',
                                ['-I', 'generated/' + part] + p.GEN_CFLAGS)
    sources = [s for s in p.HOST_SOURCES if s not in p.GFX_SOURCES]
    sources += GFX + SCREEN + ['runtime/portable/gfx/gfx_queue.c']
    objs += p.compile_stale(
        p.PORTABLE + sources + p.ADDON_SOURCES + p.SAMPLER_SOURCES,
        f'{rel}/obj/host',
        sdl_flags + tls_flags + addon_flags + GFX_FLAGS + SCREEN_FLAGS +
        ['-DGFX_QUEUE', '-DXI_SAMPLER_POSIX'])
    out = os.path.join(work, 'xi-on-anything')
    p.run(p.CXX + ['-pie', '-o', out] + objs + ['-Wl,--start-group'] +
          sdl_libs + tls_libs + addon_libs +
          ['-Wl,--end-group', '-lm', '-lpthread', '-lrt', '-ldl', '-rdynamic'])
    print(f'built {os.path.relpath(out, ROOT)} for the {device.title}')
    return out


def gfxtest(work):
    """tests/gfx for ARM64: the back end, then Direct3D 8 on it."""
    sdl(work)
    p = posix()
    rel = os.path.relpath(work, ROOT)
    flags, libs = p.sdl()
    d3d = [f'runtime/portable/winapi/{f}.c' for f in ('user32', 'input',
                                                      'd3d8')]
    if not os.path.exists(p.build.BUILD_H):
        p.build.write_build_h()
    for name, sources in (
            ('gfx_test', ['runtime/portable/plat_posix.c']),
            ('d3d8_test', p.PORTABLE + d3d)):
        objs = p.compile_stale(sources + GFX + [f'tests/gfx/{name}.c'],
                               f'{rel}/obj/{name}', flags + GFX_FLAGS)
        p.run(p.CC + ['-pie', '-o', f'{rel}/{name}'] + objs + libs +
              ['-lm', '-lpthread', '-ldl'])
        print(f'built {rel}/{name}')


def licenses(folder):
    """The licenses of what is linked in, as LICENSE.<component>.txt."""
    os.makedirs(folder)
    sources = {'xi-on-anything': os.path.join(ROOT, 'LICENSE'),
               'sdl3': os.path.join(OUT, 'src', f'SDL3-{SDL}', 'LICENSE.txt')}
    for name in ('mbedtls', 'luajit', 'imgui', 'luasocket', 'lfs'):
        found = [f for pattern in ('LICENSE*', 'COPYRIGHT*')
                 for f in glob.glob(os.path.join(ROOT, 'third_party', name,
                                                 pattern))]
        if not found:
            raise SystemExit(f'third_party/{name}: no license file')
        sources[name] = found[0]
    for name, path in sources.items():
        shutil.copyfile(path, os.path.join(folder, f'LICENSE.{name}.txt'))


def package(name, program):
    """The PortMaster port: a folder, and the zip PortMaster installs."""
    top = os.path.join(OUT, name)
    shutil.rmtree(top, ignore_errors=True)
    port = os.path.join(top, PORT)
    os.makedirs(os.path.join(port, 'gamedata'))
    for f in os.listdir(os.path.join(PLATFORM, 'port')):
        shutil.copyfile(os.path.join(PLATFORM, 'port', f),
                        os.path.join(top if f.endswith('.sh') else port, f))
    shutil.copyfile(os.path.join(ROOT, 'docs', 'platforms', 'anbernic.md'),
                    os.path.join(port, 'README.md'))
    shutil.copyfile(os.path.join(ROOT, 'assets', 'ffxi.reg'),
                    os.path.join(port, 'ffxi.reg'))
    with open(os.path.join(port, 'gamedata', 'put the game here.txt'), 'w',
              encoding='utf-8') as f:
        f.write('Copy your FINAL FANTASY XI folder into this folder.\n')
    licenses(os.path.join(port, 'licenses'))
    binary = os.path.join(port, PORT + '.aarch64')
    run(['aarch64-linux-gnu-strip', '--strip-debug', '-o', binary, program])
    os.chmod(binary, 0o755)
    archive = os.path.join(top, PORT + '.zip')
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as z:
        for folder, _, files in os.walk(top):
            for f in sorted(files):
                path = os.path.join(folder, f)
                if path != archive:
                    z.write(path, os.path.relpath(path, top))
    print(f'packed {os.path.relpath(archive, ROOT)} '
          f'({os.path.getsize(binary) / 1e6:.0f} MB program)')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n',
                                                           maxsplit=1)[0])
    ap.add_argument('target', nargs='?', default='package',
                    choices=['package', 'host', 'gfxtest', 'devices'])
    ap.add_argument('--device', choices=sorted(DEVICES), default='rg-ds-plus')
    ap.add_argument('--jobs', type=int, default=0,
                    help='files compiled at once (default: one a core; each '
                    'can take 1 GB of memory)')
    ap.add_argument('--no-container', action='store_true',
                    help="use this machine's zig and headers")
    a = ap.parse_args()
    if a.target == 'devices':
        for name, d in DEVICES.items():
            print(f'{name:12} {d.title}')
        return
    if not a.no_container:
        in_container([a.target, '--device', a.device, '--jobs', str(a.jobs)])
        return
    os.chdir(ROOT)
    if a.jobs:
        os.environ['XI_JOBS'] = str(a.jobs)
    device = DEVICES[a.device]
    work = compilers(device)
    if a.target == 'gfxtest':
        gfxtest(work)
        return
    program = host(device, work)
    if a.target == 'package':
        package(a.device, program)


if __name__ == '__main__':
    main()
