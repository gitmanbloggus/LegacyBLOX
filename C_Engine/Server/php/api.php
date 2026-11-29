<?php
// LegacyBLOX accounts, friends and profiles. The game server (lobby) runs this
// once for each request, as: php api.php
//
// Standard input, two lines of tab-separated fields (\\, \t and \n escaped):
//     context:  client address, who is online ("userid,port,place;..."), place owners ("owner,place;...")
//     request:  action, arguments...
// Standard output: "ok" or "error<TAB>message", then rows of fields.

declare(strict_types=1);
require __DIR__ . '/db.php';

function escape(string $s): string { return strtr($s, ["\\" => '\\\\', "\t" => '\\t', "\n" => '\\n', "\r" => '']); }
function unescape(string $s): string { return strtr($s, ['\\\\' => "\\", '\\t' => "\t", '\\n' => "\n"]); }
function fields(string $line): array { return array_map('unescape', explode("\t", rtrim($line, "\r\n"))); }

$out = [];
function row(...$f): void { global $out; $out[] = implode("\t", array_map(fn($x) => escape((string)$x), $f)); }

// The signed-in user for a token, or null.
function session(string $token): ?array
{
    if ($token === '') return null;
    $u = run('SELECT u.*, s.used FROM sessions s JOIN users u ON u.id = s.user WHERE s.token = ?',
             [hash('sha256', $token)])->fetch();
    if (!$u || $u['banned'] || $u['used'] < time() - SESSION_DAYS * 86400) return null;
    if ($u['used'] < time() - 300) {
        run('UPDATE sessions SET used = ? WHERE token = ?', [time(), hash('sha256', $token)]);
        run('UPDATE users SET seen = ? WHERE id = ?', [time(), $u['id']]);
    }
    return $u;
}

function signedIn(string $token): array
{
    $u = session($token);
    if (!$u) throw new Refused('Please sign in again');
    return $u;
}

function newSession(array $u, string $device): void
{
    $token = bin2hex(random_bytes(32));
    $now = time();
    run('INSERT INTO sessions (token, user, device, created, used) VALUES (?, ?, ?, ?, ?)',
        [hash('sha256', $token), $u['id'], cleanText($device, 40), $now, $now]);
    // At most ten devices signed in at once
    run('DELETE FROM sessions WHERE user = ? AND token NOT IN
         (SELECT token FROM sessions WHERE user = ? ORDER BY used DESC, created DESC LIMIT 10)', [$u['id'], $u['id']]);
    row($token, $u['id'], $u['name'], $u['colors'], $u['face']);
}

function other(string $id): array
{
    $u = run('SELECT * FROM users WHERE id = ? AND banned = 0', [(int)$id])->fetch();
    if (!$u) throw new Refused('No such player');
    return $u;
}

// How $me stands with $them: self, friend, requested, incoming, blocked, none.
function relation(?array $me, int $them): string
{
    if (!$me) return 'none';
    $id = (int)$me['id'];
    if ($id === $them) return 'self';
    if (run('SELECT 1 FROM blocks WHERE user = ? AND blocked = ?', [$id, $them])->fetch()) return 'blocked';
    $f = run('SELECT * FROM friends WHERE (a = ? AND b = ?) OR (a = ? AND b = ?)', [$id, $them, $them, $id])->fetch();
    if (!$f) return 'none';
    if ($f['state']) return 'friend';
    return (int)$f['a'] === $id ? 'requested' : 'incoming';
}

// Has either blocked the other?
function apart(int $x, int $y): bool
{
    return (bool)run('SELECT 1 FROM blocks WHERE (user = ? AND blocked = ?) OR (user = ? AND blocked = ?)',
                     [$x, $y, $y, $x])->fetch();
}

// Where a player is, as the viewer may know it: [place, port] or ['', 0].
function whereIs(array $online, ?array $me, int $them): array
{
    if (!isset($online[$them]) || ($me && apart((int)$me['id'], $them))) return ['', 0];
    return $online[$them];
}

function handle(array $context, array $request): void
{
    $address = $context[0] ?? '';
    $online = [];
    foreach (array_filter(explode(';', $context[1] ?? '')) as $o) {
        $p = explode(',', $o, 3);
        if (count($p) === 3) $online[(int)$p[0]] = [$p[2], (int)$p[1]];
    }
    $action = array_shift($request);
    $arg = fn(int $i): string => $request[$i] ?? '';

    switch ($action) {
    case 'register': {
        limit("register $address", 5, 3600);
        $name = cleanName($arg(0));
        $password = checkPassword($arg(1));
        if (run('SELECT 1 FROM users WHERE name = ?', [$name])->fetch()) throw new Refused('That name is taken');
        attempt("register $address");
        $now = time();
        run('INSERT INTO users (name, pass, colors, face, created, seen) VALUES (?, ?, ?, ?, ?, ?)',
            [$name, password_hash($password, PASSWORD_ARGON2ID, ARGON), cleanColors($arg(3)), cleanFace($arg(4)), $now, $now]);
        newSession(other(db()->lastInsertId()), $arg(2));
        break;
    }
    case 'login': {
        $name = strtolower(substr($arg(0), 0, 32));
        limit("login-name $name", 10, 600);
        limit("login-address $address", 30, 600);
        $u = run('SELECT * FROM users WHERE name = ?', [$arg(0)])->fetch();
        // Verify something even for an unknown name, so the time taken says nothing
        $stored = $u ? $u['pass'] : '$argon2id$v=19$m=19456,t=2,p=1$Q2RrUUpzMmNZNU9IUkJreg$Zb1JdLaZFk69HZGArim+N8b8azbm3UDYUPeO/6cwVno';
        if (!password_verify(substr($arg(1), 0, 128), $stored) || !$u) {
            attempt("login-name $name");
            attempt("login-address $address");
            throw new Refused('Wrong name or password');
        }
        if ($u['banned']) throw new Refused('This account is banned');
        if (password_needs_rehash($u['pass'], PASSWORD_ARGON2ID, ARGON))
            run('UPDATE users SET pass = ? WHERE id = ?', [password_hash($arg(1), PASSWORD_ARGON2ID, ARGON), $u['id']]);
        newSession($u, $arg(2));
        break;
    }
    case 'logout':
        run('DELETE FROM sessions WHERE token = ?', [hash('sha256', $arg(0))]);
        break;
    case 'whoami': {
        $me = signedIn($arg(0));
        row($me['id'], $me['name'], $me['colors'], $me['face']);
        break;
    }
    case 'avatar': {
        $me = signedIn($arg(0));
        run('UPDATE users SET colors = ?, face = ? WHERE id = ?', [cleanColors($arg(1)), cleanFace($arg(2)), $me['id']]);
        break;
    }
    case 'about': {
        $me = signedIn($arg(0));
        run('UPDATE users SET about = ? WHERE id = ?', [cleanText($arg(1), 400), $me['id']]);
        break;
    }
    case 'password': {
        $me = signedIn($arg(0));
        limit("login-name " . strtolower($me['name']), 10, 600);
        if (!password_verify($arg(1), $me['pass'])) {
            attempt("login-name " . strtolower($me['name']));
            throw new Refused('Wrong password');
        }
        run('UPDATE users SET pass = ? WHERE id = ?', [password_hash(checkPassword($arg(2)), PASSWORD_ARGON2ID, ARGON), $me['id']]);
        run('DELETE FROM sessions WHERE user = ? AND token <> ?', [$me['id'], hash('sha256', $arg(0))]);
        break;
    }
    case 'delete': {
        $me = signedIn($arg(0));
        limit("login-name " . strtolower($me['name']), 10, 600);
        if (!password_verify($arg(1), $me['pass'])) {
            attempt("login-name " . strtolower($me['name']));
            throw new Refused('Wrong password');
        }
        run('DELETE FROM users WHERE id = ?', [$me['id']]);     // sessions, friends and blocks go with it
        break;
    }
    case 'users': {                 // token (may be empty), search, sort, offset
        $me = session($arg(0));
        $mine = $me ? (int)$me['id'] : 0;
        $search = preg_replace('/[^A-Za-z0-9_]/', '', $arg(1));
        $sort = $arg(2);
        $offset = max(0, (int)$arg(3));
        $users = run('SELECT id, name, colors, face, created, seen FROM users WHERE banned = 0 AND name LIKE ? ESCAPE "!"
                      ORDER BY created DESC, id DESC', ['%' . str_replace('_', '!_', $search) . '%'])->fetchAll();
        $list = [];
        foreach ($users as $u) {
            $u['relation'] = relation($me, (int)$u['id']);
            $u['where'] = whereIs($online, $me, (int)$u['id']);
            if ($sort === 'friends' && !in_array($u['relation'], ['friend', 'incoming', 'requested'])) continue;
            $list[] = $u;
        }
        $name = fn($a, $b) => strcasecmp($a['name'], $b['name']);
        if ($sort === 'name') usort($list, $name);
        if ($sort === 'online')
            usort($list, fn($a, $b) => [$b['where'][1] > 0, $b['seen']] <=> [$a['where'][1] > 0, $a['seen']]);
        if ($sort === 'friends') {          // requests waiting for me first, then friends who are playing
            $rank = fn($u) => $u['relation'] === 'incoming' ? 0 : ($u['relation'] === 'friend' ? ($u['where'][1] ? 1 : 2) : 3);
            usort($list, fn($a, $b) => $rank($a) <=> $rank($b) ?: $name($a, $b));
        }
        row('total', count($list), $offset);
        foreach (array_slice($list, $offset, 30) as $u)
            row($u['id'], $u['name'], $u['colors'], $u['face'], $u['where'][0], $u['relation']);
        break;
    }
    case 'profile': {               // token (may be empty), id (0: mine)
        $me = session($arg(0));
        if ((int)$arg(1) === 0 && !$me) throw new Refused('Please sign in again');
        $u = other((int)$arg(1) === 0 ? (string)$me['id'] : $arg(1));
        [$place, $port] = whereIs($online, $me, (int)$u['id']);
        $friends = run('SELECT COUNT(*) AS n FROM friends WHERE state = 1 AND (a = ? OR b = ?)', [$u['id'], $u['id']])->fetch()['n'];
        row('user', $u['id'], $u['name'], $u['colors'], $u['face'], $u['about'], date('j M Y', (int)$u['created']),
            relation($me, (int)$u['id']), $place, $port, $friends);
        foreach (array_filter(explode(';', $context[2] ?? '')) as $o) {
            $p = explode(',', $o, 2);
            if (count($p) === 2 && strcasecmp($p[0], $u['name']) === 0) row('place', $p[1]);
        }
        break;
    }
    case 'friend': {                // ask, or accept their request
        $me = signedIn($arg(0));
        $u = other($arg(1));
        $a = (int)$me['id'];
        $b = (int)$u['id'];
        if ($a === $b) throw new Refused('That is you');
        if (apart($a, $b)) throw new Refused('You can\'t add this player');
        $r = relation($me, $b);
        if ($r === 'incoming') {
            run('UPDATE friends SET state = 1, since = ? WHERE a = ? AND b = ?', [time(), $b, $a]);
        } elseif ($r === 'none') {
            limit("friend $a", 30, 3600);
            $n = run('SELECT COUNT(*) AS n FROM friends WHERE a = ? OR b = ?', [$a, $a])->fetch()['n'];
            if ($n >= 200) throw new Refused('Your friend list is full');
            attempt("friend $a");
            run('INSERT INTO friends (a, b, state, since) VALUES (?, ?, 0, ?)', [$a, $b, time()]);
        }
        row(relation($me, $b));
        break;
    }
    case 'unfriend': {              // also cancels or declines a request
        $me = signedIn($arg(0));
        $b = (int)other($arg(1))['id'];
        run('DELETE FROM friends WHERE (a = ? AND b = ?) OR (a = ? AND b = ?)', [$me['id'], $b, $b, $me['id']]);
        row(relation($me, $b));
        break;
    }
    case 'block': {
        $me = signedIn($arg(0));
        $b = (int)other($arg(1))['id'];
        if ($b === (int)$me['id']) throw new Refused('That is you');
        run('DELETE FROM friends WHERE (a = ? AND b = ?) OR (a = ? AND b = ?)', [$me['id'], $b, $b, $me['id']]);
        run('INSERT OR IGNORE INTO blocks (user, blocked) VALUES (?, ?)', [$me['id'], $b]);
        row(relation($me, $b));
        break;
    }
    case 'unblock': {
        $me = signedIn($arg(0));
        $b = (int)other($arg(1))['id'];
        run('DELETE FROM blocks WHERE user = ? AND blocked = ?', [$me['id'], $b]);
        row(relation($me, $b));
        break;
    }
    case 'blocked': {               // whose chat to hide
        $me = signedIn($arg(0));
        foreach (run('SELECT u.name FROM blocks b JOIN users u ON u.id = b.blocked WHERE b.user = ?', [$me['id']]) as $u)
            row($u['name']);
        break;
    }
    case 'role': {                  // 0: player, 1: may publish places, 2: admin
        $me = signedIn($arg(0));
        row($me['role']);
        break;
    }
    case 'publisher': {             // asked by the lobby before it takes a place
        $me = signedIn($arg(0));
        if ((int)$me['role'] < 1) throw new Refused('Your account may not publish. Ask an admin of this server.');
        limit("publish {$me['id']}", 30, 3600);
        attempt("publish {$me['id']}");
        row($me['role'], $me['name']);
        break;
    }
    case 'roles': {                 // admins: token, search; those who may publish first
        if ((int)signedIn($arg(0))['role'] < 2) throw new Refused('Only admins can do that');
        $search = preg_replace('/[^A-Za-z0-9_]/', '', $arg(1));
        foreach (run('SELECT id, name, role FROM users WHERE banned = 0 AND name LIKE ? ESCAPE "!"
                      ORDER BY role DESC, name LIMIT 60', ['%' . str_replace('_', '!_', $search) . '%']) as $u)
            row($u['id'], $u['name'], $u['role']);
        break;
    }
    case 'setrole': {               // admins: token, id, 0 or 1 (admins are made on the server: admin.php)
        if ((int)signedIn($arg(0))['role'] < 2) throw new Refused('Only admins can do that');
        $u = other($arg(1));
        if ((int)$u['role'] >= 2) throw new Refused('Admins are changed on the server itself');
        run('UPDATE users SET role = ? WHERE id = ?', [$arg(2) === '1' ? 1 : 0, $u['id']]);
        row($arg(2) === '1' ? 1 : 0);
        break;
    }
    default:
        throw new Refused('Unknown request');
    }
}

try {
    $context = fields((string)fgets(STDIN, 65536));
    $request = fields((string)fgets(STDIN, 8192));
    handle($context, $request);
    echo "ok\n", $out ? implode("\n", $out) . "\n" : '';
} catch (Refused $e) {
    echo "error\t", escape($e->getMessage()), "\n";
} catch (Throwable $e) {
    fwrite(STDERR, 'accounts: ' . $e->getMessage() . "\n");
    echo "error\tThe server had a problem\n";
}
