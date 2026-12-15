#!/usr/bin/env bash
#
# Runs one MMOServer process in the foreground, for systemd
# (mmoserver-connection.service and mmoserver@.service). NAME is connection,
# chat, login, ping or a zone (tutorial, tatooine, ...). The build's bin
# directory is $MMOSERVER_BIN, or build/linux-release/bin of this checkout.
set -euo pipefail

name=${1:?usage: run-server.sh NAME}
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
bin_dir=${MMOSERVER_BIN:-$repo/build/linux-release/bin}

case "$name" in
    connection) exe=ConnectionServer; args=() ;;
    login) exe=LoginServer; args=() ;;
    ping) exe=PingServer; args=() ;;
    chat) exe=ChatServer; args=() ;;
    *)
        exe=ZoneServer
        args=(--ZoneName "$name")
        [[ -f $bin_dir/config/$name.cfg ]] || { echo "unknown zone '$name' (no config/$name.cfg)" >&2; exit 2; }
        if [[ $name != tutorial && ! -f $bin_dir/heightmaps/$name.hmpw ]]; then
            echo "$name: no heightmap (./build_server.sh --heightmaps $name)" >&2
            exit 2
        fi
        ;;
esac

[[ -x $bin_dir/$exe ]] || { echo "no $exe in $bin_dir (run ./build_server.sh -r)" >&2; exit 2; }
mkdir -p "$bin_dir/logs"
cd "$bin_dir"
exec "./$exe" "${args[@]}"
