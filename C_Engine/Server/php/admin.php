<?php
// Looking after accounts, on the server:
//     LB_DATA=legacyblox-data php admin.php list | ban NAME | unban NAME | delete NAME | password NAME
declare(strict_types=1);
require __DIR__ . '/db.php';

[$command, $name] = [$argv[1] ?? '', $argv[2] ?? ''];
if ($command === 'list') {
    foreach (run('SELECT * FROM users ORDER BY id') as $u)
        printf("%4d  %-20s  joined %s  seen %s%s\n", $u['id'], $u['name'], date('Y-m-d', (int)$u['created']),
               date('Y-m-d', (int)$u['seen']), $u['banned'] ? '  BANNED' : '');
    exit(0);
}
$u = run('SELECT * FROM users WHERE name = ?', [$name])->fetch();
if (!$u) { fwrite(STDERR, "usage: php admin.php list | ban NAME | unban NAME | delete NAME | password NAME\n"); exit(1); }
switch ($command) {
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
