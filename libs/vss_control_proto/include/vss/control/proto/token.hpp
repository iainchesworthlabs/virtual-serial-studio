//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The form of a token (docs/remote-control.md, section 4):
//
//     vsst2_<id>_<secret>
//
//     vsst2    the format, and a fixed start that a scanner for leaked
//              secrets can look for
//     id       8 random bytes as 13 characters of base32.  Public: it names
//              the token in lists and in the audit log
//     secret   32 random bytes as 52 characters of base32.  Never stored and
//              never logged
//
// Base32 here is the alphabet `a-z2-7`, lower case, without padding.  A token
// carries no claims: what it may do and when it ends is kept by the gateway.
// Nothing here decodes base32: the id is looked up as text and the secret is
// hashed as text, so two spellings can never mean the same token.
//
// The secret never goes over a connection.  It is the seed of an Ed25519 key
// pair: the gateway keeps the public half and sends a challenge, and the
// client signs it.  What is signed names the token and the place the client
// connected to, so an answer that another program collected is good for
// nothing else.
//

#pragma once

#include <vss/control/proto/secret.hpp>
#include <vss/core/bytes.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace vss::control
{

inline constexpr std::string_view token_prefix = "vsst2";
inline constexpr std::size_t token_id_bytes = 8;
inline constexpr std::size_t token_secret_bytes = 32;
inline constexpr std::size_t token_id_size = 13;
inline constexpr std::size_t token_secret_size = 52;
/// `vsst2` + `_` + id + `_` + secret.
inline constexpr std::size_t token_size =
    token_prefix.size() + 1 + token_id_size + 1 + token_secret_size;

/// Bytes as base32 text: lower case, no padding.
std::string base32_encode(bytes_view data);

/// True for 13 characters of the base32 alphabet.
bool valid_token_id(std::string_view id) noexcept;

/// The two parts of a token.
struct token_parts
{
    std::string id;
    secret_string secret;
};

/// Takes a token apart.  Nothing unless it is exactly the form above: the
/// right start, the right lengths, only characters of the alphabet, nothing
/// before and nothing after.
std::optional<token_parts> parse_token(const secret_string& token);

/// Puts a token together from an id and a secret that have the right form.
secret_string make_token(std::string_view id, const secret_string& secret);

/// What the gateway keeps of a token: the public half of its key pair, which
/// cannot be used to answer a challenge.
using token_key = std::array<std::uint8_t, 32>;
/// Random bytes the gateway sends once and never again.
using token_challenge = std::array<std::uint8_t, 32>;
/// An Ed25519 signature (RFC 8032).
using token_signature = std::array<std::uint8_t, 64>;

/// The public key of a secret.  The seed of the pair is the SHA-256 of
/// `vsst2-token` followed by the secret as text.  The secret has 256 bits of
/// entropy, so a slow hash would add nothing against guessing.
token_key token_public_key(const secret_string& secret);

/// The place of the local pipe or socket, where the operating system says who
/// is at the other end.
inline constexpr std::string_view local_place = "local";

/// The place of a loopback TCP port: `loopback:5000`.  A program that waits
/// on another port and passes the challenge on gets an answer for its own
/// port, which the gateway refuses.
std::string loopback_place(std::uint16_t port);

/// Answers a challenge as `token`, for a connection to `place`.
token_signature answer_challenge(const token_parts& token,
                                 std::string_view place,
                                 const token_challenge& challenge);

/// True when `signature` is the answer of the token `id` with the public key
/// `key` to `challenge` at `place`.
bool is_answer(const token_key& key, std::string_view id,
               std::string_view place, const token_challenge& challenge,
               const token_signature& signature);

} // namespace vss::control
