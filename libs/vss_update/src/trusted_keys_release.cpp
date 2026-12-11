//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The public keys this program trusts to sign the update feed. Public halves
// only: a private key is never in this repository.
//
// The owner made both keys on their own computer with
// `tools/plugin_sign.py keygen` (docs/releasing.md, "The update feed").
// `upd-2026-a` signs. `upd-2026-b` is the standby: its private half is never on
// an online system, and it is trusted here already so that it can take over at
// once if the first key leaks.
//
// No key has a window or a revocation yet; a later release sets `not_after`
// when a key is rotated out and `revoked_from` if one leaks, as for the licence
// keys (docs/updates.md, section 5).
//
// This file is also read as text by `tools/update_feed.py` (`keys` and
// `verify --keys-from`), which the release workflow and the website check use
// to sign and verify the feed with the keys that are listed here. So the list
// keeps this form, and the tool refuses a file that it cannot read exactly
// (see `read_feed_keys` in the tool):
//
//   - Each key is an array of exactly 32 bytes, each written as `0x` and two
//     hex digits, separated by commas, with no comma after the last:
//         constexpr public_key upd_2026_a{0x00, 0x01, ..., 0x1f};
//   - Each key is listed once, in the order that signs first, as an entry
//     with its id, `feed_purpose` and the name of its array, inside the one
//     `std::array<trusted_key, N>` that the function returns (N is the number
//     of entries):
//         make("upd-2026-a", feed_purpose, upd_2026_a)
//   - With no key the function is `return {};`.
//   - The names `not_before`, `not_after` and `revoked_from` are not allowed
//     in this file until the tool reads them. The tool cannot tell what a key
//     with a window may sign, so it refuses the file.
//

#include <vss/update/feed.hpp>

#include <array>
#include <string>
#include <string_view>

namespace vss::update
{

namespace
{

using vss::license::signed_file::public_key;
using vss::license::signed_file::trusted_key;

// c3897803476259c6b56821d0a410695675539c5083ebce56cf947e27d5879d09
constexpr public_key upd_2026_a{0xc3, 0x89, 0x78, 0x03, 0x47, 0x62, 0x59, 0xc6,
                                0xb5, 0x68, 0x21, 0xd0, 0xa4, 0x10, 0x69, 0x56,
                                0x75, 0x53, 0x9c, 0x50, 0x83, 0xeb, 0xce, 0x56,
                                0xcf, 0x94, 0x7e, 0x27, 0xd5, 0x87, 0x9d, 0x09};

// be9ce2773b3710a11fd089013c916adb108987047f7c084fc26cb6c5cdb8dd6d
constexpr public_key upd_2026_b{0xbe, 0x9c, 0xe2, 0x77, 0x3b, 0x37, 0x10, 0xa1,
                                0x1f, 0xd0, 0x89, 0x01, 0x3c, 0x91, 0x6a, 0xdb,
                                0x10, 0x89, 0x87, 0x04, 0x7f, 0x7c, 0x08, 0x4f,
                                0xc2, 0x6c, 0xb6, 0xc5, 0xcd, 0xb8, 0xdd, 0x6d};

trusted_key make(std::string_view key_id, std::string_view purpose,
                 const public_key& key)
{
    trusted_key entry;
    entry.key_id = std::string(key_id);
    entry.purpose = std::string(purpose);
    entry.key = key;
    return entry;
}

} // namespace

std::span<const trusted_key> builtin_feed_keys()
{
    static const std::array<trusted_key, 2> keys{
        make("upd-2026-a", feed_purpose, upd_2026_a),
        make("upd-2026-b", feed_purpose, upd_2026_b)};
    return keys;
}

} // namespace vss::update
