#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The answer to a challenge."""

import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

from vss_control import _token  # noqa: E402

# RFC 8032, section 7.1, tests 1 to 3: the private key, the message, the
# signature.
VECTORS = [
    (
        "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
        "",
        "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
        "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b",
    ),
    (
        "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
        "72",
        "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
        "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00",
    ),
    (
        "c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7",
        "af82",
        "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac"
        "18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a",
    ),
]


class TokenTests(unittest.TestCase):
    def test_the_signatures_of_rfc_8032(self):
        for seed, message, signature in VECTORS:
            found = _token.sign(bytes.fromhex(seed), bytes.fromhex(message))
            self.assertEqual(found.hex(), signature)

    def test_the_answer_the_gateway_expects(self):
        # The same numbers are in tests/unit/test_control_token.cpp.
        found = _token.answer_challenge("abcdefghijklm", "a" * 52, _token.loopback_place(5000), bytes(range(32)))
        self.assertEqual(
            found.hex(),
            "c3ac85a753d4ca2b53a020d9fe61ef4f85c2070a768642149a866faedfe62f90"
            "e6258c892fb54fcd2a615b73dd7d916e8cfcebc8856f80827f902467ffe29105",
        )

    def test_only_the_whole_form_is_a_token(self):
        good = "vsst2_" + "a" * 13 + "_" + "b" * 52
        self.assertEqual(_token.split_token(good), ("a" * 13, "b" * 52))
        for bad in (
            "",
            good + "\n",
            " " + good,
            good[:-1],
            good + "b",
            good.upper(),
            good.replace("vsst2", "vsst1"),
            good.replace("b", "0"),
            good + "_",
        ):
            self.assertIsNone(_token.split_token(bad))


if __name__ == "__main__":
    unittest.main()
