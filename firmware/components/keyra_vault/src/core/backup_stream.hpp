#pragma once

#include <functional>
#include <vector>

#include "backup_format.hpp"
#include "platform.hpp"
#include "secure_buf.hpp"

namespace keyra::vault::backup {

// The biggest envelope readStream() takes; keyra_api allows a whole restore request the same.
inline constexpr size_t kMaxEnvelopeBytes = 8 * 1024 * 1024;
// So the most that "data" may be in a new backup: room for the envelope's other
// members and for the rest of the request (a passphrase of up to 8 KiB as JSON).
inline constexpr size_t kMaxExportData = kMaxEnvelopeBytes - 16 * 1024;

// Pulls the v1-v3 envelope in bounded pieces. The source returns got=0 at EOF;
// false means transport failure. No caller may commit entries until this returns Ok.
using Source = std::function<bool(char*, size_t, size_t& got)>;
using Entries = std::vector<Entry, ZeroingAllocator<Entry>>;
Status readStream(Crypto& crypto, const std::string& passphrase, const Source& source, size_t maxEntries,
                  Entries& entries, Passkeys& passkeys);

}  // namespace keyra::vault::backup
