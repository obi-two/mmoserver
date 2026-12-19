# stressbot: load-testing with bots

`stressbot.py` logs in many headless "players" at once. Each bot does what
the game client does: it logs in through the LoginServer, connects to the
ConnectionServer, enters the world with its character, and then runs around
near where it spawned, sending position updates once a second. It can also
talk in spatial chat, and log out and back in now and then. The servers do
the same work they would for that many real players: logins, character
loading, everyone seeing everyone move, saving.

It needs Python 3.8 or later and nothing else, and runs on Linux or Windows,
on the server machine or another one.

## 1. Make the bots' accounts and characters

On the server machine:

    sudo ./mmoserverdb/setup.sh add-bots 100

This makes accounts `stressbot001` to `stressbot100`, all with the password
you type, and one human character each at Mos Eisley (`--city` picks
another starting city: bestine, mos_espa, coronet, theed, ...). Professions
take turns. Run it again with a bigger number to add more; it only adds
what is missing. `--prefix` and `--first` make other sets.

When you are done, `sudo ./mmoserverdb/setup.sh remove-bots 100` deletes
their characters and bans the accounts.

## 2. Let many logins through

The LoginServer allows 5 logins a minute from one address, so most bots
would be turned away. For the test, add to `bin/config/loginserver.cfg`
of the build you run, and restart the LoginServer:

    LoginAttemptsPerAddress=0
    LoginChecksPerSecond=0

Take them out again before anyone else can reach the server.

## 3. Run the bots

    python3 tools/stressbot/stressbot.py --count 100 --password <bot password>

(or set `STRESSBOT_PASSWORD`). From another machine add
`--host <server address>`. The bots start at one a second; Ctrl-C (or
`--duration`) logs them out. Every 10 seconds it prints a line like:

    [   30s] online 100  logging in 0  logins ok 100 failed 0  drops 0  abandoned 0  login 0.4s (p95 0.5s)  rtt 8ms (p95 23, max 49)  in 758.6 KB/s  out 25.5 KB/s  25861 msgs/s  76.5 moves/s  resends 0

- **online / logging in**: bots in the world, and on their way
- **failed / drops**: logins that didn't make it, and bots the server cut
  off. The first time a new kind of problem shows up it is printed as
  `problem: ...`, and all of them are counted at the end
- **login**: seconds from connecting to standing in the world
- **rtt**: round trip of a ping to the ConnectionServer, in milliseconds;
  this is the lag players would feel
- **in / out, msgs/s**: traffic between the bots and the servers
- **resends**: packets the bots had to send again

Useful options (`--help` lists them all):

| Option | What it does |
|---|---|
| `--count N`, `--first N` | how many bots, from which number |
| `--login-rate R` | bots started per second (default 1) |
| `--duration S` | stop after S seconds |
| `--radius M` | how far they roam from the spawn point (default 50 m; 0 stands still) |
| `--navigation DIR` | folder with `scenery_<planet>.txt`, so they walk round walls (found by itself in `data/navigation` or `build/*/bin/navigation`) |
| `--through-walls` | walk in straight lines through everything, as the first version did |
| `--chat-every S` | each bot says something about every S seconds |
| `--churn S` | each bot logs out and back in about every S seconds |
| `--abandon F` | that share of logins quit half way, like a player closing the client at the login screen |
| `--no-retry` | don't log bots back in after a failed login or a drop |
| `--csv FILE` | also write the summaries to a spreadsheet file |
| `-v` | print each bot's steps (good with `--count 1` to check the setup) |

## 4. Measure the servers

In a second terminal on the server machine, while the bots run:

    python3 tools/stressbot/serverstats.py --csv server.csv

Every 5 seconds (`--interval`) it prints, for each server process:

- **cpu**: share of one CPU core (100% = a whole core; the zone's main
  loop is one thread, so near 100% there means it can't keep up)
- **mem**: memory in use (RSS). Steady growth over a long run is a leak
- **thr**: threads
- **rxq / drops**: bytes waiting in the server's UDP sockets, and packets
  the kernel threw away because they were full. A growing rxq means the
  server reads its network more slowly than packets come in
- **heap-warn / out-of-order / errors**: lines added to its log since the
  start: `MessageFactory Heap` warnings (falling behind, KNOWN_ISSUES #70),
  out-of-order packets between the servers (#69), and lines with error,
  fail, exception or assert

and for the machine: load average, UDP packets in and out a second, and
`rcvbuf errors` (packets dropped since the start because some socket's
buffer was full; if the bots run on the same machine, they may be the
bots' own). Ctrl+C (or `--duration S`) prints each server's average and
peak. The CSV has one row per server per sample, to chart next to
stressbot's own `--csv`.

It reads `/proc` and the logs only, so it needs no packages and costs the
servers nothing. It finds the servers from `server.sh`'s pid files
(`--preset linux-debug` or `--bin-dir` if you have both builds).

## Things to know

- Each login checks a password, which costs the LoginServer about 64 MB
  and tens of milliseconds. At 10 logins a second it uses a whole CPU core,
  so 2 to 5 a second is a good pace.
- Each bot gets every move of every other bot near it: 200 bots in one
  place is about 55,000 messages a second, more than one Python process
  reads. Run 50 bots a process (`--count 50 --first 1`, `--first 51`,
  ...), ideally on another machine. A bot that can't keep up looks to the
  server like a player on a bad connection, which is a test too, but not
  the one you meant. serverstats' `rcvbuf errors` climbing while the
  servers' own `drops` stay 0 means the bots are falling behind.
- Load-test a release build (`./build_server.sh -r`, `./server.sh -r`):
  a debug build is several times slower and fails much sooner.
- All bots of one city spawn on the same spot, so everyone sees everyone:
  the hardest case for the zone. Use `--city` with different sets, or a
  bigger `--radius`, to spread them out.
- The bots read the ground height from the zone's heightmap
  (`data/heightmaps/<planet>.hmpw`, found by itself in this checkout, or
  give the folder with `--heightmaps`), so players see them on the ground.
  Without it they stay at the spawn point's height (0 at the starting
  cities), which is underground and out of sight.
- Walking round walls: the bots read the planet's scenery (the client's
  own walls, archways and buildings' outer walls, written to
  `data/navigation/scenery_<planet>.txt` by `tools/client/scenery.py`, see
  `data/navigation/README.md`) and draw a half-metre grid of where a body
  can go, as the zone does for its creatures. They then pick places they
  can reach within `--radius` of the first bot's spawn and run the shortest
  way there. Without the file they walk straight through everything, and
  say so. A bot that logs in outside the map runs straight into it. Player
  structures and the insides of buildings are not on the map.
- Found with it so far (docs/KNOWN_ISSUES.md): #68 (fixed), #69, #70.
