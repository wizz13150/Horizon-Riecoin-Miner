"""Human-readable projection of network events; never a proof or metric producer."""
import json
import math
import time
import shutil
import sys
import sqlite3
from collections import deque, OrderedDict


def measured_member_ratios(event):
    """Same CPU/GPU definition; never substitute viability/discovery ratios.

    An exact composite certificate is an examined logical failure, not a
    physical PRP. Include it when the producer explicitly supplies classified
    counts, as the GUI does. Conditional populations remain producer-local.
    """
    def counter(value):return type(value) is int and value>=0
    entered,passed=event.get('q0_entered'),event.get('q0_passed')
    if not (counter(entered) and counter(passed) and passed<=entered):return None
    classified='member_classified' in event
    tests=event.get('member_classified' if classified else 'member_tested')
    positives=event.get('member_prp_passed')
    pairs=[(entered,passed)]+[(None,None)]*6
    if isinstance(tests,list) and len(tests)==6 and isinstance(positives,list) and len(positives)==6:
        for index,(tested,positive) in enumerate(zip(tests,positives)):
            if counter(tested) and counter(positive) and positive<=tested<=passed:
                pairs[index+1]=(tested,positive)
    ratios=[tested/positive if positive else None for tested,positive in pairs]
    scope='Per-member · '+('PRP or exact composite classification' if classified else 'physical PRP tests')
    return ratios,pairs,scope


class Console:
    def __init__(self, raw=False, record_proofs=True):
        self.raw = raw
        self.last_print = 0.0
        self.rate = None
        self.stage_average = None
        self.samples = deque()
        self.prp_samples = deque()
        self.rate_at = 0.0
        self.ratio = None
        self.bits = None
        self.started = time.monotonic()
        self.submitted = 0
        self.r_star = None
        self.q7 = None
        self.counts = dict(accepted=0, rejected=0, stale=0, errors=0)
        self.state = 'STARTING'
        self.closed = False
        self.dashboard = None
        self.notice = ''
        self.stop_requested = False
        self.pool_history = deque()
        self.pending = 0
        self.prp = None
        self.rolling_rate = None
        self.rolling_seconds = 0.0
        self.connection = 'CONNECTING'
        self.height = None
        self.ratios = [None]*7
        self.ratio_stable = [False]*7
        self.ratio_history = [deque(maxlen=256) for _ in range(7)]
        self.ratio_scope = 'Per-member · awaiting source counters'
        self.tuple_length = 7
        self.ifma_enabled = None
        self.bit_kind = 'Target'
        self.network_difficulty = None
        self.thread_count = None
        self.thread_capacity = None
        self.thread_pending = None
        self.thread_error = ''
        self.thread_request_id = 0
        self.cpu_packages = []
        self.cpu_targets = {}
        self.cpu_focus = None
        self.cpu_native_v2 = False
        self.thread_feedback = ''
        self.thread_feedback_until = 0.0
        self.device_focus = 1
        self.change_threads = None
        self.mining_mode = 'pool'
        self.processing_counts = [None]*8
        self.processing_work = OrderedDict()
        self.processing_totals = [0]*8
        self.processing_scope = ''
        self.validated_counts = [None]*10
        self.validated_totals = [0]*10
        self.record_proofs = record_proofs
        self.proof_db = None
        self.proof_sources = {}
        self.proof_source_count = 1
        self.extension_counts = [None,None]
        self.validated_fault = False
        self.science_missing = False
        self.wallet_counts = dict(accepted=0, rejected=0, stale=0, errors=0, sent=0, unknown=0)
        self.wallet_pending = set()
        self.wallet_seen = set()
        self.wallet_history = deque()

    def select_cpu(self,delta=1):
        available=[row['package_id'] for row in self.cpu_packages if row['eligible']]
        if not available:return
        current=available.index(self.cpu_focus) if self.cpu_focus in available else 0
        self.cpu_focus=available[(current+delta)%len(available)]

    def select_device(self,number,metadata=None):
        if self.cpu_packages:
            selected=next((row for row in self.cpu_packages if row['device_id']==number),None)
            if selected is not None:self.cpu_focus=selected['package_id'];self.device_focus=number
        elif metadata and any(row['device_id']==number for row in metadata.get('devices',[])):
            self.device_focus=number

    def processing_event(self, event):
        """Count each source snapshot once; unknown checkpoints stay unknown."""
        work=str(event.get('work_id',''))
        if event.get('phase')=='work_dispatched' and work:
            self.processing_work.setdefault(work,[0]*8)
            # Only announced jobs can contribute. A late retired snapshot is
            # ignored rather than silently counted a second time.
            while len(self.processing_work)>128:self.processing_work.popitem(last=False)
        counts=event.get('tuple_counts')
        # Native GPU telemetry uses an eight-integer CSV; CPU telemetry uses
        # a JSON array. Normalize only those two verified wire representations.
        if isinstance(counts,str):
            fields=counts.split(',') if len(counts)<=512 else []
            counts=([int(value.strip()) for value in fields]
                    if len(fields)==8 and all(value.strip().isascii() and value.strip().isdigit() for value in fields)
                    else None)
        if not (isinstance(counts,list) and len(counts)==8 and
                all(isinstance(v,int) and not isinstance(v,bool) and v>=0 for v in counts)):
            return
        if event.get('processing_counts_scope')=='run':
            self.processing_counts=list(counts)
            self.processing_scope='run'
        elif work in self.processing_work:
            previous=self.processing_work[work]
            if any(value<old for value,old in zip(counts,previous)):return
            self.processing_totals=[total+value-old for total,value,old in zip(self.processing_totals,counts,previous)]
            self.processing_work[work]=list(counts)
            self.processing_counts=list(self.processing_totals)
            self.processing_scope='work snapshots'

    def validated_event(self, event):
        """One run-wide identity ledger, including late jobs and all GPUs.

        Its temporary SQLite file is private and removed on close. A bounded
        pager cache can spill to disk; retiring a job never retires its proof
        identities. A pool ACK cannot create a verified tuple.
        """
        if not self.record_proofs or self.validated_fault:return
        phase=event.get('phase');work=event.get('work_id')
        if phase not in ('work_dispatched','science_coverage','tuple_proof_verified','share_proof_admitted'):return
        if not isinstance(work,str) or not work or len(work)>1024:return
        try:
            if self.proof_db is None:
                self.proof_db=sqlite3.connect('',isolation_level=None)
                self.proof_db.execute('PRAGMA cache_size=-512')
                self.proof_db.execute('CREATE TABLE jobs (id TEXT PRIMARY KEY) WITHOUT ROWID')
                self.proof_db.execute('CREATE TABLE proofs (template TEXT, nonce TEXT, primes INTEGER, extension INTEGER, PRIMARY KEY(template,nonce)) WITHOUT ROWID')
            db=self.proof_db
            if phase=='work_dispatched':
                db.execute('INSERT OR IGNORE INTO jobs VALUES (?)',(work,));return
            if not db.execute('SELECT 1 FROM jobs WHERE id=?',(work,)).fetchone():return
            if phase=='science_coverage':
                mask=event.get('proof_classes_coverage');extension=event.get('extension_coverage')
                if not (isinstance(mask,list) and len(mask)==8 and all(type(v) is bool for v in mask) and type(extension) is bool):return
                self.proof_sources[event.get('source_id',0)]=(mask,extension)
                if len(self.proof_sources)==self.proof_source_count:
                    for i in range(8):
                        self.validated_counts[i]=(self.validated_totals[i] if all(row[0][i] for row in self.proof_sources.values()) else None)
                    if all(row[1] for row in self.proof_sources.values()) and not self.science_missing:
                        self.validated_counts[8:10]=self.validated_totals[8:10]
                        self.extension_counts=self.validated_totals[8:10].copy()
                return
            primes=event.get('prime_count');template=event.get('template_id');nonce=event.get('nonce_v1_uint256_hex')
            full=phase=='tuple_proof_verified'
            if (type(primes) is not int or not (0 if full else 5)<=primes<=7 or not isinstance(template,str) or not template or len(template)>1024
                    or not isinstance(nonce,str) or len(nonce)!=64 or any(c not in '0123456789abcdefABCDEF' for c in nonce)
                    or event.get('proof_scope') not in ('individual_gmp32_tuple_not_stage_coverage','individual_gmp32_min5_with_holes_not_stage_coverage')):
                raise ValueError('Invalid proof counter provenance')
            extension=event.get('science_length')
            qualified=(event.get('science_qualified') is True and
                       event.get('science_scope')=='gmp64_extended_tuple_not_certificate' and
                       type(extension) is int and ((primes<7 and extension==0) or (primes==7 and 7<=extension<=9)))
            extension=extension if qualified else None
            key=(template,nonce.lower())
            previous=db.execute('SELECT primes,extension FROM proofs WHERE template=? AND nonce=?',key).fetchone()
            if previous:
                if previous[0]!=primes or (previous[1] is not None and extension is not None and previous[1]!=extension):
                    raise ValueError('Conflicting proof identity')
                if previous[1] is not None or extension is None:return
                db.execute('UPDATE proofs SET extension=? WHERE template=? AND nonce=?',(extension,*key))
            else:
                db.execute('INSERT INTO proofs VALUES (?,?,?,?)',(*key,primes,extension))
                self.validated_totals[primes]+=1
                if not self.proof_sources:self.validated_counts[5:8]=self.validated_totals[5:8]
                else:
                    for i in range(8):
                        if self.validated_counts[i] is not None:self.validated_counts[i]=self.validated_totals[i]
            if primes==7 and extension is None:self.science_missing=True
            if primes==7 and extension is not None:
                for threshold in (8,9):self.validated_totals[threshold]+=int(extension>=threshold)
            if self.science_missing:
                self.validated_counts[8:10]=[None,None];self.extension_counts=[None,None]
            elif qualified and (not self.proof_sources and self.proof_source_count==1 or
                                len(self.proof_sources)==self.proof_source_count and all(row[1] for row in self.proof_sources.values())):
                self.validated_counts[8:10]=self.validated_totals[8:10]
                self.extension_counts=self.validated_totals[8:10].copy()
        except (sqlite3.Error,ValueError):
            self.validated_fault=True;self.validated_counts=[None]*10;self.extension_counts=[None,None]

    def wallet_event(self, event, now):
        """Wallet outcomes are independent of loopback Stratum share ACKs."""
        phase=event.get('phase','')
        key=event.get('block_id',event.get('submission_id'))
        if key is None or not phase.startswith('wallet_block_'):return
        key=str(key)
        if phase=='wallet_block_submitted':
            if key in self.wallet_seen:return
            self.wallet_seen.add(key);self.wallet_pending.add(key)
            self.wallet_counts['sent']+=1
            self.wallet_history.append((now,dict(sent=1)))
            return
        outcomes={'wallet_block_accepted':'accepted','wallet_block_rejected':'rejected',
                  'wallet_block_unknown':'unknown','wallet_block_stale_local':'stale'}
        outcome=outcomes.get(phase)
        if outcome is None:return
        if outcome=='accepted' and event.get('network_block_confirmed') is not True:return
        if key not in self.wallet_pending:
            if outcome!='stale' or key in self.wallet_seen:return
            self.wallet_seen.add(key)
        else:self.wallet_pending.remove(key)
        self.wallet_counts[outcome]+=1
        self.wallet_history.append((now,{outcome:1}))

    @property
    def ric_day_model(self):
        """Upstream r^n independence model, not measured pool earnings."""
        if not self.height or self.rolling_rate is None or self.ratio is None:
            return None
        if not math.isfinite(self.ratio) or self.ratio < 1:
            return None
        try:
            reward=50*2.0**(-(self.height//840000))
            value=86400*reward*self.rolling_rate/(self.ratio**self.tuple_length)
            return value if math.isfinite(value) else None
        except (OverflowError,ZeroDivisionError):return None

    def open_dashboard(self, metadata, mode='auto', no_color=False):
        if self.raw or mode=='lines': return
        import sys
        if mode=='auto' and not (sys.stdout.isatty() and sys.stdin.isatty()): return
        try:
            from dashboard import Dashboard
            self.dashboard=Dashboard(self,metadata,no_color)
        except Exception as error:
            if mode=='table': raise ValueError('Table unavailable: '+str(error)+'. On Linux install python3-rich (the Windows package carries it), or use --console lines.') from error
            self.emit('Table unavailable; using line output.')

    def close(self):
        if self.dashboard: self.dashboard.close(); self.dashboard=None
        if self.proof_db:self.proof_db.close();self.proof_db=None

    def event(self, event):
        # An allow-list keeps account/proof payloads out of the terminal.
        keys = ('phase', 'terminal_status', 'e2e_c_s', 'prp_per_second',
                'accepted', 'rejected', 'stale', 'errors', 'target_bits', 'r',
                'network_block_confirmed','block_id','submission_id')
        safe = {k: event[k] for k in keys if k in event}
        if self.raw:
            if safe:
                self.emit(json.dumps(safe), structured=True)
            return
        phase = str(event.get('phase', ''))
        self.processing_event(event)
        self.validated_event(event)
        self.wallet_event(event,time.monotonic())
        if phase=='connected': self.connection='CONNECTED'
        if phase=='authorized': self.connection='AUTHORIZED'
        if phase in ('wallet_connected','wallet_template_received'):self.connection='WALLET READY'
        if phase=='reconnecting': self.connection='RECONNECTING'; self.state='CONNECTING'
        if phase=='session_ended': self.connection='DISCONNECTED'
        if isinstance(event.get('height'),int): self.height=event['height']
        if event.get('ifma_checked') is True and isinstance(event.get('ifma_enabled'),bool):
            self.ifma_enabled=event['ifma_enabled']
        if isinstance(event.get('network_difficulty'),(int,float)) and event['network_difficulty']>0:
            self.network_difficulty=event['network_difficulty']
        if isinstance(event.get('tuple_length'),int) and 2<=event['tuple_length']<=32:
            self.tuple_length=event['tuple_length']
        if phase == 'work_dispatched':
            self.rate = self.ratio = self.r_star = self.q7 = None
            self.stage_average = None
            self.rolling_rate = self.prp = None
            self.rolling_seconds = 0.0
            self.samples.clear()
            self.prp_samples.clear()
            self.ratios=[None]*7
            self.ratio_stable=[False]*7
            for history in self.ratio_history:history.clear()
        if isinstance(event.get('target_bits'), int) and event['target_bits'] != self.bits:
            self.bits = event['target_bits']
            self.emit('Network work: {} bits'.format(self.bits))
        if isinstance(event.get('candidate_bits'),int) and event['candidate_bits'] != self.bits:
            self.bits=event['candidate_bits'];self.bit_kind='Candidate width'
            self.emit('Candidate width: {} bits'.format(self.bits))
        observed=measured_member_ratios(event)
        if observed is not None:
            ratios,sample_pairs,scope=observed
            self.ratios=ratios
            self.ratio=self.ratios[0]
            if scope!=self.ratio_scope:
                for history in self.ratio_history:history.clear()
                self.ratio_stable=[False]*7
            self.ratio_scope=scope
            source_time=event.get('bridge_elapsed_s',time.monotonic())
            if not isinstance(source_time,(int,float)) or not math.isfinite(source_time):source_time=time.monotonic()
            for i,value in enumerate(self.ratios):
                history=self.ratio_history[i]
                tested,positive=sample_pairs[i]
                counts_ok=type(tested) is int and type(positive) is int and tested>=positive>0
                if value is None or not counts_ok:
                    history.clear();self.ratio_stable[i]=False;continue
                if history and (source_time<history[-1][0] or tested<history[-1][2] or positive<history[-1][3]):
                    history.clear();self.ratio_stable[i]=False
                if not history or source_time>history[-1][0]:
                    history.append((source_time,value,tested,positive))
                while len(history)>2 and history[1][0]<=source_time-60:history.popleft()
                # Color only: a sustained source-time window plus a conservative
                # counting-precision gate. Correlated cumulative samples do not
                # constitute independent evidence or prove stationarity.
                enough=len(history)>=5 and source_time-history[0][0]>=60
                values=[entry[1] for entry in history]
                precision=1.96*math.sqrt(max(0,1/positive-1/tested))
                spread=(max(values)-min(values))/min(values)
                limit=.02 if self.ratio_stable[i] else .01
                self.ratio_stable[i]=bool(enough and positive>=10000 and precision<=.02 and spread<=limit)
        elif isinstance(event.get('r'), (int,float)):
            self.ratio = event['r']
        if isinstance(event.get('r_star_q7_exact'), (int,float)):
            self.r_star = event['r_star_q7_exact']
        if isinstance(event.get('q7_exact'), int): self.q7 = event['q7_exact']
        # Stage-local zero counters must not overwrite the pool session ledger.
        if 'pending_submissions' in event and 'submitted' in event:
            old=dict(self.counts,sent=self.submitted)
            self.submitted = event['submitted']
            self.pending = event['pending_submissions']
            for key in self.counts:
                if isinstance(event.get(key), int): self.counts[key] = event[key]
            current=dict(self.counts,sent=self.submitted)
            delta={key:max(0,current[key]-old[key]) for key in current}
            if any(delta.values()): self.pool_history.append((time.monotonic(),delta))
        now = time.monotonic()
        while self.pool_history and now-self.pool_history[0][0]>86400:self.pool_history.popleft()
        while self.wallet_history and now-self.wallet_history[0][0]>86400:self.wallet_history.popleft()
        # The engines' live prp_s_secondary grows with the stage and is not a rate: PRP/s is measured below
        # from physical tests (Q0 entries plus member tests) per source second, like the multi-GPU total.
        if isinstance(event.get('e2e_c_s'), (int, float)):
            self.stage_average = event['e2e_c_s']
        # Source-time deltas, never the slowly rising cold-start stage average.
        # Speed is the latest source interval without smoothing. A separately
        # labelled rolling average never replaces that latest interval.
        count=event.get('q0_entered'); stamp=event.get('bridge_elapsed_s')
        if isinstance(count,(int,float)) and isinstance(stamp,(int,float)):
            if self.samples and (stamp < self.samples[-1][0] or count < self.samples[-1][1]):
                self.samples.clear(); self.rate=self.rolling_rate=None; self.rolling_seconds=0.0
            if not self.samples or stamp > self.samples[-1][0]:
                self.samples.append((stamp,count))
                while len(self.samples)>2 and self.samples[1][0] <= stamp-60:
                    self.samples.popleft()
                if len(self.samples)>1:
                    before,entered=self.samples[-2]
                    self.rate=(count-entered)/(stamp-before)
                    before,entered=self.samples[0]
                    if stamp-before>60:
                        t1,n1=self.samples[1]
                        entered += (n1-entered)*(stamp-60-before)/(t1-before)
                        before=stamp-60
                    self.rolling_seconds=stamp-before
                    self.rolling_rate=(count-entered)/self.rolling_seconds
                    self.rate_at=now
        tested=event.get('member_tested')
        if (type(count) is int and isinstance(stamp,(int,float)) and isinstance(tested,list) and len(tested)==6
                and all(type(value) is int and value>=0 for value in tested)
                and event.get('member_tested_scope')=='physical_prp_tests_not_prefix_survivors'):
            physical=count+sum(tested)
            if self.prp_samples and (stamp<self.prp_samples[-1][0] or physical<self.prp_samples[-1][1]):
                self.prp_samples.clear();self.prp=None
            if not self.prp_samples or stamp>self.prp_samples[-1][0]:
                self.prp_samples.append((stamp,physical))
                while len(self.prp_samples)>2:self.prp_samples.popleft()
                if len(self.prp_samples)>1:
                    (before,tests_before),(after,tests_after)=self.prp_samples
                    self.prp=(tests_after-tests_before)/(after-before)
        status = str(event.get('terminal_status', ''))
        important = phase in ('authorized', 'graceful_draining', 'share_rejected',
                              'share_stale', 'session_ended') or status == 'graceful_stopped'
        if phase in ('authorized','wallet_connected'): self.state = 'CONNECTED'
        if phase in ('work_dispatched', 'stage_started'): self.state = 'PREPARING'
        if self.rate_at == now and self.state != 'DRAINING': self.state = 'MINING'
        if phase == 'graceful_draining': self.state = 'DRAINING'
        if status == 'graceful_stopped': self.state = 'STOPPED'
        if 'error' in phase or status in ('FAIL', 'failed', 'fatal'):
            important = True; self.state = 'ERROR'
        if not important and now-self.last_print < 5: return
        rate = '{:,.0f}'.format(self.rate) if self.rate is not None and now-self.rate_at <= 10 else '--'
        ratio = '{:.2f}'.format(self.ratio) if self.ratio is not None and now-self.rate_at <= 10 else '--'
        elapsed=int(now-self.started)
        prefix='[{:02d}:{:02d}:{:02d}] '.format(elapsed//3600,elapsed//60%60,elapsed%60)
        outcomes=self.wallet_counts if self.mining_mode=='solo' else dict(self.counts,sent=self.submitted)
        fields=[self.state, 'Speed '+rate+' c/s', 'r = '+ratio,
                '{} {}/{}'.format('Blocks' if self.mining_mode=='solo' else 'Sh',outcomes['accepted'],outcomes['sent']),
                'R/S/E {}/{}/{}'.format(outcomes['rejected'],outcomes['stale'],outcomes['errors'])]
        if self.mining_mode=='solo':fields.append('Unknown '+str(outcomes['unknown']))
        if self.rolling_rate is not None: fields.append('avg60s {:,.0f}'.format(self.rolling_rate))
        if self.ric_day_model is not None: fields.append('RIC/day model {:.2f}'.format(self.ric_day_model))
        if self.bits is not None: fields.append(str(self.bits)+'b')
        if self.ifma_enabled is not None:fields.append('IFMA '+('ON' if self.ifma_enabled else 'OFF'))
        if self.r_star is not None: fields.append('r* {:.2f}'.format(self.r_star))
        if self.q7 is not None: fields.append('Q7 '+str(self.q7))
        width=max(40,shutil.get_terminal_size((110,25)).columns-1)
        while len(prefix+' '.join(fields))>width and len(fields)>6:fields.pop()
        self.emit(prefix+' '.join(fields))
        self.emit('r1–r7 '+ ' | '.join('{:.2f}'.format(v) if v is not None else '—' for v in self.ratios)+' · '+self.ratio_scope)
        self.last_print = now

    def tick(self):
        if self.dashboard:self.dashboard.draw()
        if not self.raw and time.monotonic()-self.last_print >= 5:
            self.event({})

    def emit(self, text, structured=False):
        if self.closed: return
        if self.dashboard:
            if not text.startswith('['): self.notice=text
            self.dashboard.draw()
            return
        try: print(text, flush=True, file=sys.stderr if self.raw and not structured else sys.stdout)
        except (BrokenPipeError, OSError): self.closed = True
