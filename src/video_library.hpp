#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct Video {
    int id=0;
    std::string file, title, channel;
    std::string source, url;      // Download archive key and original URL
    int duration=-1;              // Seconds, -1 if unknown
    long long size=0, added=0;
};

// The downloaded videos and an index with their details. Separate from the
// music library: no playlists and no folder scan. Entries whose file is gone
// disappear on the next launch. Methods are thread-safe.
class VideoLibrary {
public:
    // `home` holds videos.tsv. Empty keeps the index in memory.
    VideoLibrary(std::filesystem::path folder,const std::filesystem::path& home);
    ~VideoLibrary();

    // Extensions yt-dlp may produce, with the dot.
    static bool supported(const std::string& extension);
    // Link or copy a finished download into the folder. Takes the title,
    // channel, source, url and duration from `details`. Returns an HTTP-style
    // status and the new ID.
    std::pair<int,int> import(const std::filesystem::path& file,Video details);

    unsigned revision() const;
    std::string json();
    std::optional<Video> video(int id);
    std::vector<std::string> sources();
    int remove(int id);
    const std::filesystem::path& folder() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
