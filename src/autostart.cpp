#include "autostart.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

Autostart::Autostart(const std::filesystem::path& config,const std::filesystem::path& executable,
                     int port,bool loopback) {
    if (!config.is_absolute() || !executable.is_absolute()) return;
    // Exec is a desktop-entry command, with both key-file and argument escaping.
    std::string command="\"";
    for (char c:executable.string()) {
        if (c=='\n' || c=='\r' || c=='\t') return;
        if (c=='%') command+='%';
        if (c=='\\' || c=='"' || c=='$' || c=='`') command+="\\\\";
        if (c=='\\') command+='\\';
        command+=c;
    }
    command+='"';
    if (port!=8080) command+=" --port "+std::to_string(port);
    if (loopback) command+=" --local-only";
    file=config/"autostart/local.fireplace.app.desktop";
    entry="[Desktop Entry]\nType=Application\nName=Fireplace\nTerminal=false\n"
          "X-Fireplace-Managed=true\nExec="+command+"\n";
}

std::optional<bool> Autostart::enabled() const {
    if (file.empty()) return {};
    int fd=open(file.c_str(),O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
    if (fd<0) {
        if (errno==ENOENT) return false;
        return {};
    }
    struct stat st{};
    std::string contents(entry.size(),' ');
    bool matches=fstat(fd,&st)==0 && S_ISREG(st.st_mode) && st.st_uid==geteuid()
        && st.st_size==ssize_t(entry.size()) && read(fd,contents.data(),contents.size())==st.st_size
        && contents==entry;
    close(fd);
    if (!matches) return {};
    return true;
}

bool Autostart::set(bool on) const {
    auto current=enabled();
    if (!current) return false;
    if (*current==on) return true;
    if (!on) return unlink(file.c_str())==0;

    std::error_code error;
    std::filesystem::create_directories(file.parent_path(),error);
    if (error) return false;
    // Publish only a complete entry, without replacing an existing file.
    auto temp=(file.parent_path()/".fireplace-XXXXXX").string();
    int fd=mkstemp(temp.data());
    if (fd<0) return false;
    bool written=write(fd,entry.data(),entry.size())==ssize_t(entry.size());
    bool saved=close(fd)==0 && written && link(temp.c_str(),file.c_str())==0;
    unlink(temp.c_str());
    return saved;
}
