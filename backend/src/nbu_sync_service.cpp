#include "nbu_sync_service.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace {
size_t WriteCallback(void* contents, size_t size, size_t nmemb, std::string* out) {
    out->append(static_cast<char*>(contents), size * nmemb);
    return size * nmemb;
}
}  // namespace

std::string NbuSyncService::httpGet(const std::string& url) {
    CURL* curl = curl_easy_init();
    if (!curl) throw std::runtime_error("Не вдалося ініціалізувати libcurl");
    std::string body;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "fx-analytics-ua/1.0");
    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    if (rc != CURLE_OK)
        throw std::runtime_error(std::string("Помилка запиту до API НБУ: ") + curl_easy_strerror(rc));
    if (status != 200)
        throw std::runtime_error("API НБУ повернув HTTP " + std::to_string(status));
    return body;
}

std::string NbuSyncService::convertDateToIso(const std::string& d) {
    // очікуваний формат dd.mm.yyyy
    if (d.size() != 10 || d[2] != '.' || d[5] != '.')
        throw std::invalid_argument("Некоректний формат дати НБУ: " + d);
    return d.substr(6, 4) + "-" + d.substr(3, 2) + "-" + d.substr(0, 2);
}

int NbuSyncService::syncRange(const std::string& isoCode, const std::string& startYmd,
                              const std::string& endYmd) {
    std::string url = "https://bank.gov.ua/NBU_Exchange/exchange_site?start=" + startYmd +
                      "&end=" + endYmd + "&valcode=" + isoCode +
                      "&sort=exchangedate&order=asc&json";
    std::string rawJson = httpGet(url);
    auto parsed = nlohmann::json::parse(rawJson);
    if (!parsed.is_array()) throw std::runtime_error("Неочікуваний формат відповіді API НБУ");

    pqxx::work txn(dbConn_);
    int insertedCount = 0;
    for (const auto& item : parsed) {
        if (!item.contains("rate") || !item.contains("exchangedate")) continue;
        double rate = item.at("rate").get<double>();
        int units = item.contains("units") && item.at("units").is_number_integer()
                        ? item.at("units").get<int>()
                        : 1;
        std::string isoDate = convertDateToIso(item.at("exchangedate").get<std::string>());
        txn.exec_params(
            "INSERT INTO exchange_rates (currency_id, source_id, rate_date, rate_value, units) "
            "SELECT currency_id, 1, $1::date, $2, $4 FROM currencies WHERE iso_code = $3 "
            "ON CONFLICT (currency_id, source_id, rate_date) "
            "DO UPDATE SET rate_value = EXCLUDED.rate_value, units = EXCLUDED.units",
            isoDate, rate, isoCode, units);
        ++insertedCount;
    }
    txn.commit();
    return insertedCount;
}
