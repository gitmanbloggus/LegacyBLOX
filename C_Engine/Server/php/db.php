<?php
// LegacyBLOX accounts: the database and the checks shared by api.php and admin.php.

const SESSION_DAYS = 180;
const ARGON = ['memory_cost' => 19456, 'time_cost' => 2, 'threads' => 1];   // OWASP's baseline

function db(): PDO
{
    static $db = null;
    if ($db) return $db;
    $dir = getenv('LB_DATA') ?: 'legacyblox-data';
    if (!is_dir($dir) && !mkdir($dir, 0700, true)) throw new RuntimeException("can't create $dir");
    $db = new PDO('sqlite:' . $dir . '/accounts.db');
    $db->setAttribute(PDO::ATTR_ERRMODE, PDO::ERRMODE_EXCEPTION);
    $db->setAttribute(PDO::ATTR_DEFAULT_FETCH_MODE, PDO::FETCH_ASSOC);
    $db->exec('PRAGMA busy_timeout = 5000');
    $db->exec('PRAGMA foreign_keys = ON');
    if (!$db->query("SELECT 1 FROM sqlite_master WHERE name = 'users'")->fetch()) {
        $db->exec('PRAGMA journal_mode = WAL');
        $db->exec('
            CREATE TABLE IF NOT EXISTS users (
                id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL UNIQUE COLLATE NOCASE,
                pass TEXT NOT NULL, about TEXT NOT NULL DEFAULT "", colors TEXT NOT NULL, face TEXT NOT NULL,
                created INTEGER NOT NULL, seen INTEGER NOT NULL, banned INTEGER NOT NULL DEFAULT 0);
            CREATE TABLE IF NOT EXISTS sessions (
                token TEXT PRIMARY KEY, user INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
                device TEXT NOT NULL, created INTEGER NOT NULL, used INTEGER NOT NULL);
            -- state 0: a asked b; 1: friends (one row per pair)
            CREATE TABLE IF NOT EXISTS friends (
                a INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
                b INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
                state INTEGER NOT NULL, since INTEGER NOT NULL, PRIMARY KEY (a, b));
            CREATE TABLE IF NOT EXISTS blocks (
                user INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
                blocked INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE, PRIMARY KEY (user, blocked));
            CREATE TABLE IF NOT EXISTS attempts (what TEXT NOT NULL, at INTEGER NOT NULL);
            CREATE INDEX IF NOT EXISTS attempts_what ON attempts (what, at);
        ');
    }
    // 0: player, 1: may publish places, 2: admin (since accounts began without it)
    if (!in_array('role', array_column($db->query('PRAGMA table_info(users)')->fetchAll(), 'name'))) {
        try {
            $db->exec('ALTER TABLE users ADD COLUMN role INTEGER NOT NULL DEFAULT 0');
        } catch (PDOException $e) {
            // another request added it first
        }
    }
    return $db;
}

function run(string $sql, array $args = []): PDOStatement
{
    $q = db()->prepare($sql);
    $q->execute($args);
    return $q;
}

// A refusal the player is shown.
class Refused extends RuntimeException {}

// At most $most of $what in $seconds.
function limit(string $what, int $most, int $seconds): void
{
    run('DELETE FROM attempts WHERE at < ?', [time() - 86400]);
    $n = run('SELECT COUNT(*) AS n FROM attempts WHERE what = ? AND at > ?', [$what, time() - $seconds])->fetch()['n'];
    if ($n >= $most) throw new Refused('Too many attempts. Wait a while and try again.');
}

function attempt(string $what): void
{
    run('INSERT INTO attempts (what, at) VALUES (?, ?)', [$what, time()]);
}

function cleanName(string $name): string
{
    if (!preg_match('/^[A-Za-z0-9_]{3,20}$/', $name)) throw new Refused('Names are 3 to 20 letters, digits or _');
    if (stripos($name, 'guest') === 0) throw new Refused('Names starting with "Guest" are kept for guests');
    return $name;
}

function checkPassword(string $password): string
{
    if (strlen($password) < 6) throw new Refused('Passwords need at least 6 characters');
    if (strlen($password) > 128) throw new Refused('That password is too long');
    return $password;
}

function cleanColors(string $colors): string
{
    $c = array_map('intval', explode(' ', trim($colors)));
    if (count($c) !== 6 || min($c) < 1 || max($c) > 1032) return '24 23 24 24 119 119';
    return implode(' ', $c);
}

function cleanFace(string $face): string
{
    return preg_match('/^[A-Za-z0-9_\- ][A-Za-z0-9_\-. ]{0,47}$/', $face) ? $face : 'classic';
}

function cleanText(string $text, int $most): string
{
    $text = preg_replace('/[^\x20-\x7e\n]/', '', str_replace("\r", '', $text));
    return substr(trim(preg_replace('/\n{3,}/', "\n\n", $text)), 0, $most);
}
