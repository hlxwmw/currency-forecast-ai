#pragma once
// Простий потокобезпечний пул з'єднань PostgreSQL (libpqxx).
// З'єднання створюються ліниво, не більше maxSize; розірвані з'єднання відкидаються.

#include <pqxx/pqxx>

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

class ConnectionPool {
public:
    class Lease {
    public:
        Lease(ConnectionPool& pool, std::unique_ptr<pqxx::connection> c) : pool_(&pool), conn_(std::move(c)) {}
        Lease(Lease&& other) noexcept : pool_(other.pool_), conn_(std::move(other.conn_)) {}
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        ~Lease() {
            if (conn_) pool_->release(std::move(conn_));
        }
        pqxx::connection& operator*() { return *conn_; }
        pqxx::connection* operator->() { return conn_.get(); }

    private:
        ConnectionPool* pool_;
        std::unique_ptr<pqxx::connection> conn_;
    };

    ConnectionPool(std::string connStr, size_t maxSize) : connStr_(std::move(connStr)), maxSize_(maxSize) {}

    Lease acquire(std::chrono::milliseconds timeout = std::chrono::milliseconds(5000)) {
        std::unique_lock<std::mutex> lock(mu_);
        if (!cv_.wait_for(lock, timeout, [&] { return !idle_.empty() || created_ < maxSize_; }))
            throw pqxx::broken_connection("Пул з'єднань вичерпано (таймаут очікування)");
        if (!idle_.empty()) {
            auto c = std::move(idle_.back());
            idle_.pop_back();
            return Lease(*this, std::move(c));
        }
        ++created_;
        lock.unlock();
        try {
            return Lease(*this, std::make_unique<pqxx::connection>(connStr_));
        } catch (...) {
            std::lock_guard<std::mutex> g(mu_);
            --created_;
            cv_.notify_one();
            throw;
        }
    }

private:
    void release(std::unique_ptr<pqxx::connection> c) {
        std::lock_guard<std::mutex> g(mu_);
        if (c->is_open()) idle_.push_back(std::move(c));
        else --created_;
        cv_.notify_one();
    }

    std::string connStr_;
    size_t maxSize_;
    size_t created_ = 0;
    std::vector<std::unique_ptr<pqxx::connection>> idle_;
    std::mutex mu_;
    std::condition_variable cv_;
};
