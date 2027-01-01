#!/bin/sh
# Runs the tests that need PostgreSQL and a keyring, with throwaway ones: a container, and a
# gnome-keyring on a private message bus with its files in a temporary home.
set -e
cd "$(dirname "$0")/.."; . ./.env.sh
name="remon-test-$$"; home=$(mktemp -d)
trap 'docker rm -f "$name" > /dev/null 2>&1; rm -rf "$home"' EXIT
docker run -d --rm --name "$name" -e POSTGRES_PASSWORD=test-only -p 127.0.0.1::5432 postgres:18-alpine > /dev/null
port=$(docker port "$name" 5432/tcp | sed 's/.*://')
tries=0
until docker exec "$name" psql -h 127.0.0.1 -U postgres -c 'select 1' > /dev/null 2>&1 || [ $tries -ge 60 ]; do sleep 1; tries=$((tries + 1)); done
export REMON_TEST_PG="host=127.0.0.1 port=$port user=postgres password=test-only dbname=postgres"
export REMON_TEST_KEYRING="127.0.0.1:$port:postgres:test-only:postgres"
export XDG_DATA_HOME="$home/data" XDG_RUNTIME_DIR="$home/run"; mkdir -p -m 700 "$XDG_DATA_HOME" "$XDG_RUNTIME_DIR"
dbus-run-session -- sh -c 'printf throwaway | gnome-keyring-daemon --unlock --components=secrets > /dev/null; exec blood test'
