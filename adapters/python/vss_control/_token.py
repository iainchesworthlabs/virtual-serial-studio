# SPDX-License-Identifier: GPL-3.0-or-later
"""Answers the gateway's challenge with a token.

A token never goes over a connection.  Its secret is the seed of an Ed25519
key pair: the gateway has the public half and sends 32 random bytes, and the
client signs them.  What is signed also names the token and the place the
client connected to, so that a program that waits on another port and passes
the challenge on gets an answer the gateway refuses.

Python has no Ed25519 of its own and this package has no dependencies, so the
signing of RFC 8032, section 5.1, is here.  It signs one short text for each
connection.  It does not run in constant time: a program that can time it on
this computer runs as this user and can read the token anyway.
"""

import hashlib

TOKEN_PREFIX = "vsst2"
LOCAL_PLACE = "local"
CHALLENGE_SIZE = 32

_ID_SIZE = 13
_SECRET_SIZE = 52
_ALPHABET = frozenset("abcdefghijklmnopqrstuvwxyz234567")
_SEED_LABEL = b"vsst2-token"
_ANSWER_LABEL = b"vss-control-hello-v1"

# The curve: the prime, the order of the base point, and the constant d.
_P = 2**255 - 19
_L = 2**252 + 27742317777372353535851937790883648493
_D = -121665 * pow(121666, _P - 2, _P) % _P


def split_token(text):
    """The id and the secret of a token, or None when it is not one."""
    parts = text.split("_")
    if (
        len(parts) != 3
        or parts[0] != TOKEN_PREFIX
        or len(parts[1]) != _ID_SIZE
        or len(parts[2]) != _SECRET_SIZE
        or not _ALPHABET.issuperset(parts[1] + parts[2])
    ):
        return None
    return parts[1], parts[2]


def loopback_place(port):
    return "loopback:%d" % port


def _add(first, second):
    """Adds two points in extended coordinates (RFC 8032, 5.1.4)."""
    x1, y1, z1, t1 = first
    x2, y2, z2, t2 = second
    a = (y1 - x1) * (y2 - x2) % _P
    b = (y1 + x1) * (y2 + x2) % _P
    c = 2 * t1 * t2 * _D % _P
    d = 2 * z1 * z2 % _P
    e, f, g, h = b - a, d - c, d + c, b + a
    return e * f % _P, g * h % _P, f * g % _P, e * h % _P


def _base_point():
    y = 4 * pow(5, _P - 2, _P) % _P
    squared = (y * y - 1) * pow(_D * y * y + 1, _P - 2, _P) % _P
    x = pow(squared, (_P + 3) // 8, _P)
    if (x * x - squared) % _P:
        x = x * pow(2, (_P - 1) // 4, _P) % _P
    if x % 2:
        x = _P - x
    return x, y, 1, x * y % _P


_BASE = _base_point()


def _times_base(factor):
    total = (0, 1, 1, 0)
    point = _BASE
    while factor:
        if factor & 1:
            total = _add(total, point)
        point = _add(point, point)
        factor >>= 1
    return total


def _compress(point):
    x, y, z, _t = point
    inverse = pow(z, _P - 2, _P)
    x, y = x * inverse % _P, y * inverse % _P
    return (y | (x & 1) << 255).to_bytes(32, "little")


def _sha512_number(*parts):
    digest = hashlib.sha512()
    for part in parts:
        digest.update(part)
    return int.from_bytes(digest.digest(), "little")


def sign(seed, message):
    """The Ed25519 signature of `message` with the private key `seed`."""
    expanded = hashlib.sha512(seed).digest()
    scalar = int.from_bytes(expanded[:32], "little")
    scalar = scalar & ((1 << 254) - 8) | (1 << 254)
    public = _compress(_times_base(scalar))
    nonce = _sha512_number(expanded[32:], message) % _L
    commitment = _compress(_times_base(nonce))
    factor = _sha512_number(commitment, public, message) % _L
    return commitment + ((nonce + factor * scalar) % _L).to_bytes(32, "little")


def answer_challenge(token_id, secret, place, challenge):
    """The signature that shows the gateway this client has the token."""
    seed = hashlib.sha256(_SEED_LABEL + secret.encode("ascii")).digest()
    message = b"\0".join(
        [_ANSWER_LABEL, token_id.encode("ascii"), place.encode("ascii"), challenge]
    )
    return sign(seed, message)
