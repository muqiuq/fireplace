#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

class Music {
public:
    static constexpr size_t uploadLimit=64*1024*1024;
    explicit Music(std::filesystem::path folder);
    ~Music();
    using Sink=std::function<bool(const char*,size_t)>;
    int upload(const std::string& name,size_t bytes,const std::function<bool(const Sink&)>& read);
    bool control(const std::string& action,const std::string& value);
    void volume(int percent);
    std::string status();
    void mix(float* stereo,int frames);
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
