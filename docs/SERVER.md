# Multiplayer server

Steps 1 and 2 of the plan in [PLAN-server.md](PLAN-server.md), and part of step 4's matchmaking:
players join a server by address, pick a place, and share its world.

## Running a server

```sh
cd C_Engine
make server
Makefiles/build_server/legacyblox-server places/              # every place in a folder
Makefiles/build_server/legacyblox-server MyPlace.rbxl        # or just some files
```

| Option | Meaning |
|---|---|
| `--name TEXT` | what players see the server called |
| `--data FOLDER` | the server's key and the accounts (default `legacyblox-data`) |
| `--php-dir FOLDER` | where `api.php` is (default: found beside the build) |
| `--port N` | TCP **and** UDP port (default 53640) |
| `--max-players N` | per server, default 12, up to 32 |
| `--max-instances N` | run at most this many instances (default 8) |
| `--empty-close N` | close an instance left empty for N seconds (default 60) |
| `--bind ADDRESS` | listen on one address only, for example `127.0.0.1` |
| `--web-port N` | also take WebSocket connections, for a web tunnel (default off) |
| `--web-bind ADDRESS` | where those are taken (default `127.0.0.1`) |
| `--sync-rate N` | times a second moving parts are sent (default 5) |
| `--sim-rate N` | times a second the world is simulated (default 30) |
| `--threads N` | threads each instance uses for physics (default: one fewer than the cores, at most 4) |
| `--device-physics` | let a faster signed-in player's device do the physics ([below](#device-physics)) |
| `--web-requests` | let place scripts make web requests ([below](#web-requests-and-saved-data)) |

Building it needs a C++ compiler (Linux) and the mbedTLS 3 source tarball (see the README).
Accounts also need PHP 8 on the server:

```sh
sudo apt install php-cli php-sqlite3
```

Without PHP the server still runs, with guests only.

## Pictures and descriptions

For `places/Boats.rbxl`, put these beside it and restart the server:

- `places/Boats.png` (or `.jpg`): its picture, at most 1 MB and 2048 pixels a side;
- `places/Boats.txt`: its description, plain text, at most 2000 characters.

Both are optional. The **New** tab sorts places by the place file's modification time.

## Instances

The server is a **lobby** for its places:

- Each running copy of a place (an instance) is its own process on its own port, the ports after
  the lobby's. Its log is `instance-PORT.log` in the folder the lobby was started from.
- **Play** sends a player to the fullest instance with room. If there is none, one is started.
- A player can also choose an instance, or **Create instance** to start another and join it.
- When the last instance with room fills up, another is started to take its place.
- Empty instances close, except a spare one while all the others of its place are full.
- At the instance limit, a player who would need a new one is told so.

## Joining

1. Open **Servers** at the top of the home screen, tap **Add** and enter the server's address
   (`192.168.1.10`, or `host:port`). It is saved; there are no preset servers.
2. Under **Online**, browse the server's places with the **New**, **Active** and **All** tabs. The
   left side shows the one with the most players.
3. Tap a place to see its description and running instances, then **Play**. If the device doesn't
   have the place, it downloads it to `$HOME/.legacyblox/cache/`.

Sign-in tokens are kept on the device in `$HOME/.legacyblox/servers.txt`.

For testing, `OB_JOIN=address` shows a server's places as soon as the game starts, and
`OB_PLACE=name` joins one of them.

On your home network, use the server computer's local address. From elsewhere, forward the port
and the next `--max-instances` ports (TCP and UDP) on your router, and allow them through the
computer's firewall.

## Playing over the internet with a Cloudflare tunnel

A tunnel carries web traffic from a name on your domain to the server, without opening ports on your
router or showing your home address. Players add the server as `wss://that.name`; direct addresses
keep working at home.

1. Run the server with `--web-port 53600`. It takes WebSocket connections there from the same
   machine only.
2. Install `cloudflared` on that machine (Cloudflare's package repository has Debian arm64 builds).
3. In the Cloudflare dashboard, under Zero Trust > Networks > Tunnels, create a tunnel and run the
   install command it shows on the server.
4. Give the tunnel a published application route: your name (for example `play.example.com`),
   service type HTTP, URL `localhost:53600`.

The game checks Cloudflare's certificate against the root certificates built into it
(`CoreEngine/Net/roots.h`), so the device's date must be right. The server believes Cloudflare's
`CF-Connecting-IP` header (for its per-person limits) only from its own machine. Movement goes
inside the connection instead of by UDP, so it lags more than a direct connection on a poor network.

## Accounts, friends and profiles

Each server has its own accounts. Anyone can play as a guest (`Guest_1234`) or create an account
in the game: tap your name on the home screen.

- **Profile:** your avatar, an About me text, your places and friend count. Your avatar follows
  your account to other devices.
- **Players:** search, and sort by newest, name, online or friends.
- **Friends:** send, accept and remove requests, see where friends are playing and join them.
- **Block:** removes the friendship, stops requests, hides where you are from them (and theirs
  from you) and hides their chat on your screen.
- A place belongs to a player when `Name.owner` beside it holds their name.

How it is protected:

- The connection to the server is encrypted (TLS 1.2). The server makes its own key the first
  time (`server.key` in the data folder) and each game remembers it; if it changes, the game
  refuses to connect until you remove and add the server again. The very first connection is
  trusted.
- Passwords are stored as Argon2id hashes, sign-in tokens as SHA-256 hashes.
- Joining a game needs a ticket from the lobby, signed, single-use and short-lived. The game
  connection itself (movement, chat, the world) is **not** encrypted.
- Sign-ins, registrations and friend requests are rate limited.
- No email addresses or names are asked for, so a forgotten password can only be reset by whoever
  runs the server.

Looking after accounts, in the server's folder:

```sh
LB_DATA=legacyblox-data php C_Engine/Server/php/admin.php list
LB_DATA=legacyblox-data php C_Engine/Server/php/admin.php ban NAME     # also unban, delete, password
```

Back up the data folder. If you open a server to the public, the law may require more of you
(for example about children): check before you do.

## Physics on several cores

Each instance is one process. Its physics shares the work of finding what touches what, and of
resolving it, among `--threads` threads; scripts and networking stay on one. It helps when hundreds
of parts are moving. On a Raspberry Pi 4, memory speed limits the gain: 1175 piled parts went from
9.5 to 16 steps a second (30 wanted); a desktop PC held 30.

## Device physics

With `--device-physics`, an instance may hand its physics to a player's device (the **source**):

- the game measures itself when it joins; the fastest player that is signed in, and clearly faster
  than the server, is chosen;
- the source simulates every loose part and sends back where they are, about 12 times a second; the
  server takes those places and passes them on to everyone else at `--sync-rate`;
- the server still runs the scripts, and tells the source what it did to parts (pushes, teleports,
  explosions, new parts);
- if the source goes quiet (its game is in the background, say), falls behind or leaves, the server
  takes over again, and doesn't ask that device again for a minute.

The server believes what the source says about where parts are, so a modified game could cheat:
leave this off for players you don't trust. A source uses more battery and upload (up to about
1 Mbit/s with hundreds of parts moving), and its parts reach other players a little later. A
Raspberry Pi 4 is faster than most old phones and tablets, so with only those playing it keeps the
physics.

## Web requests and saved data

With `--web-requests`, place scripts can fetch and send text over http and https (ports 80 and 443,
64 KB answers, 60 a minute for each running place). Addresses on the server itself and private
networks are refused. The requests come from your server's internet address, and anyone who can
publish a place can make them.

What scripts save for a signed-in player (`SaveNumber` and the like, or the editor's storage blocks)
is kept in `Name.rbxl.saves/` beside the place, one file for each account, and is there on their
next visit. Guests' data isn't kept.

## Publishing places

Accounts you allow can send places from the editor straight to the server. There are two roles:

- **Admin:** publishes, replaces any place, and chooses in the editor who else may publish. Only
  someone with access to the server's machine makes or removes admins.
- **Publisher:** publishes new places and replaces their own.

Nobody has a role to begin with. Register your account in the game, then on the server:

```sh
LB_DATA=legacyblox-data php C_Engine/Server/php/admin.php admin NAME      # also publisher, player
```

Published places go into the first folder the server was started with (one given only single files
takes none), as `Name.rbxl` with its `Name.owner`, `Name.png` and `Name.txt`. They are listed at
once, without a restart. A replaced place's old file is kept as `Name.rbxl.prev`; servers still
running it take no new players and close once empty. A place is at most 32 MB, and there are at most
64 places. Place scripts run on your machine (in a Lua sandbox without files or programs), so allow
people you trust.

## What is shared

The server runs the place: its physics and its Scripts. Each game loads the same place file and:

- creates, changes, moves and removes parts, decals, meshes and messages as the server says;
- joins parts exactly as the server has them;
- simulates moving parts itself, and is corrected by the server (everything moving 5 times a
  second, resting parts a few at a time);
- runs no scripts of its own.

Each device moves its own character. The server places a copy of it in its world for `Touched`
events, pushing loose parts, explosions and scripts, and tells the device about its health, walk
speed and being moved by a script. The building tools act on the server.

Chat goes through the server (at most five messages in ten seconds from each player, 120
characters each), which also fires `Player.Chatted` for the place's scripts. Sounds that scripts
play and explosions are passed on to every player; looping sounds also to those who join later.
Players who die fall to pieces on everyone's screen.

On a phone, large moving assemblies are not simulated while online: they follow the server.

## Limits

- Not shared: lighting changes, changes scripts make to characters (their colours or parts), and
  other players' health. Footsteps of others are not heard.
- LocalScripts are not run online.
- Players don't collide with each other. Chat has no filter.
- No reporting or moderation tools in the game yet; guests can join and chat.
- Join only servers you trust: their places run on your device. Scripts from a server are not run
  there, but the place loader has not been hardened against hostile files.
- A device doing the physics doesn't run the scripts: those stay on the server.

## Protocol

See `C_Engine/CoreEngine/Net/protocol.h` and `replicate.h`. TCP carries joining, each player's screen GUI (with their toolbar) and button taps, the place file,
the player list and changes to the world; UDP on the same port carries character positions (15
times a second) and moving assemblies. Other players are drawn 0.12 s in the past so their
movement stays smooth.
