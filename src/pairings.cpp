#include "pairings.hpp"

#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "digest.hpp"
#include "store.hpp"

namespace {
std::string fingerprint(const std::string& secret) {
    if (secret.size()!=64 || secret.find_first_not_of("0123456789abcdef")!=std::string::npos)
        return {};
    return sha256(secret);
}

bool hexadecimal(const std::string& text) {
    return text.size()==64 && text.find_first_not_of("0123456789abcdef")==std::string::npos;
}

// A private file of a known size, or empty.
std::string readPrivate(const std::filesystem::path& path,size_t size) {
    int fd=open(path.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if (fd<0) return {};
    struct stat info{};
    std::string text(size,' ');
    bool ok=fstat(fd,&info)==0 && S_ISREG(info.st_mode) && info.st_uid==geteuid() && !(info.st_mode&0077)
        && info.st_size==off_t(size) && read(fd,text.data(),size)==ssize_t(size);
    close(fd);
    return ok ? text : std::string{};
}

bool privateDirectory(const std::filesystem::path& folder) {
    struct stat info{};
    return !folder.empty() && lstat(folder.c_str(),&info)==0 && S_ISDIR(info.st_mode)
        && info.st_uid==geteuid() && !(info.st_mode&0077);
}
} // namespace

Pairings::Pairings(std::filesystem::path home) {
    if (!home.empty()) folder=home/"pairings";
}

bool Pairings::remember(const std::string& secret) const {
    auto key=fingerprint(secret);
    if (key.empty() || folder.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(folder.parent_path(),error);
    if (error || (mkdir(folder.c_str(),0700)!=0 && errno!=EEXIST) || !privateDirectory(folder))
        return false;
    auto file=folder/key;
    int fd=open(file.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
    if (fd<0) return false;
    if (close(fd)==0) return true;
    unlink(file.c_str());
    return false;
}

std::string Pairings::identify(const std::string& secret) const {
    auto key=fingerprint(secret);
    if (key.empty() || !privateDirectory(folder)) return {};
    struct stat info{};
    if (lstat((folder/key).c_str(),&info)!=0 || !S_ISREG(info.st_mode) || info.st_uid!=geteuid())
        return {};
    return key;
}

bool Pairings::revoke(const std::string& digest) const {
    if (folder.empty() || digest.size()!=64 || digest.find_first_not_of("0123456789abcdef")!=std::string::npos)
        return false;
    return unlink((folder/digest).c_str())==0 || errno==ENOENT;
}

Admins::Admins(const std::filesystem::path& home) {
    if (home.empty()) return;
    file=home/"admin";
    folder=home/"pairings";
}

bool Admins::valid(const std::string& pin) {
    return pin.size()==4 && pin.find_first_not_of("0123456789")==std::string::npos;
}

bool Admins::active() const {
    struct stat info{};
    return !file.empty() && (lstat(file.c_str(),&info)==0 || errno!=ENOENT);
}

std::string Admins::ticket() const {
    if (file.empty()) return {};
    auto salt=readPrivate(file,129).substr(0,64);
    return hexadecimal(salt) ? salt : std::string{};
}

bool Admins::matches(const std::string& pin) const {
    if (file.empty() || !valid(pin)) return false;
    auto text=readPrivate(file,129);
    return text.size()==129 && hexadecimal(text.substr(0,64)) && text.substr(65)==sha256(text.substr(0,64)+pin);
}

bool Admins::activate(const std::string& pin,const std::string& salt) const {
    // store::write creates private files.
    return !file.empty() && valid(pin) && hexadecimal(salt) && store::write(file,salt+' '+sha256(salt+pin));
}

bool Admins::deactivate() const {
    return !file.empty() && (unlink(file.c_str())==0 || errno==ENOENT);
}

bool Admins::enter(const std::string& pairing,bool in) const {
    auto text=in ? ticket() : std::string{};
    if (!hexadecimal(pairing) || (in && text.empty())) return false;
    // Without O_CREAT, a browser that has just signed out stays signed out.
    int fd=open((folder/pairing).c_str(),O_WRONLY|O_TRUNC|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) return false;
    bool ok=write(fd,text.data(),text.size())==ssize_t(text.size());
    return close(fd)==0 && ok;
}

bool Admins::includes(const std::string& pairing) const {
    auto current=ticket();
    return !current.empty() && hexadecimal(pairing) && readPrivate(folder/pairing,64)==current;
}
