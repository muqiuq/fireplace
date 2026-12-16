#include "pairings.hpp"

#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#else
#include <glib.h>
#endif

namespace {
std::string fingerprint(const std::string& secret) {
    if (secret.size()!=64 || secret.find_first_not_of("0123456789abcdef")!=std::string::npos)
        return {};
#ifdef __APPLE__
    unsigned char hash[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(secret.data(),static_cast<CC_LONG>(secret.size()),hash);
    constexpr char hex[]="0123456789abcdef";
    std::string result;
    for (auto byte:hash) {
        result+=hex[byte>>4];
        result+=hex[byte&15];
    }
    return result;
#else
    auto hash=g_compute_checksum_for_string(G_CHECKSUM_SHA256,secret.c_str(),secret.size());
    std::string result(hash);
    g_free(hash);
    return result;
#endif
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
