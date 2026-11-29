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
| `--port N` | TCP **and** UDP port (default 53640) |
| `--max-players N` | per server, default 12, up to 32 |
| `--max-instances N` | run at most this many instances (default 8) |
| `--empty-close N` | close an instance left empty for N seconds (default 60) |
| `--bind ADDRESS` | listen on one address only, for example `127.0.0.1` |
| `--sync-rate N` | times a second moving parts are sent (default 5) |
| `--sim-rate N` | times a second the world is simulated (default 30) |

It needs only a C++ compiler (Linux).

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

For testing, `OB_JOIN=address` shows a server's places as soon as the game starts, and
`OB_PLACE=name` joins one of them.

On your home network, use the server computer's local address. From elsewhere, forward the port
and the next `--max-instances` ports (TCP and UDP) on your router, and allow them through the
computer's firewall.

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
- No accounts and no passwords: anyone who can reach the port can join, under any name.
- Nothing is encrypted.
- Join only servers you trust: their places run on your device. Scripts from a server are not run
  there, but the place loader has not been hardened against hostile files.
- The server as source only: letting a fast player's device be the source (step 3) is not built.

## Protocol

See `C_Engine/CoreEngine/Net/protocol.h` and `replicate.h`. TCP carries joining, the place file,
the player list and changes to the world; UDP on the same port carries character positions (15
times a second) and moving assemblies. Other players are drawn 0.12 s in the past so their
movement stays smooth.
