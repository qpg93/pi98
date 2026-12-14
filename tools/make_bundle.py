"""Generate the self-contained POSIX shell source bundle."""

import argparse
from pathlib import Path
import re
import shlex


PRELUDE = '''#!/bin/sh
# Pi98 source bundle. Inspect this file, then run: sh pi98-source.sh
# Builds ./pi98 locally. Does not install anything or contact the network.
set -eu

build_pi98() {
    if [ "$#" -ne 0 ]; then
        printf '%s\\n' 'Usage: sh pi98-source.sh' >&2
        return 2
    fi
    if [ -e ./pi98 ] || [ -L ./pi98 ]; then
        printf '%s\\n' 'pi98 already exists; move it before building' >&2
        return 1
    fi
    compiler=${CXX:-g++}
    if ! command -v "$compiler" >/dev/null 2>&1; then
        printf '%s\\n' 'C++ compiler not found; set CXX to its name or path' >&2
        return 1
    fi

    umask 077
    work=$(mktemp -d ./.pi98-build.XXXXXXXX)
    trap 'rm -rf "$work"' 0
    trap 'exit 1' HUP INT TERM
'''

FOOTER = '''    # GNU ln -T publishes the completed binary without replacing an existing path.
    if ! ln -T "$work/pi98" ./pi98; then
        printf '%s\\n' 'Could not publish ./pi98 without replacing an existing path' >&2
        return 1
    fi
    printf '%s\\n' 'Built ./pi98'
}

build_pi98 "$@"
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--version', default='')
    parser.add_argument('--cxxflags', required=True)
    parser.add_argument('--ldflags', default='')
    parser.add_argument('inputs', nargs='+')
    args = parser.parse_args()
    if args.version and not re.fullmatch(r'[0-9]+\.[0-9]+\.[0-9]+(?:-rc\.[0-9]+)?', args.version):
        parser.error('version must look like 0.1.0 or 0.1.0-rc.1')
    if len(set(args.inputs)) != len(args.inputs):
        parser.error('duplicate bundle input')
    files = []
    for name in args.inputs:
        if any(not re.fullmatch(r'[A-Za-z0-9_-][A-Za-z0-9_.-]*', part) for part in name.split('/')):
            parser.error(f'invalid bundle path: {name}')
        raw = Path(name).read_bytes()
        if b'\r' in raw or b'\0' in raw or not raw.endswith(b'\n'):
            parser.error(f'input must be plain text with LF line endings: {name}')
        files.append((name, raw.decode('utf-8')))
    sources = [name for name, _ in files if name.endswith('.cpp')]
    if not sources:
        parser.error('no C++ source files in the bundle')

    lines = [PRELUDE]
    for folder in sorted({str(Path(name).parent) for name, _ in files}):
        lines.append(f'    mkdir -p "$work/{folder}"\n')
    for index, (name, text) in enumerate(files):
        delimiter = f'PI98_SOURCE_{index}'
        input_lines = set(text.split('\n'))
        while delimiter in input_lines:
            delimiter += '_'
        lines.append(f'    cat > "$work/{name}" <<\'{delimiter}\'\n{text}{delimiter}\n')
    flags = shlex.split(args.cxxflags)
    if args.version:
        flags.append(f'-DPI98_VERSION="{args.version}"')
    compiler_flags = ' '.join(shlex.quote(flag) for flag in flags)
    compiler_sources = ' '.join(f'"$work/{name}"' for name in sources)
    linker_flags = ''.join(' ' + shlex.quote(flag) for flag in shlex.split(args.ldflags))
    lines.append(f'    "$compiler" {compiler_flags} -o "$work/pi98" {compiler_sources}{linker_flags}\n')
    lines.append(FOOTER)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(''.join(lines).encode('utf-8'))


if __name__ == '__main__':
    main()
