#!/usr/bin/env python3
# Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
# SPDX-License-Identifier: GPL-3.0-or-later

"""The lab of lab.py with a real Windows as the PC of Bob. Needs KVM,
a Windows image with OpenSSH (PowerShell, user ia) and:
  tests/winlab.sh KIND BUILD_DIR [CASE...]      KIND: win11 win10 win10-32
WINVMS contains the VM folders, each with base.qcow2 and ssh/id_ed25519.
Set WINSETUP to an installer to test a release instead of loose binaries. Then
Ana needs the Elo of that release too, or they do not connect (see src/pass.h):
WINFRIEND is its elod for Linux, and beside it elod-user, built with its pass.
The image is only read: what happens goes to a file that is thrown away."""
import base64, os, re, shutil, signal, socket, sys
KIND, BUILD = sys.argv[1:3]; PICK = sys.argv[3:]
sys.argv = [sys.argv[0], os.environ.get('WINFRIEND') or BUILD + '/elod', *PICK]
from lab import *
import lab
VMS = os.environ['WINVMS']; WORK = os.environ['WINWORK']; SETUP = os.environ.get('WINSETUP')
HOME = {'win11': 'win11-ia', 'win10': 'win10-64', 'win10-32': 'win10-32'}[KIND]; ARCH = 'i686' if KIND == 'win10-32' else 'x86_64'
KEY = f'{VMS}/{HOME}/ssh/id_ed25519'; DISK = f'{WORK}/{KIND}-{os.getpid()}.qcow2'
OPT = ['-F', 'none', '-i', KEY, '-o', 'StrictHostKeyChecking=no', '-o', 'UserKnownHostsFile=/dev/null', '-o', 'LogLevel=ERROR', '-o', 'ConnectTimeout=5',
       '-o', 'ControlMaster=auto', '-o', f'ControlPath={T}/cm', '-o', 'ControlPersist=600']
EXE = r'C:\Program Files\Elo\elod.exe'; TOOL = r'C:\testes\wintool.exe'

def win(c, ok=True, t=60):
    if '"' in c: c = 'powershell -NoProfile -EncodedCommand ' + base64.b64encode(("$ProgressPreference='SilentlyContinue'; " + c).encode('utf-16-le')).decode() # quotes do not get through SSH
    r = sp.run(['ssh', *OPT, '-p', '2200', 'ia@127.0.0.1', c], capture_output=True, timeout=t)
    o = r.stdout.decode('utf-8', 'replace').replace('\r', '')
    if ok and r.returncode: raise SystemExit(f'windows: {c[:200]}\n{o}{r.stderr.decode("utf-8", "replace")}'[:900])
    return o
def put(*f, to='C:/testes/'): sp.run(['scp', '-q', *OPT, '-P', '2200', *f, f'ia@127.0.0.1:{to}'], check=True)
def q(a): return "'" + a.replace("'", "''") + "'"
def tool(*a, **k): return win(f'& {TOOL} ' + ' '.join(q(str(x)) for x in a), **k).strip()
def tool_bg(*a):
    p = sp.Popen(['ssh', *OPT, '-p', '2200', 'ia@127.0.0.1', f'& {TOOL} ' + ' '.join(q(str(x)) for x in a)], stdout=sp.PIPE, stderr=sp.STDOUT, text=True)
    l = p.stdout.readline().strip()
    if l != 'ready': raise SystemExit(f'wintool {a}: {l}')
    return p
def tool_end(): win('Get-Process wintool -ErrorAction SilentlyContinue | Stop-Process -Force', ok=False)

def boot():
    sp.run(['qemu-img', 'create', '-q', '-f', 'qcow2', '-b', f'{VMS}/{HOME}/base.qcow2', '-F', 'qcow2', DISK], check=True)
    sh('ip link set lo up; ip link add br0 type bridge; ip link set br0 up; ip tuntap add tapb mode tap; ip link set tapb master br0 up')
    nic = 'e1000e' if KIND == 'win11' else 'e1000'
    c = ['setpriv', '--pdeathsig', 'KILL', 'nice', 'qemu-system-x86_64', '-rtc', 'base=localtime', '-display', 'none', '-vga', 'std', '-qmp', f'unix:{T}/qmp,server,nowait', '-m', '3072',
         '-device', 'qemu-xhci', '-device', 'usb-tablet', '-device', 'ahci,id=ahci', '-device', 'ide-hd,drive=d0,bus=ahci.0,bootindex=1', '-nic', f'user,model={nic},restrict=on,hostfwd=tcp:127.0.0.1:2200-:22', '-netdev', 'tap,id=l,ifname=tapb,script=no,downscript=no', '-device', f'{nic},netdev=l,mac=52:54:00:e1:00:0b']
    d = f'id=d0,if=none,file={DISK},format=qcow2,cache=unsafe'
    if KIND == 'win11':
        shutil.copyfile(f'{VMS}/{HOME}/OVMF_VARS.fd', f'{T}/vars.fd')
        c += ['-machine', 'q35,accel=kvm', '-cpu', 'host,hv_relaxed,hv_spinlocks=0x1fff,hv_vapic,hv_time', '-smp', '4', '-drive', 'if=pflash,format=raw,readonly=on,file=/usr/share/edk2/x64/OVMF_CODE.4m.fd',
              '-drive', f'if=pflash,format=raw,file={T}/vars.fd', '-drive', d]
    else:
        cpu = 'SandyBridge' if KIND == 'win10-32' else 'host,hv_relaxed,hv_spinlocks=0x1fff,hv_vapic,hv_time'
        c += ['-machine', 'pc,accel=kvm', '-cpu', cpu, '-smp', '4,sockets=1,cores=2,threads=2', '-drive', d]
    p = sp.Popen(c, stdout=open(f'{T}/qemu.log', 'w'), stderr=sp.STDOUT); t = time.time()
    while time.time() - t < 60:
        if p.poll() is not None: raise SystemExit('qemu: ' + open(f'{T}/qemu.log').read())
        try:
            why = sp.run(['ssh', *OPT, '-p', '2200', 'ia@127.0.0.1', 'echo ready'], capture_output=True, text=True, timeout=8)
            if 'ready' in why.stdout: break
        except sp.TimeoutExpired as e: why = e
        time.sleep(1)
    else: raise SystemExit(f'Windows does not answer: {why}\n' + open(f'{T}/qemu.log').read())
    print(f'INFO {KIND} is up in {time.time() - t:.0f} s', flush=True); return p
def prepare():
    win(r'New-Item -ItemType Directory -Force C:\testes | Out-Null')
    win('New-Item -Force HKLM:/SYSTEM/CurrentControlSet/Control/Network/NewNetworkWindowOff | Out-Null') # Windows 10 asks about each new network, over everything
    put(f'{BUILD}/win/{ARCH}/wintool.exe')
    if SETUP:
        put(SETUP, to='C:/testes/setup.exe')
        installed = win(r'''$p = Start-Process "C:\testes\setup.exe" /S -Wait -PassThru
if ($p.ExitCode -ne 0) { throw "Installer returned $($p.ExitCode)" }
$folder = "C:\Program Files\Elo"
foreach ($name in "elo.exe","elod.exe","elo-window.exe","wintun.dll") {
    $b = [IO.File]::ReadAllBytes("$folder\$name")
    $machine = [BitConverter]::ToUInt16($b, [BitConverter]::ToInt32($b,60) + 4)
    if ($machine -ne $(if ([Environment]::Is64BitOperatingSystem) { 0x8664 } else { 0x014c })) { throw "Wrong architecture for $name" }
}
& "$folder\elod.exe" --version''', t=120).strip()
        result('installer chose ' + ARCH, installed.startswith('elo '), installed)
    else:
        put(*(f'{BUILD}/win/{ARCH}/{x}' for x in ('elod.exe', 'wintun.dll')))
        win(f'''New-Item -ItemType Directory -Force "C:\\Program Files\\Elo" | Out-Null
Copy-Item C:\\testes\\elod.exe,C:\\testes\\wintun.dll "C:\\Program Files\\Elo\\" -Force
& "{EXE}" install''')
    print(win(f'''
sc.exe config elo binPath= '\\"{EXE}\\" service -v --stay --stun 9.9.9.1=3478,9.9.9.2=3478,2a00:9::1=3478' | Out-Null
$l = Get-NetAdapter | Where-Object MacAddress -eq '52-54-00-E1-00-0B'; Rename-NetAdapter -Name $l.Name -NewName Lab
Get-NetAdapter | Where-Object Name -ne Lab | Set-NetIPInterface -InterfaceMetric 900
netsh interface ipv4 set address Lab static 192.168.1.10 255.255.255.0 192.168.1.1 | Out-Null
netsh interface ipv4 set interface Lab metric=5 dadtransmits=0 | Out-Null
netsh interface ipv6 set interface Lab dadtransmits=0 routerdiscovery=disabled | Out-Null
netsh interface ipv6 set global randomizeidentifiers=disabled | Out-Null
"INFO firewall of Windows: " + ((Get-NetFirewallProfile | ForEach-Object {{ $_.Name + "=" + $_.Enabled }}) -join " ")'''), end='')
six = None
def plug(o):
    """The cable of Bob goes to Windows instead of the network namespace."""
    global six
    ns('pb', 'ip link del eth0'); sh('ip link add vb type veth peer name lan netns rb; ip link set vb master br0 up')
    ns('rb', 'ip link set lan address 02:00:00:00:00:01'); ns('rb', 'ip addr add 192.168.1.1/24 dev lan'); ns('rb', 'ip link set lan up') # always the same router for Windows
    if o.get('v6'): ns('rb', f'ip -6 addr add {W6["b"]}:1::1/64 dev lan nodad')
    if bool(o.get('v6')) != six:
        six = bool(o.get('v6')); w = 'add' if six else 'delete'
        win(f'netsh interface ipv6 {w} address Lab {W6["b"]}:1::10/64; netsh interface ipv6 {w} route ::/0 Lab {W6["b"]}:1::1', ok=False)
_topo, _elo, _start = lab.topo, lab.elo, lab.start
def topo(A, B, C=None): _topo(A, B, C); plug(B)
def elo(s, *a, ok=True):
    if s != 'b': return _elo(s, *a, ok=ok)
    r = sp.run(['ssh', *OPT, '-p', '2200', 'ia@127.0.0.1', f'& {q(EXE)} ' + ' '.join(q(x) for x in a)], capture_output=True, timeout=30); o = r.stdout.decode().replace('\r', '')
    if ok and r.returncode: raise SystemExit(f'elo b {a}: {o}{r.stderr.decode()}')
    return o
def start(s, keep=False, name=None, **k):
    if s != 'b': return _start(s, keep=keep, name=name, **k)
    win('Stop-Service elo -ErrorAction SilentlyContinue; ' + ('' if keep else 'Remove-Item "C:\\Program Files\\Elo\\Data\\*" -ErrorAction SilentlyContinue; ') + 'Start-Service elo')
    if name: elo('b', 'name', name)
def wlog(): return win('Get-Content -Encoding UTF8 "C:\\Program Files\\Elo\\Data\\log.txt"', ok=False)
def clean():
    win('Stop-Service elo -ErrorAction SilentlyContinue', ok=False); lab_clean(); sh('ip link del vb', ok=False)
def ready(s, t=20):
    if s != 'b': return _ready(s)
    e = time.time() + t; j = None
    while time.time() < e and not (j := st('b'))['ready'] and not j['error']: time.sleep(.2)
    if not j['ready']: raise SystemExit(f'b not ready after {t} s: {j}\n' + wlog()[-3000:])
    return j
lab_clean, _ready = lab.clean, lab.ready
lab.topo, lab.elo, lab.start, lab.clean, lab.ready = topo, elo, start, clean, ready
E_, H_ = {'pcfw': 1}, {'nat': 'hard', 'pcfw': 1}
CONNECT = {'easy': (E_, E_, 'IPv4', 20), 'ipv6': (E_ | {'v6': 1}, E_ | {'v6': 1}, 'IPv6', 20), 'hard_a': (H_, E_, 'IPv4', 75), 'hard_b': (E_, H_, 'IPv4', 75),
           'tcp': (E_ | {'noudp': 1}, E_ | {'noudp': 1}, 'TCP', 45), 'tcp_one': (E_ | {'noudp': 1}, E_, 'TCP', 45)}
def connect(name):
    A, B, via, t = CONNECT[name]
    # For this case Linux has to rewrite its UDP source port. The kernel
    # refuses that in a user namespace, so run the userspace tunnel there.
    topo(A, B); start('a', name='Ana', elod=ELOD + '-user' if name == 'hard_a' else None)
    start('b', name='Zé do Windows'); pair(); r = wait_up(t)
    if not r: return result(name, False, 'no connection\n' + open(f'{T}/a.log').read()[-1500:] + '\n-- windows\n' + wlog()[-2500:])
    p = check_ping(); w = win(f"ping -n 3 -w 2000 {st('a')['ip']}", ok=False).count('TTL=')
    result(name, p == 3 and w == 3 and r[1]['via'] == via and r[1]['name'] == 'Zé do Windows', f'{r[0]:.1f}s via {r[1]["via"]}/{r[2]["via"]}, ping to Windows {p}/3, from Windows {w}/3')
    if name == 'easy': o = [st(s)['official'] for s in 'ab']; result('both have the same Elo' + (', the official one' if SETUP else ''), o == [bool(SETUP)] * 2, str(o))
def up(A=E_, B=E_):
    topo(A, B); start('a', name='Ana'); start('b', name='Bob'); pair()
    if not wait_up(20): raise SystemExit('no connection\n' + open(f'{T}/a.log').read()[-1500:] + '\n-- windows\n' + wlog()[-2500:])
    return st('a')['ip'], st('b')['ip']
def from_a(proto, ip, port):
    if proto == 'tcp': return ns('pa', f'''python3 -c "import socket;s=socket.socket();s.settimeout(1.5);
try: s.connect(('{ip}',{port})); print('open')
except Exception as e: print('shut')"''').strip()
    return ns('pa', f'''python3 -c "import socket;s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);s.settimeout(1);s.sendto(b'x',('{ip}',{port}))
try: s.recv(99); print('open')
except Exception as e: print('shut')"''').strip()
def protect():
    a, b = up(); x = [tool_bg('tcp', 8000), tool_bg('udp', 8000)]
    both = lambda: (from_a('tcp', b, 8000), from_a('udp', b, 8000))
    result('protected: closed', both() == ('shut', 'shut'), str(both()))
    elo('b', 'allow', '8000'); result('allowed: open, whatever Windows Firewall thinks', both() == ('open', 'open'), str(both()))
    elo('b', 'deny', 'udp/8000'); result('only TCP', both() == ('open', 'shut'), str(both()))
    elo('b', 'deny', '8000'); elo('b', 'open', '1'); result('open mode', both() == ('open', 'open')); elo('b', 'open', '0'); result('protected again', both() == ('shut', 'shut'))
    result('shares of Windows are not in sight', all(from_a('tcp', b, p) == 'shut' for p in (135, 139, 445, 22, 5357)))
    elo('a', 'allow', '9000'); bg('pa', 'python3 -m http.server 9000', 'h.log'); time.sleep(.5); result('Windows reaches a port of the friend', tool('try', 'tcp', a, 9000) == 'open'); result('and not a closed one', tool('try', 'tcp', a, 9001) == 'shut')
    lan = ns('rb', '''python3 -c "import socket;s=socket.socket();s.settimeout(1.5);
try: s.connect(('192.168.1.10',8000)); print('open')
except Exception as e: print('shut')"''').strip(); result('at home Windows Firewall decides as before', lan == 'shut', lan)
    ns('pa', f'ip route add 192.168.1.0/24 via {b}', ok=False); ns('pa', f'ip route add 192.168.77.0/24 via {b}')
    result('no way through this PC', from_a('tcp', '192.168.77.1', 80) == 'shut')
    tool_end()
def games():
    a, b = up(); w = tool_bg('udp', 27015); open(f'{T}/srv.py', 'w').write('''import socket
s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); s.bind(('',27016))
while 1:
    d,f=s.recvfrom(99); s.sendto(b'match '+f[0].encode(),f)'''); bg('pa', f'python3 {T}/srv.py', 'srv.log')
    open(f'{T}/home.py', 'w').write('''import socket
s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); s.bind(('',27016))
while 1:
    d,f=s.recvfrom(99); s.sendto(b'home '+f[0].encode(),f)'''); bg('rb', f'python3 {T}/home.py', 'home.log'); time.sleep(.5)
    def seek(dst): return ns('pa', f'''python3 -c "import socket;s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);s.setsockopt(1,6,1);s.settimeout(2);s.sendto(b'?',('{dst}',27015))
try: print(s.recvfrom(99))
except Exception as e: print('none')"''').strip()
    r = seek('10.66.255.255'); result('Linux finds a game on Windows', b in r and 'match ' + a in r, r)
    r = tool('seek', '10.66.255.255', 27016); result('Windows finds a game on Linux', f'{a} says match {b}' in r, r)
    r = tool('seek', '255.255.255.255', 27016); result('255.255.255.255 reaches friends', f'{a} says match {b}' in r, r); result('and still the network at home', 'says home' in r, r)
    # Minecraft, both ways
    open(f'{T}/mc.py', 'w').write(f'''import socket,struct,sys
s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
s.setsockopt(socket.IPPROTO_IP,socket.IP_MULTICAST_IF,socket.inet_aton('{a}')); s.sendto(b'[MOTD]Linux world[/MOTD][AD]1[/AD]',('224.0.2.60',4445))''')
    h = tool_bg('minecraft', 'hear'); time.sleep(.5)
    for _ in range(3): ns('pa', f'python3 {T}/mc.py'); time.sleep(.3)
    r = h.communicate(timeout=15)[0].strip(); result('a Minecraft world of Linux shows up on Windows', f'{a} says [MOTD]Linux' in r, r)
    d = bg('pa', 'python3 -c "' + "import socket\\ns=socket.socket(socket.AF_PACKET,socket.SOCK_DGRAM,socket.htons(2048)); s.bind(('elo0',0)); s.settimeout(8)\\nwhile 1:\\n    p=s.recv(2000)\\n    if p[16:20]==bytes([224,0,2,60]): print(socket.inet_ntoa(p[12:16]),p[28:]); break".replace('\\n', '\n') + '"', 'mc.log')
    time.sleep(.5); tool('minecraft', 'say'); time.sleep(.5); r = open(f'{T}/mc.log').read().strip(); result('a Minecraft world of Windows goes to friends', b in r and 'A world' in r, r); tool_end()
def back():
    a, b = up(); elo('b', 'quit'); time.sleep(1); j = st('a')['peers'][0]; result('goodbye seen at once', not j['up'] and j['hint'] == 'left', j['hint'])
    left = win('Get-NetAdapter -Name Elo -ErrorAction SilentlyContinue | Out-String', ok=False).strip(); time.sleep(1); result('the card goes away', not left, left)
    s = win('(Get-Service elo).Status').strip(); result('the service stopped by itself', s == 'Stopped', s)
    start('b', keep=True); r = wait_up(20); result('comes back without new codes', bool(r) and check_ping() == 3, f'{r and round(r[0], 1)}s')
    win('Stop-Process -Name elod -Force'); time.sleep(1); start('b', keep=True); r = wait_up(25); time.sleep(3); result('back after a crash', check_ping() == 3)
    start('b', keep=True); ready('b'); win('Disable-NetAdapter -Name Elo -Confirm:$false'); r = wait_up(25); result('the card goes away right after the start, and is made again', bool(r) and check_ping() == 3, f'{r and round(r[0], 1)}s')
    port, t = st('b')['port'], []
    for _ in range(3): # off and on again at once: the same port, so the friend finds it in a moment
        elo('b', 'off'); elo('b', 'on'); t0 = time.time(); r = wait_up(25); t.append(r and round(r[0], 1)); time.sleep(.5)
    result('off and on again', None not in t and max(t) < 6 and st('b')['port'] == port, f"{t} port {port} {st('b')['port']}")
    n = net('a'); elo('a', 'kick', n['id'], st('a')['peers'][0]['id']); time.sleep(1.5); result('removed friend is out', check_ping() == 0 and not st('b')['peers'] and net('b')['state'] == 'out')
def bridge():
    # three homes, and two of them cannot reach each other: Windows at the end of a bridge, and then as the bridge
    pr = lambda s, n: next((p for p in st(s)['peers'] if p['name'] == n), {'up': False, 'via': '', 'bridge': ''})
    def until(f, t):
        t0 = time.time()
        while time.time() - t0 < t:
            if f(): return round(time.time() - t0, 1)
            time.sleep(.3)
    def wall(x, y):
        for i, j in ((x, y), (y, x)): nft('r' + i, f"table inet wall {{ chain f {{ type filter hook forward priority -5; ip daddr {WAN[j]} drop\n}}\n}}")
    def speed(frm, to): return ns('p' + frm, f"ping -c5 -i.1 -W2 -s1200 {st(to)['ip']}", ok=False).count('bytes from')
    topo(E_, E_, E_); wall('b', 'c'); start('a', name='Ana'); start('b', name='Bob'); start('c', name='Cid')
    for s in 'abc': ready(s)
    result('off from the start', not st('b')['carry'] and not st('a')['carry'] and st('b')['meet']); elo('a', 'relay', '1'); elo('b', 'relay', '1'); elo('a', 'create', 'Ponte'); join('b'); join('c')
    t = until(lambda: pr('b', 'Cid')['via'] == 'bridge' == pr('c', 'Bob')['via'], 40); result('Windows is reached over a bridge', t is not None and pr('b', 'Cid')['bridge'] == 'Ana', f"{t}s {pr('b', 'Cid')}")
    n, w = speed('c', 'b'), win(f"ping -n 3 -w 2000 -l 1200 {st('c')['ip']}", ok=False).count('TTL='); result('ping both ways, large packets', n == 5 and w == 3, f'{n}/5 {w}/3')
    for r_ in 'bc': ns('r' + r_, 'nft delete table inet wall')
    t = until(lambda: pr('b', 'Cid')['via'] == 'IPv4' == pr('c', 'Bob')['via'], 40); result('a direct path takes over', t is not None and speed('c', 'b') == 5, f'{t}s')
    elo('a', 'relay', '0'); elo('c', 'quit'); time.sleep(1); wall('a', 'c'); start('c', keep=True)
    t = until(lambda: pr('a', 'Cid')['via'] == 'bridge' == pr('c', 'Ana')['via'], 45); n = speed('c', 'a'); result('Windows is the bridge', t is not None and pr('a', 'Cid')['bridge'] == 'Bob' and n == 5, f"{t}s ping {n}/5 {pr('a', 'Cid')}")
    result('and knows it', st('b')['carrying'] == 2 and st('b')['carry'])
def knock():
    # somebody calls all the time, also while the network card is being made; Windows Firewall would keep that away
    up(); port, t = st('b')['port'], []; win('Set-NetFirewallProfile -All -Enabled False')
    bg('rb', f"""python3 -c "import socket,time
s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
while 1: s.sendto(bytes([9]*8),('192.168.1.10',{port})); time.sleep(.0005)" """, 'knock.log')
    for _ in range(4): elo('b', 'off'); elo('b', 'on'); r = wait_up(25); t.append(r and round(r[0], 1)); time.sleep(.5)
    win('Set-NetFirewallProfile -All -Enabled True'); result('starts while somebody calls', None not in t and max(t) < 6, str(t))
def inside6():
    a, b = up(); time.sleep(3); a6, b6 = st('a')['ip6'], st('b')['ip6']
    result('Windows has an address of IPv6 in the network', b6.startswith('fd66:e10::') and st('a')['peers'][0]['ip6'] == b6, b6)
    p, w = ns('pa', f'ping -6 -c3 -i.2 -W2 {b6}', ok=False).count('bytes from'), win(f'ping -6 -n 3 -w 2000 {a6}', ok=False).count('Reply from'); result('ping over IPv6, both ways', p == w == 3, f'{p} {w}')
    def six_(): return ns('pa', f"""python3 -c "import socket
try: socket.create_connection(('{b6}',8000),1.5); print('open')
except Exception as e: print('shut')\"""").strip()
    tool_bg('tcp6', 8000); x = [six_()]; elo('b', 'allow', 'tcp/8000'); x.append(six_()); elo('b', 'deny', 'tcp/8000'); x.append(six_()); result('the protection is the same', x == ['shut', 'open', 'shut'], str(x)); tool_end()
    elo('a', 'allow', '9000'); bg('pa', 'python3 -m http.server --bind :: 9000', 'h6.log'); time.sleep(.6); x = [tool('try6', a6, 9000), tool('try6', a6, 9001)]; result('Windows reaches a port of the friend over IPv6', x == ['open', 'shut'], str(x))
    r = elo('b', 'ping', 'Ana'); result('elod ping on Windows', '4 of 4' in r, r.strip().split('\n')[-1])
def voice():
    """Answer with the same local pipe as the Windows chat, no hardware required."""
    up(); time.sleep(1.5)
    script = r'''$p = [IO.Pipes.NamedPipeClientStream]::new(".", "elo", [IO.Pipes.PipeDirection]::InOut)
$p.Connect(5000)
$writer = [IO.StreamWriter]::new($p, [Text.UTF8Encoding]::new($false))
$writer.NewLine = [string][char]10
$writer.AutoFlush = $true
$reader = [IO.StreamReader]::new($p)
$writer.WriteLine("watch")
$token = ""
while ($null -ne ($line = $reader.ReadLine())) {
    if ($line.StartsWith("voice incoming ")) {
        $token = $line.Split(" ")[3]
        $writer.WriteLine("voice answer " + $token)
    }
    if ($token -and $line -eq ("audio " + $token + " 00000001f8fffe")) {
        $writer.WriteLine("audio " + $token + " 00000002f8fffe")
        Start-Sleep -Milliseconds 350
        "received"
        break
    }
}
$p.Dispose()'''
    from concurrent.futures import ThreadPoolExecutor
    with socket.socket(socket.AF_UNIX) as k, ThreadPoolExecutor(1) as pool:
        k.connect(f'{T}/a.sock')
        k.settimeout(5)
        f = k.makefile()
        k.sendall(b'watch\n')
        p = json.loads(f.readline())['peers'][0]
        result('both have voice', p['voice'] and st('b')['peers'][0]['voice'])
        answer = pool.submit(win, script, True, 30)
        k.sendall(('voice dial '+p['id']+'\n').encode())
        end = time.time() + 20
        tag = None
        while time.time() < end:
            line = f.readline()
            if line.startswith('voice live '):
                tag = line.strip().split()[-1]
                k.sendall(('audio '+tag+' 00000001f8fffe\n').encode())
            if tag and line.strip() == 'audio '+tag+' 00000002f8fffe': break
        result('voice from Windows to Linux', bool(tag and line.strip() == 'audio '+tag+' 00000002f8fffe'))
        result('voice from Linux to Windows', answer.result().strip() == 'received')
        result('voice ends with the Windows client', any(l.startswith('voice ended ') for l in iter(f.readline, '')))

def photo():
    # Feed the Windows service through the same pipe as the window. A full
    # photo in hex is longer than the Windows command line.
    import hashlib
    up()
    def change(s, color):
        if s == 'b':
            return win('''$p = [IO.Pipes.NamedPipeClientStream]::new(".", "elo", [IO.Pipes.PipeDirection]::InOut)
$p.Connect(5000)
$line = [Text.Encoding]::ASCII.GetBytes("photo set " + ("''' + color + '''" * 9216) + [char]10)
$p.Write($line, 0, $line.Length)
[IO.StreamReader]::new($p).ReadLine()
$p.Dispose()''').strip()
        with socket.socket(socket.AF_UNIX) as c:
            c.connect(f'{T}/a.sock'); c.sendall(('photo set ' + color * 9216 + '\n').encode())
            return c.makefile().readline().strip()
    def sees(s, color):
        rgb = color * 9216
        key = hashlib.blake2b(bytes.fromhex(rgb), digest_size=16).hexdigest() if color else ''
        e = time.time() + 15
        while time.time() < e:
            if st(s)['peers'][0]['photo'] == key:
                return not color or elo(s, 'photo', 'get', key).strip() == 'pic ' + rgb
            time.sleep(.25)
        return False
    result('Windows photo on Linux', change('b', '12abcd') == 'ok' and sees('a', '12abcd'))
    result('Linux photo on Windows', change('a', 'ff2233') == 'ok' and sees('b', 'ff2233'))
    start('b', keep=True)
    result('Windows keeps its photo after restart', bool(wait_up(20)) and st('b')['photo'] == st('a')['peers'][0]['photo'] and sees('b', 'ff2233'))
    result('remove the photo', elo('b', 'photo', 'clear').strip() == 'ok' and sees('a', ''))
def chat():
    import json
    a, b = up(); time.sleep(3); k = socket.socket(socket.AF_UNIX); k.connect(f'{T}/a.sock'); k.sendall(b'watch\n'); k.settimeout(.5); d = b''; e = time.time() + 12
    elo('b', 'say', a, 'Hello from Windows'); elo('a', 'say', b, 'Hello from Linux')
    def seen(): return {(m['mine'], m['text'], m['state']) for m in (json.loads(x[5:]) for x in d.decode('utf-8', 'replace').split('\n')[:-1] if x.startswith('chat ')) if 'text' in m}
    while time.time() < e and not {(False, 'Hello from Windows', 'sent'), (True, 'Hello from Linux', 'sent')} <= seen():
        try: d += k.recv(1 << 20)
        except TimeoutError: pass
    result('messages arrive on both sides', {(False, 'Hello from Windows', 'sent'), (True, 'Hello from Linux', 'sent')} <= seen(), str(seen())); k.close()
def speed():
    a, b = up(); elo('a', 'allow', '5001'); elo('b', 'allow', '5001')
    x = tool_bg('sink', 5001); ns('pa', f'''python3 -c "import socket,time
s=socket.create_connection(('{b}',5001));e=time.time()+6;b=bytes(1<<20)
while time.time()<e: s.sendall(b)
s.close()"'''); r = x.communicate(timeout=20)[0].strip(); result('Linux to Windows', r.isdigit() and int(r) > 50, r + ' Mbit/s')
    y = bg('pa', '''python3 -c "import socket,time
s=socket.create_server(('',5001));c,_=s.accept();n=0;t=0
while 1:
    d=c.recv(1<<20)
    if not d: break
    t=t or time.time();n+=len(d)
print(round(n*8/1e6/(time.time()-t)))"''', 'sink.log'); time.sleep(.5); tool('pour', a, 5001, 6); time.sleep(.5); r = open(f'{T}/sink.log').read().strip(); result('Windows to Linux', r.isdigit() and int(r) > 50, r + ' Mbit/s')
    avg = ns('pa', f'ping -c40 -i.05 -q {b}').split('=')[1].split('/')[1]; print('INFO delay', avg, 'ms; service:', win('Get-Process elod | ForEach-Object { "$([int]($_.WorkingSet64/1kb)) kB in memory, $([int]($_.PrivateMemorySize64/1kb)) kB its own" }').strip(), flush=True)
def quiet():
    a, b = up(); t = time.time(); bad = []
    while time.time() - t < int(os.environ.get('QUIET', 60)):
        time.sleep(5)
        if not (st('a')['peers'][0]['up'] and st('b')['peers'][0]['up']): bad.append(round(time.time() - t))
    p = check_ping(); result('a long silence', not bad and p == 3, f'{bad} {p}' + ('' if p == 3 else '\n' + wlog()[-2000:]))
def qmp(*cmds):
    import json
    k = socket.socket(socket.AF_UNIX); k.connect(f'{T}/qmp'); f = k.makefile('rw'); f.readline(); r = None
    for c in ({'execute': 'qmp_capabilities'}, *cmds):
        f.write(json.dumps(c) + '\n'); f.flush()
        while 'return' not in (r := json.loads(f.readline())) and 'error' not in r: pass
    k.close(); return r
def press_(*k): qmp({'execute': 'send-key', 'arguments': {'keys': [{'type': 'qcode', 'data': x} for x in k]}}) # all together
def push_(x, y): qmp({'execute': 'input-send-event', 'arguments': {'events': [{'type': 'rel', 'data': {'axis': a, 'value': v}} for a, v in (('x', x), ('y', y))]}}) # the mouse of this machine
def looks(): # what this machine shows, as bytes
    qmp({'execute': 'screendump', 'arguments': {'filename': f'{T}/looks.ppm'}}); return open(f'{T}/looks.ppm', 'rb').read()
def alike(a, b): return len(a) == len(b) and sum(x == y for x, y in zip(a[::7], b[::7])) * 7 / len(a) # as a part of 1
def screen(name): qmp({'execute': 'screendump', 'arguments': {'filename': f'{WORK}/{name}.png', 'format': 'png'}})
def joins():
    """Windows as the owner: an invitation for one friend, the photo before the yes, and the dialogs."""
    topo(E_, E_); start('a', name='Ana'); start('b', name='Zé do Windows'); ready('a'); ready('b')
    def ask_a(l):
        with socket.socket(socket.AF_UNIX) as c: c.settimeout(5); c.connect(f'{T}/a.sock'); c.sendall((l + '\n').encode()); return c.makefile().readline().strip()
    ask_a('photo set ' + '2255ee' * 96**2); elo('b', 'create', 'Janela'); code = invite('a', 'b')
    result('another PC cannot open it', elo('b', 'paste', code, ok=False).strip() == 'err other_code')
    elo('a', 'paste', code); time.sleep(1); elo('b', 'paste', net('a')['code']); e = time.time() + 12
    while time.time() < e and not net('b')['asks'][0]['photo']: time.sleep(.2)
    k = net('b')['asks'][0]; result('name and photo before the yes', k['name'] == 'Ana' and k['photo'] == st('a')['photo'] and not st('b')['peers'] and net('a')['heard'])
    if SETUP:
        win(r"""Set-Content C:\testes\shot.cmd "set ELO_SHOT=C:\testes\w`r`nset ELO_SHOT_MS=2500`r`n`"C:\Program Files\Elo\elo-window.exe`""
schtasks /create /f /tn shot /sc once /st 00:00 /ru ia /it /tr C:\testes\shot.cmd | Out-Null; schtasks /run /tn shot | Out-Null""", ok=False); e = time.time() + 60 # the person may just be logging in
        while time.time() < e and 'True' not in win('Test-Path C:/testes/w-update.png', ok=False): time.sleep(2); win('if (-not (Get-Process elo-window -ErrorAction SilentlyContinue)) { schtasks /run /tn shot | Out-Null }', ok=False)
        sp.run(['scp', '-q', *OPT, '-P', '2200', 'ia@127.0.0.1:C:/testes/w-*.png', WORK]); result('the window shows who asks', os.path.exists(f'{WORK}/w-dialog-member-mine.png'))
    elo('b', 'admit', net('b')['id'], k['id']); result('the yes of Windows', bool(meet('ab', 20)) and check_ping() == 3)
    # and Windows as the guest: a new code each time the service starts
    was = st('b')['code']; start('b', keep=True); ready('b'); result('new code after a restart, same friends', st('b')['code'] != was and bool(meet('ab', 25)))
def desk():
    """Elo as a person has it, on the desktop of Windows; STAY seconds to look at it."""
    if not SETUP:
        put(*(f'{BUILD}/win/{ARCH}/{x}' for x in ('elo.exe', 'elo-window.exe')))
        win('Copy-Item C:\\testes\\elo.exe,C:\\testes\\elo-window.exe "C:\\Program Files\\Elo\\"')
    a, b = up()
    win('schtasks /create /f /tn elo /sc once /st 00:00 /ru ia /it /tr "\'C:\\Program Files\\Elo\\elo.exe\'" | Out-Null; schtasks /run /tn elo | Out-Null', ok=False)
    e = time.time() + 40 # the person may just be logging in
    while (n := win('(Get-Process elo,elo-window -ErrorAction SilentlyContinue).Count', ok=False).strip()) != '2' and time.time() < e: time.sleep(1)
    time.sleep(3); result('icon and window are open', n == '2', n); screen(KIND)
    print('desk:', os.getpid(), a, b, flush=True); time.sleep(int(os.environ.get('STAY', 0)))
def behind():
    """Ana and Windows behind the same router, that is all each one sees: a
    Wi-Fi for guests, or macvtap. Then they see each other again."""
    def until(f, t):
        t0 = time.time()
        while time.time() - t0 < t:
            if f(): return round(time.time() - t0, 1)
            time.sleep(.3)
    def route(): return win("(Get-NetRoute -DestinationPrefix 192.168.1.11/32 -ErrorAction SilentlyContinue | Measure-Object).Count").strip()
    via = lambda v: st('a')['peers'][0]['via'] == v == st('b')['peers'][0]['via']
    topo(E_, E_); ns('pa', 'ip link del eth0'); link('rb', 'lana', 'pa', 'eth0')
    for c in ('link set lan down', 'link set lan name lanb', 'addr flush dev lanb', 'link add lan address 02:00:00:00:00:01 type bridge', 'link set lana master lan', 'link set lanb address 02:00:00:00:00:02 master lan',
              'link set lana up', 'link set lanb up', 'addr add 192.168.1.1/24 dev lan', 'link set lan up'): ns('rb', 'ip ' + c)
    for i in ('lana', 'lanb'): ns('rb', f'bridge link set dev {i} isolated on')
    for c in ('addr add 192.168.1.11/24 dev eth0', 'link set eth0 up', 'route add default via 192.168.1.1'): ns('pa', 'ip ' + c)
    time.sleep(1); result('they cannot see each other', 'TTL=' not in win('ping -n 2 -w 700 192.168.1.11', ok=False))
    start('a', name='Ana'); start('b', name='Bob'); pair(); t = until(lambda: via('router'), 25)
    result('connected through the router', t is not None, f"{t}s {st('a')['peers'][0]['via']} {st('b')['peers'][0]['via']}" + ('' if t else '\n' + open(f'{T}/a.log').read()[-1500:] + '\n-- windows\n' + wlog()[-2500:]))
    if t is None: return
    ip, me = st('b')['ip'], st('a')['ip']; n, w = check_ping(), win(f'ping -n 3 -w 2000 {me}', ok=False).count('TTL='); result('data both ways', n == w == 3, f'{n} {w}')
    # "you could go straight there", says the router: Windows believes that from everybody
    told = lambda: int(re.search(r'IcmpOutRedirects\s+(\d+)', ns('rb', 'nstat -asz IcmpOutRedirects')).group(1))
    got = ns('pa', f'ping -c60 -i.2 -W1 {ip}', ok=False).count('bytes from'); result('a router that says "go straight" changes nothing', told() > 0 and got == 60 and via('router'), f'told {told()} times, {got} of 60')
    result('one route, for that address', route() == '1', route()); win('Stop-Process -Name elod -Force'); time.sleep(1); result('a crash leaves it', route() == '1', route())
    start('b', keep=True); t = until(lambda: via('router') and check_ping() == 3, 40); result('back after the crash', t is not None, f'{t}s')
    elo('b', 'quit'); time.sleep(1.5); result('nothing left behind', route() == '0', route())
    for i in ('lana', 'lanb'): ns('rb', f'bridge link set dev {i} isolated off')
    start('b', keep=True); t = until(lambda: via('LAN'), 25); result('they see each other: straight', t is not None and route() == '0' and check_ping() == 3, f"{t}s {st('b')['peers'][0]['via']} {route()}")
def person(name, line, high=False): # in the session of who sits there; high: as administrator
    win(f"""Set-Content C:\\testes\\{name}.cmd '{line}'; schtasks /create /f /tn {name} /sc once /st 00:00 /ru ia /it {'/rl highest ' if high else ''}/tr C:\\testes\\{name}.cmd | Out-Null; schtasks /run /tn {name} | Out-Null""", ok=False)
def there(what): return win(f'(Get-Process {what} -ErrorAction SilentlyContinue | Measure-Object).Count', ok=False).strip()
def lets_in(): # a friend, without a question, and only the icon is open
    if not SETUP:
        put(*(f'{BUILD}/win/{ARCH}/{x}' for x in ('elo.exe', 'elo-window.exe')))
        win('Copy-Item C:\\testes\\elo.exe,C:\\testes\\elo-window.exe "C:\\Program Files\\Elo\\"')
    if os.environ.get('SCALE'): person('scale', 'C:\\testes\\wintool.exe scale ' + os.environ['SCALE']); time.sleep(3) # as on most notebooks
    up(); i = st('b')['peers'][0]['id']; elo('b', 'trust', i, '3'); return i
def guest(n): # what that friend does, by its number in t_remote.cpp
    d = f'{T}/guest'; os.makedirs(d, exist_ok=True)
    return sp.Popen(f'exec ip netns exec pa env -u DISPLAY -u WAYLAND_DISPLAY DRIVES={n} ASAN_OPTIONS=detect_leaks=0 LANG=en_US.UTF-8 HOME={d} XDG_CONFIG_HOME={d} QT_QPA_PLATFORM=offscreen {BUILD}/t_remote {T}/a.sock guest {d}', shell=True, text=True, stdout=sp.PIPE, stderr=sp.STDOUT)
def remote():
    """A friend who needs no question uses this Windows: nobody opened a window, the icon lets the friend in."""
    lets_in()
    def down(): # the keys that are pressed now
        win('Remove-Item C:/testes/held.txt -ErrorAction SilentlyContinue', ok=False); person('held', 'C:\\testes\\wintool.exe held C:\\testes\\held.txt'); t = time.time()
        while 'end' not in (r := win('Get-Content C:/testes/held.txt -ErrorAction SilentlyContinue', ok=False)) and time.time() < t + 10: time.sleep(.3)
        return r.strip()
    person('tray', 'start "" "C:\\Program Files\\Elo\\elo.exe" --tray'); person('see', 'C:\\testes\\wintool.exe window C:\\testes\\seen.txt'); e = time.time() + 60 # the person may just be logging in
    while time.time() < e and (there('elo'), 'size' in win('Get-Content C:/testes/seen.txt', ok=False)) != ('1', True): time.sleep(2); person('see', 'C:\\testes\\wintool.exe window C:\\testes\\seen.txt') if there('wintool') == '0' else None; person('tray', 'start "" "C:\\Program Files\\Elo\\elo.exe" --tray') if there('elo') == '0' else None
    result('only the icon is there', (there('elo'), there('elo-window')) == ('1', '0'))
    g = guest(1)
    for x in g.stdout:
        print(x, end='', flush=True)
        if 'with nobody there' in x: time.sleep(.8); screen(KIND + '-remote') # the sign says who is there
        if 'somebody there ends it' in x:
            held = [down()]
            if os.environ.get('MENU'): person('menu', 'C:\\testes\\wintool.exe tray menu'); time.sleep(1); screen(KIND + '-remote-menu'); press_('esc'); time.sleep(.5)
            person('end', 'C:\\testes\\wintool.exe tray 101') # ID_STOP of src/win/tray.c
    result('the friend was in, until the icon ended it', g.wait(60) == 0)
    time.sleep(1); l = win('Get-Content C:/testes/seen.txt').strip().split('\n'); w, h = map(int, l[0].split()[1:]); at = [tuple(map(int, x.split()[1:])) for x in l if x.startswith('at ')]; rest = [x for x in l if x[:2] not in ('at', 'si')]
    near = lambda x, y: any(abs(p[0] - x * (w - 1)) <= 1 and abs(p[1] - y * (h - 1)) <= 1 for p in at)
    result('the mouse went where the friend moved it', all(near(*p) for p in ((.5, .5), (.1, .2), (1, 1), (0, 0), (.25, .75))), f'{w} x {h}: {at}')
    result('two buttons, the wheel and the keys', rest[:14] == ['left 1', 'left 0', 'right 1', 'right 0', 'wheel -120', 'key 1e 1', 'key 1e 0', 'key 14b 1', 'key 14b 0', 'key 145 1', 'key 145 0', 'key 1c 1', 'key 1c 0', 'key 11 1'], str(rest))
    held.append(down()); result('nothing stays pressed', held == ['57 end', 'end'], str(held))
    # somebody sits there too, with a mouse and a keyboard, and comes first
    g, n, held = guest(2), len(l), []
    for x in g.stdout:
        print(x, end='', flush=True)
        if 'moves the mouse' in x: held.append(down()); push_(30, 10); time.sleep(.5); held.append(down())
        if 'presses Ctrl and F3' in x: press_('ctrl', 'f3'); time.sleep(1); screen(KIND + '-remote-out')
    result('the friend waited, and was thrown out', g.wait(60) == 0)
    l = win('Get-Content C:/testes/seen.txt').strip().split('\n')[n:]; at = [tuple(map(int, x.split()[1:])) for x in l if x.startswith('at ')]; order = [l.index(x) if x in l else -1 for x in ('key 11 1', 'key 11 0', 'key 20 1', 'key 20 0')]
    result('what the friend held was let go when the mouse there moved', held == ['57 end', 'end'], str(held))
    result('and nothing counted until three seconds later', -1 < order[0] < order[1] < order[2] < order[3] and 'key 1f 1' not in l and near(.6, .6) and not near(.7, .7), f'{order} {[x for x in l if x[:2] != "at"]} {at[-6:]}')
    asks = lambda: st('b')['peers'][0]['trust'] == 0 and not st('a')['peers'][0]['lets']; e = time.time() + 10
    while time.time() < e and not asks(): time.sleep(.5)
    result('that friend has to ask from now on', asks() and down() == 'end')
    e = time.time() + 25
    while time.time() < e and there('elo-window') != '0': time.sleep(1)
    result('the window that nobody saw is gone', (there('elo'), there('elo-window')) == ('1', '0')); win('Get-Process wintool,elo -ErrorAction SilentlyContinue | Stop-Process -Force', ok=False)
def admin():
    """The same friend also as administrator: what Windows asks, its windows, who sits there, and the lock."""
    i = lets_in(); tray = 'start "" "C:\\Program Files\\Elo\\elo.exe" --tray'; f = lambda n: f'C:\\testes\\{n}.txt'
    def said(n, t=8): # what is in that file, once somebody wrote it
        e = time.time() + t
        while not (r := win(f'Get-Content {f(n)} -ErrorAction SilentlyContinue', ok=False).strip()) and time.time() < e: time.sleep(.4)
        return r
    hands = lambda: win("""(Get-CimInstance Win32_Process -Filter "Name='elod.exe'" | Where-Object CommandLine -like '* hands' | Measure-Object).Count""", ok=False).strip()
    ask = lambda n: person(n, f'C:\\testes\\wintool.exe ask {f(n)}')
    e = time.time() + 60 # the person may just be logging in
    while time.time() < e and there('elo') != '1': person('tray', tray); time.sleep(2)
    me = lambda: st('b')['peers'][0]
    person('sneak', f'"C:\\Program Files\\Elo\\elod.exe" admin on {i} > {f("sneak")} 2>&1'); person('sneak2', f'"C:\\Program Files\\Elo\\elod.exe" admin hands {i} 0011223344556677 > {f("sneak2")} 2>&1')
    r = said('sneak'), said('sneak2'), me()['trust_admin']; result('a program of the person cannot allow it', r == ('err denied', 'err denied', False), str(r))
    result('the friend knows that it can be allowed here', st('a')['peers'][0]['admin'] and not me()['admin'])
    g = guest(3)
    for x in g.stdout:
        print(x, end='', flush=True)
        if 'Windows asks now' in x: ask('one')
        if 'says yes' in x: time.sleep(1); screen(KIND + '-admin-asks'); r = said('one', 1); press_('alt', 'y'); result('only the yes of who sits there counted', r == '' and said('one') == 'administrator 1', r)
    result('without it the friend waited for somebody there', g.wait(60) == 0 and hands() == '0')
    elo('b', 'admin', 'on', i); result('an administrator allows it', me()['trust_admin']); g = guest(4)
    for x in g.stdout:
        print(x, end='', flush=True)
        if 'Windows asks now' in x: screen(KIND + '-admin-sign'); result('one helper, for this', hands() == '1'); ask('two')
        if 'asks once more' in x: r = said('two'); result('the yes of the friend counted', r == 'administrator 1', r); ask('three')
        if 'moves the mouse\n' in x: push_(30, 10)
        if 'window of the administrator comes' in x: result('and the no as well', said('three', 1) == ''); person('high', f'C:\\testes\\wintool.exe window {f("high")}', high=True)
        if 'mouse over it' in x: r = said('high').split('\n'); result('it took the mouse and the keys', all(k in r for k in ('left 1', 'left 0', 'key 1e 1', 'key 1e 0', 'key 2e 1', 'key 2e 0')), str(r[-12:])); push_(30, 10)
        if 'locks it' in x: win('Get-Process wintool -ErrorAction SilentlyContinue | Stop-Process -Force', ok=False); person('lock', 'rundll32.exe user32.dll,LockWorkStation')
        if 'a lock keeps me out' in x: time.sleep(1); was = looks() # the friend begins to press a moment later
        if 'keys at the lock' in x:
            screen(KIND + '-admin-locked'); r = alike(was, looks()); result('and nothing of the friend came there', r > .97, f'{r:.3f}'); press_('ret'); time.sleep(2)
            for k in 'ia': press_(k); time.sleep(.1)
            screen(KIND + '-admin-lock-open'); press_('ret')
        if 'for the last time' in x: ask('four')
        if 'at the question' in x: press_('ctrl', 'f3'); time.sleep(1); screen(KIND + '-admin-out')
    result('the friend was administrator, until who sits there ended it', g.wait(60) == 0); time.sleep(1); press_('esc')
    result('the helper is gone, and that friend has to ask', hands() == '0' and (me()['trust'], me()['trust_admin']) == (0, False), f"{hands()} {me()['trust']} {me()['trust_admin']}")
    win('Get-Process wintool,elo -ErrorAction SilentlyContinue | Stop-Process -Force', ok=False)
UI = r"""# in the session of the person: C:\testes\ui.do says NAME|TITLE|press. Finds what has this name in the windows of Elo, or only in those
# whose title begins so, waits for it, and with press clicks it as the person would. ui.txt then says where that is, as parts of the
# screen, and all the names that are in sight
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase
$A = [Windows.Automation.AutomationElement]; $all = [Windows.Automation.Condition]::TrueCondition; $do = 'C:\testes\ui.do'; $out = 'C:\testes\ui.txt'
while (1) {
    if (!(Test-Path $do)) { Start-Sleep -Milliseconds 50; continue }
    $name, $of, $press = (Get-Content $do) -split '\|'; Remove-Item $do; $end = (Get-Date).AddSeconds(12)
    do {
        $ids = @((Get-Process elo-window -ErrorAction SilentlyContinue).Id); $seen = @(); $hit = $null
        foreach ($w in $A::RootElement.FindAll('Children', $all)) {
            try {
                if ($w.Current.ProcessId -notin $ids -or ($of -and $w.Current.Name -notlike "$of*")) { continue }
                foreach ($e in $w.FindAll('Descendants', $all)) { $c = $e.Current; if ($c.IsOffscreen -or !$c.Name) { continue }; $seen += $c.Name; if ($c.Name -eq $name -and $c.IsEnabled) { $hit = $c.BoundingRectangle } }
            } catch {} # it went away meanwhile
        }
        if (!$hit) { Start-Sleep -Milliseconds 100 }
    } while (!$hit -and (Get-Date) -lt $end)
    $at = 'nowhere'
    if ($hit) {
        $s = $A::RootElement.Current.BoundingRectangle # both may be points of a screen that is not scaled: their parts are right in any case
        $at = [string]::Format([Globalization.CultureInfo]::InvariantCulture, '{0:f4} {1:f4}', ($hit.X + $hit.Width / 2) / $s.Width, ($hit.Y + $hit.Height / 2) / $s.Height)
        if ($press) { & C:\testes\wintool.exe click $at.Split(' ')[0] $at.Split(' ')[1] }
    }
    @($at) + $seen | Set-Content "$out.new" -Encoding utf8; Move-Item "$out.new" $out -Force
}
"""
def asks():
    """A friend asks for this Windows as administrator, and a person clicks here: what Elo asks, what Windows asks, the sign that both see, and what changes meanwhile."""
    i = lets_in(); elo('b', 'trust', i, '0'); me = lambda: st('b')['peers'][0]
    with open(f'{T}/ui.ps1', 'w') as o: o.write(UI)
    put(f'{T}/ui.ps1')
    def ui(name, press=True, of=''):
        r = win(f"""cd C:\\testes; Remove-Item ui.txt -ErrorAction SilentlyContinue; Set-Content ui.new '{name}|{of}|{'press' if press else ''}'; Move-Item ui.new ui.do -Force; $e = (Get-Date).AddSeconds(25)
while (!(Test-Path ui.txt) -and (Get-Date) -lt $e) {{ Start-Sleep -Milliseconds 50 }}; Get-Content -Encoding UTF8 ui.txt -ErrorAction SilentlyContinue""", ok=False).strip(); l = [x.strip() for x in r.split('\n')]
        if l[0] in ('', 'nowhere'): print(f'INFO no {name} here: {l[1:]}'); screen(f'{KIND}-asks-no-{name.split()[0]}')
        return l
    def windows(*k): # its question, and the answer
        e = time.time() + 15
        while time.time() < e and there('consent') == '0': time.sleep(.1)
        time.sleep(1); screen(f'{KIND}-asks-windows'); press_(*k); time.sleep(.6)
    def friend(name): # presses that, in the sign
        l = ui(name, False, 'Remote access')
        with open(f'{T}/guest/new', 'w') as o: o.write(l[0])
        os.rename(f'{T}/guest/new', f'{T}/guest/press'); time.sleep(.8); return ui('Hide' if name == 'No' else 'No' if name == 'Stop' else 'Show' if name == 'Hide' else 'Hide', False, 'Remote access')
    hands = lambda: win("""(Get-CimInstance Win32_Process -Filter "Name='elod.exe'" | Where-Object CommandLine -like '* hands' | Measure-Object).Count""", ok=False).strip()
    has = lambda l, t: any(t in x for x in l); admin_ = 'Also as administrator'; e = time.time() + 60 # the person may just be logging in
    while time.time() < e and there('elo-window') != '1': person('open', 'start "" "C:\\Program Files\\Elo\\elo-window.exe"'); time.sleep(3)
    person('ui', 'powershell -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File C:\\testes\\ui.ps1')
    elo('b', 'show', i); g = guest(5)
    for x in g.stdout:
        print(x, end='', flush=True)
        if 'asked as administrator' in x:
            l = ui('Accept', False); screen(f'{KIND}-asks-chat'); result('the chat says as what', has(l, 'wants to use your PC as administrator'))
            ui('Accept'); l = ui('Let in', False); screen(f'{KIND}-asks-elo'); result('so does the question of Elo', has(l, 'asks for it') and admin_ in l)
            ui('Let in'); windows('esc'); l = ui('Let in', False); screen(f'{KIND}-asks-no'); result('no to Windows: nobody is in', has(l, 'Windows did not get your yes') and hands() == '0')
            ui(admin_); ui('Let in'); windows('alt', 'y')
        if 'I press Stop' in x: l = friend('Stop'); screen(f'{KIND}-asks-sure'); result('Elo asks the friend first', has(l, 'End the access?') and hands() == '1')
        if 'then No' in x: result('and goes on', has(friend('No'), 'is using this PC as administrator'))
        if 'I hide the sign' in x: l = friend('Hide'); screen(f'{KIND}-asks-hidden'); result('only the dot is left', l[0] != 'nowhere' and not has(l, 'is using this PC'))
        if 'bring it back' in x: result('the sign is back', has(friend('Show'), 'is using this PC as administrator'))
        if 'take it away' in x: ui('Change'); ui(admin_); time.sleep(1); result('the helper goes at once', hands() == '0')
        if 'give it back' in x:
            ui(admin_); windows('esc'); l = ui('Done', False); screen(f'{KIND}-asks-change'); result('that no counts too', has(l, 'Windows did not get your yes') and hands() == '0')
            ui(admin_); windows('alt', 'y')
        if 'they press Stop' in x: ui('Done'); ui('Stop', of='Remote access')
        if 'asked without it' in x:
            ui('Accept'); l = ui('Let in', False); result('then it is not marked, and nobody asks for it', admin_ in l and not has(l, 'asks for it')); ui('Let in'); time.sleep(1); result('nor does Windows', there('consent') == '0')
    result('the friend was in twice', g.wait(60) == 0); result('nothing is allowed for good', hands() == '0' and (me()['trust'], me()['trust_admin']) == (0, False))
    win("Stop-ScheduledTask ui; Get-Process wintool,elo-window -ErrorAction SilentlyContinue | Stop-Process -Force; Get-CimInstance Win32_Process -Filter \"Name='powershell.exe'\" | Where-Object CommandLine -like '*ui.ps1*' | ForEach-Object { Stop-Process -Id $_.ProcessId -Force }", ok=False)
def again():
    """On a busy PC Windows still takes the card of before away when the service starts, and the new one goes with it."""
    topo(E_, E_); start('b', name='Bob'); ready('b'); n = int(os.environ.get('TIMES', 5))
    o = win(rf"""$bad = 0; $hit = 0; $id = 'SWD\Wintun\{{E10A7C52-3D1B-4F86-9B27-5EC041D87F13}}'; $log = "C:\Program Files\Elo\Data\log.txt"
$busy = 1..8 | ForEach-Object {{ Start-Process powershell -WindowStyle Hidden -PassThru -ArgumentList '-NoProfile','-Command','while (1) {{}}' }}
foreach ($i in 1..{n}) {{
    Stop-Service elo; Remove-Item $log -ErrorAction SilentlyContinue; $k = 0
    while ((Get-PnpDevice -InstanceId $id -ErrorAction SilentlyContinue).Present -and $k++ -lt 50) {{ Start-Sleep -Milliseconds 100 }}
    $p = Start-Process {TOOL} -WindowStyle Hidden -PassThru -ArgumentList 'unplug',$id
    Start-Sleep -Milliseconds 600; Start-Service elo; [void]$p.WaitForExit(16000); $t = Get-Date
    do {{ Start-Sleep -Milliseconds 200; $s = & "{EXE}" status | ConvertFrom-Json }} while (!$s.on -and !$s.error -and ((Get-Date) - $t).TotalSeconds -lt 15)
    Start-Sleep -Milliseconds 1500; $s = & "{EXE}" status | ConvertFrom-Json
    if ((Get-Content $log) -match 'once more') {{ $hit++ }}
    if (!$s.on) {{ $bad++; "$i " + $s.error }}
}}
$busy | Stop-Process -Force
"gone $hit times, not back $bad times"
""", t=300).strip()
    result('the card goes away while the service starts, and is made again', 'not back 0' in o and 'gone 0' not in o, f'{n} starts: ' + ', '.join(o.split('\n')))
def shell(): up(); print('shell: ' + ' '.join(['ssh', *OPT, '-p', '2200', 'ia@127.0.0.1']), os.getpid(), flush=True); time.sleep(int(os.environ.get('STAY', 3000)))
def uninstall():
    left = win(r'''$p = Start-Process "C:\Program Files\Elo\uninstall.exe" "/S /PURGE" -Wait -PassThru
if ($p.ExitCode -ne 0) { throw "Uninstaller returned $($p.ExitCode)" }
if (Test-Path "C:\Program Files\Elo") { "folder" }
if (Get-Service elo -ErrorAction SilentlyContinue) { "service" }
if (Get-NetAdapter -Name Elo -ErrorAction SilentlyContinue) { "adapter" }
if (Get-NetFirewallRule -DisplayName "Elo, files from friends" -ErrorAction SilentlyContinue) { "firewall rule" }
if (Get-Process elo,elo-window,elod -ErrorAction SilentlyContinue) { "process" }
exit 0''').strip()
    result('uninstall removes Elo', not left, left)
if __name__ == '__main__':
    class Stop(BaseException): pass
    def stop(*_): raise Stop
    vm = None; signal.signal(signal.SIGTERM, stop) # by timeout: no more cases, the VM and its disk go too
    try:
        vm = boot(); prepare()
        for c in PICK or [*CONNECT, 'protect', 'inside6', 'chat', 'photo', 'voice', 'games', 'back', 'behind', 'bridge', 'knock', 'joins', 'remote', 'admin', 'asks', 'again', 'speed']:
            try: connect(c) if c in CONNECT else globals()[c]()
            except (SystemExit, Exception) as e: result(c, False, f'{type(e).__name__}: {e}')
            finally: clean()
        if SETUP: uninstall()
    except (SystemExit, Stop) as e: result('lab', False, str(e) or 'stopped')
    finally:
        if vm: vm.kill(); vm.wait()
        if os.path.exists(DISK): os.unlink(DISK)
    sys.exit(bool(lab.fails))
