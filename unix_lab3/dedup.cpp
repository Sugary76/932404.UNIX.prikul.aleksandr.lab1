#include <openssl/evp.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

struct FileInfo {
    fs::path path;
    dev_t dev{};
    ino_t ino{};
};

std::string calc_sha1(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot open " + path.string());
    }

    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx || EVP_DigestInit_ex(ctx, EVP_sha1(), nullptr) != 1) {
        EVP_MD_CTX_free(ctx);
        throw std::runtime_error("EVP init failed");
    }

    char buf[65536];
    while (in.good()) {
        in.read(buf, sizeof(buf));
        if (in.gcount() > 0 &&
            EVP_DigestUpdate(ctx, buf, static_cast<std::size_t>(in.gcount())) != 1) {
            EVP_MD_CTX_free(ctx);
            throw std::runtime_error("EVP update failed");
        }
    }
    if (in.bad()) {
        EVP_MD_CTX_free(ctx);
        throw std::runtime_error("read error: " + path.string());
    }

    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (EVP_DigestFinal_ex(ctx, md, &len) != 1) {
        EVP_MD_CTX_free(ctx);
        throw std::runtime_error("EVP final failed");
    }
    EVP_MD_CTX_free(ctx);

    std::ostringstream out;
    out << std::hex << std::setfill('0');
    for (unsigned int i = 0; i < len; ++i) {
        out << std::setw(2) << static_cast<unsigned int>(md[i]);
    }
    return out.str();
}

bool replace_with_hardlink(const fs::path& kept, const fs::path& dup) {
    const fs::path tmp = dup.parent_path() /
        (".hl_tmp_" + std::to_string(::getpid()) + "_" + dup.filename().string());

    ::unlink(tmp.c_str());
    if (::link(kept.c_str(), tmp.c_str()) != 0) {
        std::cerr << "link() failed for " << dup << ": " << std::strerror(errno) << '\n';
        return false;
    }
    if (::rename(tmp.c_str(), dup.c_str()) != 0) {
        std::cerr << "rename() failed for " << dup << ": " << std::strerror(errno) << '\n';
        ::unlink(tmp.c_str());
        return false;
    }
    return true;
}

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "Usage: " << argv[0] << " <directory>\n";
        return 1;
    }

    const fs::path root(argv[1]);
    std::error_code ec;
    if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) {
        std::cerr << "Invalid directory: " << root << '\n';
        return 1;
    }

    std::vector<FileInfo> files;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec || it->is_symlink(ec) || !it->is_regular_file(ec)) {
            ec.clear();
            continue;
        }
        struct stat st {};
        if (::stat(it->path().c_str(), &st) == 0) {
            files.push_back({it->path(), st.st_dev, st.st_ino});
        }
    }

    std::sort(files.begin(), files.end(),
              [](const FileInfo& a, const FileInfo& b) { return a.path < b.path; });

    std::unordered_map<std::string, FileInfo> kept_by_hash;
    std::size_t replaced = 0;

    for (const auto& f : files) {
        try {
            const std::string hash = calc_sha1(f.path);
            auto [it, inserted] = kept_by_hash.emplace(hash, f);
            if (inserted) {
                continue;
            }

            if (it->second.dev == f.dev && it->second.ino == f.ino) {
                continue;
            }
            if (it->second.dev != f.dev) {
                std::cerr << "Skip cross-fs file: " << f.path << '\n';
                continue;
            }

            if (replace_with_hardlink(it->second.path, f.path)) {
                ++replaced;
                std::cout << f.path << " -> " << it->second.path << '\n';
            }
        } catch (const std::exception& ex) {
            std::cerr << "Skip " << f.path << ": " << ex.what() << '\n';
        }
    }

    std::cout << "Scanned: " << files.size() << ", hardlinked: " << replaced << '\n';
    return 0;
}
