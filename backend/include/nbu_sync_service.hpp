#pragma once
// Модуль синхронізації офіційних курсів НБУ з базою даних PostgreSQL.

#include <pqxx/pqxx>
#include <string>

class NbuSyncService {
public:
    explicit NbuSyncService(pqxx::connection& conn) : dbConn_(conn) {}

    // Завантажує курси валюти isoCode за період [startYmd; endYmd] (формат YYYYMMDD)
    // і зберігає їх в exchange_rates (UPSERT). Повертає кількість оброблених записів.
    int syncRange(const std::string& isoCode, const std::string& startYmd, const std::string& endYmd);

    // "01.12.2026" -> "2026-12-01"
    static std::string convertDateToIso(const std::string& ddmmyyyy);

private:
    static std::string httpGet(const std::string& url);
    pqxx::connection& dbConn_;
};
