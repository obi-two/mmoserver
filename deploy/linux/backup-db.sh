#!/usr/bin/env bash
#
# Dumps the MMOServer databases, keeps a few days of dumps here and copies
# each new dump off this machine. Run nightly by mmoserver-backup.timer;
# settings in /etc/mmoserver/backup.env (see backup.env.example). Exits
# non-zero if the dump or the off-site copy failed, so systemd shows the
# backup as failed (systemctl status mmoserver-backup).
#
# Restore: gunzip -c FILE.sql.gz | sudo mariadb
set -euo pipefail

repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
backup_dir=${BACKUP_DIR:-/var/backups/mmoserver}
keep_days=${BACKUP_KEEP_DAYS:-7}
remote=${BACKUP_REMOTE:-}
remote_keep_days=${BACKUP_REMOTE_KEEP_DAYS:-30}
databases=(swganh swganh_archive swganh_astromech swganh_config swganh_logs)

log() { echo "backup: $*"; }
die() { echo "backup: error: $*" >&2; exit 1; }

# Database login: DB_USER/DB_PASS from the environment; else, as root, the
# database's own root login over its socket (the servers' database user may
# not read stored procedures that root created, so its dump fails); else
# the servers' login from mmoserverdb/local.cfg.
cfg_value() {
    local file=$repo/mmoserverdb/local.cfg
    [[ -r $file ]] || return 0
    sed -n "s/^[[:space:]]*$1[[:space:]]*=[[:space:]]*//p" "$file" | tail -1 | tr -d '\r'
}
db_host=${DB_HOST:-}
db_port=${DB_PORT:-}
db_user=${DB_USER:-}
db_pass=${DB_PASS:-}
if [[ -z $db_user && $EUID -ne 0 ]]; then
    db_host=${db_host:-$(cfg_value DBServer)}
    db_port=${db_port:-$(cfg_value DBPort)}
    db_user=$(cfg_value DBUser)
    db_pass=$(cfg_value DBPass)
    [[ $db_user ]] || die "no database login: run as root, set DB_USER/DB_PASS in /etc/mmoserver/backup.env, or run mmoserverdb/setup.sh install"
fi

dump=$(command -v mariadb-dump || command -v mysqldump) || die "mariadb-dump/mysqldump not installed"

mkdir -p "$backup_dir"
chmod 700 "$backup_dir"
stamp=$(date +%Y-%m-%d_%H%M)
file=$backup_dir/mmoserver_$stamp.sql.gz
partial=$file.partial

# The password goes in a temporary options file, never on the command line.
umask 077
options=$(mktemp)
trap 'rm -f "$options" "$partial"' EXIT
{
    echo "[client]"
    [[ $db_user ]] && echo "user=$db_user"
    [[ $db_pass ]] && echo "password=$db_pass"
    [[ $db_host ]] && echo "host=$db_host"
    [[ $db_port ]] && echo "port=$db_port"
    true
} > "$options"

log "dumping ${databases[*]} to $file"
# --single-transaction: a consistent copy without stopping the servers
# (the tables are InnoDB). --routines/--triggers/--events: the stored
# procedures the servers call.
set -o pipefail
"$dump" --defaults-extra-file="$options" --single-transaction --quick \
    --routines --triggers --events --hex-blob --default-character-set=utf8mb4 \
    --databases "${databases[@]}" | gzip -6 > "$partial" \
    || die "the dump failed; $file not written"
gzip -t "$partial" || die "the dump is not a valid gzip file"
zcat "$partial" | tail -1 | grep -q "Dump completed" || die "the dump is incomplete"
mv "$partial" "$file"
log "dump ok ($(du -h "$file" | cut -f1))"

# Local retention.
find "$backup_dir" -maxdepth 1 -name 'mmoserver_*.sql.gz' -mtime +"$keep_days" -print -delete \
    | sed 's/^/backup: removed old /'

# Off-site copy.
if [[ -z $remote ]]; then
    die "BACKUP_REMOTE is not set: the dump is on this machine only"
elif [[ $remote == rclone:* ]]; then
    target=${remote#rclone:}
    command -v rclone >/dev/null || die "rclone is not installed"
    rclone copy --retries 3 "$file" "$target" || die "copy to $target failed"
    rclone delete --min-age "${remote_keep_days}d" --include 'mmoserver_*.sql.gz' "$target" \
        || log "warning: could not prune old dumps at $target"
    log "copied to $target"
else
    command -v rsync >/dev/null || die "rsync is not installed"
    ok=
    for attempt in 1 2 3; do
        if rsync -t --partial -e "ssh -o BatchMode=yes" "$file" "$remote"; then
            ok=1
            break
        fi
        sleep $((attempt * 30))
    done
    [[ $ok ]] || die "copy to $remote failed"
    log "copied to $remote"
fi
