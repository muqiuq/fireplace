#include "digest.hpp"

#include <algorithm>
#include <fcntl.h>
#include <unistd.h>

#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#else
#include <glib.h>
#endif

struct Sha256::Impl {
#ifdef __APPLE__
    CC_SHA256_CTX context;
#else
    GChecksum* checksum=nullptr;
#endif
};

Sha256::Sha256() : impl(new Impl) {
#ifdef __APPLE__
    CC_SHA256_Init(&impl->context);
#else
    impl->checksum=g_checksum_new(G_CHECKSUM_SHA256);
#endif
}

Sha256::~Sha256() {
#ifndef __APPLE__
    if (impl->checksum) g_checksum_free(impl->checksum);
#endif
}

void Sha256::update(const void* data,size_t size) {
    auto bytes=static_cast<const unsigned char*>(data);
    while (size) {
        size_t chunk=std::min<size_t>(size,1<<30);
#ifdef __APPLE__
        CC_SHA256_Update(&impl->context,bytes,static_cast<CC_LONG>(chunk));
#else
        g_checksum_update(impl->checksum,bytes,static_cast<gssize>(chunk));
#endif
        bytes+=chunk;
        size-=chunk;
    }
}

std::string Sha256::hex() {
#ifdef __APPLE__
    unsigned char hash[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256_Final(hash,&impl->context);
    constexpr char digits[]="0123456789abcdef";
    std::string result;
    for (auto byte:hash) {
        result+=digits[byte>>4];
        result+=digits[byte&15];
    }
    return result;
#else
    return g_checksum_get_string(impl->checksum);
#endif
}

std::string sha256(const std::string& data) {
    Sha256 digest;
    digest.update(data.data(),data.size());
    return digest.hex();
}

std::string sha256File(const std::filesystem::path& file) {
    int fd=open(file.c_str(),O_RDONLY|O_CLOEXEC);
    if (fd<0) return {};
    Sha256 digest;
    char buffer[65536];
    ssize_t n;
    while ((n=read(fd,buffer,sizeof buffer))>0) digest.update(buffer,size_t(n));
    close(fd);
    return n==0 ? digest.hex() : std::string{};
}
