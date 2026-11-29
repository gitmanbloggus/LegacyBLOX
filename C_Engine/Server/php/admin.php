<?php
// Looking after accounts, on the server:
//     LB_DATA=legacyblox-data php admin.php list | ban NAME | unban NAME | delete NAME | password NAME
//                                           admin NAME | publisher NAME | player NAME
// An admin may publish and replace any place, and chooses in the editor who else
// may publish; a publisher may publish places and replace their own.
declare(strict_types=1);
require __DIR__ . '/db.php';

[$command, $name] = [$argv[1] ?? '', $argv[2] ?? ''];
if ($command === 'list') {
    foreach (run('SELECT * FROM users ORDER BY id') as $u)
        printf("%4d  %-20s  joined %s  seen %s%s%s\n", $u['id'], $u['name'], date('Y-m-d', (int)$u['created']),
               date('Y-m-d', (int)$u['seen']), ['', '  publisher', '  ADMIN'][(int)$u['role']] ?? '',
               $u['banned'] ? '  BANNED' : '');
    exit(0);
}
$u = run('SELECT * FROM users WHERE name = ?', [$name])->fetch();
if (!$u) {
    fwrite(STDERR, "usage: php admin.php list | ban NAME | unban NAME | delete NAME | password NAME |\n" .
                   "                     admin NAME | publisher NAME | player NAME\n");
    exit(1);
}
switch ($command) {
    case 'admin':
    case 'publisher':
    case 'player':
        run('UPDATE users SET role = ? WHERE id = ?', [['player' => 0, 'publisher' => 1, 'admin' => 2][$command], $u['id']]);
        break;
    case 'ban':
        run('UPDATE users SET banned = 1 WHERE id = ?', [$u['id']]);
        run('DELETE FROM sessions WHERE user = ?', [$u['id']]);
        break;
    case 'unban': run('UPDATE users SET banned = 0 WHERE id = ?', [$u['id']]); break;
    case 'delete': run('DELETE FROM users WHERE id = ?', [$u['id']]); break;
    case 'password':
        $new = bin2hex(random_bytes(6));
        run('UPDATE users SET pass = ? WHERE id = ?', [password_hash($new, PASSWORD_ARGON2ID, ARGON), $u['id']]);
        run('DELETE FROM sessions WHERE user = ?', [$u['id']]);
        echo "New password for {$u['name']}: $new\n";
        break;
    default: fwrite(STDERR, "unknown command\n"); exit(1);
}
echo "done\n";
