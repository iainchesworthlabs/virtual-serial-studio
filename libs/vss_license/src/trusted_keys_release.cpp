//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The public keys this program trusts. Public halves only: a private key is
// never in this repository.
//
// The owner made these keys on their own computer (docs/licensing.md, "Where
// the private keys live"). `lic-2026-a` signs. `lic-2026-b` is the standby:
// its private half has never been on an online system, and it is trusted
// here already so that it can take over at once if the first key leaks.
//
// A key verifies one purpose, so each key is listed for licences and for
// revocation lists. Neither has a window or a revocation yet; a later release
// sets `not_after` when a key is rotated out and `revoked_from` if one leaks
// (docs/licensing.md, "Rotation").
//
// The shop has a key and a standby of its own, `vss-shop-2026-a` and
// `vss-shop-2026-b`. They are listed for licences only, so a fault in the shop
// cannot withdraw a licence, and a release can withdraw them without touching
// the owner's keys. Their private halves are in AWS KMS and cannot be
// exported.
//

#include <vss/license/license.hpp>
#include <vss/license/signed_file.hpp>

#include <array>
#include <string>
#include <string_view>

namespace vss::license::signed_file
{

namespace
{

// base64url 7yaM1JZlHf0zkoch3l1F_HBlo2Ha52GsaWVoqTITQDU
constexpr public_key lic_2026_a{0xef, 0x26, 0x8c, 0xd4, 0x96, 0x65, 0x1d, 0xfd,
                                0x33, 0x92, 0x87, 0x21, 0xde, 0x5d, 0x45, 0xfc,
                                0x70, 0x65, 0xa3, 0x61, 0xda, 0xe7, 0x61, 0xac,
                                0x69, 0x65, 0x68, 0xa9, 0x32, 0x13, 0x40, 0x35};

// base64url JZxSM-Dqrdsz-SSSltoDVefb3Ky79bEAzVXL_aBHhd0
constexpr public_key lic_2026_b{0x25, 0x9c, 0x52, 0x33, 0xe0, 0xea, 0xad, 0xdb,
                                0x33, 0xf9, 0x24, 0x92, 0x96, 0xda, 0x03, 0x55,
                                0xe7, 0xdb, 0xdc, 0xac, 0xbb, 0xf5, 0xb1, 0x00,
                                0xcd, 0x55, 0xcb, 0xfd, 0xa0, 0x47, 0x85, 0xdd};

// base64url xDAdlbnl4VlSqSpWsmq_djf0FUFWOe_6NpHMK_dAqOc
constexpr public_key shop_a{0xc4, 0x30, 0x1d, 0x95, 0xb9, 0xe5, 0xe1, 0x59,
                            0x52, 0xa9, 0x2a, 0x56, 0xb2, 0x6a, 0xbf, 0x76,
                            0x37, 0xf4, 0x15, 0x41, 0x56, 0x39, 0xef, 0xfa,
                            0x36, 0x91, 0xcc, 0x2b, 0xf7, 0x40, 0xa8, 0xe7};

// base64url VEtbOsie_v3jGVSaKyZG1kxpmC7fAN8ysAbJ0dWlTR8
constexpr public_key shop_b{0x54, 0x4b, 0x5b, 0x3a, 0xc8, 0x9e, 0xfe, 0xfd,
                            0xe3, 0x19, 0x54, 0x9a, 0x2b, 0x26, 0x46, 0xd6,
                            0x4c, 0x69, 0x98, 0x2e, 0xdf, 0x00, 0xdf, 0x32,
                            0xb0, 0x06, 0xc9, 0xd1, 0xd5, 0xa5, 0x4d, 0x1f};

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

std::span<const trusted_key> builtin_keys()
{
    static const std::array<trusted_key, 6> keys{
        make("lic-2026-a", licence_purpose, lic_2026_a),
        make("lic-2026-a", revocations_purpose, lic_2026_a),
        make("lic-2026-b", licence_purpose, lic_2026_b),
        make("lic-2026-b", revocations_purpose, lic_2026_b),
        make("vss-shop-2026-a", licence_purpose, shop_a),
        make("vss-shop-2026-b", licence_purpose, shop_b)};
    return keys;
}

} // namespace vss::license::signed_file
