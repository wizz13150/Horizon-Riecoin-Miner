"""Rich terminal presentation; never owns mining, proofs or pool counters."""
import atexit
import codecs
import os
import re
import sys

WINDOWS = os.name == 'nt'
if not WINDOWS:
    import select
import time

from rich import box
from rich.align import Align
from rich.console import Console as RichConsole, Group
from rich.live import Live
from rich.layout import Layout
from rich.panel import Panel
from rich.table import Table
from rich.text import Text

MUTED = 'bright_black'
DEVICE_KEYS='123456789ABCDEFGHIJKLMNPRSTUVWXYZ'


def safe(value):
    return ''.join(c for c in str(value) if c.isprintable())[:240]


def number(value):
    return '—' if value is None else '{:,.0f}'.format(value)


def compact_number(value):
    if value is None:return '—'
    scaled=value;unit=0
    suffixes=('','k','M','G','T','P','E')
    while scaled>=999.5 and unit<len(suffixes)-1:scaled/=1000;unit+=1
    if not unit:return str(value)
    digits=2 if scaled<10 else 1 if scaled<100 else 0
    return ('{:,.%df}'%digits).format(scaled).rstrip('0').rstrip('.')+suffixes[unit] if digits else '{:,.0f}'.format(scaled)+suffixes[unit]


def pool_values(model, key, now):
    elapsed = max(0, now-model.started)
    counts=model.wallet_counts if model.mining_mode=='solo' else dict(model.counts,sent=model.submitted)
    history=model.wallet_history if model.mining_mode=='solo' else model.pool_history
    values = [number(counts[key])]
    for seconds in (300, 3600, 86400):
        count = sum(delta.get(key, 0) for stamp, delta in history if 0 <= now-stamp <= seconds)
        values.append(number(count)+('*' if elapsed < seconds else ''))
    return values


def metric(title, value, detail, height=5):
    body=Text(value,style='bold cyan',justify='center')
    if detail:
        rows=[body,Text(detail,style=MUTED,justify='center')]
        if height>=5:rows.insert(0,Text(''))
        body=Group(*rows)
    return Panel(Align.center(body,vertical='middle',height=height-2),height=height,
                 title=Text(title, style='bold white'), title_align='center',
                 border_style=MUTED, box=box.ROUNDED, padding=(0, 1))


def render(model, metadata, width=100, height=30, now=None):
    """Pure bounded Rich layout: independently testable without GPU or terminal."""
    now = time.monotonic() if now is None else now
    elapsed = max(0, int(now-model.started))
    duration = '{:02d}:{:02d}:{:02d}'.format(elapsed//3600, elapsed//60 % 60, elapsed % 60)
    fresh = model.rate is not None and now-model.rate_at <= 10 and model.state == 'MINING'
    color = 'green' if model.state == 'MINING' else 'red' if model.state == 'ERROR' else 'yellow'
    engine = safe(metadata.get('engine', 'GPU'))
    title = Text.assemble(('HORIZON', 'bold cyan'), ('  /  RIECOIN '+engine, 'bold white'),
                          ('   RC9', MUTED))
    status = Text.assemble((safe(model.state), 'bold '+color), ('   '+duration, 'white'))
    header = Table.grid(expand=True)
    header.add_column(ratio=1); header.add_column(justify='right')
    header.add_row(title, status)
    intro = Panel(header, border_style='cyan', box=box.ROUNDED, padding=(0, 1))
    columns=4 if width>=118 else 2
    network_height=5 if width>=118 else 7
    cpu_inventory=model.cpu_packages if engine=='CPU' and len(model.cpu_packages)>1 else []
    gpu_inventory=metadata.get('devices',[]) if engine=='GPU' and len(metadata.get('devices',[]))>1 else []
    device_count=len(model.cpu_packages) if engine=='CPU' else len(metadata.get('devices',[]))
    inventory_present=bool(cpu_inventory or gpu_inventory)
    inventory_columns=2 if width>=118 else 1
    inventory_rows=(device_count+inventory_columns-1)//inventory_columns if inventory_present else 0
    if inventory_present:network_height+=inventory_rows+1
    footer=Text.assemble((' Q / Ctrl+C ', 'bold cyan'), ('Stop safely', 'white'))
    if engine=='CPU' and callable(model.change_threads):
        footer.append('   |   + / − Threads',style='bold cyan')
        if model.thread_error:footer.append('  '+safe(model.thread_error),style='red')
    if engine=='CPU' and device_count>1:
        footer.append('   |   '+', '.join(DEVICE_KEYS[:device_count])+' '+engine,style='bold cyan')
    feedback=Text(model.thread_feedback if now<model.thread_feedback_until else '',style='yellow',no_wrap=True)
    footer_height=max(1,len(footer.wrap(RichConsole(width=width,color_system=None),width,overflow='fold')))
    footer_grid=footer
    if feedback.plain:
        if footer.cell_len+feedback.cell_len+4<=width:
            footer_grid=Table.grid(expand=True,padding=(0,1))
            footer_grid.add_column(ratio=1);footer_grid.add_column(justify='right',width=feedback.cell_len)
            footer_grid.add_row(footer,feedback)
        else:
            footer_grid=Group(footer,Align.right(feedback))
            footer_height+=1
    solo=metadata.get('mining_mode')=='solo'
    address=safe(metadata.get('mining_address','')) if solo else ''
    inner_width=max(1,width-4)
    address_text='Mining address  '+address if address else ''
    address_lines=[address_text[i:i+inner_width] for i in range(0,len(address_text),inner_width)]
    address_rows=len(address_lines)
    counter_height=4 if columns==4 else 6
    ratio_height=3 if columns==4 else 4
    span = model.rolling_seconds
    pending='Pending response  '+compact_number(len(model.wallet_pending) if solo else model.pending)
    if solo:pending+='   |   Wallet result unavailable  '+compact_number(model.wallet_counts['unknown'])
    if model.r_star is not None or model.q7 is not None:
        pending+='   |   Exact Q7 '+compact_number(model.q7)+'   r* '+number(model.r_star)
    estimate=model.ric_day_model if fresh else None
    earnings='Estimated RIC/day  '+('—' if estimate is None else '{:.2f}'.format(estimate))
    # Derive space from the actual footer, not a second approximate formula.
    # The table contributes two header rows, five data rows and two borders.
    measuring=RichConsole(width=inner_width,color_system=None)
    def footer_text(compact):
        extra=pending+('   |   ' if compact else '\n')+earnings
        if address:extra+='\n'+'\n'.join(address_lines)
        return Text(extra,style='white')
    pool_footer=footer_text(False)
    extra_rows=len(pool_footer.wrap(measuring,inner_width,overflow='fold'))
    fixed_height=3+network_height+ratio_height+counter_height+footer_height
    card_height=5
    required_height=fixed_height+card_height*(4//columns)+9+extra_rows
    if height<required_height:
        pool_footer=footer_text(True)
        extra_rows=len(pool_footer.wrap(measuring,inner_width,overflow='fold'))
        required_height=fixed_height+card_height*(4//columns)+9+extra_rows
    if height<required_height:
        # A partial average must not hide the entire dashboard for its first
        # minute. In the tight layout its observation window belongs in the
        # title, preserving the single centred value row and the same height.
        card_height=3
        required_height=fixed_height+card_height*(4//columns)+9+extra_rows
    if width < 66 or height < required_height:
        return Group(intro, Panel(Text('Enlarge the terminal to at least {} × {}.\nMining continues. Q / Ctrl+C requests a safe stop.'.format(118 if columns==4 else 66,required_height)),
                                  title='Terminal size', border_style='yellow'))
    compact_average=card_height==3 and span<60
    detail = '' if span >= 60 or compact_average else 'Observed {:.0f} s / 60 s'.format(span)
    average_title='Average · {:.0f} / 60 s'.format(span) if compact_average else 'Average · 60 s'
    cards = [metric('Speed', number(model.rate if fresh else None)+' c/s', '',card_height),
             metric(average_title, number(model.rolling_rate if fresh else None)+' c/s', detail,card_height),
             metric('PRP/s', number(model.prp if fresh else None)+' prp/s', '',card_height),
             metric('r · First member', 'r = '+('{:.2f}'.format(model.ratio) if fresh and model.ratio is not None else '—'),
                    '',card_height)]
    metrics = Table.grid(expand=True, padding=(0, 1))
    for _ in range(columns): metrics.add_column(ratio=1)
    for i in range(0, 4, columns): metrics.add_row(*cards[i:i+columns])
    results = Table(box=box.SIMPLE, expand=True, header_style='bold cyan', border_style=MUTED,
                    padding=(0, 1), show_edge=False)
    results.add_column('Wallet results' if solo else 'Pool results', ratio=2, min_width=12)
    for label in (('This run', 'Last 5 min', 'Last 1 h', 'Last 24 h') if width >= 78 else ('This run', '5 min', '1 h', '24 h')):
        results.add_column(label, justify='center', ratio=1, min_width=9, no_wrap=True)
    shares_height=height-(3+card_height*(4//columns)+network_height+ratio_height+counter_height+footer_height)
    # Exact fixed overhead: table header/separator + panel borders + footer.
    # Never permit the Layout minimum to exceed the measured viewport.
    body_height=shares_height-4-extra_rows
    result_counts=model.wallet_counts if solo else dict(model.counts,sent=model.submitted)
    for row,(key,label) in enumerate([('accepted','Accepted'), ('sent','Sent'), ('rejected','Rejected'),
                                    ('stale','Stale'), ('errors','Errors')]):
        count = result_counts[key]
        style = 'green' if key == 'accepted' else 'red' if key in ('rejected','errors') and count else 'yellow' if key == 'stale' and count else 'white'
        row_height=1 if row==0 else (body_height-1)//4+(row<=(body_height-1)%4)
        results.add_row(Align.left(Text(label,style=style),height=row_height,vertical='middle'),
                        *(Align.center(Text(v,style=style),height=row_height,vertical='middle') for v in pool_values(model,key,now)))
    pool_panel = Panel(Group(results, pool_footer), title=Text('BLOCKS' if solo else 'SHARES', style='bold white'),
                       title_align='left', border_style=MUTED, box=box.ROUNDED, padding=(0,1))
    layout = Layout()
    sections=[Layout(intro,size=3), Layout(metrics,size=card_height*(4//columns))]
    # Reserve the shares/footer before adding optional detail rows. Never let
    # fixed panel minima crop the safe-stop control on a smaller terminal.
    if height >= required_height:
        details=Table.grid(expand=True,padding=(0,2))
        details.add_column(ratio=1);details.add_column(ratio=1)
        link=Text('Connection  '+model.connection,style='green' if model.connection in ('AUTHORIZED','POOL WORK RECEIVED','WALLET READY','WALLET WORK RECEIVED') else 'yellow')
        if engine=='CPU':
            link.append('  |  IFMA ')
            link.append('CHECKING' if model.ifma_enabled is None else 'ON' if model.ifma_enabled else 'OFF',style='green' if model.ifma_enabled else 'yellow')
        endpoint=Text(('Wallet  ' if metadata.get('mining_mode')=='solo' else 'Pool  ')+safe(metadata.get('pool','—')),no_wrap=True,overflow='ellipsis')
        difficulty=('Network difficulty  {:.3f}'.format(model.network_difficulty) if model.network_difficulty is not None else '{}  {} bits'.format(model.bit_kind,model.bits or '—'))
        device=Text('Device  '+safe(metadata.get('gpu','—')),no_wrap=True,overflow='ellipsis')
        if gpu_inventory:device=Text('Devices  '+str(len(gpu_inventory))+' GPUs · total metrics')
        workers=Text('Threads  '+safe(metadata.get('threads','—'))+' / '+safe(metadata.get('threads_available','—')) if engine=='CPU' else 'CUDA capability  '+safe(metadata.get('compute','—')),no_wrap=True,overflow='ellipsis')
        if width>=118:
            details.add_row(endpoint,link)
            details.add_row(Text('Block height  '+number(model.height)),Text(difficulty))
            details.add_row(device,workers)
        else:
            details=Table.grid(expand=True)
            details.add_column()
            details.add_row(endpoint)
            details.add_row(link)
            details.add_row(Text('Block height  '+number(model.height)+'   '+difficulty))
            details.add_row(device)
            details.add_row(workers)
        device_body=details
        if cpu_inventory:
            inventory=Table.grid(expand=True,padding=(0,2))
            for _ in range(inventory_columns):inventory.add_column(ratio=1,justify='center')
            entries=[]
            for row in cpu_inventory:
                key=row['package_id'];requested=model.cpu_targets.get(key,row['requested'])
                label='CPU '+str(row['device_id'])
                if not row.get('topology_known',True):label+=' (?)'
                if key==model.cpu_focus:label='['+label+']'
                text=label+'   '+str(row['requested'])+' / '+str(row['capacity'])+' threads'
                if not row['eligible']:text+='   unused'
                elif requested!=row['requested']:text+=' → '+str(requested)
                entries.append(Text(text,style='bold cyan' if key==model.cpu_focus else 'white' if row['requested'] else 'yellow'))
            for index in range(0,len(entries),inventory_columns):inventory.add_row(*entries[index:index+inventory_columns])
            summary=Text('CPUs  '+str(sum(row['requested']>0 for row in cpu_inventory))+' / '+str(len(cpu_inventory)),justify='center')
            device_body=Group(details,summary,inventory)
        elif gpu_inventory:
            inventory=Table.grid(expand=True,padding=(0,2))
            for _ in range(inventory_columns):inventory.add_column(ratio=1,justify='center')
            entries=[]
            for row in gpu_inventory:
                label='GPU '+str(row['device_id'])
                state=safe(row.get('state','selected' if row.get('selected') else 'unused'))
                text=label+'   '+state+'   '+safe(row.get('name','—'))
                entries.append(Text(text,style='white' if row.get('selected') else 'yellow',no_wrap=True,overflow='ellipsis'))
            for index in range(0,len(entries),inventory_columns):inventory.add_row(*entries[index:index+inventory_columns])
            summary=Text('GPUs  '+str(sum(bool(row.get('selected')) for row in gpu_inventory))+' / '+str(len(gpu_inventory)),justify='center')
            device_body=Group(details,summary,inventory)
        sections.append(Layout(Panel(device_body,title='NETWORK & DEVICE',title_align='left',border_style=MUTED,box=box.ROUNDED),size=network_height))
    ratios=Table.grid(expand=True,padding=(0,1))
    ratio_columns=7 if columns==4 else 4
    for _ in range(ratio_columns):ratios.add_column(ratio=1,justify='center')
    cells=[]
    for i,value in enumerate(model.ratios):
        ratio_text=Text()
        ratio_text.append('r{} '.format(i+1),style='white')
        ratio_text.append('—' if value is None else '{:.2f}'.format(value),style='white' if model.ratio_stable[i] else MUTED)
        cells.append(ratio_text)
    for index in range(0,7,ratio_columns):ratios.add_row(*cells[index:index+ratio_columns])
    sections.append(Layout(Panel(ratios,title='ALL r',title_align='left',border_style=MUTED,box=box.ROUNDED),size=ratio_height))
    checkpoints=Table.grid(expand=True,padding=(0,1))
    checkpoint_columns=10 if columns==4 else 5
    for _ in range(checkpoint_columns):checkpoints.add_column(ratio=1,justify='center')
    cells=[Text.assemble(('V{} '.format(i),'white'),(compact_number(value),'bold cyan' if value is not None else MUTED))
           for i,value in enumerate(model.processing_counts+model.extension_counts)]
    qualified=[Text.assemble(('Q{} '.format(i),'white'),(compact_number(value),'bold cyan' if value is not None else MUTED))
               for i,value in enumerate(model.validated_counts)]
    for index in range(0,10,checkpoint_columns):
        checkpoints.add_row(*cells[index:index+checkpoint_columns])
        if checkpoint_columns==5:checkpoints.add_row(*qualified[index:index+checkpoint_columns])
    if checkpoint_columns==10:checkpoints.add_row(*qualified)
    counter_panel=Panel(checkpoints,title='CUMULATIVE COUNTS',title_align='left',border_style=MUTED,box=box.ROUNDED,padding=(0,1))
    sections.extend([Layout(pool_panel,size=shares_height),
                     Layout(counter_panel,size=counter_height),Layout(footer_grid,size=footer_height)])
    layout.split_column(*sections)
    return layout


class TerminalKeys:
    """Incremental input: keep escape packets atomic, never scan their payload."""
    def __init__(self,device_count=0):
        self.decoder=codecs.getincrementaldecoder('utf-8')('replace')
        self.buffer=''
        self.pasting=False
        self.device_count=device_count

    @staticmethod
    def character(key):
        if key.isdecimal():
            number=int(key)
            if 1<=number<=9:return 'device:'+str(number)
        if key in ('+','=','＋'):return 1
        if key in ('-','_','−','－'):return -1
        if key in ('q','Q','\x03'):return 'stop'
        if len(key)==1 and key.upper() in DEVICE_KEYS[9:]:return 'device:'+str(DEVICE_KEYS.index(key.upper())+1)
        if key in '&é\"\'(èç':return 'device:'+str({'&':1,'é':2,'\"':3,"'":4,'(':5,'è':7,'ç':9}[key])

    def sequence(self,packet):
        if packet=='\x1b[200~':self.pasting=True;return
        if packet=='\x1b[201~':self.pasting=False;return
        if self.pasting:return
        if packet in ('\x1bOk','\x1bOm'):return 1 if packet.endswith('k') else -1
        try:
            if packet.endswith('_'):
                vk,scan,code,down,control,repeat=map(int,packet[2:-1].split(';'))
                if not down:return
                if control&12 and vk==67:return 'stop'
                if control&15:return
                command=None
                if scan==7 and code==54 and control&16:command='device:6' if self.device_count>=6 else -1
                elif 49<=vk<=57 or 97<=vk<=105:command='device:'+str(vk-(48 if vk<=57 else 96))
                elif vk in (107,187):command=1
                elif vk in (109,189):command=-1
                # French AZERTY Shift+6 is the physical minus key. A keypad6
                # or unshifted QWERTY6 is not treated as a thread command.
                else:command=self.character(chr(code))
                return (command,max(1,min(repeat,1024))) if command is not None else None
            if packet.endswith('u') and not packet.startswith('\x1b[?'):
                fields=packet[2:-1].split(';')
                codes=[int(code) for code in fields[0].split(':') if code]
                modifiers=fields[1].split(':') if len(fields)>1 else ['1']
                if len(modifiers)>1 and modifiers[1]=='3':return
                bits=int(modifiers[0])-1
                if bits&4 and codes[0] in (67,99):return 'stop'
                if bits&~1:return
                if codes[0] in (57413,57415):return 1
                if codes[0]==57412:return -1
                for code in codes[:2]:
                    command=self.character(chr(code))
                    if command is not None:return command
            if packet.endswith('~'):
                fields=packet[2:-1].split(';')
                if len(fields)==3 and fields[0]=='27':return self.character(chr(int(fields[2])))
        except (ValueError,OverflowError):return

    def feed(self,data):
        self.buffer+=self.decoder.decode(data)
        commands=[]
        while self.buffer:
            if self.buffer.startswith('\x1b['):
                match=re.match(r'\x1b\[[ -?]*[@-~]',self.buffer)
                if not match:
                    if len(self.buffer)>2048:self.buffer=''
                    break
                packet=match.group(0);self.buffer=self.buffer[len(packet):]
                command=self.sequence(packet)
            elif self.buffer.startswith('\x1bO'):
                if len(self.buffer)<3:break
                command=self.sequence(self.buffer[:3]);self.buffer=self.buffer[3:]
            elif self.buffer[0]=='\x1b':
                if len(self.buffer)<2:break
                self.buffer=self.buffer[2:];command=None
            else:
                key=self.buffer[0];self.buffer=self.buffer[1:]
                command=None if self.pasting else self.character(key)
            if isinstance(command,tuple):command,repeat=command
            else:repeat=1
            if isinstance(command,str) and command.startswith('device:'):
                if self.device_count<2 or int(command.split(':')[1])>self.device_count:continue
            if command is not None:commands.extend([command]*repeat)
        return commands


class Dashboard:
    def __init__(self, model, metadata, no_color=False):
        if not sys.stdout.isatty() or not sys.stdin.isatty() or (not WINDOWS and os.environ.get('TERM','dumb') == 'dumb'):
            raise RuntimeError('Table mode requires a terminal; use --console lines.')
        if WINDOWS:
            # Windows console: keys come one by one through msvcrt; Ctrl+C stays a console signal.
            import msvcrt
            self.msvcrt, termios, tty = msvcrt, None, None
        else:
            import termios
            import tty
        self.model, self.metadata = model, metadata
        self.saved = None
        self.live = None
        self.last = 0.0
        self.size = None
        self.termios = termios
        self.fd = sys.stdin.fileno()
        self.console = RichConsole(no_color=no_color, highlight=False)
        self.keys=TerminalKeys(len(model.cpu_packages) if metadata.get('engine')=='CPU' else 0)
        self.enhanced_input=False
        try:
            if not WINDOWS:
                self.saved = termios.tcgetattr(self.fd)
                tty.setcbreak(self.fd)
            self.live = Live(console=self.console, screen=True, auto_refresh=False,
                             redirect_stdout=False, redirect_stderr=False, vertical_overflow='crop')
            self.live.start()
            # Terminals that do not implement these requests retain legacy input.
            # Alternate-key reports preserve international physical-key meaning.
            if not WINDOWS:
                sys.stdout.write('\x1b[?2004h\x1b[>15u')
                if os.environ.get('WSL_INTEROP') or os.environ.get('WT_SESSION'):
                    sys.stdout.write('\x1b[?9001h')
                sys.stdout.flush();self.enhanced_input=True
            atexit.register(self.close)
            self.draw(force=True)
        except Exception:
            self.close()
            raise

    def terminal_size(self):
        """Use the real TTY viewport, never inherited COLUMNS/LINES overrides."""
        for descriptor in (self.fd,sys.stdout.fileno()):
            try:
                size=os.get_terminal_size(descriptor)
                if size.columns>0 and size.lines>0:return size
            except OSError:pass
        return self.console.size

    def draw(self, force=False):
        if self.live is None:return
        try:
            commands=[]
            if WINDOWS:
                commands=self.windows_keys()
            elif select.select([self.fd], [], [], 0)[0]:
                key = os.read(self.fd, 4096)
                if not key: self.model.closed = True
                commands=self.keys.feed(key)
            if commands:
                for command in commands:
                    if command=='stop':self.model.stop_requested=True
                    elif isinstance(command,str) and command.startswith('device:'):self.model.select_device(int(command.split(':')[1]),self.metadata)
                    elif command in (-1,1) and callable(self.model.change_threads):self.model.change_threads(command)
                if commands:force=True
            now = time.monotonic()
            size = self.terminal_size()
            if not force and size == self.size and now-self.last < 1: return
            width,height=size
            # Keep the established Live renderer, but give both its crop region
            # and the layout the same actual viewport, including after resize.
            self.console.width=width
            self.console.height=height
            self.live.update(render(self.model,self.metadata,width,height,now),refresh=True)
            self.size, self.last = size, now
        except (OSError, EOFError):
            self.model.closed = True

    def windows_keys(self):
        commands=[]
        while self.msvcrt.kbhit():
            key=self.msvcrt.getwch()
            if key in ('\x00','\xe0'):
                self.msvcrt.getwch();continue  # arrows and function keys: no command
            command=self.keys.character(key)
            if isinstance(command,str) and command.startswith('device:'):
                if self.keys.device_count<2 or int(command.split(':')[1])>self.keys.device_count:continue
            if command is not None:commands.append(command)
        return commands

    def close(self):
        try:
            if self.enhanced_input:
                self.enhanced_input=False
                sys.stdout.write('\x1b[?9001l\x1b[<u\x1b[?2004l');sys.stdout.flush()
            if self.live is not None:
                live,self.live=self.live,None
                live.stop()
        finally:
            if self.saved is not None:
                saved, self.saved = self.saved, None
                try: self.termios.tcsetattr(self.fd, self.termios.TCSANOW, saved)
                except (OSError, self.termios.error): pass
