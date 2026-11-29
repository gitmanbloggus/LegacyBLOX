#!/usr/bin/env python3
"""Checks api.php: python3 test.py  (uses a temporary data folder)."""
import os, subprocess, tempfile, sys

here = os.path.dirname(os.path.abspath(__file__))
data = tempfile.mkdtemp(prefix='lb-accounts-')
failures = 0


def esc(s):
    return s.replace('\\', '\\\\').replace('\t', '\\t').replace('\n', '\\n')


def api(*request, address='10.0.0.1', online='', owners=''):
    text = '\t'.join(map(esc, (address, online, owners))) + '\n' + '\t'.join(esc(str(r)) for r in request) + '\n'
    out = subprocess.run(['php', os.path.join(here, 'api.php')], input=text, capture_output=True, text=True,
                         env=dict(os.environ, LB_DATA=data), timeout=30).stdout
    lines = out.rstrip('\n').split('\n')
    return lines[0].split('\t'), [l.split('\t') for l in lines[1:]]


def check(what, condition):
    global failures
    if not condition:
        failures += 1
    print(('ok    ' if condition else 'FAIL  ') + what)


status, rows = api('register', 'Alice', 'secret12', 'pc', '1 2 3 4 5 6', 'classic')
check('register', status == ['ok'] and rows[0][2] == 'Alice')
alice, alice_id = rows[0][0], rows[0][1]
status, rows = api('register', 'bobby', 'secret12', 'n900', 'junk', '../x')
bob, bob_id = rows[0][0], rows[0][1]
check('bad colours and face replaced', rows[0][3] == '24 23 24 24 119 119' and rows[0][4] == 'classic')
check('name taken in any case', api('register', 'ALICE', 'secret12', 'x')[0][0] == 'error')
for bad in ('ab', 'a b', "x'; DROP TABLE users;--", 'Guest_12', 'a' * 21):
    check('refused name %r' % bad, api('register', bad, 'secret12', 'x', address='10.0.0.2')[0][0] == 'error')
check('short password refused', api('register', 'carol', '123', 'x', address='10.0.0.3')[0][0] == 'error')
check('login', api('login', 'alice', 'secret12', 'pc')[0] == ['ok'])
check('wrong password', api('login', 'alice', 'secret13', 'pc')[0] == ['error', 'Wrong name or password'])
check('unknown name says the same', api('login', 'nobody', 'secret13', 'pc')[0] == ['error', 'Wrong name or password'])
check('whoami', api('whoami', alice)[1][0][1] == 'Alice')
check('bad token', api('whoami', 'f' * 64)[0][0] == 'error')
check('avatar', api('avatar', alice, '21 21 21 21 21 21', 'none')[0] == ['ok'] and api('whoami', alice)[1][0][3] == 'none')
api('about', alice, 'Hello\nthere\ttabbed \\ back\x01')
check('about: line breaks kept, control characters dropped, nothing lost in transit',
      api('profile', bob, alice_id)[1][0][5] == 'Hello\\ntheretabbed \\\\ back')
check('ask', api('friend', alice, bob_id)[1] == [['requested']])
check('incoming', api('profile', bob, alice_id)[1][0][7] == 'incoming')
check('asking twice changes nothing', api('friend', alice, bob_id)[1] == [['requested']])
check('accept', api('friend', bob, alice_id)[1] == [['friend']])
online = '%s,53641,Boat map' % bob_id
check('friend is seen online', api('profile', alice, bob_id, online=online)[1][0][8:10] == ['Boat map', '53641'])
rows = api('users', alice, '', 'friends', '0', online=online)[1]
check('friends list', rows[0][:2] == ['total', '1'] and rows[1][1] == 'bobby' and rows[1][4] == 'Boat map')
check('search', api('users', '', 'ali', 'name', '0')[1][0][1] == '1')
check('search wildcards are letters', api('users', '', '%', 'name', '0')[1][0][1] == '2' and
      api('users', '', '_', 'name', '0')[1][0][1] == '0')
check('places on a profile', ['place', 'Boat map'] in api('profile', '', alice_id, owners='alice,Boat map;bobby,Other')[1])
check('block', api('block', alice, bob_id)[1] == [['blocked']])
check('blocked cannot ask', api('friend', bob, alice_id)[0][0] == 'error')
check('blocked cannot see where', api('profile', bob, alice_id, online='%s,1,X' % alice_id)[1][0][8] == '')
check('blocked list', api('blocked', alice)[1] == [['bobby']])
check('unblock', api('unblock', alice, bob_id)[1] == [['none']])
check('guest cannot add', api('friend', '', alice_id)[0][0] == 'error')
check('password change', api('password', alice, 'secret12', 'newsecret')[0] == ['ok'] and
      api('login', 'alice', 'newsecret', 'x')[0] == ['ok'])
check('logout', api('logout', bob)[0] == ['ok'] and api('whoami', bob)[0][0] == 'error')
for i in range(10):
    api('login', 'bobby', 'nope%d' % i, 'x', address='10.9.9.9')
check('guessing is stopped', 'Too many' in api('login', 'bobby', 'secret12', 'x', address='10.8.8.8')[0][1])
for i in range(6):
    status = api('register', 'many%d' % i, 'secret12', 'x', address='10.7.7.7')[0]
check('registration limit', status[0] == 'error')
admin = lambda *a: subprocess.run(['php', os.path.join(here, 'admin.php'), *a], capture_output=True, text=True,
                                  env=dict(os.environ, LB_DATA=data)).stdout
admin('ban', 'alice')
check('banned', api('whoami', alice)[0][0] == 'error' and api('profile', '', alice_id)[0][0] == 'error')
admin('unban', 'alice')
token = api('login', 'alice', 'newsecret', 'x')[1][0][0]
cara, cara_id = api('register', 'cara', 'secret12', 'x', address='10.5.5.5')[1][0][:2]
check('players may not publish', api('role', cara)[1] == [['0']] and api('publisher', cara)[0][0] == 'error')
check('only admins choose', api('setrole', cara, cara_id, '1')[0][0] == 'error' and api('roles', cara, '')[0][0] == 'error')
admin('admin', 'alice')
check('admin', api('publisher', token)[1] == [['2', 'Alice']])
check('admin lets a player publish', api('setrole', token, cara_id, '1')[1] == [['1']] and api('publisher', cara)[1] == [['1', 'cara']])
check('publisher is not an admin', api('setrole', cara, cara_id, '0')[0][0] == 'error')
check('list of roles', api('roles', token, 'car')[1] == [[cara_id, 'cara', '1']])
check('admins are not changed from the game', api('setrole', token, api('whoami', token)[1][0][0], '0')[0][0] == 'error')
check('and takes it back', api('setrole', token, cara_id, '0')[1] == [['0']] and api('publisher', cara)[0][0] == 'error')
check('guests may not publish', api('publisher', '')[0][0] == 'error')
check('delete account', api('delete', token, 'newsecret')[0] == ['ok'] and api('login', 'alice', 'newsecret', 'x')[0][0] == 'error')
check('junk request', api('drop everything')[0][0] == 'error')
db = open(os.path.join(data, 'accounts.db'), 'rb').read()
check('no password or token stored in the clear', b'secret12' not in db and bob.encode() not in db)
print('%d failures' % failures)
sys.exit(1 if failures else 0)
