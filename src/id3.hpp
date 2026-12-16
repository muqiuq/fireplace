#pragma once

#include <filesystem>
#include <string>

struct Tags {
    std::string title, artist, album;
    int number=0;   // Track number on the album, 0 if unknown
};

// `head` is the start of the file, `tail` its last 128 bytes. Returned text is
// valid UTF-8 without control characters, at most 200 characters per field.
Tags parseTags(const std::string& head,const std::string& tail);
Tags readTags(const std::filesystem::path& file);
