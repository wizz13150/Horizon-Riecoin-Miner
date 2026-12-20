"""GPU-owned GBT/submitblock adapter; no CPU miner or third-party runtime dependency.

Only the owned native backend connects to the authenticated loopback Stratum
facade. Wallet acceptance is a correlated submitblock result, never local proof.
"""
import base64
import hashlib
import hmac
import http.client
import json
import os
import queue
import secrets
import socket
import struct
import threading
import time

PATTERNS = ((0, 2, 4, 2, 4, 6, 2), (0, 2, 6, 4, 2, 4, 2))
MAX_MESSAGE = 32 * 1024 * 1024  # Operational memory bound, not a consensus claim.


class WalletError(ValueError):
    """Safe error classes contain no RPC body, URL, account or credentials."""


class UnknownSubmission(WalletError):
    pass


def checked_config(config):
    if config.get('schema') != 'horizon-riecoin-wallet-v1':
        raise WalletError('wallet_config_schema_mismatch')
    value = dict(config)  # Endpoint and credentials are one immutable launch snapshot.
    for name in ('rpc_host', 'rpc_username', 'rpc_password', 'payout_address'):
        field = value.get(name)
        if not isinstance(field, str) or not field or any(c in field for c in '\r\n\x00'):
            raise WalletError('wallet_config_required_field_invalid')
    if ':' in value['rpc_username'] or any(c in value['rpc_host'] for c in '/\\ @'):
        raise WalletError('wallet_config_endpoint_or_account_invalid')
    port = value.get('rpc_port')
    if type(port) is not int or not 1 <= port <= 65535:
        raise WalletError('wallet_config_port_invalid')
    if type(value.get('network_mining_enabled')) is not bool:
        raise WalletError('wallet_config_enable_flag_invalid')
    scheme = value.setdefault('rpc_scheme', 'http')
    if scheme not in ('http', 'https'):
        raise WalletError('wallet_config_rpc_scheme_invalid')
    if scheme == 'http' and value['rpc_host'] not in ('127.0.0.1', 'localhost', '::1'):
        raise WalletError('remote_wallet_requires_https')
    path = value.setdefault('rpc_path', '/')
    if not isinstance(path, str) or not path.startswith('/') or any(c in path for c in '\r\n\x00'):
        raise WalletError('wallet_config_rpc_path_invalid')
    return value


def sha256d(data):
    return hashlib.sha256(hashlib.sha256(data).digest()).digest()


def unhex(value, width=None):
    if not isinstance(value, str) or len(value) % 2 or len(value) > MAX_MESSAGE * 2:
        raise WalletError('wallet_hex_field_invalid')
    try:
        data = bytes.fromhex(value)
    except ValueError:
        raise WalletError('wallet_hex_field_invalid') from None
    if len(data) * 2 != len(value) or (width is not None and len(data) != width):
        raise WalletError('wallet_hex_field_width_invalid')
    return data


def compact_size(n):
    if type(n) is not int or not 0 <= n < 2**64:
        raise WalletError('compact_size_out_of_range')
    if n < 253:
        return bytes((n,))
    return (b'\xfd' + struct.pack('<H', n) if n <= 65535 else
            b'\xfe' + struct.pack('<I', n) if n <= 0xffffffff else
            b'\xff' + struct.pack('<Q', n))


def stripped_transaction(data):
    """Return stripped bytes; validate bounds and canonical CompactSize."""
    position = 0

    def take(n):
        nonlocal position
        if n < 0 or position + n > len(data):
            raise WalletError('wallet_transaction_truncated')
        result = data[position:position+n]
        position += n
        return result

    def count():
        tag = take(1)[0]
        if tag < 253:
            return tag
        size = {253: 2, 254: 4, 255: 8}[tag]
        n = int.from_bytes(take(size), 'little')
        if n < {253: 253, 254: 65536, 255: 2**32}[tag]:
            raise WalletError('wallet_transaction_noncanonical_count')
        if n > MAX_MESSAGE:
            raise WalletError('wallet_transaction_count_too_large')
        return n

    version = take(4)
    witness = data[position:position+2] == b'\x00\x01'
    if witness:
        take(2)
    start = position
    inputs = count()
    if inputs == 0:
        raise WalletError('wallet_transaction_empty_inputs')
    for _ in range(inputs):
        take(36); take(count()); take(4)
    for _ in range(count()):
        take(8); take(count())
    body = data[start:position]
    if witness:
        for _ in range(inputs):
            for _ in range(count()):
                take(count())
    locktime = take(4)
    if position != len(data):
        raise WalletError('wallet_transaction_trailing_bytes')
    return version + body + locktime


def transaction_txid(data):
    return sha256d(stripped_transaction(data))


def merkle_root(leaves):
    if not leaves:
        raise WalletError('wallet_empty_merkle_tree')
    level = list(leaves)
    while len(level) > 1:
        if len(level) % 2:
            level.append(level[-1])
        level = [sha256d(level[i] + level[i+1]) for i in range(0, len(level), 2)]
    return level[0]


def coinbase_branches(txids):
    level, branches = [bytes(32)] + list(txids), []
    while len(level) > 1:
        if len(level) % 2:
            level.append(level[-1])
        branches.append(level[1])
        level = [sha256d(level[i] + level[i+1]) for i in range(0, len(level), 2)]
    return branches


class WalletRPC:
    def __init__(self, config):
        self.config = checked_config(config)
        self.next_id = 0

    def call(self, method, params, on_send=None):
        request_id = self.next_id
        self.next_id += 1
        c = self.config
        connection_class = http.client.HTTPSConnection if c['rpc_scheme'] == 'https' else http.client.HTTPConnection
        connection = connection_class(c['rpc_host'], c['rpc_port'], timeout=10)
        # Core v2606 omits error on successful JSON-RPC2 replies. Legacy RPC keeps
        # BOTH result/error, preserving our explicit-null/correlated acceptance gate.
        body = json.dumps(dict(jsonrpc='1.0', id=request_id, method=method, params=params))
        authentication = base64.b64encode((c['rpc_username'] + ':' + c['rpc_password']).encode()).decode()
        try:
            if on_send:
                on_send(request_id)  # Durable attempt exists BEFORE the potentially ambiguous send.
            connection.request('POST', c['rpc_path'], body, {'Authorization': 'Basic '+authentication, 'Content-Type': 'application/json'})
            response = connection.getresponse()
            raw = response.read(MAX_MESSAGE + 1)
            if len(raw) > MAX_MESSAGE:
                raise WalletError('wallet_rpc_response_oversized')
            value = json.loads(raw)
            if (not isinstance(value, dict) or type(value.get('id')) is not int or
                    value['id'] != request_id or 'result' not in value or 'error' not in value):
                raise WalletError('wallet_rpc_response_uncorrelated_or_incomplete')
            if value['error'] is not None:
                raise WalletError('wallet_rpc_correlated_error')
            if response.status != 200:
                raise WalletError('wallet_rpc_http_status_invalid')
            return value['result']
        except WalletError as error:
            if method == 'submitblock' and str(error) != 'wallet_rpc_correlated_error':
                raise UnknownSubmission('wallet_submit_outcome_unknown') from None
            raise
        except (OSError, ValueError, http.client.HTTPException):
            if method == 'submitblock':
                raise UnknownSubmission('wallet_submit_outcome_unknown') from None
            raise WalletError('wallet_rpc_transport_or_parse_error') from None
        finally:
            connection.close()


class Template:
    def __init__(self, value, script_pubkey, job_id):
        if not isinstance(value, dict) or type(value.get('powversion')) is not int or value['powversion'] != 1:
            raise WalletError('wallet_pow_version_unsupported')
        rules = value.get('rules', [])
        if not isinstance(rules, list) or any(not isinstance(r, str) or (r.startswith('!') and r != '!segwit') for r in rules):
            raise WalletError('wallet_mandatory_rule_unsupported')
        patterns = value.get('patterns', [])
        if not isinstance(patterns, list):
            raise WalletError('wallet_constellation_unsupported')
        self.pattern = next((p for p in patterns if isinstance(p, list) and all(type(n) is int for n in p) and tuple(p) in PATTERNS), None)
        if self.pattern is None:
            raise WalletError('wallet_constellation_unsupported')
        self.job_id = job_id
        self.previous = unhex(value['previousblockhash'], 32)[::-1]
        self.height, self.version, self.ntime, self.reward = (value[k] for k in ('height', 'version', 'curtime', 'coinbasevalue'))
        for n, limit in ((self.height, 0x7fffff), (self.version, 0xffffffff), (self.ntime, 2**64-1), (self.reward, 2**64-1)):
            if type(n) is not int or not 0 <= n <= limit:
                raise WalletError('wallet_template_integer_out_of_range')
        if self.height < 17 or self.ntime < value.get('mintime', 0):
            raise WalletError('wallet_template_height_or_time_unsupported')
        self.bits = int.from_bytes(unhex(value['bits'], 4), 'big')
        if not 265 <= self.bits // 256 <= 32768:
            raise WalletError('wallet_difficulty_out_of_supported_range')
        self.script = script_pubkey
        if not script_pubkey or len(script_pubkey) > 10000:
            raise WalletError('wallet_payout_script_invalid')
        transactions = value['transactions']
        if not isinstance(transactions, list) or len(transactions) > 100000:
            raise WalletError('wallet_transaction_list_invalid')
        self.transactions, txids, wtxids = [], [], [bytes(32)]
        self.transaction_weight = 0
        total = 0
        for tx in transactions:
            data = unhex(tx['data'])
            total += len(data)
            if total > MAX_MESSAGE:
                raise WalletError('wallet_transaction_bytes_oversized')
            stripped = stripped_transaction(data)
            txid, wtxid = sha256d(stripped), sha256d(data)
            self.transaction_weight += len(stripped)*3 + len(data)
            if txid != unhex(tx['txid'], 32)[::-1] or wtxid != unhex(tx['hash'], 32)[::-1]:
                raise WalletError('wallet_transaction_hash_mismatch')
            self.transactions.append(data); txids.append(txid); wtxids.append(wtxid)
        self.branches = coinbase_branches(txids)
        self.commitment = b'\x6a\x24\xaa\x21\xa9\xed' + sha256d(merkle_root(wtxids) + bytes(32))
        supplied = value.get('default_witness_commitment')
        if supplied is not None:
            script = unhex(supplied)
            if script[:38] != self.commitment:
                raise WalletError('wallet_witness_commitment_mismatch')
            self.commitment = script
        height = self.height.to_bytes((self.height.bit_length()+7)//8, 'little')
        if height[-1] & 0x80:
            height += b'\x00'
        if len(height) > 3:
            raise WalletError('wallet_height_exceeds_backend_contract')
        height_push = bytes((len(height),)) + height
        tag = b'/Horizon-GPU/'
        auxiliary = value.get('coinbaseaux', {})
        if not isinstance(auxiliary, dict):
            raise WalletError('wallet_coinbase_aux_invalid')
        tag += b''.join(unhex(v) for v in auxiliary.values())
        script_length = len(height_push) + len(tag) + 12  # ExtraNonce1(4) + ExtraNonce2(8).
        if script_length > 100:
            raise WalletError('wallet_coinbase_script_oversized')
        self.size_limit, self.weight_limit = value.get('sizelimit', MAX_MESSAGE), value.get('weightlimit', MAX_MESSAGE*4)
        if any(type(n) is not int or n <= 0 for n in (self.size_limit, self.weight_limit)):
            raise WalletError('wallet_block_limit_invalid')
        self.coinbase1 = (struct.pack('<I', 1) + b'\x01' + bytes(32) + b'\xff'*4 +
                          compact_size(script_length) + height_push + tag)
        payout = struct.pack('<Q', self.reward) + compact_size(len(self.script)) + self.script
        commitment = bytes(8) + compact_size(len(self.commitment)) + self.commitment
        self.coinbase2 = b'\xff'*4 + b'\x02' + payout + commitment + bytes(4)

    def notify(self, clean):
        # Existing GPU protocol reverses bytes within each previous-hash word.
        previous_wire = b''.join(self.previous[i:i+4][::-1] for i in range(0, 32, 4))
        return dict(id=None, method='mining.notify', params=[self.job_id, previous_wire.hex(),
                    self.coinbase1.hex(), self.coinbase2.hex(), [h.hex() for h in self.branches],
                    f'{self.version:08x}', f'{self.bits:08x}', f'{self.ntime:016x}', clean, 1, [self.pattern]])

    def block(self, extra_nonce1, extra_nonce2, ntime, nonce):
        if len(extra_nonce1) != 4 or len(extra_nonce2) != 8 or ntime != f'{self.ntime:016x}':
            raise WalletError('wallet_submission_job_binding_mismatch')
        encoded = unhex(nonce, 32)[::-1]  # submit uint256 text -> consensus little-endian bytes.
        if encoded[:2] != b'\x02\x00' or any(encoded[10:14]) or any(encoded[22:30]):
            raise WalletError('wallet_submission_nonce_contract_invalid')
        stripped = self.coinbase1 + extra_nonce1 + extra_nonce2 + self.coinbase2
        root = sha256d(stripped)
        for branch in self.branches:
            root = sha256d(root + branch)
        header = struct.pack('<I', self.version) + self.previous + root + struct.pack('<QI', self.ntime, self.bits)
        # SegWit marker/flag and single zero reserved value do not change txid/target.
        coinbase = stripped[:4] + b'\x00\x01' + stripped[4:-4] + b'\x01\x20' + bytes(32) + stripped[-4:]
        prefix = header + encoded + compact_size(len(self.transactions)+1)
        block = prefix + coinbase + b''.join(self.transactions)
        weight = len(prefix)*4 + len(stripped)*3 + len(coinbase) + self.transaction_weight
        if len(block) > self.size_limit or weight > self.weight_limit:
            raise WalletError('wallet_assembled_block_exceeds_template_limit')
        return block


class SoloAdapter:
    def __init__(self, config, journal, rpc=None):
        self.config = checked_config(config)
        self.rpc = rpc if rpc is not None else WalletRPC(self.config)
        self.journal = journal
        self.username, self.password = secrets.token_hex(16), secrets.token_hex(32)
        self.listener = self.client = None
        self.closed = threading.Event()
        self.failure = None
        self.jobs = {}
        self.seen = set()
        self.serial = 0
        self.thread = None
        self.events = queue.SimpleQueue()

    def record(self, phase, **fields):
        value = dict(schema='horizon-wallet-event-v1', mining_mode='solo', phase=phase, **fields)
        value['network_block_confirmed'] = phase == 'wallet_block_accepted'
        if value['network_block_confirmed']:
            value['confirmation_source'] = 'wallet_submitblock_correlated_result'
        # No username/password or raw wallet response is written.
        with open(self.journal, 'a', encoding='utf-8') as output:
            output.write(json.dumps(value, separators=(',', ':'))+'\n')
            output.flush(); os.fsync(output.fileno())
        self.events.put(value)  # Foreground CLI renders only after the receipt is durable.

    def fetch(self):
        value = self.rpc.call('getblocktemplate', [dict(rules=['segwit'])])
        template = Template(value, self.script, 'wallet-'+str(self.serial))
        self.serial += 1
        return template

    def start(self):
        if not self.config['network_mining_enabled']:
            raise WalletError('wallet_mining_disabled')
        address = self.rpc.call('validateaddress', [self.config['payout_address']])
        if not isinstance(address, dict) or address.get('isvalid') is not True:
            raise WalletError('wallet_payout_address_invalid')
        self.script = unhex(address.get('scriptPubKey'))
        self.current = self.fetch()  # No facade is AUTHORIZED before verified wallet work.
        self.listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.listener.bind(('127.0.0.1', 0)); self.listener.listen(1); self.listener.settimeout(0.5)
        self.thread = threading.Thread(target=self.serve, name='owned-gpu-wallet-adapter', daemon=True)
        self.thread.start()
        return self.pool_config(self.listener.getsockname()[1])

    def pool_config(self, port):
        return dict(schema='riecoin-pool-config-v1', network='mainnet', host='127.0.0.1', port=port,
                    payout_address=self.config['payout_address'], username=self.username, password=self.password,
                    gpu_uuid='', gpu_pci='', network_mining_enabled=self.config['network_mining_enabled'],
                    minimum_prime_count=7, observability_gate='ready-full-horizon-network-runtime')

    def install(self, template, clean):
        if clean:
            self.jobs.clear()
        self.jobs[template.job_id] = template
        self.current = template
        return template.notify(clean)

    def handle(self, request, extra_nonce1, authorized):
        request_id = request.get('id')
        if type(request_id) is not int or not isinstance(request.get('params'), list):
            raise WalletError('local_wallet_protocol_invalid_request')
        method, params = request.get('method'), request['params']
        response = dict(id=request_id, result=None, error=None)
        if method == 'mining.subscribe':
            response['result'] = [[], extra_nonce1.hex(), 8]
            return [response], authorized
        if method == 'mining.authorize':
            authorized = (len(params) == 2 and isinstance(params[0], str) and isinstance(params[1], str) and
                          hmac.compare_digest(params[0], self.username) and hmac.compare_digest(params[1], self.password))
            response['result'] = authorized
            # Reconnecting must refresh work before issuing an authorization ACK.
            return [response, self.install(self.fetch(), True)] if authorized else [response], authorized
        if method != 'mining.submit' or not authorized or len(params) != 5:
            raise WalletError('local_wallet_protocol_unexpected_method')
        username, job_id, extra_nonce2, ntime, nonce = params
        if not isinstance(username, str) or not hmac.compare_digest(username, self.username):
            raise WalletError('local_wallet_protocol_account_mismatch')
        template = self.jobs.get(job_id)
        if template is None:
            response.update(result=False, error=[21, 'stale wallet job', None])
            return [response], authorized
        block = template.block(extra_nonce1, unhex(extra_nonce2, 8), ntime, nonce)
        block_id = sha256d(block[:112])[::-1].hex()
        submission_fields = dict(block_id=block_id, height=template.height, request_id=request_id,
                                 pool_job_id=job_id, extra_nonce2=extra_nonce2, nonce_v1_uint256_hex=nonce)
        if block_id in self.seen:
            response.update(result=False, error=[20, 'duplicate local block attempt', None])
            return [response], authorized
        # Refresh parent identity immediately before submission; old parents never submit.
        latest = self.fetch()
        if (latest.previous != template.previous or latest.height != template.height or
                latest.bits != template.bits or latest.pattern != template.pattern):
            self.record('wallet_block_stale_local', **submission_fields)
            response.update(result=False, error=[21, 'stale wallet parent', None])
            return [self.install(latest, True), response], authorized
        self.seen.add(block_id)  # Never blindly retry even after an unknown RPC outcome.
        attempt = {}
        def before_send(rpc_id):
            attempt['rpc_id'] = rpc_id
            self.record('wallet_block_submitted', **submission_fields, rpc_request_id=rpc_id)
        try:
            result = self.rpc.call('submitblock', [block.hex()], before_send)
            if result is None:
                self.record('wallet_block_accepted', **submission_fields, rpc_request_id=attempt.get('rpc_id'))
                response['result'] = True
            elif isinstance(result, str):
                self.record('wallet_block_rejected', **submission_fields, rpc_request_id=attempt.get('rpc_id'))
                response.update(result=False, error=[20, 'wallet rejected block', None])
            else:
                raise UnknownSubmission('wallet_submit_outcome_unknown')
        except UnknownSubmission:
            self.record('wallet_block_unknown', **submission_fields, rpc_request_id=attempt.get('rpc_id'))
            raise  # Socket closes WITHOUT an invented negative ACK; backend pending stays unknown.
        except WalletError:
            self.record('wallet_submit_rpc_error', **submission_fields, rpc_request_id=attempt.get('rpc_id'))
            response.update(result=False, error=[20, 'correlated wallet RPC error', None])
        return [response], authorized

    def serve(self):
        try:
            while not self.closed.is_set():
                try:
                    self.client, _ = self.listener.accept()
                except socket.timeout:
                    continue
                self.client.settimeout(0.5)
                extra_nonce1, authorized, buffered = secrets.token_bytes(4), False, b''
                last_poll = time.monotonic()
                with self.client:
                    while not self.closed.is_set():
                        try:
                            data = self.client.recv(65536)
                            if not data:
                                break
                            buffered += data
                        except socket.timeout:
                            pass
                        if len(buffered) > 1024*1024:
                            raise WalletError('local_wallet_protocol_frame_oversized')
                        while b'\n' in buffered:
                            line, buffered = buffered.split(b'\n', 1)
                            request = json.loads(line)
                            if not isinstance(request, dict):
                                raise WalletError('local_wallet_protocol_invalid_request')
                            messages, authorized = self.handle(request, extra_nonce1, authorized)
                            for message in messages:
                                self.client.sendall((json.dumps(message)+'\n').encode())
                        now = time.monotonic()
                        if authorized and now-last_poll >= 5:
                            latest = self.fetch(); last_poll = time.monotonic()
                            clean = (latest.previous != self.current.previous or latest.bits != self.current.bits or
                                     latest.height != self.current.height or latest.pattern != self.current.pattern)
                            # Keep the active transaction set/time immutable on the same
                            # parent. Native ExtraNonce2 allocations still create unique
                            # targets. No timed eviction can discard a long-stage proof.
                            if clean:
                                message = self.install(latest, clean)
                                self.client.sendall((json.dumps(message)+'\n').encode())
                self.client = None
        except Exception as error:
            if not self.closed.is_set():
                self.failure = 'wallet_submit_outcome_unknown' if isinstance(error, UnknownSubmission) else 'wallet_adapter_stopped_safely'
        finally:
            self.closed.set()
            if self.listener is not None:
                self.listener.close()

    def close(self):
        self.closed.set()
        for connection in (self.client, self.listener):
            if connection is not None:
                try:
                    connection.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
                connection.close()
        if self.thread is not None and self.thread is not threading.current_thread():
            self.thread.join(timeout=2)
