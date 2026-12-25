#!/usr/bin/env python3
"""Builds the editor for the web with Emscripten.

    python web/build.py                 the editor, into web/dist
    python web/build.py --tools         fuicheck and fmtcheck, to run with node
    python web/build.py --compile-only  stop after compiling

em++ is found through EMSDK or PATH. Set EMXX to use a specific em++.py.
"""
import argparse
import concurrent.futures
import glob
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))).replace('\\', '/')
WEB = ROOT + '/web'


def compiler():
    explicit = os.environ.get('EMXX')
    if explicit:
        return [sys.executable, explicit] if explicit.endswith('.py') else [explicit]
    emsdk = os.environ.get('EMSDK')
    if emsdk and os.path.exists(emsdk + '/upstream/emscripten/em++.py'):
        return [sys.executable, emsdk + '/upstream/emscripten/em++.py']
    found = shutil.which('em++')
    if not found:
        sys.exit('em++ was not found. Install Emscripten and run its emsdk_env script first.')
    return [found]


def newest_header():
    names = [f for d in ('src', 'res', 'third_party', 'web/shim') for f in glob.glob(ROOT + '/' + d + '/**/*.h', recursive=True)]
    return max(os.path.getmtime(f) for f in names)


def compile_all(sources, flags, out, jobs):
    os.makedirs(out, exist_ok=True)
    headers = newest_header()
    em = compiler()
    objects, stale = [], []
    for source in sources:
        name = os.path.relpath(source, ROOT).replace('\\', '/').replace('/', '_') + '.o'
        target = out + '/' + name
        objects.append(target)
        if not os.path.exists(target) or os.path.getmtime(target) < max(os.path.getmtime(source), headers):
            stale.append((source, target))

    def one(item):
        source, target = item
        run = subprocess.run(em + flags + ['-c', source, '-o', target], capture_output=True, text=True)
        return source, run.returncode, run.stdout + run.stderr

    failed = 0
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for source, code, text in pool.map(one, stale):
            if text.strip():
                print(text.strip())
            print(('FAILED ' if code else 'ok     ') + os.path.relpath(source, ROOT).replace('\\', '/'), flush=True)
            failed += code != 0
    if failed:
        sys.exit('%d of %d files failed' % (failed, len(stale)))
    return objects


def write_resources(out):
    """Turns res/app.rc into a table the module can look things up in. Fonts are included when res/fonts has them."""
    ids = dict(re.findall(r'#define (ID\w+) (\d+)', open(ROOT + '/res/resource.h').read()))
    parts, rows = [], []
    for name, file in re.findall(r'^(ID\w+) (?:ICON|RCDATA) "([^"]+)"', open(ROOT + '/res/app.rc').read(), re.M):
        path = ROOT + '/res/' + file
        if not os.path.exists(path):
            continue
        parts.append('static const unsigned char k%s[] = {\n#embed "%s"\n};' % (name, path))
        rows.append('\t{ %s, k%s, sizeof(k%s) },' % (ids[name], name, name))
    text = '#include "%s/shim/src/shim.h"\n\n%s\n\nstatic const Resource kResources[] = {\n%s\n};\n\n' % (WEB, '\n'.join(parts), '\n'.join(rows))
    text += 'const Resource *findResource(int id)\n{\n\tfor (const Resource &r : kResources)\n\t{\n\t\tif (r.id == id)\n\t\t\treturn &r;\n\t}\n\treturn nullptr;\n}\n'
    os.makedirs(out, exist_ok=True)
    path = out + '/resources.cpp'
    if not os.path.exists(path) or open(path).read() != text or any(os.path.getmtime(f) > os.path.getmtime(path) for f in glob.glob(ROOT + '/res/**/*.*', recursive=True)):
        open(path, 'w', newline='\n').write(text)
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--tools', action='store_true')
    parser.add_argument('--compile-only', action='store_true')
    parser.add_argument('--jobs', type=int, default=max(1, min(3, (os.cpu_count() or 2) - 1)))
    parser.add_argument('--build-dir', default=WEB + '/build')
    parser.add_argument('--dist', default=WEB + '/dist')
    options = parser.parse_args()

    common = ['-std=c++17', '-O2', '-DUNICODE', '-D_UNICODE', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX',
              '-fwasm-exceptions', '-sWASM_LEGACY_EXCEPTIONS=0', '-Wall', '-Wno-missing-braces', '-Wno-unused-function',
              '-include', WEB + '/shim/include/prefix.h', '-I' + WEB + '/shim/include', '-I' + ROOT + '/third_party/stb', '-I' + ROOT + '/third_party', '-I' + ROOT + '/res']
    link = ['-O2', '-fwasm-exceptions', '-sWASM_LEGACY_EXCEPTIONS=0', '-sALLOW_MEMORY_GROWTH', '-sSTACK_SIZE=4MB']
    core = sorted(glob.glob(ROOT + '/src/fui/*.cpp'))
    em = compiler()

    if options.tools:
        for tool in ('fuicheck', 'fmtcheck'):
            objects = compile_all(core + [WEB + '/shim/src/crt.cpp', ROOT + '/tools/' + tool + '.cpp', WEB + '/shim/src/tool_main.cpp'], common, options.build_dir + '/obj', options.jobs)
            if not options.compile_only:
                subprocess.run(em + objects + link + ['-sNODERAWFS', '-sEXIT_RUNTIME', '-sENVIRONMENT=node', '-o', options.build_dir + '/' + tool + '.js'], check=True)
        return

    sources = core + sorted(glob.glob(ROOT + '/src/*.cpp') + [f for d in ('app', 'ui', 'panels', 'render') for f in glob.glob(ROOT + '/src/' + d + '/*.cpp')])
    sources += sorted(f for f in glob.glob(WEB + '/shim/src/*.cpp') if not f.replace('\\', '/').endswith('tool_main.cpp'))
    sources.append(write_resources(options.build_dir))
    objects = compile_all(sources, common + ['-Wno-c23-extensions'], options.build_dir + '/obj', options.jobs)
    if options.compile_only:
        return
    dist = options.dist
    os.makedirs(dist, exist_ok=True)
    subprocess.run(em + objects + link + ['-sJSPI', '-sENVIRONMENT=web', '-sINITIAL_MEMORY=64MB', '-sMAXIMUM_MEMORY=2GB',
                                          '-sEXPORTED_FUNCTIONS=_main,_malloc,_free', '-o', dist + '/editor.js'], check=True)
    for file in glob.glob(WEB + '/page/*'):
        shutil.copy(file, dist)
    shutil.copy(ROOT + '/res/app.ico', dist)
    print('built ' + dist)


if __name__ == '__main__':
    main()
