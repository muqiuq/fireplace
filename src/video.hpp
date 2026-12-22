#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

class VideoLibrary;

// One picture in planar YUV 4:2:0, BT.709 limited range, square pixels.
struct VideoFrame {
    int width=0, height=0;                  // Even numbers
    double time=0;                          // Seconds into the video
    unsigned long serial=0;                 // Unique, to upload each picture once
    std::unique_ptr<std::uint8_t[]> data;   // Y, then U and V at half size
};

// Plays one video through ffmpeg child processes, one for the picture and one
// for the sound. The samples taken by the audio callback drive the clock.
class VideoPlayer {
public:
    struct Options {
        int width=1920, height=1080, fps=60;          // Upper limits for the picture
        std::vector<std::filesystem::path> search;    // Folders with ffmpeg. Empty searches the usual ones
    };
    explicit VideoPlayer(VideoLibrary& library);
    VideoPlayer(VideoLibrary& library,Options options);
    ~VideoPlayer();

    // Without a sound device, a steady clock drives the picture.
    void output(bool available);
    int play(int id);                       // 204, 404 unknown video, 412 ffmpeg missing
    // pause, resume, toggle, stop, or seek with milliseconds. False without an open video.
    bool control(const std::string& action,const std::string& value={});
    void volume(int percent);
    // True from play() until the video ends, stops or fails.
    bool active() const;
    int current() const;                    // The open video, or 0
    std::string status();

    void mix(float* stereo,int frames);
    // The picture due now. Empty until the first one is decoded.
    std::shared_ptr<const VideoFrame> frame();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
