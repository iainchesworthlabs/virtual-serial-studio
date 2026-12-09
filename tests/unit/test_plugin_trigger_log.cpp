//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/host/decode_store.hpp>
#include <vss/plugin/host/trigger_log.hpp>

#include "test_framework.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace vss::plugin::host;

namespace
{

decoded_trigger trigger_at(decode_trigger_kind kind, std::string place)
{
    decoded_trigger out;
    out.kind = kind;
    out.place = std::move(place);
    out.text = "text";
    if (kind == decode_trigger_kind::custom)
        out.code = "x.y";
    return out;
}

} // namespace

TEST_CASE("trigger log: triggers are numbered in the order they come")
{
    trigger_log log;
    REQUIRE_EQ(
        log.add("p.one", 3, trigger_at(decode_trigger_kind::check, "a"), 10),
        std::uint64_t{1});
    REQUIRE_EQ(
        log.add("p.two", 4, trigger_at(decode_trigger_kind::timeout, "b"), 20),
        std::uint64_t{2});
    const trigger_page page = log.read({});
    REQUIRE_EQ(page.triggers.size(), std::size_t{2});
    REQUIRE_EQ(page.triggers[0]->id, std::uint64_t{1});
    REQUIRE_EQ(page.triggers[0]->from, std::string("p.one"));
    REQUIRE_EQ(page.triggers[1]->instance, std::uint64_t{4});
    REQUIRE_EQ(page.last, std::uint64_t{2});
    REQUIRE(!page.gap);
    REQUIRE(!page.more);
}

TEST_CASE("trigger log: a reader asks after a number, by kind and by place")
{
    trigger_log log;
    for (int i = 0; i < 6; ++i)
    {
        log.add("p", 1,
                trigger_at(i % 2 == 0 ? decode_trigger_kind::check
                                      : decode_trigger_kind::timeout,
                           i < 3 ? "a" : "b"),
                100 + static_cast<std::uint64_t>(i));
    }
    trigger_filter after;
    after.since = 4;
    REQUIRE_EQ(log.read(after).triggers.size(), std::size_t{2});

    trigger_filter kinds;
    kinds.kinds = {decode_trigger_kind::timeout};
    const trigger_page timeouts = log.read(kinds);
    REQUIRE_EQ(timeouts.triggers.size(), std::size_t{3});
    REQUIRE_EQ(timeouts.triggers[0]->id, std::uint64_t{2});

    trigger_filter places;
    places.places = {"b"};
    places.kinds = {decode_trigger_kind::check};
    const trigger_page found = log.read(places);
    REQUIRE_EQ(found.triggers.size(), std::size_t{1});
    REQUIRE_EQ(found.triggers[0]->id, std::uint64_t{5});

    trigger_filter limited;
    limited.limit = 2;
    const trigger_page first = log.read(limited);
    REQUIRE_EQ(first.triggers.size(), std::size_t{2});
    REQUIRE(first.more);
    limited.since = first.triggers.back()->id;
    limited.limit = 10;
    const trigger_page rest = log.read(limited);
    REQUIRE_EQ(rest.triggers.size(), std::size_t{4});
    REQUIRE(!rest.more);
}

TEST_CASE("trigger log: what is dropped is counted and a reader is told")
{
    trigger_log_limits limits;
    limits.max_triggers = 3;
    trigger_log log(limits);
    for (int i = 0; i < 5; ++i)
        log.add("p", 1, trigger_at(decode_trigger_kind::check, "a"), 1);
    const trigger_page all = log.read({});
    REQUIRE_EQ(all.triggers.size(), std::size_t{3});
    REQUIRE_EQ(all.triggers.front()->id, std::uint64_t{3});
    // A reader that had number 1 missed number 2.
    trigger_filter late;
    late.since = 1;
    REQUIRE(log.read(late).gap);
    // One that had number 2 missed nothing.
    late.since = 2;
    REQUIRE(!log.read(late).gap);
    const trigger_counts counts = log.counts(4);
    REQUIRE_EQ(counts.total, std::uint64_t{5});
    REQUIRE_EQ(counts.dropped, std::uint64_t{2});

    // The bytes bound the log too.
    trigger_log_limits small;
    small.max_bytes =
        trigger_cost(trigger_at(decode_trigger_kind::check, "a")) * 2;
    trigger_log bytes(small);
    for (int i = 0; i < 4; ++i)
        bytes.add("p", 1, trigger_at(decode_trigger_kind::check, "a"), 1);
    REQUIRE_EQ(bytes.read({}).triggers.size(), std::size_t{2});
}

TEST_CASE("trigger log: the counts are by kind and place, the busiest first")
{
    trigger_log log;
    for (int i = 0; i < 5; ++i)
        log.add("p", 1, trigger_at(decode_trigger_kind::check, "busy"), 1);
    for (int i = 0; i < 2; ++i)
        log.add("p", 1, trigger_at(decode_trigger_kind::timeout, "quiet"), 1);
    log.add("p", 1, trigger_at(decode_trigger_kind::custom, "rare"), 1);
    const trigger_counts counts = log.counts(2);
    REQUIRE_EQ(counts.total, std::uint64_t{8});
    REQUIRE_EQ(counts.kinds.size(), std::size_t{3});
    REQUIRE_EQ(counts.places.size(), std::size_t{2});
    REQUIRE_EQ(counts.places[0].first, std::string("busy"));
    REQUIRE_EQ(counts.places[0].second, std::uint64_t{5});
    REQUIRE_EQ(counts.places[1].first, std::string("quiet"));
    REQUIRE_EQ(counts.other_places, std::uint64_t{1});
}
