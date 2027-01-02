# Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
# SPDX-License-Identifier: GPL-3.0-or-later

"""The tray on a private session bus, with a made up panel and service."""
import json, os, signal, subprocess as sp, sys, time
D = sys.argv[1]; env = dict(os.environ, ELO_SOCK=f'{D}/t.sock', ELO_WINDOW=f'{D}/window', HOME=D, XDG_CONFIG_HOME=f'{D}/cfg', XDG_RUNTIME_DIR=D, LANG=sys.argv[2])
os.makedirs(f'{D}/cfg', exist_ok=True); open(f'{D}/window', 'w').write(f'#!/bin/sh\necho "$@" >>{D}/window.log\n[ "$2" != ringing ] || exec sleep 31.5\n'); os.chmod(f'{D}/window', 0o755); open(f'{D}/window.log', 'w').close(); here = os.path.dirname(os.path.abspath(__file__))
log = open(f'{D}/svc.log', 'w+'); svc = sp.Popen([sys.executable, f'{here}/fake_service.py', f'{D}/t.sock', 'full'], stdout=log)
time.sleep(.5); tray = sp.Popen([f'{here}/../build/elo', '--tray'], env=env); time.sleep(.6)
bad = 0
def ok(n, v, x=''):
    global bad; bad += not v; print('PASS' if v else 'FAIL', n, x)
def call(*a): return sp.run(['busctl', '--user', '--json=short', '--', *a], text=True, capture_output=True, env=env).stdout
N = 'com.kxinha.Elo'
def prop(p): return json.loads(call('get-property', N, '/StatusNotifierItem', 'org.kde.StatusNotifierItem', p) or '{"data":null}')['data']
def labels(): return {i['data'][0]: {k: v['data'] for k, v in i['data'][1].items()} for i in json.loads(call('call', N, '/MenuBar', 'com.canonical.dbusmenu', 'GetLayout', 'iias', '0', '-1', '0'))['data'][1][2]}
def click(i): call('call', N, '/MenuBar', 'com.canonical.dbusmenu', 'Event', 'isvu', str(i), 'clicked', 's', '', '0'); time.sleep(.3)
ok('icon', prop('IconName') == 'elo-vpn-online-symbolic', prop('IconName')); ok('tooltip', '2' in str(prop('ToolTip')), prop('ToolTip')[-1])
m = labels(); ok('menu', len(m) == 8 and not m[2]['visible'], [v.get('label') for v in m.values()])
click(5); log.seek(0); ok('disconnect reaches the service', 'off' in log.read())
click(6); f = f'{D}/cfg/autostart/elo.desktop'; ok('start with system on', os.path.exists(f) and '--tray' in open(f).read()); click(6); ok('and off', not os.path.exists(f))
# a message of a friend: one notice that changes, and a click on it opens that chat
code = """
import sys
from gi.repository import Gio, GLib
X = '<node><interface name="org.freedesktop.Notifications"><method name="Notify"><arg type="s" direction="in"/><arg type="u" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="as" direction="in"/><arg type="a{sv}" direction="in"/><arg type="i" direction="in"/><arg type="u" direction="out"/></method></interface></node>'
n = [40]
def call(c, who, path, ifc, m, a, inv):
    a = a.unpack(); i = a[1] or n[0] + 1; n[0] = max(n[0], i); print(repr(a), flush=True); inv.return_value(GLib.Variant('(u)', (i,)))
    if 'clica' in a[4]:
        for s, v in (('ActivationToken', 'tok'), ('ActionInvoked', 'default')): c.emit_signal(None, path, ifc, s, GLib.Variant('(us)', (i, v)))
Gio.bus_own_name(Gio.BusType.SESSION, 'org.freedesktop.Notifications', 0, lambda c, _: c.register_object('/org/freedesktop/Notifications', Gio.DBusNodeInfo.new_for_xml(X).interfaces[0], call, None, None), None, None)
GLib.MainLoop().run()"""
nl = open(f'{D}/note.log', 'w+'); note = sp.Popen([sys.executable, '-c', code], stdout=nl, env=env); time.sleep(.7)
import socket; k = socket.socket(socket.AF_UNIX); k.connect(f'{D}/t.sock')
def say(l): k.sendall(b'! ' + l.encode() + b'\n'); time.sleep(.4); nl.seek(0); return [eval(x) for x in nl.read().split('\n') if x]
for n, name, words in ((1, 'call', ('call', 'chamada')), (3, 'call-sharing', ('screen', 'tela')), (2, 'sharing', ('screen', 'tela')), (0, 'online', ('2',))):
    say(f'state 1 2 6 {n}'); tip = str(prop('ToolTip')); ok(f'icon: {name}', prop('IconName') == f'elo-vpn-{name}-symbolic' and any(w in tip for w in words), tip[-70:])
say('state 0 0 6 3'); ok('icon: off, whatever else', prop('IconName') == 'elo-vpn-off-symbolic'); say('state 1 2 6'); ok('icon: an older service', prop('IconName') == 'elo-vpn-online-symbolic')
r = say('msg a1b2c3d4\tBob\toi <b>tudo</b> & bem? \U0001f604'); ok('message shows, without its markup', len(r) == 1 and r[0][3:5] == ('Bob', 'oi &lt;b&gt;tudo&lt;/b&gt; &amp; bem? \U0001f604'), r[-1:])
r = say('msg a1b2c3d4\tBob\toutra'); ok('the next one takes its place', r[-1][1] == 41, r[-1][1]); r = say('file 51b2c3d4\tCarol\tmapa.zip'); ok('a file of somebody else, apart', r[-1][1] == 0 and 'mapa.zip' in r[-1][4], r[-1][4])
r = say('ring 51b2c3d4\tCarol'); ok('voice call at the tray', r[-1][3] == 'Carol' and ('voice call' in r[-1][4] or 'Chamada de voz' in r[-1][4]))
ring = lambda: sp.run(['pgrep', '-fx', 'sleep 31.5'], capture_output=True).returncode == 0
played = lambda: open(f'{D}/window.log').read().split('\n'); ok('it plays the sounds, and tells the desktop to play none', played().count('--play message') == 3 and played().count('--play ringing') == 1 and all(x[6].get('suppress-sound') for x in r), played())
ok('rings until somebody answers', ring()); say('hush'); ok('and then no more', not ring())
r = say('files'); ok('checks for automatic downloads without another notification', '--files' in played() and len(r) == 4)
r = say('online 1 1 a1b2c3d4\tBob\tSexta <à> noite'); ok('a friend online', r[-1][3].startswith('Bob ') and 'online' in r[-1][3] and 'Sexta &lt;à&gt; noite' in r[-1][4] and r[-1][6].get('suppress-sound'), r[-1][3:5])
r = say('online 1 3 a1b2c3d4\tBob, Ana, Cid\t'); ok('several at once: one notice', r[-1][3].startswith('3 ') and r[-1][4] == 'Bob, Ana, Cid', r[-1][3:5])
n = len(r); r = say('online 0 1 a1b2c3d4\tBob\tx'); ok('without a notice, only the sound', len(r) == n and played().count('--play online') == 3)
r = say('joined 1 0a0b0c0d\tAna\tSexta\t3'); ok('somebody joined the call', r[-1][3].startswith('Ana ') and 'Sexta' in r[-1][4] and '3 ' in r[-1][4], r[-1][3:5]); r = say('joined 0 0a0b0c0d\tAna\tSexta\t3'); ok('in front of the chat only the sound', len(r) == n + 1 and played().count('--play joined') == 2)
for x in ('online', 'online 1', 'online 1 1 zz', 'online 1 1 a1b2c3d4\tBob', 'joined 1 0a0b0c0d\tAna', 'joined'): r = say(x)
ok('half a line says nothing', len(r) == n + 1)
r = say('screen a1b2c3d4\tBob\tscreen sound'); ok('a screen to watch', 'screen' in r[-1][4] or 'tela' in r[-1][4], r[-1][4])
n = len(r); r = say('remote a1b2c3d4\tBob\t0'); ok('somebody asks for this PC: a question', len(r) == n + 1 and any(x in r[-1][4] for x in ('Wants to use this PC', 'Quer usar este PC')) and '--serve' not in played(), r[-1][4])
say('state 1 2 6 4'); m = labels(); ok('a friend uses this PC: the icon, the words and a way to end it', prop('IconName') == 'elo-vpn-sharing-symbolic' and any(x in str(prop('ToolTip')) for x in ('using this PC', 'usando este PC')) and m[2]['visible'] and 'Ctrl+F3' in m[2]['label'], m[2]); click(2); log.seek(0); ok('which reaches the service', 'let_go' in log.read()); say('state 1 2 6 0')
r = say('serve a1b2c3d4\tBob\t3'); ok('one who may come in: told, and a window that nobody sees', len(r) == n + 2 and any(x in r[-1][4] for x in ('as you allowed', 'como você permitiu')) and '--serve' in played(), r[-1][4])
# a newer version: asked for out of sight, then a notice while the network is open, and the window when it closes
opened = lambda: played().count('') - 1
say('look'); ok('asks for the newest version without a window', played().count('--look') == 1 and not opened()); n = len(r)
r = say('state 1 2 6 8'); r = say('state 1 1 6 8'); ok('a newer one is out: one notice, and the words of the icon', len(r) == n + 1 and any(x in r[-1][4] for x in ('new version', 'versão nova')) and any(x in str(prop('ToolTip')) for x in ('Update Elo', 'Atualize o Elo')) and not opened(), r[-1][4])
say('state 0 0 6 8'); say('state 0 0 5 8'); ok('the network closed: the window comes by itself, once', opened() == 1, opened()); log.seek(0); k0 = log.read().split('\n').count('on')
click(5); log.seek(0); ok('Connect opens it again', opened() == 2 and log.read().split('\n').count('on') == k0, opened()); r = say('state 1 2 6 0'); ok('after the update nothing more', len(r) == n + 1 and opened() == 2); n -= 1
r = say('out a1b2c3d4\tBob\t0'); s = say('out a1b2c3d4\tBob\t1'); ok('thrown out with the keys for it: said, and whether that one has to ask', len(s) == n + 4 and r[-1][3] == 'Bob' and any(x in r[-1][4] for x in ('out of this PC.', 'Saiu deste PC.')) and any(x in s[-1][4] for x in ('has to ask the next time', 'precisa pedir')) and played().count('--serve') == 1, [r[-1][4], s[-1][4]])
r = say('msg a1b2c3d4\tBob\tclica'); log.seek(0); ok('a click asks for that chat', 'show a1b2c3d4' in log.read()); note.terminate(); k.close()
mem = {l.split(':')[0]: int(l.split()[1]) for l in open(f'/proc/{tray.pid}/smaps_rollup') if 'kB' in l}; print('INFO tray memory', mem['Rss'], 'kB')
svc.terminate(); svc.wait(); time.sleep(.3); ok('service gone', prop('IconName') == 'elo-vpn-off-symbolic'); 
svc = sp.Popen([sys.executable, f'{here}/fake_service.py', f'{D}/t.sock', 'full'], stdout=log); time.sleep(5.5); ok('service back', prop('IconName') == 'elo-vpn-online-symbolic')
click(8); log.seek(0); ok('quit reaches the service', 'quit' in log.read()); svc.terminate(); time.sleep(1.5); ok('tray closed', tray.poll() == 0)
sys.exit(bad)
