# Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
# SPDX-License-Identifier: GPL-3.0-or-later

"""Speaks like elod, with made up friends, to look at the window."""
import json, os, socket, sys, threading
path, kind = sys.argv[1:]
docs = kind.startswith('docs')
kind, _, kind2 = kind.partition('-')
if docs: kind = 'full'
P = lambda i, n, ip, up=False, hint='', via='', ms=-1, **k: dict(id=i, name=n, ip=ip, up=up, hint=hint, via=via, ms=ms, rx=18_400_000, tx=2_100_000, addr='', bridge='Bob' if via == 'bridge' else '', carry=n == 'Bob' if up else None, ip6=f'fd66:e10::{i[:4]}:{i[4:]}' if up else '', ver='0.5.0' if up else '',
    net6=True, chat=up, voice=up, screen=up, remote=up, lets=n == 'Carol', admin=False, trust=3 if n == 'Bob' and kind2 == 'trust' else 0, trust_admin=False, unread=0, nat='easy', shake=42, mac='02:3f:' + ':'.join(i[k:k + 2] for k in (0, 2, 4, 6)), key=(i * 8), **{'for': 4260}, **k)
S = dict(version='0.1.0', official=True, must='', closes=0, on=True, ready=True, error='', name='Alice', ip='10.66.83.17', ip6='fd66:e10::7c1e:90ab',
         v4=True, v6=True, udp=True, nat='easy', map='UPnP', pin=False, router=dict(want=True, door='open'), port=24601, open=False, lan=True, meet=True, carry=False, carry_max=0, carrying=0, tell=dict(online=True, joined=True), code='elo-' + 'at45c2g6flwzqjsrnmr62yg7fn6ab4mn2yrqiw7uqwpn52pw6ott5epoab5q', allow=['both/25565', 'udp/16261-16262', 'tcp/8080'], peers=[], nets=[])
CODE = 'elo-' + 'aebcq7xk2m5wz3nd' * 15
N = lambda i, n, st='member', mine=False, members=(), asks=(), code='', mute=False: dict(id=i, name=n, state=st, mine=mine, mute=mute, members=list(members), asks=list(asks), code=code)
if kind == 'full':
    S['peers'] = [P('a1b2c3d4', 'Bob', '10.66.12.9', True, via='IPv6', ms=14, method='ipv6', localPort=24601, remotePort=28516), P('51b2c3d4', 'Carol', '10.66.140.77', True, via='bridge', ms=31, method='relay', tried=['ipv6', 'ipv6-500', 'punch', 'ports', 'tcp']), P('01b2c3d4', 'Office laptop with a very long name', '10.66.3.4', True, via='TCP', ms=52, method='tcp-out', localPort=24601, remotePort=42173),
                  P('91b2c3d4', 'Dave', '10.66.3.5', hint='connecting'), P('e1b2c3d4', 'Erin', '10.66.3.6', hint='waiting'), P('71b2c3d4', 'João', '10.66.3.7', hint='no_way', tried=['ipv6', 'ipv6-500', 'punch', 'ports', 'tcp'])]
    S['nets'] = [N('n1', 'Friday night', mine=True, members=['a1b2c3d4', '51b2c3d4', '91b2c3d4'], asks=[dict(id='x', name='Grace', photo='')]), N('n2', 'Minecraft at Erin', mute=True, members=['e1b2c3d4', '01b2c3d4', '71b2c3d4']),
                 N('n3', 'Studio', 'joining', members=['e1b2c3d4'], code=CODE[:200]) | dict(heard=kind2 == 'heard', asked=0 if kind2 == 'fresh' else 60)]
    S['nets'].append(N('n4', 'Trabalho', 'paused', mine=True) | dict(others=5))
if kind == 'off': S.update(on=False, ready=False, peers=[P('a1b2c3d4', 'Bob', '10.66.12.9', hint='starting')], nets=[N('n1', 'Friday night', mine=True, members=['a1b2c3d4'])])
if kind == 'error': S.update(on=False, ready=False, error='WireGuard: Operation not supported')
M = lambda k, mine, state='sent', **x: dict(peer='a1b2c3d4', key=f'{k:016x}', mine=mine, at=1798225200000 + k * 41000, state=state, **x)
CHAT = [M(1, False, text='bora um Minecraft? 😄'), M(2, True, text='bora! deixa eu só terminar aqui'), M(3, True, text='abre o servidor na porta 25565 e me manda o modpack, o link antigo não funciona mais: https://example.com/uma/pasta/bem/comprida/modpack-versao-final-agora-vai.zip'),
        M(4, False, text='🔥🔥'), M(5, False, 'done', file='modpack.zip', size=48_200_000, path='/home/alice/Downloads/modpack.zip'), M(6, True, 'refused', file='foto da viagem com um nome bem comprido mesmo.png', size=3_100_000),
        M(7, True, 'going', file='gravação.mkv', size=1_840_000_000), M(8, False, 'wait', file='mapa.tar.gz', size=212_000_000), M(9, True, 'lost', text='chegou?'), M(10, False, 'wait', remote='0'), M(11, True, 'lost', remote='0')] if kind == 'full' else []
if kind == 'full': S['peers'][1]['unread'] = 3
# Local test images for the list, chat, properties and editor.
def landscape(cool):
    import math
    def color(x, y):
        if y > 71 + 9 * math.sin(x / 17): return (22, 34, 65)
        if y > 56 + 14 * math.cos((x + 24) / 15): return (41, 87, 124) if cool else (124, 61, 103)
        if y > 47 + 11 * math.cos(x / 12): return (70, 130, 148) if cool else (208, 100, 110)
        if (x - 57)**2 + (y - 30)**2 < 15**2: return (255, 248, 201)
        return (91 + y * 2, 164 + y, 222) if cool else (240, 115 + y * 2, 116)
    return bytes(c for y in range(96) for x in range(96) for c in color(x, y)).hex()
photos = {}
S['photo'] = ''
if kind == 'full':
    S['photo'] = 'a' * 32
    S['peers'][0]['photo'] = 'b' * 32
    if not docs or kind2 != 'code': S['nets'][0]['asks'][0]['photo'] = 'a' * 32
    if kind2 == 'code': S['nets'][0]['asks'] = []
    photos = {S['photo']: landscape(False), S['peers'][0]['photo']: landscape(True)}
if docs:
    S['version'] = '0.28.0'
    for p in S['peers']: p['ver'] = S['version'] if p['up'] else ''
    CHAT = [M(2, True, text='Ready in five minutes!'), M(3, True, text='Can you send me the modpack?'),
            M(5, False, 'done', file='modpack.zip', size=48_200_000, path='/home/alice/Downloads/modpack.zip'),
            M(7, True, 'going', file='recording.mkv', size=1_840_000_000), M(8, False, 'wait', file='map.tar.gz', size=212_000_000)]
if os.path.exists(path): os.unlink(path)
s = socket.socket(socket.AF_UNIX); s.bind(path); s.listen(5)
def serve(c):
    with c:
        try: respond(c)
        except ConnectionError: pass
def respond(c):
    global tray
    for l in c.makefile():
        if l.startswith('photo get '):
            c.sendall(('pic ' + photos.get(l.strip()[10:], '') + '\n').encode())
            continue
        print(l.strip(), flush=True)
        if l == 'tray\n': tray = c
        if l.startswith('! '): tray.sendall(l[2:].encode()); continue  # the test speaks as the service
        c.send((json.dumps(S) + '\n').encode() if l.startswith(('watch', 'status')) else b'state 1 2 6\n' if l == 'tray\n' else (CODE + '\n').encode() if l.startswith('invite ') else b'err code\n' if l.startswith('paste') else b'ok\n')
        if l == 'watch\n':
            for m in CHAT: c.send(b'chat ' + json.dumps(m).encode() + b'\n')
while True: threading.Thread(target=serve, args=(s.accept()[0],), daemon=True).start()
