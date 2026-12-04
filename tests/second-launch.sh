#!/usr/bin/env bash
set -euo pipefail
executable="$1"
cache="$(mktemp -d /tmp/tracker-launch.XXXXXX)"
export XDG_DATA_HOME="$cache"
export QT_QPA_PLATFORM=offscreen
export QT_FORCE_STDERR_LOGGING=1
"$executable" > "$cache/first.log" 2>&1 &
first=$!
cleanup() {
    kill "$first" "${third:-}" 2>/dev/null || true
    wait 2>/dev/null || true
    rm -r -- "$cache"
}
trap cleanup EXIT
for attempt in {1..50}; do
    [[ -s "$cache/Task Tracker/.lock" ]] && break
    sleep .06
done
[[ -s "$cache/Task Tracker/.lock" ]]
timeout 5s "$executable" > "$cache/second.log" 2>&1 || {
    cat "$cache/second.log" >&2
    echo 'Second launch did not hand off to the running instance.' >&2
    exit 1
}
kill -0 "$first"
[[ "$(head -1 "$cache/Task Tracker/.lock")" == "$first" ]]
echo 'Second launch exited promptly and retained the original instance.'
kill "$first"
wait "$first" || true

"$executable" > "$cache/third.log" 2>&1 &
third=$!
for attempt in {1..50}; do
    if [[ "$(head -1 "$cache/Task Tracker/.lock" 2>/dev/null || true)" == "$third" ]]; then
        break
    fi
    sleep .06
done
[[ "$(head -1 "$cache/Task Tracker/.lock")" == "$third" ]]
timeout 5s "$executable" > "$cache/reopened.log" 2>&1
echo 'A new instance recovered the old lock and accepted another launch.'
