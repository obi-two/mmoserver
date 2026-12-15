#!/usr/bin/env bash
#
# Installs the MMOServer as systemd services on a Linux server: one unit per
# server process with automatic restart, crash dumps, log rotation, a bounded
# journal and the nightly database backup. Run with -h for usage.
set -euo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd "$here/../.." && pwd)

usage() {
    cat <<USAGE
Usage: sudo $(basename "$0") [options]

Options:
  --user USER        Account the servers run as (default: the user who ran
                     sudo). It must own the checkout and the build.
  --zones "Z1 Z2"    Zones to run (default: "tutorial tatooine")
  --bin DIR          The build's bin directory
                     (default: $repo/build/linux-release/bin)
  --no-backup        Do not install the nightly backup timer
  --dest DIR         Write the files under DIR instead of / and do not touch
                     systemd (to look at them first)
  -h, --help         Show this help and exit

Build first: ./build_server.sh -r   (release build, with debug symbols for
crash dumps). Then: systemctl start mmoserver.target
USAGE
}

user=${SUDO_USER:-}
zones="tutorial tatooine"
bin_dir=$repo/build/linux-release/bin
backup=1
dest=

while [[ $# -gt 0 ]]; do
    case "$1" in
        --user) user=${2:?}; shift ;;
        --zones) zones=${2:?}; shift ;;
        --bin) bin_dir=${2:?}; shift ;;
        --no-backup) backup= ;;
        --dest) dest=${2:?}; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "error: unknown option '$1'" >&2; usage >&2; exit 2 ;;
    esac
    shift
done

[[ $user && $user != root ]] || { echo "error: give --user (the servers must not run as root)" >&2; exit 2; }
id "$user" >/dev/null 2>&1 || { echo "error: no user '$user'" >&2; exit 2; }
group=$(id -gn "$user")
if [[ -z $dest ]]; then
    [[ $EUID -eq 0 ]] || { echo "error: run with sudo" >&2; exit 2; }
    [[ -x $bin_dir/ConnectionServer ]] || { echo "error: no build in $bin_dir (./build_server.sh -r)" >&2; exit 2; }
    version=$(systemctl --version | awk 'NR==1 {print $2}')
    (( version >= 249 )) || echo "warning: systemd $version is older than 249: servers that stop are not started again by mmoserver.target" >&2
fi

units=(mmoserver-connection.service)
for name in chat login ping $zones; do
    units+=("mmoserver@$name.service")
done

render() {
    sed -e "s|@USER@|$user|g" -e "s|@GROUP@|$group|g" -e "s|@BIN_DIR@|$bin_dir|g" \
        -e "s|@REPO@|$repo|g" -e "s|@UNITS@|${units[*]}|g" "$1"
}

install_file() {  # install_file SOURCE TARGET (rendered)
    local target=$dest$2
    mkdir -p "$(dirname "$target")"
    render "$1" > "$target"
    chmod 644 "$target"
    echo "wrote $target"
}

unit_dir=/etc/systemd/system
for unit in mmoserver.target mmoserver-connection.service mmoserver@.service; do
    install_file "$here/systemd/$unit" "$unit_dir/$unit"
done
if [[ $backup ]]; then
    install_file "$here/systemd/mmoserver-backup.service" "$unit_dir/mmoserver-backup.service"
    install_file "$here/systemd/mmoserver-backup.timer" "$unit_dir/mmoserver-backup.timer"
fi
install_file "$here/logrotate.conf" /etc/logrotate.d/mmoserver
install_file "$here/coredump.conf" /etc/systemd/coredump.conf.d/mmoserver.conf
install_file "$here/journald.conf" /etc/systemd/journald.conf.d/mmoserver.conf

if [[ $backup ]]; then
    env_file=$dest/etc/mmoserver/backup.env
    if [[ ! -e $env_file ]]; then
        mkdir -p "$(dirname "$env_file")"
        install -m 600 "$here/backup.env.example" "$env_file"
        echo "wrote $env_file (set BACKUP_REMOTE in it)"
    fi
    backup_dir=$(sed -n 's/^BACKUP_DIR=//p' "$env_file" | tail -1)
    backup_dir=$dest${backup_dir:-/var/backups/mmoserver}
    mkdir -p "$backup_dir"
    chmod 700 "$backup_dir"
fi

if [[ $dest ]]; then
    echo "Files written under $dest; systemd not changed."
    exit 0
fi

if ! command -v coredumpctl >/dev/null; then
    echo "note: install systemd-coredump to keep crash dumps (sudo apt install systemd-coredump)"
fi
systemctl daemon-reload
systemctl restart systemd-journald || true
systemctl enable mmoserver.target "${units[@]}"
[[ $backup ]] && systemctl enable --now mmoserver-backup.timer

cat <<DONE

Installed. Servers: ${units[*]}
  Start:   sudo systemctl start mmoserver.target
  Stop:    sudo systemctl stop mmoserver.target
  Status:  systemctl list-units 'mmoserver*'
  Logs:    journalctl -u 'mmoserver*' -f     (and $bin_dir/logs/)
  Crashes: coredumpctl list; coredumpctl gdb <PID>
  Backup:  sudo systemctl start mmoserver-backup   (test it once now)
They start at boot. Do not also run ./server.sh start.
DONE
