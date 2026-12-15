// Модульні тести AnalyticsEngine (без зовнішніх фреймворків).
#include "analytics_engine.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::cerr << "FAIL " << __LINE__ << ": " #cond << std::endl;         \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

static bool near(double a, double b, double eps = 1e-6) { return std::fabs(a - b) < eps; }

int main() {
    const std::vector<double> y{41.0, 41.2, 41.1, 41.4, 41.5, 41.3, 41.6, 41.8};

    // SMA
    auto sma = AnalyticsEngine::computeSMA(y, 3);
    CHECK(sma.size() == y.size());
    CHECK(near(sma[0], 41.0));
    CHECK(near(sma[1], 41.1));
    CHECK(near(sma[2], (41.0 + 41.2 + 41.1) / 3));
    CHECK(near(sma[7], (41.3 + 41.6 + 41.8) / 3));

    // EMA: alpha = 2/(3+1) = 0.5
    auto ema = AnalyticsEngine::computeEMA(y, 3);
    CHECK(near(ema[0], 41.0));
    CHECK(near(ema[1], 0.5 * 41.2 + 0.5 * 41.0));

    // RSI: монотонне зростання -> 100, недостатньо даних -> 50
    CHECK(near(AnalyticsEngine::computeRSI({1, 2, 3, 4, 5, 6}, 3), 100.0));
    CHECK(near(AnalyticsEngine::computeRSI({1, 2}, 14), 50.0));
    double rsi = AnalyticsEngine::computeRSI(y, 5);
    CHECK(rsi > 0.0 && rsi < 100.0);

    // Холт: лінійний ряд прогнозується точно, інтервал вироджується
    std::vector<double> lin{10, 11, 12, 13, 14, 15};
    auto f = AnalyticsEngine::forecastHolt(lin, 3);
    CHECK(f.size() == 3);
    CHECK(near(f[0].predicted, 16.0));
    CHECK(near(f[2].predicted, 18.0));
    CHECK(near(f[0].lower95, f[0].upper95));

    auto f2 = AnalyticsEngine::forecastHolt(y, 7);
    CHECK(f2.size() == 7);
    for (const auto& p : f2) CHECK(p.lower95 <= p.predicted && p.predicted <= p.upper95);
    CHECK(f2[6].upper95 - f2[6].lower95 > f2[0].upper95 - f2[0].lower95);

    bool threw = false;
    try {
        AnalyticsEngine::forecastHolt({1.0, 2.0}, 3);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);

    // Метрики
    auto m = AnalyticsEngine::computeErrors({10, 20}, {11, 18});
    CHECK(near(m.mae, 1.5));
    CHECK(near(m.rmse, std::sqrt((1.0 + 4.0) / 2)));
    CHECK(near(m.mape, 100.0 * (0.1 + 0.1) / 2));

    if (failures == 0) std::cout << "Усі тести пройдено" << std::endl;
    return failures == 0 ? 0 : 1;
}
