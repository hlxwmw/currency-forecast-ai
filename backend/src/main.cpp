// FX-Analytics UA — REST API сервер (C++17, Crow, libpqxx, nlohmann::json)

#include "crow.h"
#include "analytics_engine.hpp"
#include "nbu_sync_service.hpp"
#include "connection_pool.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <pqxx/pqxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using json = nlohmann::json;

namespace {

// Помилка вхідних даних -> HTTP 400
struct BadRequest : std::runtime_error {
    using std::runtime_error::runtime_error;
};
// Ресурс не знайдено -> HTTP 404
struct NotFound : std::runtime_error {
    using std::runtime_error::runtime_error;
};
// Помилка зовнішнього сервісу -> HTTP 502
struct UpstreamError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

std::string envOr(const char* name, const std::string& def) {
    const char* v = std::getenv(name);
    return (v && *v) ? std::string(v) : def;
}

const std::string& connStr() {
    static const std::string s = envOr(
        "FX_DB_CONN", "dbname=fx_analytics user=fx_user password=secret host=127.0.0.1 port=5432");
    return s;
}

// Пул з'єднань з БД; розмір задається змінною FX_DB_POOL (типово 8).
ConnectionPool& pool() {
    static ConnectionPool p(connStr(), static_cast<size_t>(std::stoi(envOr("FX_DB_POOL", "8"))));
    return p;
}

crow::response jsonResponse(int status, const json& body) {
    crow::response resp(status, body.dump());
    resp.add_header("Content-Type", "application/json; charset=utf-8");
    resp.add_header("Access-Control-Allow-Origin", "*");
    return resp;
}

crow::response errorResponse(int status, const std::string& msg) {
    return jsonResponse(status, json{{"error", msg}, {"status", status}});
}

int intParam(const crow::request& req, const char* name, int def, int minV, int maxV) {
    const char* raw = req.url_params.get(name);
    if (!raw) return def;
    std::string s(raw);
    if (s.empty() || !std::all_of(s.begin(), s.end(), ::isdigit) || s.size() > 6)
        throw BadRequest(std::string("Параметр ") + name + " має бути цілим числом");
    int v = std::stoi(s);
    if (v < minV || v > maxV)
        throw BadRequest(std::string("Параметр ") + name + " має бути в діапазоні " +
                         std::to_string(minV) + "–" + std::to_string(maxV));
    return v;
}

// Перевіряє формат ISO-коду (3 латинські великі літери) та наявність валюти в БД.
std::string requireCurrency(pqxx::transaction_base& txn, const std::string& rawCode) {
    static const std::regex re("^[A-Z]{3}$");
    if (!std::regex_match(rawCode, re)) throw BadRequest("Некоректний код ISO валюти");
    auto r = txn.exec_params("SELECT 1 FROM currencies WHERE iso_code = $1", rawCode);
    if (r.empty()) throw BadRequest("Валюта " + rawCode + " не підтримується");
    return rawCode;
}

std::string codeParam(const crow::request& req) {
    const char* c = req.url_params.get("code");
    return c ? std::string(c) : std::string("USD");
}

// Нормалізує дату до YYYYMMDD (приймає YYYY-MM-DD або YYYYMMDD).
std::string toYmd(const std::string& d) {
    static const std::regex iso("^(\\d{4})-(\\d{2})-(\\d{2})$");
    static const std::regex ymd("^\\d{8}$");
    std::smatch m;
    if (std::regex_match(d, m, iso)) return m[1].str() + m[2].str() + m[3].str();
    if (std::regex_match(d, ymd)) return d;
    throw BadRequest("Дата має бути у форматі YYYY-MM-DD або YYYYMMDD: " + d);
}

void logApi(const std::string& endpoint, int status, double ms) {
    try {
        auto lease = pool().acquire();
        pqxx::connection& conn = *lease;
        pqxx::work txn(conn);
        txn.exec_params("INSERT INTO api_logs (endpoint, http_status, exec_ms) VALUES ($1, $2, $3)",
                        endpoint, status, std::round(ms * 100.0) / 100.0);
        txn.commit();
    } catch (...) {
        // журналювання не має ламати обробку запиту
    }
}

// Єдина обгортка: замір часу, перетворення винятків у HTTP-коди, запис у api_logs.
crow::response handle(const std::string& endpoint, const std::function<crow::response()>& fn) {
    auto t0 = std::chrono::steady_clock::now();
    crow::response resp;
    try {
        resp = fn();
    } catch (const BadRequest& e) {
        resp = errorResponse(400, e.what());
    } catch (const NotFound& e) {
        resp = errorResponse(404, e.what());
    } catch (const UpstreamError& e) {
        resp = errorResponse(502, e.what());
    } catch (const pqxx::broken_connection&) {
        resp = errorResponse(503, "База даних недоступна");
    } catch (const json::exception& e) {
        resp = errorResponse(400, std::string("Некоректний JSON: ") + e.what());
    } catch (const std::exception& e) {
        resp = errorResponse(500, std::string("Внутрішня помилка сервера: ") + e.what());
    }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    logApi(endpoint, resp.code, ms);
    return resp;
}

struct Series {
    std::vector<std::string> dates;
    std::vector<double> rates;
};

// Останні `days` котирувань валюти у хронологічному порядку.
Series loadSeries(pqxx::transaction_base& txn, const std::string& code, int days) {
    auto res = txn.exec_params(
        "SELECT r.rate_date::text, (r.rate_value / r.units)::float8 "
        "FROM exchange_rates r JOIN currencies c ON r.currency_id = c.currency_id "
        "WHERE c.iso_code = $1 ORDER BY r.rate_date DESC LIMIT $2",
        code, days);
    Series s;
    for (int i = static_cast<int>(res.size()) - 1; i >= 0; --i) {
        s.dates.push_back(res[i][0].as<std::string>());
        s.rates.push_back(res[i][1].as<double>());
    }
    return s;
}

std::string readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::string mimeFor(const std::string& path) {
    auto ends = [&](const char* ext) {
        std::string e(ext);
        return path.size() >= e.size() && path.compare(path.size() - e.size(), e.size(), e) == 0;
    };
    if (ends(".html")) return "text/html; charset=utf-8";
    if (ends(".js")) return "application/javascript; charset=utf-8";
    if (ends(".css")) return "text/css; charset=utf-8";
    if (ends(".svg")) return "image/svg+xml";
    if (ends(".png")) return "image/png";
    return "application/octet-stream";
}

}  // namespace

int main() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    crow::SimpleApp app;
    app.loglevel(crow::LogLevel::Warning);
    const std::string frontendDir = envOr("FX_FRONTEND_DIR", "../frontend");
    const int port = std::stoi(envOr("PORT", "8080"));

    // ---- Службовий маршрут -------------------------------------------------
    CROW_ROUTE(app, "/api/health")([] {
        json body{{"status", "ok"}};
        try {
            auto lease = pool().acquire();
            pqxx::nontransaction ping(*lease);
            ping.exec("SELECT 1");
            body["database"] = "ok";
        } catch (...) {
            body["database"] = "unavailable";
        }
        return jsonResponse(200, body);
    });

    // ---- GET /api/v1/currencies --------------------------------------------
    CROW_ROUTE(app, "/api/v1/currencies").methods(crow::HTTPMethod::GET)([](const crow::request& req) {
        return handle("GET /api/v1/currencies", [&] {
            const char* activeRaw = req.url_params.get("active");
            std::string active = activeRaw ? activeRaw : "";
            if (!active.empty() && active != "true" && active != "false")
                throw BadRequest("Параметр active має бути true або false");
            auto lease = pool().acquire();
            pqxx::connection& conn = *lease;
            pqxx::read_transaction txn(conn);
            std::string sql =
                "SELECT c.iso_code, c.num_code, c.name_uk, c.is_active, "
                "(SELECT MAX(rate_date)::text FROM exchange_rates r WHERE r.currency_id = c.currency_id) "
                "FROM currencies c";
            if (active == "true") sql += " WHERE c.is_active";
            if (active == "false") sql += " WHERE NOT c.is_active";
            sql += " ORDER BY c.iso_code";
            auto res = txn.exec(sql);
            json items = json::array();
            for (const auto& row : res) {
                items.push_back({{"code", row[0].as<std::string>()},
                                 {"num_code", row[1].as<int>()},
                                 {"name", row[2].as<std::string>()},
                                 {"is_active", row[3].as<bool>()},
                                 {"last_rate_date", row[4].is_null() ? json(nullptr)
                                                                     : json(row[4].as<std::string>())}});
            }
            return jsonResponse(200, json{{"currencies", items}});
        });
    });

    // ---- GET /api/v1/rates ---------------------------------------------------
    CROW_ROUTE(app, "/api/v1/rates").methods(crow::HTTPMethod::GET)([](const crow::request& req) {
        return handle("GET /api/v1/rates", [&] {
            int days = intParam(req, "days", 30, 1, 3650);
            auto lease = pool().acquire();
            pqxx::connection& conn = *lease;
            pqxx::read_transaction txn(conn);
            std::string code = requireCurrency(txn, codeParam(req));
            auto res = txn.exec_params(
                "SELECT r.rate_id, r.rate_date::text, r.rate_value::float8, r.units "
                "FROM exchange_rates r JOIN currencies c ON r.currency_id = c.currency_id "
                "WHERE c.iso_code = $1 ORDER BY r.rate_date DESC LIMIT $2",
                code, days);
            json rates = json::array();
            for (int i = static_cast<int>(res.size()) - 1; i >= 0; --i) {
                rates.push_back({{"id", res[i][0].as<long long>()},
                                 {"date", res[i][1].as<std::string>()},
                                 {"rate", res[i][2].as<double>()},
                                 {"units", res[i][3].as<int>()}});
            }
            return jsonResponse(200, json{{"currency", code}, {"count", rates.size()}, {"rates", rates}});
        });
    });

    // ---- POST /api/v1/rates/sync  {code, start, end} -------------------------
    CROW_ROUTE(app, "/api/v1/rates/sync").methods(crow::HTTPMethod::POST)([](const crow::request& req) {
        return handle("POST /api/v1/rates/sync", [&] {
            json body = req.body.empty() ? json::object() : json::parse(req.body);
            if (!body.is_object()) throw BadRequest("Тіло запиту має бути JSON-об'єктом");
            if (!body.contains("start") || !body.contains("end") || !body["start"].is_string() ||
                !body["end"].is_string())
                throw BadRequest("Потрібні поля start та end (YYYY-MM-DD)");
            std::string rawCode = body.value("code", std::string("USD"));
            std::string start = toYmd(body["start"].get<std::string>());
            std::string end = toYmd(body["end"].get<std::string>());
            if (start > end) throw BadRequest("Дата start не може бути пізнішою за end");

            auto lease = pool().acquire();
            pqxx::connection& conn = *lease;
            {
                pqxx::read_transaction check(conn);
                requireCurrency(check, rawCode);
            }
            NbuSyncService sync(conn);
            int processed = 0;
            try {
                processed = sync.syncRange(rawCode, start, end);
            } catch (const pqxx::failure&) {
                throw;
            } catch (const json::exception& e) {
                throw UpstreamError(std::string("Некоректна відповідь API НБУ: ") + e.what());
            } catch (const std::runtime_error& e) {
                throw UpstreamError(e.what());
            }
            return jsonResponse(200, json{{"currency", rawCode},
                                          {"start", start},
                                          {"end", end},
                                          {"processed", processed},
                                          {"status", "synced"}});
        });
    });

    // ---- DELETE /api/v1/rates/{id} -------------------------------------------
    CROW_ROUTE(app, "/api/v1/rates/<int>").methods(crow::HTTPMethod::DELETE)([](int rateId) {
        return handle("DELETE /api/v1/rates/{id}", [&] {
            if (rateId <= 0) throw BadRequest("Некоректний ідентифікатор запису");
            auto lease = pool().acquire();
            pqxx::connection& conn = *lease;
            pqxx::work txn(conn);
            auto r = txn.exec_params("DELETE FROM exchange_rates WHERE rate_id = $1", rateId);
            txn.commit();
            if (r.affected_rows() == 0) throw NotFound("Запис котирування не знайдено");
            return jsonResponse(200, json{{"deleted", rateId}});
        });
    });

    // ---- GET /api/v1/analytics -----------------------------------------------
    CROW_ROUTE(app, "/api/v1/analytics").methods(crow::HTTPMethod::GET)([](const crow::request& req) {
        return handle("GET /api/v1/analytics", [&] {
            int days = intParam(req, "days", 30, 2, 3650);
            int smaWin = intParam(req, "sma", 5, 1, 200);
            auto lease = pool().acquire();
            pqxx::connection& conn = *lease;
            pqxx::read_transaction txn(conn);
            std::string code = requireCurrency(txn, codeParam(req));
            Series s = loadSeries(txn, code, days);
            if (s.rates.empty()) throw NotFound("Немає котирувань для " + code + " — виконайте синхронізацію");

            auto sma = AnalyticsEngine::computeSMA(s.rates, static_cast<size_t>(smaWin));
            auto ema = AnalyticsEngine::computeEMA(s.rates, 12);
            double rsi = AnalyticsEngine::computeRSI(s.rates, 14);

            double mn = *std::min_element(s.rates.begin(), s.rates.end());
            double mx = *std::max_element(s.rates.begin(), s.rates.end());
            double mean = std::accumulate(s.rates.begin(), s.rates.end(), 0.0) / s.rates.size();
            // волатильність — стандартне відхилення денних змін, %
            double vol = 0.0;
            if (s.rates.size() > 2) {
                std::vector<double> ret;
                for (size_t i = 1; i < s.rates.size(); ++i)
                    ret.push_back(100.0 * (s.rates[i] - s.rates[i - 1]) / s.rates[i - 1]);
                double m = std::accumulate(ret.begin(), ret.end(), 0.0) / ret.size();
                double sq = 0.0;
                for (double r : ret) sq += (r - m) * (r - m);
                vol = std::sqrt(sq / (ret.size() - 1));
            }

            json payload = {{"currency", code},
                            {"days", s.rates.size()},
                            {"sma_window", smaWin},
                            {"rsi_14", rsi},
                            {"stats",
                             {{"min", mn},
                              {"max", mx},
                              {"mean", mean},
                              {"last", s.rates.back()},
                              {"volatility_pct", vol}}},
                            {"series", json::array()}};
            for (size_t i = 0; i < s.rates.size(); ++i) {
                payload["series"].push_back(
                    {{"date", s.dates[i]}, {"rate", s.rates[i]}, {"sma", sma[i]}, {"ema", ema[i]}});
            }
            return jsonResponse(200, payload);
        });
    });

    // ---- GET /api/v1/forecast ------------------------------------------------
    CROW_ROUTE(app, "/api/v1/forecast").methods(crow::HTTPMethod::GET)([](const crow::request& req) {
        return handle("GET /api/v1/forecast", [&] {
            int horizon = intParam(req, "horizon", 7, 1, 60);
            int history = intParam(req, "history", 90, 10, 3650);
            const char* modelRaw = req.url_params.get("model");
            std::string model = modelRaw ? modelRaw : "holt";
            if (model != "holt" && model != "ols")
                throw BadRequest("Параметр model має бути holt або ols");
            const std::string modelType = model == "holt" ? "HOLT_LINEAR_TREND" : "OLS_LINEAR";
            const double alpha = 0.45, beta = 0.25;

            auto lease = pool().acquire();
            pqxx::connection& conn = *lease;
            pqxx::work txn(conn);
            std::string code = requireCurrency(txn, codeParam(req));
            Series s = loadSeries(txn, code, history);
            if (s.rates.size() < 3)
                throw BadRequest("Недостатньо даних для прогнозування (потрібно щонайменше 3 котирування)");

            auto runModel = [&](const std::vector<double>& series, int h) {
                return model == "holt" ? AnalyticsEngine::forecastHolt(series, h, alpha, beta)
                                       : AnalyticsEngine::forecastOLS(series, h);
            };
            auto points = runModel(s.rates, horizon);

            // Ретроспективна перевірка: відкладаємо останні k точок і порівнюємо прогноз із фактом.
            json backtest = nullptr;
            size_t k = std::min<size_t>(static_cast<size_t>(horizon), s.rates.size() / 4);
            if (k >= 1 && s.rates.size() - k >= 3) {
                std::vector<double> train(s.rates.begin(), s.rates.end() - k);
                std::vector<double> test(s.rates.end() - k, s.rates.end());
                auto bt = runModel(train, static_cast<int>(k));
                std::vector<double> pred;
                for (const auto& p : bt) pred.push_back(p.predicted);
                auto m = AnalyticsEngine::computeErrors(test, pred);
                backtest = {{"points", k}, {"mae", m.mae}, {"rmse", m.rmse}, {"mape_pct", m.mape}};
            }

            // Дати прогнозу: календарні дні після останнього котирування.
            auto dateRes = txn.exec_params(
                "SELECT ($1::date + g)::text FROM generate_series(1, $2) AS g ORDER BY g",
                s.dates.back(), horizon);

            json fc = json::array();
            for (size_t i = 0; i < points.size(); ++i) {
                const auto& p = points[i];
                std::string target = dateRes[static_cast<int>(i)][0].as<std::string>();
                fc.push_back({{"step", p.step},
                              {"target_date", target},
                              {"predicted", p.predicted},
                              {"lower_95", p.lower95},
                              {"upper_95", p.upper95}});
                txn.exec_params(
                    "INSERT INTO forecasts (currency_id, target_date, predicted, lower_ci, upper_ci, model_type) "
                    "SELECT currency_id, $2::date, $3, $4, $5, $6 "
                    "FROM currencies WHERE iso_code = $1",
                    code, target, p.predicted, p.lower95, p.upper95, modelType);
            }
            txn.commit();

            return jsonResponse(200, json{{"currency", code},
                                          {"base_currency", "UAH"},
                                          {"model", modelType},
                                          {"parameters",
                                           model == "holt"
                                               ? json{{"alpha", alpha}, {"beta", beta}, {"confidence_level", 0.95}}
                                               : json{{"confidence_level", 0.95}}},
                                          {"history_points", s.rates.size()},
                                          {"last_date", s.dates.back()},
                                          {"backtest", backtest},
                                          {"forecast", fc}});
        });
    });

    // ---- Статичні файли фронтенду -------------------------------------------
    CROW_ROUTE(app, "/")([frontendDir] {
        std::string html = readFile(frontendDir + "/index.html");
        if (html.empty()) return crow::response(404, "index.html not found");
        crow::response r(200, html);
        r.add_header("Content-Type", "text/html; charset=utf-8");
        return r;
    });
    CROW_ROUTE(app, "/<string>")([frontendDir](const std::string& name) {
        static const std::regex safe("^[A-Za-z0-9_\\-]+\\.(html|js|css|svg|png)$");
        if (!std::regex_match(name, safe)) return crow::response(404);
        std::string data = readFile(frontendDir + "/" + name);
        if (data.empty()) return crow::response(404);
        crow::response r(200, data);
        r.add_header("Content-Type", mimeFor(name));
        return r;
    });

    app.port(port).multithreaded().run();
    curl_global_cleanup();
    return 0;
}
