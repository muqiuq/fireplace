#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct Track {
    int id=0;
    std::string file, title, artist, album;
    std::string source, url;      // Download archive key and original URL for yt-dlp imports
    long long size=0, mtime=0, added=0;
    int number=0;                 // Track number on the album from ID3, 0 if unknown
    int duration=-1;              // Seconds. -1 until measured, -2 if unreadable
    bool edited=false;            // Details changed in the remote. Never overwritten from tags
};

struct Playlist {
    int id=0;
    std::string name;
    std::vector<int> tracks;
};

// The MP3 folder plus an index that gives every file a stable ID and cached
// metadata. Files placed in the folder manually appear after a rescan or
// restart. Methods are thread-safe. None of them holds the internal lock
// during file I/O, so playback status stays responsive.
class Library {
public:
    static constexpr size_t uploadLimit=64*1024*1024;
    static constexpr size_t playlistLimit=100, entryLimit=1000;

    // `home` holds library.tsv and playlists.tsv. Empty keeps the index in memory.
    Library(std::filesystem::path folder,std::filesystem::path home);
    ~Library();

    using Sink=std::function<bool(const char*,size_t)>;
    int upload(const std::string& name,size_t bytes,const std::function<bool(const Sink&)>& read);
    struct Origin { std::string source, url; };
    // Copy or link a finished download into the folder under a name derived
    // from its title. Returns an HTTP-style status and the new track ID.
    std::pair<int,int> import(const std::filesystem::path& file,const std::string& fallbackTitle,
                              const Origin& origin);

    unsigned revision() const;
    std::string json();
    std::optional<Track> track(int id);
    std::filesystem::path path(int id);
    int findFile(const std::string& name);
    std::vector<std::string> sources();
    // Track IDs for "library" (title order), a playlist ID, "artist:<name>"
    // (album and track order) or "album:<name>" (track number order). Empty
    // for an unknown playlist or an artist or album without tracks.
    std::optional<std::vector<int>> order(const std::string& source);

    int edit(int id,const std::string& title,const std::string& artist,const std::string& album);
    int remove(int id);
    // Delete several tracks with one index update. 404 if none exist.
    int remove(const std::vector<int>& ids);
    void rescan();

    std::pair<int,int> createPlaylist(const std::string& name);
    int renamePlaylist(int id,const std::string& name);
    int deletePlaylist(int id);
    int addToPlaylist(int id,const std::vector<int>& tracks);
    int removeFromPlaylist(int id,size_t index);
    int moveInPlaylist(int id,size_t from,size_t to);

    const std::filesystem::path& folder() const;
    void waitForDurations();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
