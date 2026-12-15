// Оцінка точності прогнозів на контрольній вибірці (ковзне вікно, rolling origin).
//
// Використання:
//   evaluate_forecasts <file.csv> [--window 60] [--test-start 2026-09-01]
//                      [--horizons 1,5,10] [--alpha 0.45] [--beta 0.25] [--details out.csv]
//
// CSV: заголовок "date,rate", далі рядки YYYY-MM-DD,курс у хронологічному порядку.
// Для кожної точки прогнозу t у контрольній вибірці модель навчається лише на
// `window` спостереженнях, що передують моменту прогнозу, тобто майбутні дані не використовуються.

#include "analytics_engine.hpp"

#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::vector<int> parseList(const std::string& s) {
    std::vector<int> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ',')) out.push_back(std::stoi(item));
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Використання: evaluate_forecasts <file.csv> [--window N] [--test-start YYYY-MM-DD] "
                     "[--horizons 1,5,10] [--alpha A] [--beta B] [--details out.csv]\n";
        return 2;
    }
    std::string path = argv[1];
    size_t window = 60;
    std::string testStart = "2026-09-01";
    std::vector<int> horizons{1, 5, 10};
    double alpha = 0.45, beta = 0.25;
    std::string detailsPath;
    for (int i = 2; i + 1 < argc; i += 2) {
        std::string k = argv[i], v = argv[i + 1];
        if (k == "--window") window = std::stoul(v);
        else if (k == "--test-start") testStart = v;
        else if (k == "--horizons") horizons = parseList(v);
        else if (k == "--alpha") alpha = std::stod(v);
        else if (k == "--beta") beta = std::stod(v);
        else if (k == "--details") detailsPath = v;
    }

    std::ifstream in(path);
    if (!in) {
        std::cerr << "Не вдалося відкрити " << path << "\n";
        return 1;
    }
    std::vector<std::string> dates;
    std::vector<double> y;
    std::string line;
    std::getline(in, line);  // заголовок
    while (std::getline(in, line)) {
        auto comma = line.find(',');
        if (comma == std::string::npos) continue;
        dates.push_back(line.substr(0, comma));
        y.push_back(std::stod(line.substr(comma + 1)));
    }

    using Model = std::function<std::vector<ForecastPoint>(const std::vector<double>&, int)>;
    std::vector<std::pair<std::string, Model>> models = {
        {"HOLT", [&](const std::vector<double>& s, int h) { return AnalyticsEngine::forecastHolt(s, h, alpha, beta); }},
        {"OLS", [](const std::vector<double>& s, int h) { return AnalyticsEngine::forecastOLS(s, h); }},
        {"NAIVE", [](const std::vector<double>& s, int h) { return AnalyticsEngine::forecastNaive(s, h); }},
    };

    std::ofstream details;
    if (!detailsPath.empty()) {
        details.open(detailsPath);
        details << "model,horizon,origin_date,target_date,actual,predicted,lower95,upper95\n";
    }

    size_t firstTest = 0;
    while (firstTest < dates.size() && dates[firstTest] < testStart) ++firstTest;

    std::cout << "Файл: " << path << ", спостережень: " << y.size() << " (" << dates.front() << " – "
              << dates.back() << ")\n";
    std::cout << "Навчальне вікно: " << window << " спостережень; контрольна вибірка: " << dates[firstTest]
              << " – " << dates.back() << " (" << (y.size() - firstTest) << " спостережень)\n";
    std::cout << "Параметри Холта: alpha=" << alpha << ", beta=" << beta << "\n\n";
    std::cout << "model,horizon,points,MAE,RMSE,MAPE_pct,coverage95_pct\n";
    std::cout << std::fixed;

    for (int h : horizons) {
        for (const auto& [name, fn] : models) {
            std::vector<double> actual, pred;
            int covered = 0;
            // ціль target = origin + h, де target належить контрольній вибірці
            for (size_t target = firstTest; target < y.size(); ++target) {
                if (target < static_cast<size_t>(h) + window - 1) continue;
                size_t origin = target - h;  // останнє відоме спостереження
                std::vector<double> train(y.begin() + (origin + 1 - window), y.begin() + origin + 1);
                auto fc = fn(train, h);
                const auto& p = fc.back();
                actual.push_back(y[target]);
                pred.push_back(p.predicted);
                if (y[target] >= p.lower95 && y[target] <= p.upper95) ++covered;
                if (details.is_open())
                    details << name << ',' << h << ',' << dates[origin] << ',' << dates[target] << ','
                            << std::setprecision(4) << y[target] << ',' << p.predicted << ',' << p.lower95
                            << ',' << p.upper95 << '\n';
            }
            auto m = AnalyticsEngine::computeErrors(actual, pred);
            std::cout << name << ',' << h << ',' << actual.size() << ',' << std::setprecision(4) << m.mae
                      << ',' << m.rmse << ',' << std::setprecision(3) << m.mape << ',' << std::setprecision(1)
                      << (name == "NAIVE" ? 0.0 : 100.0 * covered / actual.size()) << '\n';
        }
    }
    return 0;
}
