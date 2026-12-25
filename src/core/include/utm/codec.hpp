/**
 * @file codec.hpp
 * @brief How file contents are stored: as-is, zlib-compressed and/or encrypted
 *
 * Encrypted files are "UTMENC1\n", a 16 byte salt, then 64 KiB chunks sealed with
 * AES-256-GCM. Each file has its own key, HKDF-SHA256(master key, salt). The nonce is
 * the chunk number plus a last-chunk marker, so reordering or truncation is detected.
 *
 * The recorded hash is SHA-256 of the bytes on the backup disk: verification needs no
 * passphrase, and the hash reveals nothing about encrypted contents.
 */
#pragma once

#include "utm/util.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace utm {

enum Codec : int { kPlain = 0, kCompressed = 1, kEncrypted = 2 }; // bit flags

using MasterKey = std::array<unsigned char, 32>;

struct CodecOptions {
    int compressionLevel = 0;
    const MasterKey* key = nullptr;
    int flags() const { return (compressionLevel > 0 ? kCompressed : 0) | (key ? kEncrypted : 0); }
};

struct StoredFile {
    std::string hash;
    std::int64_t size = 0;       ///< Bytes read from the source
    std::int64_t storedSize = 0; ///< Bytes on the backup disk
};

/// Reading the original failed, as opposed to writing the backup.
struct SourceReadError : SysError {
    explicit SourceReadError(int err) : SysError("Cannot read file", err) {}
};

/// Called with the number of source bytes handled since the last call; may throw Cancelled.
using ByteCallback = std::function<void(std::int64_t)>;

StoredFile encodeFile(int srcFd, int dstFd, const CodecOptions& options, const ByteCallback& onBytes);
/// Writes the original contents to dstFd. Throws unless the stored bytes match expectedHash.
void decodeFile(int srcFd, int dstFd, int flags, const MasterKey* key, const std::string& expectedHash,
                std::int64_t expectedSize, const ByteCallback& onBytes);
std::string hashFile(int fd, const ByteCallback& onBytes);

/// Loads (or creates) the key parameters stored next to the snapshots and derives the key.
/// Throws when the passphrase does not match the one the existing backups use.
MasterKey unlockKey(const std::string& keyInfoPath, const std::string& passphrase, bool createIfMissing);

} // namespace utm
