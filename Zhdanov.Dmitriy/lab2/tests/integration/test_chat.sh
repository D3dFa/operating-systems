#!/bin/bash
set -u

HOST_BIN=${1:-}
CLIENT_BIN=${2:-}
if [ -z "$HOST_BIN" ] || [ -z "$CLIENT_BIN" ]; then
    echo "Использование: $0 host client" >&2
    exit 2
fi

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
. "$SCRIPT_DIR/common.sh"

TMP=$(mktemp -d)
CODE=$(host_code "$HOST_BIN")
HOST_PID=""

cleanup() {
    if [ -n "$HOST_PID" ]; then
        stop_host "$HOST_PID"
        cleanup_paths "$CODE" "$HOST_PID"
    fi
    rm -rf "$TMP"
}
trap cleanup EXIT

export QT_QPA_PLATFORM=offscreen
export CHAT_IDLE_TIMEOUT=60

"$HOST_BIN" >"$TMP/host.log" 2>&1 &
HOST_PID=$!
wait_for_text "$TMP/host.log" "ожидание клиента" 100 || fail "хост не начал ожидание"

printf '/g привет\n/p секрет\n/q\n' | "$CLIENT_BIN" "$HOST_PID" >"$TMP/client.log" 2>&1
CLIENT_STATUS=$?
if [ "$CLIENT_STATUS" -ne 0 ]; then
    cat "$TMP/client.log" >&2
    fail "клиент завершился с кодом $CLIENT_STATUS"
fi

wait_for_text "$TMP/host.log" "клиент завершил сеанс" 50 || fail "хост не увидел завершение клиента"

grep -qF "клиент присоединился" "$TMP/host.log" || fail "нет статуса подключения"

grep -qF "подключено к хосту" "$TMP/client.log" || fail "клиент не подтвердил подключение"

last_screen "$TMP/client.log" >"$TMP/client.last"
grep -qF "[общее] клиент: привет" "$TMP/client.last" || fail "нет общего сообщения в чате клиента"
grep -qF "[лично] клиент: секрет" "$TMP/client.last" || fail "нет личного сообщения в чате клиента"

GENERAL_LINE=$(grep -nF "[общее] клиент: привет" "$TMP/client.last" | head -1 | cut -d: -f1)
PRIVATE_LINE=$(grep -nF "[лично] клиент: секрет" "$TMP/client.last" | head -1 | cut -d: -f1)
[ -n "$GENERAL_LINE" ] && [ -n "$PRIVATE_LINE" ] || fail "не удалось определить порядок сообщений"
[ "$GENERAL_LINE" -lt "$PRIVATE_LINE" ] || fail "нарушен порядок сообщений"

stop_host "$HOST_PID"
cleanup_paths "$CODE" "$HOST_PID"
HOST_PID=""

echo "OK"
