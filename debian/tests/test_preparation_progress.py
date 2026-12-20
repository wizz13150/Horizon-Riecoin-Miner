"""R1286/R1287/R1290: mocked generator/streams and tiny fixture bytes only."""
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.dont_write_bytecode = True
GPU = Path(__file__).resolve().parents[1]/'cli/riecoin-gpu'
sys.path.insert(0, str(GPU))
import prepare_data as data
import riecoin_cli as cli

BYTES = {'basis.rcpi': b'offline-basis-fixture',
         'band-1000000000-2000000000.u32': b'offline-band-fixture'}
FILES = [dict(path='backend/'+name if name.endswith('.rcpi') else 'data/riecoin/base/'+name,
              raw_bytes=len(value), raw_sha256=hashlib.sha256(value).hexdigest())
         for name, value in BYTES.items()]


class Terminal(io.StringIO):
    def isatty(self):
        return True


class FixtureProcess:
    """No OS subprocess: writes only tiny bytes in the test-owned directory."""
    def __init__(self, arguments, options, instances, failure=0, corrupt=False, race=False):
        self.args, self.options = arguments, options
        self.returncode = None
        self.failure = failure
        self.terminated = self.killed = False
        output = Path(arguments[-1])
        name = output.name.removesuffix('.preparing')
        value = BYTES[name]
        output.write_bytes(b'x'*len(value) if corrupt else value)
        if race:
            output.parent.parent.joinpath(name).write_bytes(b'foreign-race-file')
        phase = 'basis_inverses' if arguments[1] == 'basis' else 'primes'
        self.stdout = io.StringIO('stderr noise never forwarded\n'+
            ''.join(json.dumps(dict(phase=phase, done=i, total=100))+'\n' for i in range(101))+
            '{"status":"GENERATED"}\n'+json.dumps(dict(phase=[], done=0, total=1))+'\n')
        instances.append(self)

    def poll(self):
        return self.returncode

    def wait(self, timeout=None):
        self.returncode = self.failure if self.returncode is None else self.returncode
        return self.returncode

    def terminate(self):
        self.terminated = True
        self.returncode = -15

    def kill(self):
        self.killed = True
        self.returncode = -9


class PreparationTests(unittest.TestCase):
    def fixture(self, directory, **options):
        instances = []
        stack = contextlib.ExitStack()
        stack.enter_context(patch.object(data, 'entries', return_value=FILES))
        stack.enter_context(patch.object(data.subprocess, 'Popen',
            side_effect=lambda arguments, **kwargs: FixtureProcess(arguments, kwargs, instances, **options)))
        stack.enter_context(patch.object(data.shutil, 'get_terminal_size', return_value=os.terminal_size((45, 30))))
        self.addCleanup(stack.close)
        return Path(directory)/'prepared', instances

    def test_one_tty_line_all_files_and_same_generator_parameters(self):
        with tempfile.TemporaryDirectory() as directory:
            target, processes = self.fixture(directory)
            stream = Terminal()
            with data.Progress('table', stream) as display:
                with self.assertRaises(ValueError):
                    data.verify_mining_data(target/'data/riecoin', target/'backend/basis.rcpi', progress=display)
                data.prepare(target, progress=display)
                data.verify_mining_data(target/'data/riecoin', target/'backend/basis.rcpi', progress=display)
            output = stream.getvalue()
            self.assertEqual(output.count('\n'), 1)
            self.assertIn('\r\x1b[2K', output)
            self.assertNotIn('"phase"', output)
            self.assertNotIn('stderr noise', output)
            self.assertTrue(all(len(fragment.split('\r')[0].split('\n')[0])<=44 for fragment in output.split('\x1b[2K')[1:]))
            self.assertIn('2/2 verified', output)
            self.assertEqual(processes[0].args[1:4], ['basis','1000000000','114'])
            self.assertEqual(processes[1].args[1:5], ['band','1000000000','2000000000','0'])
            for process in processes:
                self.assertEqual(process.options['stdout'], subprocess.PIPE)
                self.assertEqual(process.options['stderr'], subprocess.STDOUT)
                self.assertEqual(process.options['stdin'], subprocess.DEVNULL)
                self.assertNotIn('start_new_session', process.options)
            for entry in FILES:
                path = target/entry['path']
                self.assertTrue(data.valid(path, entry))
                self.assertEqual(path.stat().st_nlink, 1)
            self.assertFalse(list(target.rglob('*.preparing*')))

    def test_lines_and_nontty_are_sparse_readable_not_json_or_escape(self):
        for mode in ('lines', 'auto'):
            with tempfile.TemporaryDirectory() as directory:
                target, _ = self.fixture(directory)
                stream = io.StringIO()
                data.prepare(target, mode=mode, stream=stream)
                output = stream.getvalue()
                self.assertNotIn('\r', output)
                self.assertNotIn('\x1b', output)
                self.assertNotIn('{', output)
                self.assertLess(len(output.splitlines()), 15)
                self.assertIn('Verify SHA-256', output)

    def test_all_eight_manifest_routes_and_delta_arguments_without_real_tables(self):
        manifest = json.loads((GPU/'riecoin-data-manifest.json').read_text())['files']
        values = {Path(entry['path']).name: ('tiny '+entry['path']).encode() for entry in manifest}
        small = [dict(entry, raw_bytes=len(values[Path(entry['path']).name]),
                      raw_sha256=hashlib.sha256(values[Path(entry['path']).name]).hexdigest()) for entry in manifest]
        self.assertEqual(len(small), 8)
        with tempfile.TemporaryDirectory() as directory:
            target, processes = self.fixture(directory)
            with patch.dict(BYTES, values), patch.object(data, 'entries', return_value=small):
                data.prepare(target, stream=io.StringIO())
                data.verify_mining_data(target/'data/riecoin',target/small[0]['path'],stream=io.StringIO())
            self.assertEqual(len(processes), 8)
            for process, entry in zip(processes, small):
                name = Path(entry['path']).name
                self.assertTrue(data.valid(target/entry['path'], entry))
                if name.endswith('.rcpi'):
                    self.assertEqual(process.args[1:4], ['basis','1000000000','114'])
                else:
                    parts = name.removeprefix('delta4b-').removesuffix('.u32').split('-')
                    self.assertEqual(process.args[1:5], ['band',parts[1],parts[2],
                        '4000000000' if name.startswith('delta4b-') else '0'])

    def test_cli_explicit_prepare_json_routes_progress_stderr_no_devices(self):
        with tempfile.TemporaryDirectory() as directory:
            target, _ = self.fixture(directory)
            stdout, stderr = io.StringIO(), io.StringIO()
            with (patch.object(cli, 'verify_package', return_value=dict(backend='fixture-backend',stage='fixture-stage')),
                 patch.object(cli, 'devices', side_effect=AssertionError('no GPU inventory allowed')),
                 patch.object(sys, 'argv', ['riecoin-gpu','--prepare-data',str(target),'--json','--console','lines']),
                 contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr)):
                self.assertEqual(cli.main(), 0)
            self.assertEqual(stdout.getvalue(), '')
            self.assertIn('Tables ready', stderr.getvalue())
            self.assertNotIn('{', stderr.getvalue())

    def test_exit_failure_and_wrong_generated_hash_do_not_publish(self):
        for options in (dict(failure=42), dict(corrupt=True)):
            with tempfile.TemporaryDirectory() as directory:
                target, _ = self.fixture(directory, **options)
                with self.assertRaises(ValueError):
                    data.prepare(target, stream=io.StringIO())
                self.assertFalse((target/'backend/basis.rcpi').exists())
                self.assertFalse(list(target.rglob('*.preparing*')))

    def test_preexisting_bad_and_legacy_partial_are_preserved(self):
        for name in ('basis.rcpi', 'basis.rcpi.preparing'):
            with tempfile.TemporaryDirectory() as directory:
                target, processes = self.fixture(directory)
                path = target/'backend'/name
                path.parent.mkdir(parents=True)
                path.write_bytes(b'preexisting-user-file')
                with self.assertRaises(ValueError):
                    data.prepare(target, stream=io.StringIO())
                self.assertEqual(path.read_bytes(), b'preexisting-user-file')
                self.assertEqual(processes, [])

    def test_publication_race_preserves_foreign_target(self):
        with tempfile.TemporaryDirectory() as directory:
            target, _ = self.fixture(directory, race=True)
            with self.assertRaises(FileExistsError):
                data.prepare(target, stream=io.StringIO())
            self.assertEqual((target/'backend/basis.rcpi').read_bytes(), b'foreign-race-file')
            self.assertFalse(list(target.rglob('*.preparing*')))

    def test_ctrl_c_stops_only_owned_generator_cleans_own_partial(self):
        with tempfile.TemporaryDirectory() as directory:
            target, processes = self.fixture(directory)
            complete = target/'data/riecoin/base/band-1000000000-2000000000.u32'
            complete.parent.mkdir(parents=True)
            complete.write_bytes(BYTES[complete.name])
            display = data.Progress('auto', Terminal())
            update = display.update
            def cancel(index,total,name,phase,done=None,count=None):
                if phase == 'Inverses':
                    raise KeyboardInterrupt()
                return update(index,total,name,phase,done,count)
            display.update = cancel
            with self.assertRaises(KeyboardInterrupt), display:
                data.prepare(target, progress=display)
            self.assertTrue(processes[0].terminated)
            self.assertEqual(complete.read_bytes(), BYTES[complete.name])
            self.assertFalse((target/'backend/basis.rcpi').exists())
            self.assertFalse(list(target.rglob('*.preparing*')))
            self.assertEqual(display.stream.getvalue().count('\n'), 1)

    def test_stop_owned_escalation_not_completed_process(self):
        class Owned:
            active = True
            terminated = killed = False
            def poll(self):return None if self.active else 0
            def terminate(self):self.terminated=True
            def kill(self):self.killed=True;self.active=False
            def wait(self,timeout=None):
                if timeout:raise subprocess.TimeoutExpired('offline-owned',timeout)
                return 0
        process = Owned()
        data.stop_owned(process)
        self.assertTrue(process.terminated and process.killed)
        process.terminated=process.killed=False
        data.stop_owned(process)
        self.assertFalse(process.terminated or process.killed)

    def test_no_premature_100_percent_and_spawn_failure_cleanup(self):
        stream = Terminal()
        with data.Progress('table', stream) as display:
            display.update(1, 1, 'basis.rcpi', 'Primes', 999, 1000)
            self.assertIn('99%', stream.getvalue())
            self.assertNotIn('100%', stream.getvalue())
            display.update(1, 1, 'a'*64+'.rcpi', 'Inverses', 1, 2)
            self.assertIn('Inverses 50%', stream.getvalue())
        with tempfile.TemporaryDirectory() as directory:
            target, processes = self.fixture(directory)
            with patch.object(data.subprocess, 'Popen', side_effect=OSError('offline spawn failure')):
                with self.assertRaises(OSError):
                    data.prepare(target, stream=io.StringIO())
            self.assertEqual(processes, [])
            self.assertFalse(list(target.rglob('*.preparing*')))

    def test_reader_start_failure_stops_owned_process(self):
        with tempfile.TemporaryDirectory() as directory:
            target, processes = self.fixture(directory)
            with patch.object(data.threading.Thread, 'start', side_effect=RuntimeError('offline reader failure')):
                with self.assertRaises(RuntimeError):
                    data.prepare(target, stream=io.StringIO())
            self.assertTrue(processes[0].terminated)
            self.assertFalse(list(target.rglob('*.preparing*')))


if __name__ == '__main__':
    unittest.main(verbosity=2)
