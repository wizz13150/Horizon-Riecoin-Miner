"""Bind the single native CPU executable shared by GUI and CLI."""
import hashlib
import json
import pathlib

root = pathlib.Path(__file__).resolve().parents[1]
folder = root / 'app/native-cpu'
executable = folder / 'horizon-riecoin-cpu'
package = dict(schema='horizon-native-cpu-package-v1', release='RC8',
               implementation='Horizon native CPU, rieMiner 2507-derived with Horizon extensions',
               executable=executable.name,
               sha256=hashlib.sha256(executable.read_bytes()).hexdigest())
if b'horizon-cpu-threads-v2' in executable.read_bytes():
    package['cpu_thread_budget']='horizon-cpu-threads-v2'
encoded = json.dumps(package, indent=2) + '\n'
(folder / 'package.json').write_text(encoded, encoding='utf-8')
(root / 'cli/riecoin-cpu/package.json').write_text(encoded, encoding='utf-8')
