#pragma once

#include <memory>
#include <string>

class Library;

// Plays the library or a playlist through the fire's audio callback. The
// source and play order are rebuilt whenever the library changes.
class Music {
public:
    // A nonzero seed makes shuffling repeatable for tests.
    explicit Music(Library& library,unsigned seed=0);
    ~Music();
    bool control(const std::string& action,const std::string& value);
    void volume(int percent);
    std::string status();
    void mix(float* stereo,int frames);
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
