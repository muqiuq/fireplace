#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class Library;
class VideoLibrary;

// Installs yt-dlp from a GitHub repository the user confirmed on the fire
// and downloads queued URLs as MP3 into the library or as videos into the video
// library. Fireplace ships neither yt-dlp nor its address. One worker thread runs installs and downloads in turn.
class Ytdlp {
public:
    struct Options {
        std::filesystem::path curl;      // Default: /usr/bin/curl
        // Folders searched for ffmpeg, ffprobe and a JavaScript runtime.
        // Empty searches PATH plus the usual Homebrew and Deno folders.
        std::vector<std::filesystem::path> search;
        unsigned long long minimumFree=512ull<<20;
        std::chrono::seconds timeout{45*60};
        // Videos are larger. A running download stops below `reserve`.
        VideoLibrary* videos=nullptr;
        int videoHeight=1080, videoFps=60;
        unsigned long long minimumFreeVideo=2ull<<30, reserve=512ull<<20;
        std::chrono::seconds videoTimeout{3*3600};
        // YouTube blocks computers that ask too often. Leave a random time between two downloads,
        // and when it blocks one, wait longer after every further try. Then give up.
        std::chrono::milliseconds spacing{5000}, spacingMore{5000};
        std::vector<std::chrono::seconds> pauses{std::chrono::minutes(15),std::chrono::hours(1),std::chrono::hours(4)};
    };
    Ytdlp(std::filesystem::path folder,Library& library);
    Ytdlp(std::filesystem::path folder,Library& library,Options options);
    ~Ytdlp();

    // The release asset for this build, or empty if there is none.
    static std::string asset();
    static bool validSource(const std::string& url);
    static bool validUrl(const std::string& url);
    static bool youtube(const std::string& url);
    // Only the YouTube lines of a cookies.txt, and whether they contain a login that is still valid.
    struct Cookies {
        std::string state="none";    // none, ok, incomplete, expired, stale or unreadable
        std::string text;
    };
    static Cookies youtubeCookies(const std::string& file,long long now);

    bool setSource(const std::string& url);
    struct Reply { int status=204; std::string body; };
    Reply command(const std::string& action,const std::string& id,const std::string& url,
                  const std::string& kind={});
    void detect();
    std::string status();
    unsigned revision() const;
    // Output of a job, or of the last install or check for ID 0.
    std::optional<std::string> log(int id);
    // Wait until no task or job is pending. For tests.
    void wait();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
