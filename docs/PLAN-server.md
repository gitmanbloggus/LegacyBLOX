# Plan: the OpenBLOX server

Status: plan (November 2026). Replaces the server half of `PLAN-lua-and-server.md`.
Scripting is in `LUA.md`; the game server builds on its change tracking.

## 0. Agreed design (November 2026)

These decisions replace anything below that disagrees with them.

- **Anyone can play.** The live game server is **C++**, built from the engine. **PHP** handles
  the slower things: accounts, friends, avatars, place downloads, the server list and offline
  messages. PHP gives a joining player a short-lived signed ticket that the C++ server checks.
- **Every device simulates the world** and receives periodic sync packets. One **source** at a
  time is the reference:
  - the source runs the place's Scripts and sends parts being created, destroyed or changed;
  - each player always controls their own character and sends its movement 10-15 times a second.
- **Choosing the source.** By default the server is the source. It sends moving parts about 5
  times a second; its simulation runs at 30 steps a second (measured at under 5% of a PC core for
  the test places when quiet, about 25% in a heavy disaster; `--sim-rate` lowers it). As a server setting (weak hosts, trusted
  players), a client can be the source:
  - choose by simulation speed and connection quality, not rendering FPS alone;
  - a source must run without the handheld limit on moving assemblies;
  - if every client is under 10 FPS, the server takes over;
  - switch only when another source is clearly better for several seconds, or the current one
    drops below 10 FPS or disconnects.
- **Sync rate.** A faster source means fewer full syncs. A device that has drifted gets extra
  corrections of its own. Clients smooth corrections instead of jumping.
- **Cheating.** Reported FPS can be faked, so the server also measures each device's response
  time. Acting on odd values is left for later.
- **Transport:** TCP for what must arrive (joining, the place file, roster, chat, world events),
  UDP on the same port for positions. This replaces the custom reliability layer in section 7.

Build order:

| Step | Work | State |
|---|---|---|
| 1 | Server, joining by address, players see each other move | built (`SERVER.md`) |
| 2 | World events and physics sync, with the server as source | built (`SERVER.md`) |
| 3 | Client sources and speed-based switching | |
| 4 | PHP accounts, friends, avatars, places, tickets | built: accounts, friends, profiles, avatars, tickets (`SERVER.md`); uploading places waits for the editor |
| 5 | UI: 2016-style top bar and player list, health, sounds, chat, pause menu, particles, GUI objects, touch zoom (in-game chat needs step 1 only) | built, except GUI objects (put off with Natural Disasters) |

## 1. What it has to do

- **Accounts:**
  - register, log in, log out, sessions on several devices;
  - change password; delete account;
  - roles (player, moderator, admin) and bans.
- **Friends:**
  - requests, accept/decline, unfriend, block;
  - presence (online, in which place, can I join them);
  - private messages between friends.
- **Forum:** boards, threads, posts, editing, moderation (lock, pin, delete, move), reports.
- **Places:**
  - upload and update by their owner, with versions;
  - thumbnails, descriptions, visits, favourites;
  - the **live player count** per place;
  - Popular / Recent / Friends' places lists for the client's browser.
- **Server instances:**
  - each place runs as one or more instances with a player cap;
  - joining picks an instance with room and **starts a new one when all are full**;
  - "join friend" puts you in the friend's instance;
  - instances close when empty.
- **Chat:** in-game chat per instance (with the 2007 `Chatted` event for scripts), plus friend
  messages outside games.
- **Avatars and cosmetics:**
  - body colours, faces, shirts, pants, T-shirts, hats and gear;
  - a catalog of items, each user's inventory, and what is equipped;
  - the files for items (meshes, textures) are stored and served by the server.
- **Game data:** `Player:SaveNumber`/`LoadNumber` etc. stored per user per place, and badges
  (`BadgeService:AwardBadge`), which the scripts in the test places already call.

Clients:
- the **N900** (Maemo 5, glibc 2.5, 600 MHz, 256 MB);
- **Android 1.6+** phones (ARMv6 without FPU up to the Kindle Fire);
- the **PC** build.

Networks: home Wi-Fi to 3G-era mobile data. Everything below is sized for that.

## 2. Architecture

```
                 +------------------- one host (VPS or home PC) -------------------+
 clients  --TLS-->  API service (HTTP/JSON)  ---------------------->  database       |
 (N900,           |   accounts, friends, forum, places, avatars,       (PostgreSQL)  |
  Android,        |   catalog, assets, matchmaking, presence                         |
  PC)             |        |  start/stop instances, heartbeats                       |
          --UDP-->|   game servers (headless OpenBLOX engine)  <------ asset store   |
                  |   one process per instance; physics, scripts,      (files by     |
                  |   replication, in-game chat                         content hash)|
                  +------------------------------------------------------------------+
```

| Part | Job |
|---|---|
| **API service** | One program. Everything that is not real-time: accounts, sessions, friends, presence, private messages, forum, places, catalog, inventory, avatars, badges, player data, and the **matchmaker** (which instance to join, start new ones). Stateless apart from the database and the matchmaker's view of running instances, so it can be restarted at any time. |
| **Game servers** | The OpenBLOX engine built without GL (`make server`): it loads a place, runs physics and Scripts, owns the world, and talks to its players over UDP. One process per instance, so a crashing place takes down one instance, not the server. Started and stopped by the API service (locally, or through a small agent on other machines later). |
| **Database** | PostgreSQL: concurrent writers (API service, game servers' data saves through the API), transactions, full-text search for the forum. SQLite is fine for a single-person test setup, using the same SQL where possible. |
| **Asset store** | Files on disk, named by their SHA-256 (place files, thumbnails, item meshes and textures). The database only stores hashes. Content addressing gives free caching on clients (a hash never changes) and de-duplication. |

### Language choice
- **Game servers: C++.** They are the engine; no choice there.
- **API service: Go (recommended).** A single static binary, a good standard HTTP and TLS
  library, easy to deploy on a VPS or home PC, and simple concurrency for long-polling. Python
  (FastAPI) is the alternative if you'd rather hack on it quickly; C++ is possible but slow to
  build features in.

## 3. Security

- **Transport: TLS on every client.**
  - The N900 already has a working modern TLS stack in this project: notPipe-N900 links libcurl
    with mbedTLS (TLS 1.3) statically.
  - On Android, [Wolfius](https://github.com/gohoski/Wolfius) shows that wolfSSL brings TLS 1.3 to
    Android 1.5+. OpenBLOX should still bundle its TLS library in the app (mbedTLS as on the N900,
    or wolfSSL) rather than rely on Wolfius: Wolfius is a system-wide proxy that works best with
    root and its own CA installed, which most players won't have. A phone that does run Wolfius
    could still use the system's HTTPS through it. Either way the clients don't depend on their
    systems' 2010-era TLS.
  - The API service serves TLS itself (Let's Encrypt) or sits behind a reverse proxy.
  - Plain HTTP is allowed only when the server is configured as LAN-only.
- **Passwords:**
  - argon2id hashes (bcrypt as fallback);
  - minimum length;
  - login rate limits per account and per IP;
  - no password ever reaches a game server.
- **Sessions:** a random 256-bit token per device, stored hashed, revocable (log out everywhere).
- **Join tickets:**
  - The matchmaker gives the client a short-lived ticket (user id, instance id, expiry), signed
    with HMAC-SHA256 using a key shared with the game servers.
  - The game server checks the signature, so it never needs the user's session.
  - Tickets work once and expire after 60 s.
- **Game traffic:** UDP, after the ticket check, with per-connection keys from the handshake.
  Encrypting it (ChaCha20-Poly1305 via mbedTLS) is optional per server; the 600 MHz N900 can
  afford it at these packet rates, but measure first.
- **Server authority:**
  - Scripts, physics of unowned parts, damage and data saves happen only on the game server.
  - Clients own their character's movement (as in 2007), checked against speed and position
    limits.
  - Clients can never call the data/badge API directly.
- **Abuse:**
  - reports on posts, messages, users and places;
  - word filter (optional per board/server);
  - chat and post rate limits;
  - bans with reasons and expiry;
  - an audit log of moderator actions.
- **Privacy:**
  - email optional (only for password resets);
  - no real names;
  - account deletion removes personal data and anonymises posts.

## 4. Data model (PostgreSQL)

Main tables (ids are 64-bit; times are UTC):

| Table | Columns (main ones) |
|---|---|
| `users` | id, name (unique, case-insensitive), display_name, password_hash, email?, role, created, last_seen, banned_until, ban_reason |
| `sessions` | token_hash, user_id, device_name, created, last_used, expires |
| `friendships` | user_a, user_b (a < b), state (requested by a / requested by b / friends), since |
| `blocks` | user_id, blocked_id |
| `messages` | id, from_id, to_id, body, sent, read |
| `boards` | id, name, description, sort, min_role_to_post |
| `threads` | id, board_id, author_id, title, created, last_post, pinned, locked, deleted |
| `posts` | id, thread_id, author_id, body, created, edited, deleted, `tsvector` for search |
| `reports` | id, reporter_id, kind (post, message, user, place), target_id, reason, state, handled_by |
| `places` | id, owner_id, name, description, created, updated, visits, favourites, max_players, public, current_version |
| `place_versions` | place_id, version, file_hash, size, uploaded |
| `place_thumbs` | place_id, image_hash |
| `instances` | id, place_id, version, host, port, started, state (starting, running, closing), players, max_players, last_heartbeat |
| `presence` | user_id, status (offline, online, in-game), instance_id, updated |
| `items` | id, kind (hat, face, shirt, pants, tshirt, gear, body part), name, creator_id, price, files (mesh_hash, texture_hash, ...), attachment data, on_sale |
| `inventory` | user_id, item_id, acquired |
| `avatars` | user_id, body colours (head, torso, left/right arm, left/right leg), equipped item ids (hats up to 3, face, shirt, pants, t-shirt, gear) |
| `badges` | id, place_id, name, description, image_hash |
| `user_badges` | user_id, badge_id, awarded |
| `player_data` | user_id, place_id, key, value (text), updated (the 2010 `SaveNumber`/`SaveString` store) |
| `audit_log` | id, moderator_id, action, target, reason, time |

Currency (tickets/robux-like) is left out on purpose. Items are free or granted by admins unless
you want an economy; adding one later is a `balances` table and a `price` check.

## 5. API (HTTP/JSON, versioned under `/v1`)

Auth with `Authorization: Bearer <session token>`. Lists are paginated (`?cursor=`).

- **Accounts:**
  - `POST /v1/register` (name, password) and `POST /v1/login` (name, password, device_name) → token;
  - `POST /v1/logout`, `POST /v1/logout-all`;
  - `GET /v1/me`, `PATCH /v1/me` (display name, password, email), `DELETE /v1/me`.
- **Users:** `GET /v1/users/<id>` (profile: name, avatar, badges, places, friends count, online
  status if allowed).
- **Friends:**
  - `GET /v1/friends` (with presence: where they are, joinable?);
  - `POST /v1/friends/<id>` (request or accept), `DELETE /v1/friends/<id>`;
  - `GET /v1/friend-requests`;
  - `POST /v1/blocks/<id>`, `DELETE /v1/blocks/<id>`.
- **Messages:**
  - `GET /v1/messages?with=<id>`, `POST /v1/messages` (to, body);
  - `GET /v1/inbox` (unread counts).
- **Live updates:** `GET /v1/updates?since=<seq>`. One long-poll (held up to 25 s) delivers new
  messages, friend requests, presence changes and forum replies. Long-polling over plain HTTPS
  works on every client and keeps one connection, which is cheap for phone radios; WebSockets
  would need more client code for little gain.
- **Forum:**
  - `GET /v1/boards`, `GET /v1/boards/<id>/threads`;
  - `GET /v1/threads/<id>` (posts), `POST /v1/boards/<id>/threads`, `POST /v1/threads/<id>/posts`;
  - `PATCH`/`DELETE` own posts;
  - moderator actions: `POST /v1/threads/<id>/lock|pin|move`, `DELETE /v1/posts/<id>`;
  - `GET /v1/search?q=`;
  - `POST /v1/reports`.
- **Places:**
  - `GET /v1/places?sort=popular|recent|friends&search=` (each with `players_online`);
  - `GET /v1/places/<id>`;
  - `POST /v1/places` (upload) and `PUT /v1/places/<id>/file` (new version);
  - `POST /v1/places/<id>/favourite`;
  - files and thumbnails through the asset endpoint.
- **Assets:** `GET /v1/assets/<sha256>`: immutable, cacheable forever, gzip. Clients keep a cache
  folder keyed by hash.
- **Catalog and avatar:**
  - `GET /v1/catalog?kind=hat&page=`, `GET /v1/items/<id>`;
  - `GET /v1/inventory`, `POST /v1/items/<id>/take` (for free items);
  - `GET /v1/avatar`, `PUT /v1/avatar` (body colours, equipped items: only items you own);
  - `GET /v1/users/<id>/avatar` (for drawing other players).
- **Badges:** `GET /v1/users/<id>/badges`, `GET /v1/places/<id>/badges`.
- **Joining:**
  - `POST /v1/places/<id>/join` → `{ticket, host, port, instance_id}`, or `{status: "starting",
    retry_after: 2}` while a new instance boots;
  - `POST /v1/friends/<id>/join` (follow a friend).
- **Game servers only** (authenticated with the server key, not a user token):
  - `POST /v1/internal/heartbeat` (players, state);
  - `POST /v1/internal/player-data` (batch save), `GET /v1/internal/player-data?user=&place=`;
  - `POST /v1/internal/badges`;
  - `POST /v1/internal/presence`;
  - `POST /v1/internal/chat-log` (optional, for moderation).

## 6. Instances and matchmaking

The matchmaker lives in the API service and keeps the `instances` table up to date:

1. **`join(place)`:** find running instances of the place's current version with
   `players + reserved < max_players`, and pick the **fullest** one that still has room (better
   games than spreading players thin). Reserve a slot for 60 s (the ticket's life) and return the
   ticket.
2. **No room:** start a new instance. Choose the host with the most free capacity (CPU and
   memory from heartbeats), spawn `legacyblox-server --place <hash> --instance <id> --port <p>`
   (the place file comes from the asset store), mark it `starting`, and tell the client to retry
   in 2 s. Booting takes about a second for the test places on a PC. With several joins at once,
   only one start happens per place at a time (row lock on the place).
3. **Join a friend:** if the friend's presence says `in-game` and their instance has room, join it.
   Otherwise say why (full, private, offline).
4. **Heartbeats:**
   - every 5 s from each instance: player list, CPU time per tick, state;
   - after 3 missed heartbeats, the instance is considered dead (its players get "disconnected"
     and can rejoin);
   - player counts per place = the sum over its instances, cached and pushed to `places`
     every 5 s for the browser's `players_online`.
5. **Shutdown:** an instance with no players for 60 s saves pending player data, reports `closing`
   and exits. When a place is updated, old-version instances keep running but take no new
   players; they close as they empty.
6. **Capacity:**
   - `max_players` per place (default 12; the 2007 default was around 6-12);
   - a host-level cap on instances.
   
   On a small VPS, a simple place with 8 players should take well under one core; Natural
   Disasters-style places with constant script activity will tell us real numbers (measure in
   milestone 3).

## 7. The game server and its protocol

The engine pieces come from `LUA.md` step 1 (live world and change tracking).

- **Transport:** UDP. One packet ≤ 1200 bytes (safe MTU over mobile networks). Two channels:
  - **reliable-ordered:** joins, instance creation/deletion, property changes, chat, events;
  - **unreliable-latest:** positions and velocities.
  
  Reliability uses sequence numbers with acknowledgement bitfields and resend after RTT × 1.5 (a
  small, well-understood scheme; RakNet is not needed).
- **Handshake:**
  1. Client sends the join ticket.
  2. The server checks the HMAC and expiry, and sends back the session key and the place's file
     hash.
  3. The client loads the place file from its cache, or downloads it from the asset endpoint.
  4. The server streams the **difference** between the file and the live world (instances
     created, removed or changed since load), so the join payload stays small.
- **Replication:**
  - Every instance gets a network id.
  - The server sends create (class, parent, properties), destroy, and property changes from the
    engine's change tracking.
  - Moving parts and other characters: 10 Hz to phones, 20 Hz to PCs (per client, decided by the
    client's hello).
  - Quantisation: position 3 × 16-bit relative to the place bounds (about 1/8 stud precision on a
    4000-stud place), rotation as a 32-bit smallest-three quaternion.
  - Only parts within a radius of the player, plus anything a script touches, so a Natural
    Disasters map change is sent once, not every frame.
  - Clients interpolate 100-150 ms behind.
- **Characters:**
  - Each client simulates its own character and sends position, velocity, look direction and
    animation state at 10-15 Hz.
  - The server checks speed, flight and teleports against what server scripts did, and corrects
    the client if needed (as 2007 did).
- **Scripts:**
  - `Script`s run on the server.
  - `LocalScript`s run on the owning client (in its character, Backpack or PlayerGui).
  - `Chatted` fires on the server from in-game chat.
  - Messages/Hints and GUI objects replicate like any instance.
- **Bandwidth target:** a busy 12-player instance under 15 KB/s down and 3 KB/s up per phone,
  which leaves room for slower networks.

## 8. Chat

- **In-game chat:**
  - sent on the reliable channel to the game server;
  - checked (length, rate: 5 messages per 10 s; word filter if the server enables it);
  - fired to scripts as `Player.Chatted`, then broadcast to the instance;
  - logged with the instance id for reports, kept for 30 days.
- **Friend messages:** go through the API (section 5), delivered by the long-poll. Stored until
  deleted, readable from the client's Friends screen while in a game too.
- **Commands:** `/w <name>` whispers inside an instance; admins get `/kick` and `/ban`. Places can
  add their own commands with `Chatted`, as the "Advanced Commands" script in Autumn already does.

## 9. Avatars and cosmetics

- **What exists already:** the client draws the 2007 character from `fonts/character.rbxm` with
  body colours from the file. The 2009 client content has the meshes for the classic body
  (`torso.mesh`, `leftarm.mesh`, ...) and the composite shirt/pants templates
  (`CompositShirtTemplate.mesh`, `CompositPantsTemplate.mesh`).
- **Client work:**
  - **Mesh loader:** a loader for Roblox `.mesh` files (version 1.00/1.01 are text: vertices with
    normals and UVs). It is also needed for `FileMesh` SpecialMeshes in places (Autumn's trees),
    so it pays twice.
  - **Hats:** a mesh plus texture, attached to the head with the item's attachment point
    (2009: `AttachmentPos`/`AttachmentForward`/`AttachmentRight`).
  - **Shirts and pants:** a template image mapped onto the body with the composite meshes; the
    client composes the body texture once per avatar (one 256×256 texture on the N900).
  - **Faces:** a decal on the head (the face decal already works).
  - **Gear:** a `Tool` model; needs Tools from `LUA.md` step 6.
- **Server side:**
  - items store their files by hash and their attachment data;
  - `avatars` stores body colours and what is equipped;
  - the game server sends each player's appearance (item ids and colours) to the others on join;
  - clients fetch and cache item files by hash.
- **Starter catalog:**
  - the classic faces and a set of hats made for OpenBLOX (meshes we make or that people upload
    with clear rights);
  - not Roblox catalog items, which belong to Roblox and their creators.
- **Avatar screen:** body colour pickers, an inventory grid by kind, a rotating preview (the engine
  already draws the character in the game; the preview reuses that).

## 10. Forum

- **Boards:** for example Announcements (admins post), General, Places, Scripting, Help, Off-topic.
- **Threads and posts:**
  - plain text with a few formatting codes (`[b]`, `[i]`, `[quote]`, links), rendered by the
    client UI;
  - no images at first (they need moderation and bandwidth).
- **Reading in the client:**
  - a Forum screen with boards → threads → posts, paged 20 at a time;
  - replies typed with the hardware keyboard (N900, Backflip) or the Android on-screen keyboard
    (needs `InputMethodManager` from the Java side).
- **Moderation:** pin, lock, move, delete, edit history kept, reports queue, bans from a post.
- **Search:** PostgreSQL full-text on titles and bodies.
- **Also a web front end?** The same API could feed a small website for the forum and profiles;
  optional, after the client screens.

## 11. Client work (in this repository)

New screens in the engine-drawn UI:
- **Log in / register**, shown first when a server is configured (or "Play offline").
- **Online tab** in the places browser:
  - Popular / Recent / Friends' places with player counts;
  - Join; downloading with progress.
- **Friends:** list with presence and Join, requests, messages.
- **Forum:** as above.
- **Avatar editor and catalog.**
- **In-game:** chat box (open with a key or a HUD button), player list, notifications (friend
  online, message).

Under the hood:
- **HTTP client** with mbedTLS (shared with notPipe's setup), JSON (a small parser), the asset
  cache.
- **The UDP client** for game servers and the replication receiver.
- **Text input:** the UI only has search typing now; it needs a real text field (cursor,
  selection-free editing, on-screen keyboard on Android).

## 12. Deployment

- **Production:** one Linux host (a 2-core VPS with 2-4 GB RAM is plenty to start). Docker
  Compose or plain systemd units: `legacyblox-api`, `postgres`, and game servers spawned by the API
  service.
- **Ports:** 443/tcp (API) and a UDP range for instances (for example 30000-30200). Behind a home
  router that means port forwarding for the UDP range.
- **Backups:** nightly `pg_dump` plus the asset folder (content-addressed, so incremental copies
  are trivial).
- **Configuration:**
  - server name, public URL, LAN-only mode, registration open/invite-only;
  - word filter on/off, default `max_players`, instance limits.
- **Monitoring:** `/v1/internal/status` (instances, players, errors) and logs. A tiny admin page
  can come with the web front end.

## 13. Milestones

| # | Milestone | Depends on |
|---|---|---|
| 1 | API service skeleton: accounts, sessions, TLS, database migrations | |
| 2 | Client: HTTP+TLS (mbedTLS), log in/register screens, the Online tab browsing places, downloads and the asset cache; play downloaded places solo | 1 |
| 3 | Headless game server; join tickets; one instance, players see each other move | 2, `LUA.md` step 1 |
| 4 | Replication of instances and moving parts; server Scripts, LocalScripts on clients; in-game chat with `Chatted` | 3 |
| 5 | Matchmaker: several instances, start new ones when full, heartbeats, player counts, join friend | 3 |
| 6 | Friends, presence, private messages, long-poll updates | 1 |
| 7 | Player data and badges stored per account | 4 |
| 8 | Forum (API + client screens), reports and moderation | 1 |
| 9 | Avatars: mesh loader, body colours, faces, hats, shirts/pants; catalog and inventory; avatar screen | 4 |
| 10 | Tuning on the N900 and Android over mobile data; admin tools; optional web front end | all |

Milestones 6 and 8 can be done in parallel with 3-5 (they only need the API service).

## 14. Decisions for you

1. **API service language:** Go (recommended), Python, or C++.
2. **Hosting:** a VPS on the internet or your PC on the LAN first. This decides TLS certificates
   (Let's Encrypt needs a domain) and UDP port forwarding.
3. **Registration:** open, or invite-only (safer for a small community at first).
4. **Economy:** none (recommended to start), or a currency for items.
5. **Cosmetics content:** who makes the starter hats/shirts, and whether users may upload items
   (needs moderation).
6. **Protocol:** our own (recommended, section 7). Compatibility with real 2007/2009 clients
   remains a separate, much larger project.
