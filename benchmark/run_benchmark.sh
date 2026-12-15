#!/usr/bin/env bash
# Навантажувальне порівняння серверів C++17 (Crow) і Python (FastAPI + uvicorn).
#
# Умови (однакові для обох серверів):
#   - та сама БД PostgreSQL 16 і той самий набір даних;
#   - маршрут GET /api/v1/analytics?code=USD&days=30&sma=5;
#   - ApacheBench: N запитів, C паралельних клієнтів, без keep-alive;
#   - перед вимірюванням — прогрів WARMUP запитами;
#   - RUNS повторів, у звіт іде медіана;
#   - кількість потоків/процесів сервера = кількості ядер (nproc);
#   - пул з'єднань з БД: 8 на процес (FX_DB_POOL) в обох серверах;
#   - пам'ять — пікове сумарне RSS усіх процесів сервера (опитування кожні 50 мс).
#
# Використання: benchmark/run_benchmark.sh <шлях до fx_server> [N] [C] [RUNS]
set -euo pipefail

SERVER_BIN=${1:?"вкажіть шлях до fx_server"}
N=${2:-1000}
C=${3:-50}
RUNS=${4:-5}
WARMUP=200
URL_PATH="/api/v1/analytics?code=USD&days=30&sma=5"
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-$HERE/results}
mkdir -p "$OUT"
CORES=$(nproc)

start_cpp() { PORT=8080 "$SERVER_BIN" >"$OUT/cpp_server.log" 2>&1 & echo $!; }
start_py() {
  (cd "$HERE/python_reference" &&
    exec uvicorn app:app --host 127.0.0.1 --port 8081 --workers "$CORES" --log-level warning) \
    >"$OUT/py_server.log" 2>&1 &
  echo $!
}

# пікове сумарне RSS (КБ) дерева процесів, поки існує файл-прапорець
watch_rss() {
  local root=$1 flag=$2 peak=0
  while [ -f "$flag" ]; do
    local pids sum
    pids=$(pgrep -P "$root" | paste -sd, - || true)
    sum=$(ps -o rss= -p "$root${pids:+,$pids}" 2>/dev/null | awk "{s+=\$1} END {print s+0}" || true)
    [ "$sum" -gt "$peak" ] && peak=$sum
    sleep 0.05
  done
  echo "$peak"
}

wait_ready() {
  for _ in $(seq 1 100); do
    curl -sf "http://127.0.0.1:$1$URL_PATH" >/dev/null && return 0
    sleep 0.1
  done
  echo "сервер на порту $1 не відповідає" >&2
  exit 1
}

bench() {
  local name=$1 port=$2 pid=$3
  wait_ready "$port"
  ab -q -n "$WARMUP" -c "$C" "http://127.0.0.1:$port$URL_PATH" >/dev/null
  for run in $(seq 1 "$RUNS"); do
    local flag="$OUT/.watch_$name"
    touch "$flag"
    watch_rss "$pid" "$flag" >"$OUT/${name}_rss_$run.txt" &
    local wpid=$!
    ab -n "$N" -c "$C" "http://127.0.0.1:$port$URL_PATH" >"$OUT/${name}_ab_$run.txt" 2>&1
    rm -f "$flag"
    wait "$wpid"
  done
}

echo "Середовище: $(lscpu | sed -n 's/Model name: *//p'), ядер: $CORES, ОЗП: $(free -m | awk '/Mem:/ {print $2}') МБ" | tee "$OUT/environment.txt"
echo "ОС: $(. /etc/os-release && echo "$PRETTY_NAME"), $(psql --version), $(ab -V | head -1)" | tee -a "$OUT/environment.txt"
echo "Python $(python3 -c 'import sys;print(sys.version.split()[0])'), FastAPI $(python3 -c 'import fastapi;print(fastapi.__version__)'), uvicorn $(python3 -c 'import uvicorn;print(uvicorn.__version__)')" | tee -a "$OUT/environment.txt"
echo "Параметри: N=$N, C=$C, повторів=$RUNS, прогрів=$WARMUP, маршрут $URL_PATH" | tee -a "$OUT/environment.txt"

PID=$(start_cpp); bench cpp 8080 "$PID"; kill "$PID"; wait "$PID" 2>/dev/null || true
PID=$(start_py); bench py 8081 "$PID"; kill "$PID"; sleep 1

python3 "$HERE/summarize.py" "$OUT" "$RUNS"
