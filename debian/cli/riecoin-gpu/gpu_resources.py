"""Configuration-first GPU identity and isolated telemetry projection."""
from collections import deque, OrderedDict
import math


def inventory_devices(rows):
    """Unsupported and unused GPUs are still inventory, not hidden resources."""
    inventory = sorted((dict(row) for row in rows), key=lambda row: int(row['index']))
    if len({row['uuid'] for row in inventory}) != len(inventory) or len({row['index'] for row in inventory}) != len(inventory):
        raise ValueError('GPU inventory contains duplicate identities')
    for number, row in enumerate(inventory, 1):
        row.update(device_id=number, selected=False, state='UNUSED')
    return inventory


def plan_devices(rows, resource=None):
    """Keep complete inventory; user IDs are not CUDA/driver indices."""
    if resource is None:
        resource = {'count': 'auto', 'devices': [{'id': 'all'}]}
    if not isinstance(resource, dict) or set(resource) != {'count', 'devices'}:
        raise ValueError('gpu must contain only count and devices')
    count, entries = resource['count'], resource['devices']
    if count != 'auto' and (type(count) is not int or count < 1):
        raise ValueError('gpu.count must be auto or a positive integer')
    if not isinstance(entries, list) or not entries:
        raise ValueError('gpu.devices must be a nonempty list of {id: ...}')
    if any(not isinstance(entry, dict) or set(entry) != {'id'} for entry in entries):
        raise ValueError('each gpu.devices entry must contain only id')
    inventory = inventory_devices(rows)
    if not inventory:
        raise ValueError('no NVIDIA GPU detected (NVIDIA driver)')
    ids = [entry['id'] for entry in entries]
    if ids == ['all']:
        amount = len(inventory) if count == 'auto' else count
        if amount > len(inventory):
            raise ValueError('gpu.count exceeds detected inventory')
        selected = inventory[:amount]
    else:
        selected = []
        for identifier in ids:
            if type(identifier) is int:
                match = next((row for row in inventory if row['device_id'] == identifier), None)
            elif isinstance(identifier, str) and identifier.startswith('GPU-'):
                match = next((row for row in inventory if row['uuid'] == identifier), None)
            else:
                raise ValueError('gpu.devices id must be 1..N, a GPU- UUID, or all alone')
            if match is None:
                raise ValueError('gpu.devices id is not in the detected inventory')
            if match in selected:
                raise ValueError('gpu.devices selects the same GPU twice')
            selected.append(match)
        if count != 'auto' and count != len(selected):
            raise ValueError('gpu.count must equal the number of explicit device IDs')
        selected.sort(key=lambda row: row['device_id'])
    for row in selected:
        capability = row.get('compute')
        if not isinstance(capability, (int, float)) or isinstance(capability, bool) or not math.isfinite(capability) or capability < 8.6:
            raise ValueError('selected GPU {} requires NVIDIA compute capability >=8.6 for the CUDA engine'.format(row['device_id']))
        row.update(selected=True, state='STARTING')
    return inventory, selected


class PoolLedger:
    """Session snapshots contribute differences, never repeated totals."""
    def __init__(self):
        self.counts = dict(accepted=0, rejected=0, stale=0, errors=0, sent=0)
        self.previous = dict(self.counts)
        self.pending = 0
        self.history = deque()
        self.connected = False

    def event(self, event, now):
        if event.get('phase') == 'connected':
            self.previous = dict.fromkeys(self.previous, 0)
            self.pending = 0
            self.connected = True
        if 'submitted' not in event or 'pending_submissions' not in event:
            return
        snapshot = {key: event.get('submitted' if key == 'sent' else key) for key in self.counts}
        if any(type(value) is not int or value < 0 for value in snapshot.values()):
            raise ValueError('GPU pool ledger snapshot has invalid counters')
        if any(snapshot[key] < self.previous[key] for key in snapshot):
            raise ValueError('GPU pool counters reset without a new connection')
        delta = {key: snapshot[key] - self.previous[key] for key in snapshot}
        self.counts = {key: self.counts[key] + delta[key] for key in delta}
        self.previous = snapshot
        pending = event.get('active_pending_submissions', event['pending_submissions'])
        if type(pending) is not int or pending < 0:
            raise ValueError('GPU pool pending counter is invalid')
        self.pending = pending
        if any(delta.values()):
            self.history.append((now, delta))
        while self.history and now - self.history[0][0] > 86400:
            self.history.popleft()


FOCUS_FIELDS = ('rate', 'stage_average', 'rate_at', 'ratio', 'bits', 'r_star',
                'q7', 'state', 'prp', 'rolling_rate', 'rolling_seconds',
                'connection', 'height', 'ratios', 'ratio_stable', 'ratio_scope',
                'tuple_length', 'ifma_enabled', 'bit_kind', 'network_difficulty')


class SourceMeasure:
    """Exact delivered counter differences per announced work, not summaries."""
    def __init__(self):
        self.work = ''
        self.records = OrderedDict()
        self.retired_q0 = self.retired_prp = 0
        self.retired_prp_known = True
        self.latest = None
        self.at = None
        self.revision = 0

    def event(self, event, now):
        work = str(event.get('work_id', ''))
        if event.get('phase') == 'work_dispatched' and work:
            self.work = work
            self.latest = self.at = None
            self.records.setdefault(work, dict(q0=0, prp=0, stamp=None))
            while len(self.records) > 128:
                _, record = self.records.popitem(last=False)
                self.retired_q0 += record['q0']
                if record['prp'] is None:
                    self.retired_prp_known = False
                else:
                    self.retired_prp += record['prp']
            return
        stamp, count = event.get('bridge_elapsed_s'), event.get('q0_entered')
        if work not in self.records or type(count) is not int or count < 0 or not isinstance(stamp, (int, float)) or isinstance(stamp, bool) or not math.isfinite(stamp) or stamp <= 0:
            return
        record = self.records[work]
        if record['stamp'] is not None and (stamp < record['stamp'] or count < record['q0']):
            # A late/rewound source cannot remove already observed work.
            return
        tested = event.get('member_tested')
        physical = (isinstance(tested, list) and len(tested) == 6 and all(type(value) is int and value >= 0 for value in tested)
                    and event.get('member_tested_scope') == 'physical_prp_tests_not_prefix_survivors')
        prp = count + sum(tested) if physical else None
        if prp is not None and record['prp'] is not None and prp < record['prp']:
            return
        duplicate = stamp == record['stamp'] and count == record['q0'] and prp == record['prp']
        record.update(q0=count, prp=prp, stamp=stamp)
        if work == self.work and not duplicate:
            self.latest = dict(event)
            self.at = now
            self.revision += 1

    @property
    def q0(self):
        return self.retired_q0 + sum(record['q0'] for record in self.records.values())

    @property
    def prp(self):
        if not self.retired_prp_known or any(record['prp'] is None for record in self.records.values()):
            return None
        return self.retired_prp + sum(record['prp'] for record in self.records.values())


class CommonCuts:
    """Join completed observations on one wall clock; no rate interpolation."""
    def __init__(self):
        self.revisions = None
        self.samples = deque()
        self.suspended = False
        self.rate = self.average = self.prp = None
        self.seconds = 0.0
        self.at = 0.0

    def sample(self, measures, now, available=True):
        fresh = available and all(measure.at is not None and 0 <= now - measure.at <= 10 for measure in measures)
        if not fresh:
            self.rate = self.average = self.prp = None
            self.seconds = 0.0
            self.samples.clear()
            self.revisions = None
            self.suspended = True
            return False
        revisions = [measure.revision for measure in measures]
        if self.revisions is not None and not all(new > old for new, old in zip(revisions, self.revisions)):
            return True
        total = sum(measure.q0 for measure in measures)
        physical = [measure.prp for measure in measures]
        prp = sum(physical) if all(value is not None for value in physical) else None
        if self.samples and now <= self.samples[-1][0]:
            return True
        self.revisions = revisions
        self.samples.append((now, total, prp))
        self.at = now
        self.suspended = False
        if len(self.samples) > 1:
            before, count, physical_before = self.samples[-2]
            self.rate = (total - count) / (now - before)
            self.prp = (prp - physical_before) / (now - before) if prp is not None and physical_before is not None else None
            # Completed-cohort delivery is a step function: its value at t-60
            # is the last completed cut at/before that boundary, not a linear
            # estimate of the unobserved physical candidates in a GPU batch.
            while len(self.samples) > 2 and self.samples[1][0] <= now - 60:
                self.samples.popleft()
            before, count, _ = self.samples[0]
            self.seconds = min(60.0, now - before)
            self.average = (total - count) / self.seconds
        return True


def project(console, metadata, children, now=None):
    """R1253 supersedes focus: all selected measurements share one boundary."""
    import time
    from console import Console, measured_member_ratios
    now = time.monotonic() if now is None else now
    available = all(not child.get('exited') and child['model'].state not in ('ERROR', 'STOPPED', 'DRAINING') for child in children)
    if len(children) == 1:
        for field in FOCUS_FIELDS:
            setattr(console, field, getattr(children[0]['model'], field))
        metadata.update(gpu=children[0]['device']['name'], compute=children[0]['device']['compute'])
    else:
        cuts = getattr(console, 'gpu_common_cuts', None)
        if cuts is None:
            cuts = console.gpu_common_cuts = CommonCuts()
            console.gpu_ratio_model = Console()
            console.gpu_ratio_model.emit = lambda *_args, **_kwargs: None
        measures = [child['measure'] for child in children]
        fresh = cuts.sample(measures, now, available)
        console.rate, console.rolling_rate, console.prp = cuts.rate, cuts.average, cuts.prp
        console.rolling_seconds, console.rate_at = cuts.seconds, cuts.at
        console.state = 'MINING' if cuts.rate is not None and fresh else 'ERROR' if any(child['model'].state == 'ERROR' for child in children) else 'PREPARING'
        console.connection = children[0]['model'].connection if len({child['model'].connection for child in children}) == 1 else 'CONNECTING'
        for field in ('bits', 'height', 'network_difficulty', 'tuple_length', 'bit_kind'):
            values = [getattr(child['model'], field) for child in children]
            setattr(console, field, values[0] if all(value == values[0] for value in values) else None)
        metadata.update(gpu='{} selected / {} detected GPUs'.format(len(children), len(metadata['devices'])), compute=' / '.join(str(child['device']['compute']) for child in children))
        observed = [measured_member_ratios(measure.latest) if measure.latest else None for measure in measures]
        same_scope = all(row is not None for row in observed) and len({row[2] for row in observed}) == 1
        if fresh and same_scope:
            pairs = [(sum(row[1][i][0] for row in observed), sum(row[1][i][1] for row in observed))
                     if all(type(row[1][i][0]) is int and type(row[1][i][1]) is int for row in observed) else (None, None) for i in range(7)]
            aggregate = dict(q0_entered=pairs[0][0], q0_passed=pairs[0][1], bridge_elapsed_s=now-console.started,
                             member_prp_passed=[pair[1] for pair in pairs[1:]])
            aggregate['member_classified' if 'member_classified' in measures[0].latest else 'member_tested'] = [pair[0] for pair in pairs[1:]]
            console.gpu_ratio_model.event(aggregate)
            for field in ('ratio', 'ratios', 'ratio_stable', 'ratio_scope'):
                setattr(console, field, getattr(console.gpu_ratio_model, field))
        else:
            console.ratio = None
            console.ratios = [None] * 7
            console.ratio_stable = [False] * 7
            console.ratio_scope = 'Per-member · awaiting all selected source counters'
            for history in console.gpu_ratio_model.ratio_history:
                history.clear()
            console.gpu_ratio_model.ratio_stable = [False] * 7
        exact = [measure.latest for measure in measures]
        known_q7 = fresh and all(row and type(row.get('q7_exact')) is int and row['q7_exact'] >= 0 and isinstance(row.get('strict_prefix_counts'), list) and len(row['strict_prefix_counts']) == 8 and type(row['strict_prefix_counts'][0]) is int and row.get('q7_metric_boundary') == 'exact_before_network_submission' for row in exact)
        console.q7 = sum(row['q7_exact'] for row in exact) if known_q7 else None
        console.r_star = (sum(row['strict_prefix_counts'][0] for row in exact) / console.q7) ** (1/7) if console.q7 else None
    console.counts = {key: sum(child['ledger'].counts[key] for child in children) for key in console.counts}
    console.submitted = sum(child['ledger'].counts['sent'] for child in children)
    console.pending = sum(child['ledger'].pending for child in children)
    console.pool_history = deque(sorted((item for child in children for item in child['ledger'].history), key=lambda item: item[0]))
    console.wallet_counts = {key: sum(child['model'].wallet_counts[key] for child in children) for key in console.wallet_counts}
    console.wallet_pending = {(child['device']['device_id'], key) for child in children for key in child['model'].wallet_pending}
    console.wallet_history = deque(sorted((item for child in children for item in child['model'].wallet_history), key=lambda item: item[0]))
    known = all(isinstance(child['model'].processing_counts, list) and len(child['model'].processing_counts) == 8 and
                all(type(value) is int and value >= 0 for value in child['model'].processing_counts) for child in children)
    scopes = {child['model'].processing_scope for child in children}
    console.processing_counts = [sum(child['model'].processing_counts[i] for child in children) for i in range(8)] if known and len(scopes) == 1 else [None] * 8
    console.processing_scope = next(iter(scopes)) if known and len(scopes) == 1 else ''
    # Q/V8/V9 use the parent's canonical template+nonce ledger, not sums of
    # child ledgers which could count a replay on another GPU twice.
    for child in children:
        child['device']['state'] = 'STOPPED' if child.get('exited') else child['model'].state
