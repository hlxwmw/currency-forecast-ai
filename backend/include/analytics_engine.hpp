#pragma once
// Математичне ядро: індикатори технічного аналізу (SMA, EMA, RSI),
// метрики якості (MAE, RMSE, MAPE) та прогноз методом лінійного тренду Холта.

#include <cmath>
#include <numeric>
#include <stdexcept>
#include <vector>

struct ForecastPoint {
    int step;
    double predicted;
    double lower95;
    double upper95;
};

struct ErrorMetrics {
    double mae;
    double rmse;
    double mape;
};

class AnalyticsEngine {
public:
    // Просте ковзне середнє. Для перших (window - 1) точок — середнє наявних значень.
    static std::vector<double> computeSMA(const std::vector<double>& prices, size_t window) {
        std::vector<double> sma(prices.size(), 0.0);
        if (prices.empty() || window == 0) return sma;
        double sum = 0.0;
        for (size_t i = 0; i < prices.size(); ++i) {
            sum += prices[i];
            if (i >= window) sum -= prices[i - window];
            sma[i] = (i >= window - 1) ? (sum / window) : (sum / (i + 1));
        }
        return sma;
    }

    // Експоненціальне ковзне середнє, alpha = 2 / (k + 1).
    static std::vector<double> computeEMA(const std::vector<double>& prices, size_t window) {
        std::vector<double> ema(prices.size(), 0.0);
        if (prices.empty()) return ema;
        double alpha = 2.0 / (static_cast<double>(window) + 1.0);
        ema[0] = prices[0];
        for (size_t i = 1; i < prices.size(); ++i) {
            ema[i] = alpha * prices[i] + (1.0 - alpha) * ema[i - 1];
        }
        return ema;
    }

    // Індекс відносної сили за останні period змін.
    static double computeRSI(const std::vector<double>& prices, size_t period = 14) {
        if (period == 0 || prices.size() <= period) return 50.0;
        double gainSum = 0.0, lossSum = 0.0;
        for (size_t i = prices.size() - period; i < prices.size(); ++i) {
            double diff = prices[i] - prices[i - 1];
            if (diff > 0) gainSum += diff;
            else lossSum -= diff;
        }
        if (lossSum == 0.0) return 100.0;
        double rs = (gainSum / period) / (lossSum / period);
        return 100.0 - (100.0 / (1.0 + rs));
    }

    // Метод Холта: L_t = a*y_t + (1-a)(L_{t-1}+T_{t-1}); T_t = b(L_t-L_{t-1}) + (1-b)T_{t-1}.
    // Прогноз: y_{n+h} = L_n + h*T_n; межі — наближені, ±1.96*sigma*sqrt(h).
    static std::vector<ForecastPoint> forecastHolt(const std::vector<double>& y, int horizon,
                                                   double alpha = 0.45, double beta = 0.25) {
        if (y.size() < 3) throw std::invalid_argument("Недостатньо даних для прогнозування");
        if (horizon < 1) throw std::invalid_argument("Горизонт прогнозу має бути додатним");
        double level = y[0];
        double trend = y[1] - y[0];
        double sqErrSum = 0.0;
        for (size_t t = 1; t < y.size(); ++t) {
            double pred = level + trend;
            double err = y[t] - pred;
            sqErrSum += err * err;
            double prevLevel = level;
            level = alpha * y[t] + (1.0 - alpha) * (level + trend);
            trend = beta * (level - prevLevel) + (1.0 - beta) * trend;
        }
        double sigma = std::sqrt(sqErrSum / static_cast<double>(y.size() - 1));
        std::vector<ForecastPoint> out;
        out.reserve(static_cast<size_t>(horizon));
        for (int h = 1; h <= horizon; ++h) {
            double val = level + h * trend;
            double margin = 1.96 * sigma * std::sqrt(static_cast<double>(h));
            out.push_back({h, val, val - margin, val + margin});
        }
        return out;
    }

    // Метрики похибки прогнозу: MAE, RMSE, MAPE (%).
    static ErrorMetrics computeErrors(const std::vector<double>& actual,
                                      const std::vector<double>& predicted) {
        if (actual.size() != predicted.size() || actual.empty())
            throw std::invalid_argument("Розміри рядів не збігаються або ряди порожні");
        double absSum = 0.0, sqSum = 0.0, pctSum = 0.0;
        for (size_t i = 0; i < actual.size(); ++i) {
            double e = actual[i] - predicted[i];
            absSum += std::fabs(e);
            sqSum += e * e;
            if (actual[i] != 0.0) pctSum += std::fabs(e / actual[i]);
        }
        double n = static_cast<double>(actual.size());
        return {absSum / n, std::sqrt(sqSum / n), 100.0 * pctSum / n};
    }
};
