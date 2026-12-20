"""Reproduce and verify public deterministic tables; never download them."""
import contextlib
import hashlib
import json
import os
import pathlib
import queue
import re
import shutil
import subprocess
import sys
import tempfile
import threading

ROOT = pathlib.Path(__file__).resolve().parent


class Progress:
    """One TTY line; non-TTY output changes only at file/phase boundaries."""
    def __init__(self, mode='auto', stream=None):
        self.stream = sys.stdout if stream is None else stream
        self.tty = mode != 'lines' and self.stream.isatty()
        self.key = None
        self.total = 0
        self.closed = False

    def update(self, index, total, name, phase, done=None, count=None):
        self.total = total
        percentage = (' {}%'.format(100*done//count)
                      if type(done) is int and type(count) is int and 0 <= done <= count and count > 0 else '')
        # Keep the changing phase/percentage visible even for a long basis hash.
        message = 'Preparation {}/{} {}{} | {}'.format(index, total, phase, percentage, name)
        self._draw(message, (index, phase))

    def _draw(self, message, key):
        if self.tty:
            width = max(1, shutil.get_terminal_size((80, 24)).columns-1)
            self.stream.write('\r\x1b[2K'+message[:width])
            self.stream.flush()
        elif key != self.key:
            print(message, file=self.stream, flush=True)
        self.key = key

    def __enter__(self):
        return self

    def __exit__(self, kind, _value, _traceback):
        if not self.closed:
            message = ('Preparation cancelled' if kind and issubclass(kind, KeyboardInterrupt)
                       else 'Preparation failed' if kind else 'Tables ready: {}/{} verified'.format(self.total, self.total))
            self._draw(message, ('finished', message))
            if self.tty:
                self.stream.write('\n')
                self.stream.flush()
            self.closed = True


def entries():
    return json.loads((ROOT/'riecoin-data-manifest.json').read_text())['files']


def valid(path, entry, progress=None):
    if not path.is_file() or path.stat().st_size != entry['raw_bytes']:
        return False
    digest = hashlib.sha256()
    done = 0
    with path.open('rb') as stream:
        while block := stream.read(1024*1024):
            digest.update(block)
            done += len(block)
            if progress:
                progress(done, entry['raw_bytes'])
    return digest.hexdigest().upper() == entry['raw_sha256'].upper()


def verify_mining_data(data_dir, basis, progress=None, mode='auto', stream=None):
    files = entries()
    with (contextlib.nullcontext(progress) if progress else Progress(mode, stream)) as display:
        for index, entry in enumerate(files, 1):
            relative = pathlib.PurePosixPath(entry['path'])
            path = basis if relative.suffix == '.rcpi' else data_dir / pathlib.Path(*relative.parts[2:])
            display.update(index, len(files), relative.name, 'Verify SHA-256', 0, entry['raw_bytes'])
            callback = lambda done, total: display.update(index, len(files), relative.name, 'Verify SHA-256', done, total)
            if not valid(path, entry, callback):
                raise ValueError('Missing or invalid admission data: '+str(path)+'; use --prepare-data or supply valid --data-dir/--basis')
            display.update(index, len(files), relative.name, 'Verified', 1, 1)


def stop_owned(process):
    """A Popen handle, never a global process name or foreign PID."""
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=2)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def generate(arguments, display, index, total, name):
    # One merged pipe drains stderr as well: neither stream reaches the terminal.
    # A bounded reader lets the foreground thread handle Ctrl+C while no output
    # is available. Keep the existing foreground process group/signal semantics.
    process = subprocess.Popen([str(ROOT/'bin'/('data-generator.exe' if os.name == 'nt' else 'data-generator')), *arguments],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               stdin=subprocess.DEVNULL, text=True, errors='replace', bufsize=1)
    messages = queue.Queue(maxsize=32)
    stopped = threading.Event()
    read_error = []
    sentinel = object()

    def enqueue(value):
        while not stopped.is_set():
            try:
                messages.put(value, timeout=0.1)
                return
            except queue.Full:
                pass

    def read_output():
        try:
            for line in iter(lambda: process.stdout.readline(8192), ''):
                if stopped.is_set():
                    break
                enqueue(line)
        except (OSError, ValueError):
            read_error.append(True)
        finally:
            enqueue(sentinel)

    reader = threading.Thread(target=read_output, name='owned-preparation-output', daemon=True)
    try:
        reader.start()
        while True:
            try:
                line = messages.get(timeout=0.1)
            except queue.Empty:
                continue
            if line is sentinel:
                break
            try:
                event = json.loads(line)
            except ValueError:
                continue
            if not isinstance(event, dict) or not isinstance(event.get('phase'), str):
                continue
            phase = {'primes':'Primes', 'basis_primes':'Prime sieve', 'basis_inverses':'Inverses'}.get(event['phase'])
            if phase:
                display.update(index, total, name, phase, event.get('done'), event.get('total'))
        code = process.wait()
        if code:
            raise ValueError('Data-generator failed (exit {})'.format(code))
        if read_error:
            raise ValueError('Data-generator output could not be read')
    except BaseException:
        stop_owned(process)
        raise
    finally:
        stopped.set()
        if reader.ident is not None:
            reader.join(timeout=2)
        process.stdout.close()


def prepare(destination, progress=None, mode='auto', stream=None):
    destination = pathlib.Path(destination).expanduser().resolve()
    files = entries()
    with (contextlib.nullcontext(progress) if progress else Progress(mode, stream)) as display:
        for index, entry in enumerate(files, 1):
            relative = pathlib.PurePosixPath(entry['path'])
            target = destination / pathlib.Path(*relative.parts)
            target.parent.mkdir(parents=True, exist_ok=True)
            callback = lambda done, total: display.update(index, len(files), relative.name, 'Verify SHA-256', done, total)
            display.update(index, len(files), relative.name, 'Check existing file')
            if valid(target, entry, callback):
                display.update(index, len(files), relative.name, 'Verified', 1, 1)
                continue
            if target.exists() or target.is_symlink():
                raise ValueError('Existing data fails verification; move it aside before retrying: '+str(target))
            legacy = target.with_name(target.name+'.preparing')
            if legacy.exists() or legacy.is_symlink():
                raise ValueError('Unfinished previous preparation; move it aside before retrying: '+str(legacy))
            # The generator requires an absent output file. An atomically owned
            # temporary directory permits cancellation cleanup without touching
            # preexisting user files or another invocation's partial output.
            with tempfile.TemporaryDirectory(prefix=target.name+'.preparing-', dir=target.parent) as folder:
                temporary = pathlib.Path(folder)/(target.name+'.preparing')
                if relative.suffix == '.rcpi':
                    arguments = ['basis', '1000000000', '114', str(temporary)]
                else:
                    match = re.fullmatch(r'(delta4b-)?band-(\d+)-(\d+)\.u32', relative.name)
                    if not match:
                        raise ValueError('Unknown manifest table shape')
                    arguments = ['band', match[2], match[3], '4000000000' if match[1] else '0', str(temporary)]
                display.update(index, len(files), relative.name, 'Generate')
                generate(arguments, display, index, len(files), relative.name)
                display.update(index, len(files), relative.name, 'Verify SHA-256', 0, entry['raw_bytes'])
                if not valid(temporary, entry, callback):
                    raise ValueError('Generated file failed its published size/SHA-256: '+str(target))
                # Atomic no-overwrite publication on the same filesystem. The
                # owned temporary link is removed on scope exit; final nlink=1.
                os.link(temporary, target)
            display.update(index, len(files), relative.name, 'Verified', 1, 1)
