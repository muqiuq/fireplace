#include "process.hpp"

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

using Clock=std::chrono::steady_clock;

std::string ProcessResult::describe() const {
    if (!started) return "could not start";
    if (canceled) return "canceled";
    if (timedOut) return "timed out";
    if (signal) return "killed by signal "+std::to_string(signal);
    return "exit status "+std::to_string(status);
}

std::string shellQuote(const std::vector<std::string>& argv) {
    std::string out;
    for (const auto& arg:argv) {
        if (!out.empty()) out+=' ';
        bool plain=!arg.empty() && arg.find_first_not_of(
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-+=./:,@%")==std::string::npos;
        if (plain) {
            out+=arg;
            continue;
        }
        out+='\'';
        for (char c:arg) {
            if (c=='\'') out+="'\\''";
            else out+=c;
        }
        out+='\'';
    }
    return out;
}

ProcessResult runProcess(const ProcessOptions& options,
                         const std::function<void(const std::string&)>& line,
                         const std::function<bool()>& canceled) {
    ProcessResult result;
    if (options.argv.empty() || options.argv[0].empty() || options.argv[0][0]!='/') return result;
    // Prepare everything the child needs before forking. Between fork and
    // exec, a multithreaded parent's child may only call async-signal-safe functions.
    std::vector<char*> args, env;
    for (const auto& arg:options.argv) args.push_back(const_cast<char*>(arg.c_str()));
    args.push_back(nullptr);
    for (const auto& item:options.environment) env.push_back(const_cast<char*>(item.c_str()));
    env.push_back(nullptr);
    std::string failure="Cannot start "+options.argv[0]+"\n";
    std::string directory=options.directory.string();
    long limit=sysconf(_SC_OPEN_MAX);
    if (limit<0 || limit>65536) limit=65536;
    int niceness=options.niceness;
    int fds[2];
    if (pipe(fds)!=0) return result;
    fcntl(fds[0],F_SETFD,FD_CLOEXEC);
    fcntl(fds[1],F_SETFD,FD_CLOEXEC);
    pid_t pid=fork();
    if (pid<0) {
        close(fds[0]);
        close(fds[1]);
        return result;
    }
    if (pid==0) {
        setpgid(0,0);
        if (niceness) setpriority(PRIO_PROCESS,0,niceness);
        int null=open("/dev/null",O_RDONLY);
        if (null>=0) dup2(null,0);
        dup2(fds[1],1);
        dup2(fds[1],2);
        // The remote's listening socket and the audio device must not outlive Fireplace in a child.
        for (int fd=3; fd<limit; ++fd) close(fd);
        signal(SIGPIPE,SIG_DFL);
        if (!directory.empty() && chdir(directory.c_str())!=0) {
            ssize_t ignored=write(2,failure.data(),failure.size());
            (void)ignored;
            _exit(126);
        }
        execve(args[0],args.data(),env.data());
        ssize_t ignored=write(2,failure.data(),failure.size());
        (void)ignored;
        _exit(127);
    }
    setpgid(pid,pid);
    close(fds[1]);
    result.started=true;
    int fd=fds[0];
    fcntl(fd,F_SETFL,fcntl(fd,F_GETFL)|O_NONBLOCK);

    std::string pending;
    bool carriage=false;
    auto feed=[&](const char* data,size_t size) {
        for (size_t i=0; i<size; ++i) {
            char c=data[i];
            if (c=='\n' && carriage) {
                carriage=false;
                continue;
            }
            carriage=c=='\r';
            if (c=='\n' || c=='\r') {
                line(pending);
                pending.clear();
            } else {
                pending+=c;
                // A runaway line without terminators must not grow without bound.
                if (pending.size()>=65536) {
                    line(pending);
                    pending.clear();
                }
            }
        }
    };

    auto start=Clock::now();
    bool open=true, exited=false, terminating=false, killed=false;
    Clock::time_point killAt{}, exitedAt{};
    for (;;) {
        if (open) {
            pollfd p{fd,POLLIN,0};
            int ready=poll(&p,1,100);
            if (ready>0) {
                char buffer[8192];
                for (;;) {
                    ssize_t n=read(fd,buffer,sizeof buffer);
                    if (n>0) feed(buffer,size_t(n));
                    else if (n<0 && errno==EINTR) continue;
                    else {
                        if (n==0 || errno!=EAGAIN) open=false;
                        break;
                    }
                }
            }
        } else std::this_thread::sleep_for(std::chrono::milliseconds(20));
        auto now=Clock::now();
        if (!exited) {
            // Look without reaping. The zombie keeps the process group ID
            // reserved, so signalling the group below can't hit a stranger.
            siginfo_t info{};
            info.si_pid=0;
            if (waitid(P_PID,id_t(pid),&info,WEXITED|WNOHANG|WNOWAIT)==0 && info.si_pid==pid) {
                exited=true;
                exitedAt=now;
            }
        }
        if (exited && (!open || now-exitedAt>std::chrono::seconds(1))) break;
        if (!terminating) {
            bool stop=canceled && canceled();
            bool late=options.timeout.count() && now-start>=options.timeout;
            if (stop || late) {
                result.canceled=stop;
                result.timedOut=!stop;
                kill(-pid,SIGTERM);
                terminating=true;
                killAt=now+options.grace;
            }
        } else if (!killed && now>=killAt) {
            kill(-pid,SIGKILL);
            killed=true;
        }
    }
    // Helpers left behind by a finished child would otherwise keep running.
    kill(-pid,SIGKILL);
    int status=0;
    while (waitpid(pid,&status,0)<0 && errno==EINTR) {}
    close(fd);
    if (!pending.empty()) line(pending);
    if (WIFEXITED(status)) result.status=WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) result.signal=WTERMSIG(status);
    return result;
}
