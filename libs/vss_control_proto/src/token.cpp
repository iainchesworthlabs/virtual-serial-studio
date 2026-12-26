//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/control/proto/token.hpp>

#include <boost/hash2/sha2.hpp>
#include <monocypher-ed25519.h>
#include <monocypher.h>

#include <algorithm>
#include <vector>

namespace vss::control
{
namespace
{

constexpr std::string_view alphabet = "abcdefghijklmnopqrstuvwxyz234567";
constexpr std::string_view seed_label = "vsst2-token";
/// Every signed text starts with this, so an answer can never be taken for
/// a signature of something else.
constexpr std::string_view answer_label = "vss-control-hello-v1";

bool in_alphabet(char letter) noexcept
{
    return (letter >= 'a' && letter <= 'z') || (letter >= '2' && letter <= '7');
}

bool all_in_alphabet(std::string_view text) noexcept
{
    return std::ranges::all_of(text, in_alphabet);
}

/// The key pair of a secret, wiped when it goes out of scope.
struct key_pair
{
    /// The seed and the public key, as Monocypher signs with them.
    std::array<std::uint8_t, 64> secret{};
    token_key public_half{};

    explicit key_pair(const secret_string& from)
    {
        boost::hash2::sha2_256 hash;
        hash.update(seed_label.data(), seed_label.size());
        const std::string_view text = from.expose();
        hash.update(text.data(), text.size());
        auto digest = hash.result();
        std::array<std::uint8_t, 32> seed{};
        std::copy(digest.begin(), digest.end(), seed.begin());
        crypto_wipe(digest.data(), digest.size());
        // It wipes the seed it is given.
        crypto_ed25519_key_pair(secret.data(), public_half.data(), seed.data());
    }
    key_pair(const key_pair&) = delete;
    key_pair& operator=(const key_pair&) = delete;
    ~key_pair() { crypto_wipe(secret.data(), secret.size()); }
};

/// What is signed: the label, the id and the place, each with a zero byte
/// after it, and the challenge.  No part can hold a zero byte, so two
/// different sets of parts never make the same text.
std::vector<std::uint8_t> signed_text(std::string_view id,
                                      std::string_view place,
                                      const token_challenge& challenge)
{
    std::vector<std::uint8_t> out;
    out.reserve(answer_label.size() + id.size() + place.size() + 3 +
                challenge.size());
    for (const std::string_view part : {answer_label, id, place})
    {
        out.insert(out.end(), part.begin(), part.end());
        out.push_back(0);
    }
    out.insert(out.end(), challenge.begin(), challenge.end());
    return out;
}

} // namespace

std::string base32_encode(bytes_view data)
{
    std::string out;
    out.reserve((data.size() * 8 + 4) / 5);
    std::uint32_t buffer = 0;
    unsigned bits = 0;
    for (const byte value : data)
    {
        buffer = (buffer << 8) | static_cast<std::uint32_t>(value);
        bits += 8;
        while (bits >= 5)
        {
            bits -= 5;
            out.push_back(alphabet[(buffer >> bits) & 0x1fu]);
        }
        // Only the bits not yet written are kept.
        buffer &= (1u << bits) - 1u;
    }
    if (bits > 0)
        out.push_back(alphabet[(buffer << (5 - bits)) & 0x1fu]);
    return out;
}

bool valid_token_id(std::string_view id) noexcept
{
    return id.size() == token_id_size && all_in_alphabet(id);
}

std::optional<token_parts> parse_token(const secret_string& token)
{
    const std::string_view text = token.expose();
    if (text.size() != token_size)
        return std::nullopt;
    const std::size_t id_at = token_prefix.size() + 1;
    const std::size_t secret_at = id_at + token_id_size + 1;
    if (text.substr(0, token_prefix.size()) != token_prefix ||
        text[id_at - 1] != '_' || text[secret_at - 1] != '_')
        return std::nullopt;
    const std::string_view id = text.substr(id_at, token_id_size);
    const std::string_view secret = text.substr(secret_at);
    if (!all_in_alphabet(id) || !all_in_alphabet(secret))
        return std::nullopt;
    token_parts out;
    out.id = id;
    out.secret = secret_string(secret);
    return out;
}

secret_string make_token(std::string_view id, const secret_string& secret)
{
    std::string text;
    text.reserve(token_size);
    text += token_prefix;
    text += '_';
    text += id;
    text += '_';
    text += secret.expose();
    secret_string out(text);
    secure_wipe(text.data(), text.size());
    return out;
}

token_key token_public_key(const secret_string& secret)
{
    return key_pair(secret).public_half;
}

std::string loopback_place(std::uint16_t port)
{
    return "loopback:" + std::to_string(port);
}

token_signature answer_challenge(const token_parts& token,
                                 std::string_view place,
                                 const token_challenge& challenge)
{
    const key_pair pair(token.secret);
    const auto text = signed_text(token.id, place, challenge);
    token_signature out{};
    crypto_ed25519_sign(out.data(), pair.secret.data(), text.data(),
                        text.size());
    return out;
}

bool is_answer(const token_key& key, std::string_view id,
               std::string_view place, const token_challenge& challenge,
               const token_signature& signature)
{
    const auto text = signed_text(id, place, challenge);
    return crypto_ed25519_check(signature.data(), key.data(), text.data(),
                                text.size()) == 0;
}

} // namespace vss::control
