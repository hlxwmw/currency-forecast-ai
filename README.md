# FX-Analytics UA

Вебзастосунок для аналізу та короткострокового прогнозування офіційних курсів валют НБУ.
Курсова робота, група ФеІ-22с, Гаркуша Ангеліна.

**Стек:** C++17 · [Crow](https://crowcpp.org/) (REST API) · libpqxx · libcurl · nlohmann/json · PostgreSQL 16 · HTML5/CSS3/JavaScript · Chart.js

## Можливості

- синхронізація курсів з API НБУ (`exchange_site`) зі збереженням у PostgreSQL без дублів (UPSERT);
- індикатори технічного аналізу: SMA, EMA, RSI, мінімум, максимум, середнє, волатильність;
- прогноз методом лінійного тренду Холта та лінійною регресією (МНК) з 95-відсотковим інтервалом;
- ретроспективна перевірка прогнозу (MAE, RMSE, MAPE);
- односторінкова аналітична панель із графіком, таблицею розрахунків та експортом у CSV;
- журналювання запитів у таблицю `api_logs`.

## Структура репозиторію

```
database/
  schema_init.sql            схема БД (3НФ) і довідкові дані
backend/
  CMakeLists.txt             збирання (Crow завантажується через FetchContent)
  Dockerfile
  include/
    analytics_engine.hpp     SMA, EMA, RSI, метод Холта, MAE/RMSE/MAPE
    nbu_sync_service.hpp
  src/
    main.cpp                 маршрути REST API, валідація, обробка помилок
    nbu_sync_service.cpp     запит до API НБУ, розбір JSON, запис у БД
  tools/
    evaluate_forecasts.cpp   оцінка MAE/RMSE/MAPE на контрольній вибірці
  tests/
    test_analytics.cpp       модульні тести математичного ядра
benchmark/                   навантажувальне порівняння C++ і Python (ApacheBench)
data/                        курси USD/UAH з API НБУ за 2026 рік
docs/evaluation.md           методика й результати оцінки точності та навантаження
frontend/
  index.html, app.js, styles.css
docker-compose.yml
```

## REST API

| Метод | Маршрут | Параметри | Призначення |
|---|---|---|---|
| GET | `/api/health` | — | стан сервера і БД |
| GET | `/api/v1/currencies` | `active=true\|false` | перелік валют |
| GET | `/api/v1/rates` | `code=USD&days=30` | історичні курси |
| POST | `/api/v1/rates/sync` | JSON `{"code","start","end"}` | синхронізація з API НБУ |
| GET | `/api/v1/analytics` | `code=USD&days=30&sma=5` | статистики та індикатори |
| GET | `/api/v1/forecast` | `code=USD&horizon=7&model=holt\|ols` | прогноз і межі інтервалу |
| DELETE | `/api/v1/rates/{id}` | id у шляху | видалення помилкового запису |

Коди відповідей: `200` — успіх, `400` — некоректні параметри (зокрема невідомий або
некоректний код валюти), `404` — запис або дані не знайдено, `502` — помилка API НБУ,
`503` — БД недоступна.

## Запуск через Docker

```bash
docker compose up --build
```

Панель відкривається на http://localhost:8080. Спочатку завантажте дані:

```bash
curl -X POST http://localhost:8080/api/v1/rates/sync \
     -H "Content-Type: application/json" \
     -d '{"code":"USD","start":"2026-09-01","end":"2026-12-15"}'
```

або натисніть «Синхронізувати з НБУ» у панелі.

## Локальне збирання (Ubuntu 24.04)

```bash
sudo apt install build-essential cmake pkg-config git \
     libpqxx-dev libcurl4-openssl-dev nlohmann-json3-dev libasio-dev postgresql

# база даних
sudo -u postgres psql -c "CREATE USER fx_user PASSWORD 'secret'"
sudo -u postgres psql -c "CREATE DATABASE fx_analytics OWNER fx_user"
psql -h 127.0.0.1 -U fx_user fx_analytics -f database/schema_init.sql

# сервер
cmake -S backend -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
FX_FRONTEND_DIR=frontend ./build/fx_server
```

## Оцінка точності та навантаження

Методика, таблиці результатів і команди для відтворення — у [docs/evaluation.md](docs/evaluation.md).

```bash
./build/evaluate_forecasts data/nbu_usd_2026_business_days.csv --window 60 --test-start 2026-09-01
benchmark/run_benchmark.sh ./build/fx_server 1000 50 5
```

Змінні середовища:

| Змінна | Типове значення |
|---|---|
| `FX_DB_CONN` | `dbname=fx_analytics user=fx_user password=secret host=127.0.0.1 port=5432` |
| `FX_FRONTEND_DIR` | `../frontend` |
| `PORT` | `8080` |
| `FX_DB_POOL` | `8` (розмір пулу з'єднань) |

## Приклади запитів

```bash
curl "http://localhost:8080/api/v1/analytics?code=USD&days=30&sma=5"
curl "http://localhost:8080/api/v1/forecast?code=USD&horizon=7&model=holt"
curl "http://localhost:8080/api/v1/rates?code=XYZ&days=10"      # 400 Bad Request
```

Показники прогнозу описують минулу динаміку курсу і не є фінансовою рекомендацією.
Курсова робота, ЛНУ імені Івана Франка, 2026
