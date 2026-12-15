-- =====================================================================
-- Схема реляційної бази даних системи аналізу валютного ринку (3НФ)
-- СУБД: PostgreSQL 16
-- =====================================================================

CREATE TABLE IF NOT EXISTS currencies (
    currency_id SERIAL PRIMARY KEY,
    iso_code    VARCHAR(3)   NOT NULL UNIQUE CHECK (iso_code ~ '^[A-Z]{3}$'),
    num_code    INTEGER      NOT NULL UNIQUE,
    name_uk     VARCHAR(100) NOT NULL,
    is_active   BOOLEAN      NOT NULL DEFAULT TRUE
);

CREATE TABLE IF NOT EXISTS data_sources (
    source_id   SERIAL PRIMARY KEY,
    source_name VARCHAR(60) NOT NULL UNIQUE,
    api_url     TEXT        NOT NULL,
    sync_period INTEGER     NOT NULL DEFAULT 3600 CHECK (sync_period > 0)
);

CREATE TABLE IF NOT EXISTS exchange_rates (
    rate_id     BIGSERIAL PRIMARY KEY,
    currency_id INTEGER       NOT NULL REFERENCES currencies(currency_id) ON DELETE RESTRICT,
    source_id   INTEGER       NOT NULL REFERENCES data_sources(source_id) ON DELETE RESTRICT,
    rate_date   DATE          NOT NULL,
    rate_value  NUMERIC(12,6) NOT NULL CHECK (rate_value > 0),
    units       INTEGER       NOT NULL DEFAULT 1 CHECK (units > 0),
    created_at  TIMESTAMP     NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CONSTRAINT uq_currency_source_date UNIQUE (currency_id, source_id, rate_date)
);

CREATE TABLE IF NOT EXISTS forecasts (
    forecast_id BIGSERIAL PRIMARY KEY,
    currency_id INTEGER       NOT NULL REFERENCES currencies(currency_id) ON DELETE CASCADE,
    target_date DATE          NOT NULL,
    predicted   NUMERIC(12,6) NOT NULL CHECK (predicted > 0),
    lower_ci    NUMERIC(12,6) NOT NULL,
    upper_ci    NUMERIC(12,6) NOT NULL,
    model_type  VARCHAR(30)   NOT NULL,
    created_at  TIMESTAMP     NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS api_logs (
    log_id      BIGSERIAL PRIMARY KEY,
    endpoint    VARCHAR(120) NOT NULL,
    http_status INTEGER      NOT NULL,
    exec_ms     NUMERIC(8,2) NOT NULL,
    created_at  TIMESTAMP    NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE INDEX IF NOT EXISTS idx_rates_currency_date
    ON exchange_rates (currency_id, rate_date DESC);
CREATE INDEX IF NOT EXISTS idx_forecasts_currency_target
    ON forecasts (currency_id, target_date ASC);

-- ---------------------------------------------------------------------
-- Початкові довідкові дані
-- ---------------------------------------------------------------------
INSERT INTO data_sources (source_id, source_name, api_url, sync_period)
VALUES (1, 'NBU', 'https://bank.gov.ua/NBU_Exchange/exchange_site', 86400)
ON CONFLICT (source_id) DO NOTHING;

INSERT INTO currencies (iso_code, num_code, name_uk) VALUES
    ('USD', 840, 'Долар США'),
    ('EUR', 978, 'Євро'),
    ('PLN', 985, 'Польський злотий')
ON CONFLICT (iso_code) DO NOTHING;
