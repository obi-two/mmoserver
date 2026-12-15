#!/usr/bin/env bash
#
# Undoes install-services.sh: stops the servers and the backup timer, then
# removes their systemd units, the logrotate, coredump and journald settings.
# The databases, the build, bin/logs/ and the backup dumps are kept.
# Run with -h for usage.
set -euo pipefail

usage() {
    cat <<USAGE
Usage: sudo $(basename "$0") [--purge-backups]

Stops mmoserver.target and the nightly backup, and removes everything
install-services.sh put under /etc. Afterwards run the servers by hand
(./server.sh start, or ./server.sh debug).

Kept: the databases, the build, bin/logs/, /var/backups/mmoserver and
/etc/mmoserver/backup.env.

  --purge-backups    Also delete /var/backups/mmoserver and /etc/mmoserver
  -h, --help         Show this help and exit
USAGE
}

purge=
while [[ $# -gt 0 ]]; do
    case "$1" in
        --purge-backups) purge=1 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "error: unknown option '$1'" >&2; usage >&2; exit 2 ;;
    esac
    shift
done
[[ $EUID -eq 0 ]] || { echo "error: run with sudo" >&2; exit 2; }

unit_dir=/etc/systemd/system

# Everything loaded or enabled whose name starts with mmoserver, including
# the zone instances (mmoserver@tatooine.service ...).
mapfile -t units < <(
    {
        systemctl list-units --all --plain --no-legend 'mmoserver*' | awk '{print $1}'
        find "$unit_dir" -name 'mmoserver*' \( -type f -o -type l \) -printf '%f\n'
    } | grep -E '^mmoserver.*\.(service|target|timer)$' | sort -u
)

echo "Stopping the servers and the backup timer"
systemctl stop mmoserver.target mmoserver-backup.timer 2>/dev/null || true
if [[ ${#units[@]} -gt 0 ]]; then
    systemctl stop "${units[@]}" 2>/dev/null || true
    systemctl disable "${units[@]}" 2>/dev/null || true
fi

remove() {
    if [[ -e $1 || -L $1 ]]; then
        rm -rf "$1"
        echo "removed $1"
    fi
}

# Unit files, plus any enable symlinks left in *.wants/ directories.
while IFS= read -r -d '' path; do
    remove "$path"
done < <(find "$unit_dir" -name 'mmoserver*' \( -type f -o -type l \) -print0)
find "$unit_dir" -depth -type d -name 'mmoserver*' -empty -delete

remove /etc/logrotate.d/mmoserver
remove /etc/systemd/coredump.conf.d/mmoserver.conf
remove /etc/systemd/journald.conf.d/mmoserver.conf

if [[ $purge ]]; then
    remove /var/backups/mmoserver
    remove /etc/mmoserver
fi

systemctl daemon-reload
systemctl reset-failed 'mmoserver*' 2>/dev/null || true
systemctl restart systemd-journald || true

echo
if systemctl list-units --all --plain --no-legend 'mmoserver*' | grep -q .; then
    echo "warning: some mmoserver units are still loaded:" >&2
    systemctl list-units --all --plain --no-legend 'mmoserver*' >&2
else
    echo "Services removed. Nothing starts at boot any more."
fi
[[ $purge ]] || echo "Backups kept in /var/backups/mmoserver (--purge-backups deletes them)."
echo "Run the servers by hand now: ./server.sh debug   (or ./server.sh start)"
