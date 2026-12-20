import pathlib,sys,io,contextlib,time,os,pty,fcntl,termios,struct,subprocess,select
root=pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'cli/riecoin-gpu'))
from console import Console
from dashboard import render,pool_values
from rich.console import Console as RichConsole
c=Console();now=time.monotonic();c.started=now-1000;c.state='MINING';c.rate=650000;c.rate_at=now;c.stage_average=380000;c.ratio=19.67
c.pool_history.extend([(now-600,dict(accepted=2)),(now-100,dict(accepted=5))]);c.counts['accepted']=7
c.rolling_rate=640000;c.rolling_seconds=60;c.prp=820000
for width,height in [(40,10),(66,44),(80,44),(100,44),(120,30),(160,45)]:
 out=io.StringIO();console=RichConsole(file=out,width=width,height=height,no_color=True,force_terminal=False)
 console.print(render(c,dict(gpu='RTX 3090',pool='pool.example:2005'),width,height,now))
 assert all(len(line)<=width for line in out.getvalue().splitlines())
 if width>=66:
  for word in ('Speed','Average','PRP/s','Accepted','Last 24 h' if width>=118 else '24 h','Stop safely','V9','Q9'):
   assert word in out.getvalue(),(width,height,word,out.getvalue())
  assert 'RECENT' not in out.getvalue() and 'stage mean' not in out.getvalue()
assert pool_values(c,'accepted',now)==['7','5','7*','7*']
print('PASS: bounded layout, accepted windows, partial flags')
master,slave=pty.openpty();before=termios.tcgetattr(slave)
fcntl.ioctl(slave,termios.TIOCSWINSZ,struct.pack('HHHH',24,80,0,0))
code='''import sys,time,termios
sys.path.insert(0,sys.argv[1])
from console import Console
c=Console();c.open_dashboard(dict(gpu='RTX 3090',pool='pool.example:2005'),'table')
end=time.monotonic()+5
while time.monotonic()<end and not c.stop_requested:c.tick();time.sleep(.05)
assert c.stop_requested,'Q was not handled'
c.close();print('TABLE_CLOSED_NORMALLY',flush=True)
'''
env=dict(os.environ,TERM='xterm-256color')
child=subprocess.Popen([sys.executable,'-c',code,sys.path[0]],stdin=slave,stdout=slave,stderr=slave,env=env)
output=bytearray();start=time.monotonic();resized=False;sent=False
while child.poll() is None and time.monotonic()-start<7:
 age=time.monotonic()-start
 if age>.5 and not resized:fcntl.ioctl(slave,termios.TIOCSWINSZ,struct.pack('HHHH',10,40,0,0));resized=True
 if age>1 and not sent:fcntl.ioctl(slave,termios.TIOCSWINSZ,struct.pack('HHHH',35,120,0,0));os.write(master,b'q');sent=True
 if select.select([master],[],[],.1)[0]:output.extend(os.read(master,65536))
child.wait(timeout=2)
while select.select([master],[],[],0)[0]:output.extend(os.read(master,65536))
after=termios.tcgetattr(slave)
assert child.returncode==0,bytes(output)
assert b'TABLE_CLOSED_NORMALLY' in output
assert (before[3]&(termios.ECHO|termios.ICANON))==(after[3]&(termios.ECHO|termios.ICANON))
os.close(master);os.close(slave)
print('PASS: real pseudoterminal, resize, Q safe-stop input, terminal restoration')
