#pragma once

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>

// Turns credits into a code for another system, which hears about it through a URL.
//
// A code has 20 digits: seven for the amount, four for a running number and nine for the
// signature. The signature is HMAC-SHA256 over the first eleven digits with a key that both
// sides know. Its first twelve hexadecimal digits, as a number, modulo 1'000'000'000.
class Cashier {
public:
    struct Settings {
        std::string url, key;
        bool post=true;
    };
    enum class Answer {
        Paid,                                       // 200 with OK
        Refused,                                    // Any other clear answer
        Unreachable,                                // The code was never sent
        Unknown                                     // It may have arrived
    };
    static constexpr int serials=10000;

    // The file "cashier" is only readable for this user, because it holds the key.
    explicit Cashier(const std::filesystem::path& home,std::filesystem::path curl="/usr/bin/curl");
    Settings settings() const;
    bool ready() const { return !settings().url.empty(); }
    // An empty key keeps the current one. Returns an HTTP status code.
    int save(Settings next);
    bool forget();
    // Waits up to about ten seconds.
    Answer send(const Settings& to,const std::string& code,int amount,const std::string& date) const;
    void stop() { stopping=true; }

    static bool validUrl(const std::string& url);
    static bool validKey(const std::string& key);
    // Five groups of four digits, such as 0001-1800-0428-1234-5678
    static std::string code(int amount,int serial,const std::string& key);
    // True for OK, or a JSON object with "status":"OK".
    static bool agrees(const std::string& body);
    static std::string date();                      // 2026-12-23T22:10:05+01:00
private:
    std::filesystem::path file, curl;
    mutable std::mutex lock;
    std::atomic<bool> stopping{false};
};
