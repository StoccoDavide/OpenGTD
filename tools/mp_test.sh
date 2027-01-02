#!/bin/sh
# Multiplayer test: a dedicated server and a null-driver client on localhost. The client joins as a
# new company and builds a grid with network commands (substations, plants, a pylon, a planner
# route, a line, tariff, governor and phase shifter). Both print the grid hash every 2 game days;
# the hashes of the same dates must be equal and neither side may report a desync.
# The game starts in 2015 so the client can build wind, solar and batteries (unlock years, DECISIONS 54).
# Usage: tools/mp_test.sh [days]   (uses build/opengtd, or $OPENGTD_BIN). Exit code 0 on success.
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="${OPENGTD_BIN:-$ROOT/build/opengtd}"
DAYS="${1:-24}"
DIR="$ROOT/run/tests/mp"
# A free port (other test runs may be listening).
PORT=$((30000 + $$ % 20000))
while lsof -nP -iTCP:$PORT -iUDP:$PORT >/dev/null 2>&1; do PORT=$((PORT + 1)); done
rm -rf "$DIR"
for side in server client; do
	mkdir -p "$DIR/$side/scripts" "$DIR/$side/baseset"
	BASESET="$ROOT/build/baseset/opengfx-7.1.tar"
	[ -f "$BASESET" ] || BASESET="$(dirname "$BIN")/baseset/opengfx-7.1.tar"
	cp "$BASESET" "$DIR/$side/baseset/"
	printf '[gui]\nautosave = off\nautosave_on_exit = false\n[difficulty]\nmax_loan = 5000000\n[network]\nserver_port = %s\nserver_game_type = local\n' "$PORT" > "$DIR/$side/openttd.cfg"
	# Private settings are not read from openttd.cfg: set them before the network starts.
	printf 'name gtd_%s\nserver_name gtd_test\nsetting use_relay_service never\n' "$side" > "$DIR/$side/scripts/autoexec.scr"
done
# Server: hash log from the start.
printf 'gtd_hashlog 2\n' > "$DIR/server/scripts/game_start.scr"
# Client: hash log, then the two build stages once the map is loaded, then quit.
printf 'gtd_hashlog 2\ngtd_after_days 1 scripts/loan.scr\ngtd_after_days 2 scripts/objects.scr\ngtd_after_days 5 scripts/lines.scr\ngtd_after_days %s scripts/quit.scr\n' "$DAYS" > "$DIR/client/scripts/on_client.scr"
printf 'gtd_netbuild loan\n' > "$DIR/client/scripts/loan.scr"
printf 'gtd_netbuild objects\n' > "$DIR/client/scripts/objects.scr"
printf 'gtd_netbuild lines\n' > "$DIR/client/scripts/lines.scr"
printf 'gtd_report\nquit\n' > "$DIR/client/scripts/quit.scr"

LIMIT=$((DAYS * 3 + 90))
cd "$DIR/server"
perl -e 'alarm shift; exec @ARGV' "$LIMIT" "$BIN" -c openttd.cfg -D "127.0.0.1:$PORT" -G 4242 -t 2015 -d grid=4 -d net=3 > "$DIR/server.log" 2>&1 &
SERVER=$!
# Wait until the server listens.
i=0
while [ $i -lt 60 ] && ! grep -q "Map generated, starting game" "$DIR/server.log" 2>/dev/null; do sleep 1; i=$((i + 1)); done
sleep 2
cd "$DIR/client"
perl -e 'alarm shift; exec @ARGV' "$LIMIT" "$BIN" -c openttd.cfg -v null:ticks=100000000,sleep=1 -s null -m null -n "127.0.0.1:$PORT" -d grid=4 -d net=3 > "$DIR/client.log" 2>&1
CLIENT_RC=$?
sleep 1
kill "$SERVER" 2>/dev/null
wait "$SERVER" 2>/dev/null
pkill -f "opengtd -c openttd.cfg -D 127.0.0.1:$PORT" 2>/dev/null

cd "$ROOT"
FAIL=0
check() { if [ "$2" = 1 ]; then echo "PASS $1"; else echo "FAIL $1"; FAIL=1; fi }
ok() { if "$@"; then echo 1; else echo 0; fi }
check "client exited normally (rc=$CLIENT_RC)" "$(ok test "$CLIENT_RC" = 0)"
check "client joined as a company" "$(ok grep -q "GTD_NETBUILD objects posted" "$DIR/client.log")"
check "network build stages ran" "$(ok test "$(grep -c "GTD_NETBUILD PASS" "$DIR/client.log")" = 3)"
check "no desync on the client" "$(ok sh -c "! grep -Eqi 'desync|sync error' '$DIR/client.log'")"
check "no desync on the server" "$(ok sh -c "! grep -Eqi 'desync|sync error' '$DIR/server.log'")"
grep "GTD_HASH" "$DIR/server.log" | sed -E 's/.*GTD_HASH ([0-9a-f]+) spans=([0-9]+) date=([0-9]+).*/\3 \1 \2/' | sort > "$DIR/server.hashes"
grep "GTD_HASH" "$DIR/client.log" | sed -E 's/.*GTD_HASH ([0-9a-f]+) spans=([0-9]+) date=([0-9]+).*/\3 \1 \2/' | sort > "$DIR/client.hashes"
COMMON=$(join "$DIR/server.hashes" "$DIR/client.hashes" | wc -l | tr -d ' ')
DIFF=$(join "$DIR/server.hashes" "$DIR/client.hashes" | awk '$2 != $4 || $3 != $5' | wc -l | tr -d ' ')
WITH_GRID=$(join "$DIR/server.hashes" "$DIR/client.hashes" | awk '$3 > 0' | wc -l | tr -d ' ')
check "grid hashes compared on $COMMON dates, $WITH_GRID with power lines" "$(ok test "$COMMON" -ge 5 -a "$WITH_GRID" -ge 3)"
check "grid hashes equal on server and client ($DIFF differences)" "$(ok test "$DIFF" = 0)"
check "client company has a working grid" "$(ok grep -q "GTD_LEDGER company=[0-9]* .*energy=[1-9]" "$DIR/client.log")"
[ $FAIL = 0 ] || { echo "--- server"; tail -15 "$DIR/server.log"; echo "--- client"; tail -15 "$DIR/client.log"; }
exit $FAIL
