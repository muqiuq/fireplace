#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

struct ProcessOptions {
    std::vector<std::string> argv;            // argv[0] is an absolute path. No shell is involved.
    std::vector<std::string> environment;     // Complete environment as NAME=value
    std::filesystem::path directory;          // Working directory, empty to inherit
    std::chrono::seconds timeout{0};          // Zero waits indefinitely
    std::chrono::milliseconds grace{3000};    // Between SIGTERM and SIGKILL
    int niceness=10;
};

struct ProcessResult {
    bool started=false, canceled=false, timedOut=false;
    int status=-1;   // Exit status when the child exited
    int signal=0;    // Terminating signal otherwise
    bool succeeded() const { return started && !canceled && !timedOut && !signal && status==0; }
    std::string describe() const;
};

// Run a child in its own process group with stdin from /dev/null and stdout
// and stderr combined. Each line goes to `line` without its terminator.
// Cancelling or timing out terminates the whole group, including helpers such
// as ffmpeg that the child started.
ProcessResult runProcess(const ProcessOptions& options,
                         const std::function<void(const std::string&)>& line,
                         const std::function<bool()>& canceled={});

// The command line as a POSIX shell would need it, for logs.
std::string shellQuote(const std::vector<std::string>& argv);
