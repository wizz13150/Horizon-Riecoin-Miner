"""CPU-only CLI regression tests. No wallet, pool, CUDA or secrets required."""
import contextlib, importlib, io, json, os, pathlib, subprocess, sys, tempfile, time, unittest
from unittest.mock import patch
ROOT=pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'cli/riecoin-gpu'))
import riecoin_cli as cli
from console import Console
import prepare_data

class CliTests(unittest.TestCase):
    def test_help_aliases(self):
        for flag in ('--help','-h','-help','/help'):
            p=subprocess.run([sys.executable,str(ROOT/'cli/riecoin-gpu/riecoin_cli.py'),flag],capture_output=True,text=True)
            self.assertEqual(p.returncode,0,p.stderr)
            self.assertIn('--console',p.stdout)
            self.assertNotIn('password=',p.stdout)

    def test_default_session(self):
        self.assertEqual(cli.parser().parse_args(['--version']).session_seconds,3600)

    def test_shipped_config_and_no_hidden_creation_option(self):
        from mining_config import read_document
        template=read_document(ROOT/'cli/riecoin-gpu/config.json')
        self.assertFalse(template['pool']['network_mining_enabled'])
        self.assertFalse(template['solo']['network_mining_enabled'])
        with tempfile.TemporaryDirectory() as temp:
            p=pathlib.Path(temp)/'pool.json'
            command=[sys.executable,str(ROOT/'cli/riecoin-gpu/riecoin_cli.py'),'--init-config',str(p)]
            self.assertEqual(subprocess.run(command,capture_output=True).returncode,2)
            self.assertFalse(p.exists())
            cli.save(p,dict(test='private state'))
            if os.name!='nt':self.assertEqual(p.stat().st_mode&0o777,0o600)

    def test_instance_lock(self):
        with tempfile.TemporaryDirectory() as temp:
            state=pathlib.Path(temp);lock=cli.lock_state(state)
            try:
                with self.assertRaises(ValueError):cli.lock_state(state)
            finally:lock.close()

    def test_process_identity_and_reuse(self):
        with tempfile.TemporaryDirectory() as temp:
            state=pathlib.Path(temp)
            child=subprocess.Popen([sys.executable,'-c','import sys; sys.stdin.readline()'],stdin=subprocess.PIPE)
            try:
                identity=cli.identity(child.pid)
                self.assertTrue(identity[0].startswith('sha256:'))
                receipt=dict(pid=child.pid,identity=identity,live_state=str(state/'live'),token='test-only')
                cli.save(state/'owner.json',receipt)
                self.assertEqual(cli.owner(state),receipt)
                cli.stop(receipt)
                stop=json.loads((state/'live/stop-request.json').read_text())
                self.assertEqual(stop['action'],'drain');self.assertEqual(stop['backend_pid'],child.pid)
                receipt['identity'][1]='wrong-birth';cli.save(state/'owner.json',receipt)
                self.assertIsNone(cli.owner(state))
            finally:child.communicate(b'\n',timeout=5)
            self.assertIsNone(cli.owner(state))

    def test_rates_and_counter_ownership(self):
        c=Console()
        with contextlib.redirect_stdout(io.StringIO()):
            c.event(dict(phase='authorized',pending_submissions=0,submitted=7,accepted=7,rejected=0,stale=0,errors=0))
            c.event(dict(phase='work_dispatched',height=123,target_bits=1112))
            c.event(dict(q0_entered=1000000,bridge_elapsed_s=40,accepted=0))
            self.assertIsNone(c.rate)
            for t in range(41,121):c.event(dict(q0_entered=1000000+(t-40)*600000,bridge_elapsed_s=t))
            self.assertEqual(c.rate,600000);self.assertEqual(c.rolling_rate,600000)
            self.assertEqual(c.rolling_seconds,60);self.assertEqual(c.counts['accepted'],7)
            self.assertEqual(c.connection,'AUTHORIZED');self.assertEqual(c.height,123)
            c.event(dict(phase='graceful_draining'));c.event(dict(q0_entered=49600000,bridge_elapsed_s=121))
            self.assertEqual(c.state,'DRAINING')
            c.event(dict(phase='work_dispatched'));self.assertIsNone(c.rate)

    def test_preparation_preserves_legacy_partial_and_corrupt_files(self):
        import hashlib
        with tempfile.TemporaryDirectory() as temp:
            dest=pathlib.Path(temp);path=dest/'data/riecoin/base/band-2-5.u32'
            path.parent.mkdir(parents=True)
            data=b'verified fixture'
            entry=dict(path='data/riecoin/base/band-2-5.u32',raw_bytes=len(data),raw_sha256=hashlib.sha256(data).hexdigest())
            path.with_name(path.name+'.preparing').write_bytes(data)
            with patch.object(prepare_data,'entries',return_value=[entry]),contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaises(ValueError):prepare_data.prepare(dest)
                self.assertFalse(path.exists())
                self.assertEqual(path.with_name(path.name+'.preparing').read_bytes(),data)
                path.write_bytes(data)
                prepare_data.prepare(dest)
                self.assertEqual(path.read_bytes(),data)
                path.write_bytes(b'corrupt')
                with self.assertRaises(ValueError):prepare_data.prepare(dest)
                self.assertEqual(path.read_bytes(),b'corrupt')

    def test_table_requires_terminal(self):
        with self.assertRaises(ValueError):Console().open_dashboard({},'table')

    def test_json_notices_are_separate(self):
        output=io.StringIO();errors=io.StringIO();c=Console(True)
        with contextlib.redirect_stdout(output),contextlib.redirect_stderr(errors):
            c.emit('Connecting to the pool')
            c.event(dict(phase='authorized',accepted=1,password='must-not-leak'))
        self.assertEqual(json.loads(output.getvalue()),dict(phase='authorized',accepted=1))
        self.assertEqual(errors.getvalue(),'Connecting to the pool\n')

if __name__=='__main__':unittest.main()
