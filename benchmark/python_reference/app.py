"""Еталонна реалізація маршруту GET /api/v1/analytics на Python (FastAPI) для
навантажувального порівняння з сервером на C++17.

Логіка повторює backend/src/main.cpp: перевірка параметрів і коду валюти,
вибірка курсів з PostgreSQL, SMA / EMA / RSI, статистики, запис у api_logs.
Як і сервер на C++, використовується пул з'єднань з БД (FX_DB_POOL, типово 8 на процес).
"""

import math
import os
import re
import time

import psycopg
from psycopg_pool import ConnectionPool
from fastapi import FastAPI, Query
from fastapi.responses import JSONResponse

DB_CONN = os.environ.get(
    "FX_DB_CONN", "dbname=fx_analytics user=fx_user password=secret host=127.0.0.1 port=5432"
)
CODE_RE = re.compile(r"^[A-Z]{3}$")
POOL = ConnectionPool(DB_CONN, min_size=1, max_size=int(os.environ.get("FX_DB_POOL", "8")), open=True)
app = FastAPI()


def sma(prices, window):
    out, s = [], 0.0
    for i, p in enumerate(prices):
        s += p
        if i >= window:
            s -= prices[i - window]
        out.append(s / window if i >= window - 1 else s / (i + 1))
    return out


def ema(prices, window):
    if not prices:
        return []
    a = 2.0 / (window + 1.0)
    out = [prices[0]]
    for p in prices[1:]:
        out.append(a * p + (1 - a) * out[-1])
    return out


def rsi(prices, period=14):
    if len(prices) <= period:
        return 50.0
    gain = loss = 0.0
    for i in range(len(prices) - period, len(prices)):
        d = prices[i] - prices[i - 1]
        if d > 0:
            gain += d
        else:
            loss -= d
    if loss == 0:
        return 100.0
    rs = (gain / period) / (loss / period)
    return 100.0 - 100.0 / (1.0 + rs)


def log_api(endpoint, status, ms):
    try:
        with POOL.connection() as conn:
            conn.execute(
                "INSERT INTO api_logs (endpoint, http_status, exec_ms) VALUES (%s, %s, %s)",
                (endpoint, status, round(ms, 2)),
            )
    except Exception:
        pass


def error(status, msg):
    return JSONResponse({"error": msg, "status": status}, status_code=status)


@app.get("/api/v1/analytics")
def analytics(code: str = "USD", days: str = "30", sma_win: str = Query("5", alias="sma")):
    t0 = time.perf_counter()
    resp = _analytics(code, days, sma_win)
    log_api("GET /api/v1/analytics", resp.status_code, (time.perf_counter() - t0) * 1000)
    return resp


def _analytics(code, days, sma_win):
    if not days.isdigit() or not sma_win.isdigit():
        return error(400, "Параметри days і sma мають бути цілими числами")
    days, sma_win = int(days), int(sma_win)
    if not (2 <= days <= 3650) or not (1 <= sma_win <= 200):
        return error(400, "Параметри поза допустимим діапазоном")
    if not CODE_RE.match(code):
        return error(400, "Некоректний код ISO валюти")
    with POOL.connection() as conn:
        if conn.execute("SELECT 1 FROM currencies WHERE iso_code = %s", (code,)).fetchone() is None:
            return error(400, f"Валюта {code} не підтримується")
        rows = conn.execute(
            "SELECT r.rate_date::text, (r.rate_value / r.units)::float8 "
            "FROM exchange_rates r JOIN currencies c ON r.currency_id = c.currency_id "
            "WHERE c.iso_code = %s ORDER BY r.rate_date DESC LIMIT %s",
            (code, days),
        ).fetchall()
    rows.reverse()
    if not rows:
        return error(404, f"Немає котирувань для {code}")
    dates = [r[0] for r in rows]
    rates = [r[1] for r in rows]
    s, e = sma(rates, sma_win), ema(rates, 12)
    vol = 0.0
    if len(rates) > 2:
        ret = [100 * (rates[i] - rates[i - 1]) / rates[i - 1] for i in range(1, len(rates))]
        m = sum(ret) / len(ret)
        vol = math.sqrt(sum((r - m) ** 2 for r in ret) / (len(ret) - 1))
    payload = {
        "currency": code,
        "days": len(rates),
        "sma_window": sma_win,
        "rsi_14": rsi(rates, 14),
        "stats": {
            "min": min(rates),
            "max": max(rates),
            "mean": sum(rates) / len(rates),
            "last": rates[-1],
            "volatility_pct": vol,
        },
        "series": [
            {"date": dates[i], "rate": rates[i], "sma": s[i], "ema": e[i]} for i in range(len(rates))
        ],
    }
    return JSONResponse(payload)
