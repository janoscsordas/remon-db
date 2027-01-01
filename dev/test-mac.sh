#!/bin/bash
# Runs the tests that need PostgreSQL and the Keychain on a Mac, with a throwaway server and
# keychain. It changes the default keychain while it runs, so it is meant for build machines.
set -euo pipefail
cd "$(dirname "$0")/.."
[ -n "${CI:-}" ] || { echo "This is for build machines; set CI=1 to run it anyway." >&2; exit 1; }
pg=$(brew --prefix postgresql@17)/bin; t=$(mktemp -d); old=$(security default-keychain | tr -d ' "')
trap '"$pg/pg_ctl" -D "$t/db" -m immediate stop > /dev/null; security default-keychain -s "$old"; security delete-keychain "$t/test.keychain-db"; rm -rf "$t"' EXIT
echo test-only > "$t/pw"
LC_ALL=C "$pg/initdb" -D "$t/db" -U postgres -A scram-sha-256 --pwfile="$t/pw" -E UTF8 > /dev/null
"$pg/pg_ctl" -D "$t/db" -w -l "$t/log" -o "-p 55433 -c listen_addresses=127.0.0.1 -k $t" start > /dev/null
security create-keychain -p throwaway "$t/test.keychain-db"
security list-keychains -s "$t/test.keychain-db" "$old"
security default-keychain -s "$t/test.keychain-db"
security unlock-keychain -p throwaway "$t/test.keychain-db"
export REMON_TEST_PG="host=127.0.0.1 port=55433 user=postgres password=test-only dbname=postgres"
export REMON_TEST_KEYRING="127.0.0.1:55433:postgres:test-only:postgres"
blood test
# The keyring test tries a wrong password on purpose. Without it in the log, the test did not run.
grep -m1 'password authentication failed' "$t/log"
security list-keychains -s "$old"
