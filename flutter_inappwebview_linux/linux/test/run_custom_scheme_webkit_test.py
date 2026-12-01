#!/usr/bin/env python3
"""Compile and exercise the production router with the pinned real WPE runtime."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import shlex
import signal
import subprocess
import sys
import time


CASES = {'two-owners': 35, 'csp-headers': 30, 'disposal': 80}
MODULES = ['wpe-webkit-2.0', 'wpe-platform-2.0', 'wpe-platform-headless-2.0', 'wpe-1.0']


def group_members(group):
    result = []
    for entry in Path('/proc').iterdir():
        if not entry.name.isdecimal():
            continue
        try:
            raw = (entry / 'stat').read_text()
            values = raw[raw.rindex(')') + 2:].split()
            if int(values[2]) == group and values[0] != 'Z':
                result.append(dict(pid=int(entry.name), ppid=int(values[1]), pgid=int(values[2]),
                                   session=int(values[3]), start_ticks=values[19],
                                   uid=entry.stat().st_uid))
        except (FileNotFoundError, ProcessLookupError):
            continue
    return result


def identity(row):
    return tuple(row[key] for key in ('pid', 'pgid', 'session', 'start_ticks', 'uid'))


def observe_owned_group(child, known):
    rows = group_members(child.pid)
    if not rows:
        return rows
    assert all(row['uid'] == os.getuid() and row['session'] == child.pid for row in rows)
    if not known:
        assert any(row['pid'] == child.pid and row['ppid'] == os.getpid() for row in rows)
    else:
        assert any(identity(row) == known.get(row['pid']) for row in rows), 'Owned session identity lost'
        assert all(row['pid'] not in known or identity(row) == known[row['pid']] for row in rows), 'PID reused'
    known.update({row['pid']: identity(row) for row in rows})
    return rows


def signal_owned_members(child, known, number):
    rows = observe_owned_group(child, known)
    descriptors = []
    try:
        for row in rows:
            try:
                descriptor = os.pidfd_open(row['pid'])
            except ProcessLookupError:
                continue
            descriptors.append((row, descriptor))
            current = {item['pid']: item for item in group_members(child.pid)}
            assert row['pid'] in current and identity(current[row['pid']]) == identity(row), 'PID changed before signal'
        for row, descriptor in descriptors:
            try:
                signal.pidfd_send_signal(descriptor, number)
            except ProcessLookupError:
                pass
    finally:
        for _, descriptor in descriptors:
            os.close(descriptor)
    return rows


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    assert sys.platform == 'linux', 'Real WPE evidence requires Linux; this is not a skip'
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    test = Path(__file__).resolve().parent
    files = [test / 'custom_scheme_webkit_test.cc',
             test.parent / 'in_app_webview/custom_scheme_handler.h', Path(__file__).resolve()]
    proof = dict(started=datetime.now(timezone.utc).isoformat(), validated=False,
                 sources={str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in files},
                 platform=sys.platform, cases=[], file_access=False, universal_file_access=False,
                 real_webkit_runtime=True, modules=MODULES)
    environment = os.environ.copy()
    for name in ('XDG_DATA_HOME', 'XDG_CONFIG_HOME', 'XDG_CACHE_HOME', 'XDG_RUNTIME_DIR'):
        path = output / name.lower()
        path.mkdir(mode=0o700)
        environment[name] = str(path)
    environment['LIBGL_ALWAYS_SOFTWARE'] = '1'

    def save():
        (output / 'manifest.json').write_text(json.dumps(proof, indent=2) + '\n')

    def command(label, argv, timeout):
        with (output / (label + '.log')).open('w') as log:
            completed = subprocess.run(argv, env=environment, stdout=log, stderr=subprocess.STDOUT,
                                       timeout=timeout)
        assert completed.returncode == 0, label + ' failed; inspect its log'

    try:
        versions = subprocess.check_output(['pkg-config', '--modversion', *MODULES], text=True, timeout=10)
        proof['pkg_config_versions'] = versions.splitlines()
        assert proof['pkg_config_versions'][0] == '2.48.7'
        flags = shlex.split(subprocess.check_output(
            ['pkg-config', '--cflags', '--libs', *MODULES, 'libsoup-3.0'], text=True, timeout=10))
        executable = output / 'custom-scheme-webkit-test'
        command('compile', [os.environ.get('CXX', 'c++'), '-std=c++17', '-Wall', '-Wextra',
                            '-Werror', '-Wno-deprecated-declarations',
                            str(test / 'custom_scheme_webkit_test.cc'), '-o', str(executable), *flags], 90)
        linked = subprocess.check_output(['ldd', str(executable)], env=environment, text=True, timeout=10)
        (output / 'linked-libraries.log').write_text(linked)
        assert 'not found' not in linked, 'The pinned runtime has missing shared libraries'
        for name, cap in CASES.items():
            child = None
            known = {}
            case = dict(name=name, cap_seconds=cap, passed=False, cleanup_errors=[], signals=[])
            proof['cases'].append(case)
            try:
                with (output / (name + '.stdout')).open('w') as stdout, (output / (name + '.stderr')).open('w') as stderr:
                    child = subprocess.Popen([str(executable), name], env=environment,
                                             stdout=stdout, stderr=stderr, start_new_session=True)
                    case['pid'] = case['pgid'] = child.pid
                    save()
                    until = time.monotonic() + cap
                    while child.poll() is None:
                        observe_owned_group(child, known)
                        if time.monotonic() >= until:
                            raise subprocess.TimeoutExpired(child.args, cap)
                        time.sleep(0.05)
                    case['exit'] = child.wait(timeout=3)
                lines = (output / (name + '.stdout')).read_text().splitlines()
                assert case['exit'] == 0 and lines.count('PASS ' + name) == 1, name
                assert not any(line.startswith('FAIL') for line in lines), name
                case['passed'] = True
            except BaseException as error:
                case['error'] = repr(error)
                raise
            finally:
                if child is not None:
                    try:
                        until = time.monotonic() + 5
                        while observe_owned_group(child, known) and time.monotonic() < until:
                            time.sleep(0.05)
                        case['remaining_after_grace'] = observe_owned_group(child, known)
                        for number in (signal.SIGTERM, signal.SIGKILL):
                            if not observe_owned_group(child, known):
                                break
                            rows = signal_owned_members(child, known, number)
                            case['signals'].append(dict(signal=signal.Signals(number).name, members=rows))
                            until = time.monotonic() + 3
                            while observe_owned_group(child, known) and time.monotonic() < until:
                                time.sleep(0.05)
                        child.wait(timeout=3)
                    except BaseException as error:
                        case['cleanup_errors'].append(repr(error))
                    try:
                        case['members_after_cleanup'] = group_members(child.pid)
                    except BaseException as error:
                        case['cleanup_errors'].append(repr(error))
                    if case['signals'] or case['cleanup_errors'] or case.get('members_after_cleanup'):
                        case['passed'] = False
                    case['observed_process_identities'] = known
                try:
                    save()
                except BaseException as error:
                    case['cleanup_errors'].append('manifest save: ' + repr(error))
                    case['passed'] = False
            assert case['passed'] and not case['members_after_cleanup'], name + ' cleanup failed'
        assert len(proof['cases']) == 3 and all(case['passed'] for case in proof['cases'])
        proof['validated'] = True
    except BaseException as error:
        proof['failure'] = repr(error)
        raise
    finally:
        proof['finished'] = datetime.now(timezone.utc).isoformat()
        try:
            save()
        except BaseException as error:
            proof['validated'] = False
            print(json.dumps({'manifest_save_error': repr(error), 'failure': proof.get('failure')}), file=sys.stderr)
    assert proof['validated'], 'Real WPE validation did not complete'
    print(json.dumps({'validated': True, 'cases': list(CASES), 'evidence': str(output)}))


if __name__ == '__main__':
    main()
