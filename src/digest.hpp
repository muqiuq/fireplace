#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>

// SHA-256 from the platform library: CommonCrypto on macOS, GLib on Linux.
class Sha256 {
public:
    Sha256();
    ~Sha256();
    Sha256(const Sha256&)=delete;
    Sha256& operator=(const Sha256&)=delete;
    void update(const void* data,size_t size);
    // Lowercase hexadecimal digest. Call once.
    std::string hex();
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

std::string sha256(const std::string& data);
// Lowercase hexadecimal HMAC-SHA256.
std::string hmacSha256(const std::string& key,const std::string& data);
// Empty if the file cannot be read completely.
std::string sha256File(const std::filesystem::path& file);
