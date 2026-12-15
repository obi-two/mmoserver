# Running a public server on Linux

These files turn a build into a server that looks after itself: each server
process is a systemd service that restarts when it crashes, crashes leave a
core dump, logs are rotated, and the database is backed up every night to
another machine.

Tested on Ubuntu 24.04 (systemd 255, MariaDB 10.11). systemd 249 or later is
needed (Ubuntu 22.04+, Debian 12+).

## 1. Build and set up the database

```sh
./build_server.sh -r --heightmaps tatooine     # release build (RelWithDebInfo)
sudo ./mmoserverdb/setup.sh install --public-address <the server's public IP>
sudo ./mmoserverdb/setup.sh add-account <name>
```

The release build keeps its debug symbols, so a crash dump shows where it
crashed. Run the servers as an ordinary account that owns the checkout,
never as root.

## 2. Install the services

```sh
sudo apt install systemd-coredump logrotate rsync   # rclone too, if you use it
sudo ./deploy/linux/install-services.sh --zones "tutorial tatooine"
sudo systemctl start mmoserver.target
```

`--user` picks the account the servers run as (default: whoever ran sudo).
To look at the files before installing anything:
`./deploy/linux/install-services.sh --user <name> --dest /tmp/preview`.

| What | How |
|------|-----|
| Start / stop everything | `sudo systemctl start mmoserver.target` / `stop` |
| Restart everything | `sudo systemctl restart mmoserver.target` |
| Status | `systemctl list-units 'mmoserver*'` |
| Live logs | `journalctl -u 'mmoserver*' -f` |
| One server's log | `journalctl -u mmoserver@tatooine` |
| Crashes | `coredumpctl list`, then `coredumpctl gdb <PID>` and `bt` |

What the services do:

- **Restart**: a server that exits is started again after 10 seconds, without
  limit. When the ConnectionServer restarts, the others stop with it and
  come back after it (they register with it at startup).
- **Start at boot**, after the database.
- **Stopping one server alone** does not stick: `mmoserver.target` starts it
  again. Stop the whole target instead, or take the zone out with
  `install-services.sh --zones ...` and `systemctl daemon-reload`.
- **Core dumps** go to systemd-coredump, up to 8 GB each and 10 GB in all
  (`/etc/systemd/coredump.conf.d/mmoserver.conf`).
- **Logs**: the servers' output goes to the journal, kept for 30 days or
  2 GB. The files in `bin/logs/` are rotated daily (or at 200 MB), 14 kept.
- Do not also run `./server.sh start`: it would start a second copy.

## 3. Backups

Every night at about 04:30 (server time) `mmoserver-backup.service` dumps
all MMOServer databases without stopping the servers, keeps 7 days of dumps
in `/var/backups/mmoserver`, and copies the new dump off the machine.

Set where in `/etc/mmoserver/backup.env` (the installer creates it from
`backup.env.example`):

- `BACKUP_REMOTE=user@backup-host:/srv/backups/mmoserver/` for rsync over
  ssh. Give root an ssh key first: `sudo ssh-keygen`, then
  `sudo ssh-copy-id user@backup-host`.
- `BACKUP_REMOTE=rclone:remote:bucket/mmoserver` for any rclone remote
  (S3, Backblaze B2, Google Drive...). Run `sudo rclone config` first. Old
  dumps there are deleted after `BACKUP_REMOTE_KEEP_DAYS` (30).

Without `BACKUP_REMOTE` the dump is still made, but the backup is reported
as failed, so it is not forgotten.

Run one now and check it:

```sh
sudo systemctl start mmoserver-backup
systemctl status mmoserver-backup        # "Dump completed", "copied to ..."
systemctl list-timers mmoserver-backup   # the next run
```

Restore (stop the servers first; this replaces the databases):

```sh
sudo systemctl stop mmoserver.target
gunzip -c /var/backups/mmoserver/mmoserver_<date>.sql.gz | sudo mariadb
sudo systemctl start mmoserver.target
```

## Removing the services

To go back to running the servers by hand (for a Debug build, say):

```sh
sudo ./deploy/linux/uninstall-services.sh
./server.sh debug          # or ./server.sh start; -r for the release build
```

It stops everything, removes the units, the backup timer and the logrotate,
coredump and journald settings. The databases, the build, `bin/logs/` and
the dumps in `/var/backups/mmoserver` are kept (`--purge-backups` deletes
the dumps and `/etc/mmoserver` too). `install-services.sh` puts it all back.

## Login limits

The LoginServer refuses logins before they reach the database once an
address has tried 5 in a minute, an account has had 10 wrong passwords in
15 minutes, or the whole server has started 10 password checks in the
current second. Each check uses about 64 MB, so this keeps a flood of
logins from exhausting memory. The player sees a message to wait and try
again. The limits are in `config/loginserver.cfg` (`LoginAttemptsPerAddress`
and the settings next to it); refused logins are logged with their address.
