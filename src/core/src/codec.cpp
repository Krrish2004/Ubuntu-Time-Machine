#include "utm/codec.hpp"
#include "utm/util.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#include <openssl/rand.h>
#include <unistd.h>
#include <vector>
#include <zlib.h>

namespace utm {
namespace {

constexpr size_t kChunk = 64 * 1024;
constexpr size_t kTag = 16;
constexpr size_t kSalt = 16;
constexpr char kMagic[] = "UTMENC1\n";
constexpr size_t kMagicLen = 8;

void check(bool ok, const char* what) {
    if (!ok) throw Error(std::string("Cryptography failure: ") + what);
}

ssize_t readSome(int fd, unsigned char* buf, size_t len) {
    for (;;) {
        ssize_t n = ::read(fd, buf, len);
        if (n >= 0) return n;
        if (errno != EINTR) throw SysError("Read failed", errno);
    }
}

class Sha256 {
public:
    Sha256() : ctx_(EVP_MD_CTX_new(), EVP_MD_CTX_free) {
        check(ctx_ && EVP_DigestInit_ex(ctx_.get(), EVP_sha256(), nullptr) == 1, "SHA-256");
    }
    void update(const unsigned char* d, size_t n) { check(EVP_DigestUpdate(ctx_.get(), d, n) == 1, "SHA-256"); }
    std::string hex() {
        unsigned char out[32];
        unsigned int n = 0;
        check(EVP_DigestFinal_ex(ctx_.get(), out, &n) == 1, "SHA-256");
        return toHex(out, n);
    }

private:
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx_;
};

using Sink = std::function<void(const unsigned char*, size_t)>;

std::array<unsigned char, 32> hkdf(const MasterKey& key, const unsigned char* salt, size_t saltLen, const char* info) {
    std::unique_ptr<EVP_KDF, decltype(&EVP_KDF_free)> kdf(EVP_KDF_fetch(nullptr, "HKDF", nullptr), EVP_KDF_free);
    check(kdf != nullptr, "HKDF");
    std::unique_ptr<EVP_KDF_CTX, decltype(&EVP_KDF_CTX_free)> ctx(EVP_KDF_CTX_new(kdf.get()), EVP_KDF_CTX_free);
    char digest[] = "SHA256";
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, digest, 0),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY, const_cast<unsigned char*>(key.data()), key.size()),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, const_cast<unsigned char*>(salt), saltLen),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_INFO, const_cast<char*>(info), std::strlen(info)),
        OSSL_PARAM_construct_end()};
    std::array<unsigned char, 32> out{};
    check(ctx && EVP_KDF_derive(ctx.get(), out.data(), out.size(), params) == 1, "HKDF");
    return out;
}

/// AES-256-GCM over numbered chunks.
class ChunkCipher {
public:
    ChunkCipher(const MasterKey& master, const unsigned char* salt)
        : key_(hkdf(master, salt, kSalt, "utm-file")), ctx_(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free) {
        check(ctx_ != nullptr, "AES");
    }
    ~ChunkCipher() { OPENSSL_cleanse(key_.data(), key_.size()); }

    void seal(const unsigned char* in, size_t len, bool last, std::vector<unsigned char>& out) {
        out.resize(len + kTag);
        int n = 0;
        auto iv = nextNonce(last);
        check(EVP_EncryptInit_ex(ctx_.get(), EVP_aes_256_gcm(), nullptr, key_.data(), iv.data()) == 1, "AES");
        check(EVP_EncryptUpdate(ctx_.get(), out.data(), &n, in, static_cast<int>(len)) == 1, "AES");
        int m = 0;
        check(EVP_EncryptFinal_ex(ctx_.get(), out.data() + n, &m) == 1, "AES");
        check(EVP_CIPHER_CTX_ctrl(ctx_.get(), EVP_CTRL_GCM_GET_TAG, kTag, out.data() + len) == 1, "AES");
    }

    void open(unsigned char* in, size_t len, bool last, std::vector<unsigned char>& out) {
        if (len < kTag) throw Error("The encrypted file is truncated");
        len -= kTag;
        out.resize(len + 1);
        int n = 0, m = 0;
        auto iv = nextNonce(last);
        check(EVP_DecryptInit_ex(ctx_.get(), EVP_aes_256_gcm(), nullptr, key_.data(), iv.data()) == 1, "AES");
        check(EVP_DecryptUpdate(ctx_.get(), out.data(), &n, in, static_cast<int>(len)) == 1, "AES");
        check(EVP_CIPHER_CTX_ctrl(ctx_.get(), EVP_CTRL_GCM_SET_TAG, kTag, in + len) == 1, "AES");
        if (EVP_DecryptFinal_ex(ctx_.get(), out.data() + n, &m) != 1)
            throw Error("Decryption failed: wrong passphrase or damaged data");
        out.resize(len);
    }

private:
    std::array<unsigned char, 12> nextNonce(bool last) {
        std::array<unsigned char, 12> iv{};
        std::uint64_t c = counter_++;
        for (int i = 0; i < 8; ++i) iv[static_cast<size_t>(10 - i)] = static_cast<unsigned char>(c >> (8 * i));
        iv[11] = last;
        return iv;
    }
    std::array<unsigned char, 32> key_;
    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> ctx_;
    std::uint64_t counter_ = 0;
};

/// Writes a file, leaving holes for blocks of zeros.
class SparseWriter {
public:
    explicit SparseWriter(int fd) : fd_(fd) {}
    void write(const unsigned char* d, size_t n) {
        while (n) {
            size_t len = std::min(n, kChunk);
            const bool zero = len >= 4096 && d[0] == 0 && std::memcmp(d, d + 1, len - 1) == 0;
            if (zero) {
                if (::lseek(fd_, static_cast<off_t>(len), SEEK_CUR) < 0) throw SysError("Seek failed", errno);
            } else {
                writeAll(fd_, d, len, "file");
            }
            hole_ = zero;
            size_ += static_cast<off_t>(len);
            d += len;
            n -= len;
        }
    }
    void finish() {
        if (hole_ && ::ftruncate(fd_, size_) != 0) throw SysError("Cannot write file", errno);
    }

private:
    int fd_;
    off_t size_ = 0;
    bool hole_ = false;
};

} // namespace

StoredFile encodeFile(int srcFd, int dstFd, const CodecOptions& options, const ByteCallback& onBytes) {
    StoredFile result;
    Sha256 sha;
    SparseWriter writer(dstFd);
    auto store = [&](const unsigned char* d, size_t n) {
        sha.update(d, n);
        writer.write(d, n);
        result.storedSize += static_cast<std::int64_t>(n);
    };

    std::unique_ptr<ChunkCipher> cipher;
    std::vector<unsigned char> pending, sealed;
    if (options.key) {
        unsigned char header[kMagicLen + kSalt];
        std::memcpy(header, kMagic, kMagicLen);
        check(RAND_bytes(header + kMagicLen, kSalt) == 1, "random data");
        cipher = std::make_unique<ChunkCipher>(*options.key, header + kMagicLen);
        store(header, sizeof header);
    }
    auto encrypt = [&](const unsigned char* d, size_t n) {
        if (!cipher) return store(d, n);
        pending.insert(pending.end(), d, d + n);
        // Keep at least one byte back so the final chunk is always sealed as "last".
        size_t off = 0;
        for (; pending.size() - off > kChunk; off += kChunk) {
            cipher->seal(pending.data() + off, kChunk, false, sealed);
            store(sealed.data(), sealed.size());
        }
        pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(off));
    };

    z_stream z{};
    std::vector<unsigned char> zbuf;
    const bool compress = options.compressionLevel > 0;
    if (compress) {
        if (deflateInit(&z, options.compressionLevel) != Z_OK) throw Error("Cannot start compression");
        zbuf.resize(kChunk);
    }
    std::unique_ptr<z_stream, void (*)(z_stream*)> zguard(compress ? &z : nullptr, [](z_stream* s) { deflateEnd(s); });
    auto deflateSome = [&](unsigned char* d, size_t n, int flush) {
        z.next_in = d;
        z.avail_in = static_cast<uInt>(n);
        int rc;
        do {
            z.next_out = zbuf.data();
            z.avail_out = static_cast<uInt>(zbuf.size());
            rc = deflate(&z, flush);
            encrypt(zbuf.data(), zbuf.size() - z.avail_out);
        } while (z.avail_out == 0 || (flush == Z_FINISH && rc != Z_STREAM_END));
    };

    std::vector<unsigned char> buf(kChunk);
    for (;;) {
        // Fill the block completely so zero blocks line up with holes.
        size_t have = 0;
        while (have < buf.size()) {
            ssize_t n;
            try {
                n = readSome(srcFd, buf.data() + have, buf.size() - have);
            } catch (const SysError& e) {
                throw SourceReadError(e.code);
            }
            if (n == 0) break;
            have += static_cast<size_t>(n);
        }
        if (have) {
            result.size += static_cast<std::int64_t>(have);
            if (compress) deflateSome(buf.data(), have, Z_NO_FLUSH);
            else encrypt(buf.data(), have);
            if (onBytes) onBytes(static_cast<std::int64_t>(have));
        }
        if (have < buf.size()) break;
    }
    if (compress) deflateSome(nullptr, 0, Z_FINISH);
    if (cipher) {
        cipher->seal(pending.data(), pending.size(), true, sealed);
        store(sealed.data(), sealed.size());
    }
    writer.finish();
    result.hash = sha.hex();
    return result;
}

void decodeFile(int srcFd, int dstFd, int flags, const MasterKey* key, const std::string& expectedHash,
                std::int64_t expectedSize, const ByteCallback& onBytes) {
    if ((flags & kEncrypted) && !key) throw Error("This backup is encrypted; a passphrase is required");
    Sha256 sha;
    SparseWriter writer(dstFd);
    std::int64_t written = 0;
    auto emit = [&](const unsigned char* d, size_t n) {
        written += static_cast<std::int64_t>(n);
        if (written > expectedSize) throw Error("The stored file is damaged (it is larger than recorded)");
        writer.write(d, n);
        if (onBytes) onBytes(static_cast<std::int64_t>(n));
    };

    z_stream z{};
    bool zEnd = false;
    std::vector<unsigned char> zbuf;
    const bool compressed = flags & kCompressed;
    if (compressed) {
        if (inflateInit(&z) != Z_OK) throw Error("Cannot start decompression");
        zbuf.resize(kChunk);
    }
    std::unique_ptr<z_stream, void (*)(z_stream*)> zguard(compressed ? &z : nullptr, [](z_stream* s) { inflateEnd(s); });
    auto inflateSome = [&](unsigned char* d, size_t n) {
        if (!compressed) return emit(d, n);
        z.next_in = d;
        z.avail_in = static_cast<uInt>(n);
        while (!zEnd) {
            z.next_out = zbuf.data();
            z.avail_out = static_cast<uInt>(zbuf.size());
            int rc = inflate(&z, Z_NO_FLUSH);
            if (rc != Z_OK && rc != Z_STREAM_END && rc != Z_BUF_ERROR) throw Error("The compressed file is damaged");
            emit(zbuf.data(), zbuf.size() - z.avail_out);
            zEnd = rc == Z_STREAM_END;
            if (z.avail_out != 0) break;
        }
    };

    std::vector<unsigned char> buf(kChunk + kTag);
    auto readFull = [&](unsigned char* d, size_t want) {
        size_t have = 0;
        while (have < want) {
            ssize_t n = readSome(srcFd, d + have, want - have);
            if (n == 0) break;
            have += static_cast<size_t>(n);
        }
        sha.update(d, have);
        return have;
    };

    if (flags & kEncrypted) {
        unsigned char header[kMagicLen + kSalt];
        if (readFull(header, sizeof header) != sizeof header || std::memcmp(header, kMagic, kMagicLen) != 0)
            throw Error("The encrypted file is damaged");
        ChunkCipher cipher(*key, header + kMagicLen);
        std::vector<unsigned char> next(buf.size()), plain;
        size_t have = readFull(buf.data(), buf.size());
        for (;;) {
            size_t more = have == buf.size() ? readFull(next.data(), next.size()) : 0;
            cipher.open(buf.data(), have, more == 0, plain);
            inflateSome(plain.data(), plain.size());
            if (more == 0) break;
            buf.swap(next);
            have = more;
        }
    } else {
        while (size_t have = readFull(buf.data(), kChunk)) inflateSome(buf.data(), have);
    }
    if (sha.hex() != expectedHash) throw Error("The stored file is damaged (checksum mismatch)");
    if ((compressed && !zEnd) || written != expectedSize) throw Error("The stored file is damaged (size mismatch)");
    writer.finish();
}

std::string hashFile(int fd, const ByteCallback& onBytes) {
    Sha256 sha;
    std::vector<unsigned char> buf(4 * kChunk);
    while (ssize_t n = readSome(fd, buf.data(), buf.size())) {
        sha.update(buf.data(), static_cast<size_t>(n));
        if (onBytes) onBytes(n);
    }
    return sha.hex();
}

MasterKey unlockKey(const std::string& keyInfoPath, const std::string& passphrase, bool createIfMissing) {
    using nlohmann::json;
    if (passphrase.empty()) throw Error("This profile is encrypted but no passphrase is set");

    std::uint64_t n = 1 << 15, r = 8, p = 1;
    std::vector<unsigned char> salt;
    std::string expected;
    const bool exists = std::filesystem::exists(keyInfoPath);
    if (exists) {
        const json j = json::parse(readFile(keyInfoPath));
        n = j.at("n").get<std::uint64_t>();
        r = j.at("r").get<std::uint64_t>();
        p = j.at("p").get<std::uint64_t>();
        salt = fromHex(j.at("salt").get<std::string>());
        expected = j.at("check").get<std::string>();
        if (n > (1u << 20) || r > 32 || p > 16) throw Error("Unreasonable key parameters in " + keyInfoPath);
    } else {
        if (!createIfMissing) throw Error("The encryption parameters are missing: " + keyInfoPath);
        salt = fromHex(randomHex(32));
    }

    MasterKey key{};
    if (EVP_PBE_scrypt(passphrase.data(), passphrase.size(), salt.data(), salt.size(), n, r, p,
                       2ULL * 1024 * 1024 * 1024, key.data(), key.size()) != 1)
        throw Error("Cannot derive the encryption key");
    const auto c = hkdf(key, salt.data(), salt.size(), "utm-check");
    const std::string actual = toHex(c.data(), c.size());
    if (exists) {
        if (actual.size() != expected.size() || CRYPTO_memcmp(actual.data(), expected.data(), actual.size()) != 0)
            throw Error("Wrong passphrase: it does not match the existing backups");
    } else {
        writeFileAtomic(keyInfoPath, json{{"kdf", "scrypt"}, {"n", n}, {"r", r}, {"p", p},
                                          {"salt", toHex(salt.data(), salt.size())}, {"check", actual}}
                                             .dump(2) + "\n");
    }
    return key;
}

} // namespace utm
