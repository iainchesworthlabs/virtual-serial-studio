//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "advanced/plot_data.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace vss::gui
{
namespace
{

/// More parts than this on a line are not read.
constexpr std::size_t kMaxParts = 64;
constexpr int kMaxName = 48;
constexpr qsizetype kMaxUnit = 5;
/// Beyond this a number is noise, and an axis for it could overflow.
constexpr double kMaxMagnitude = 1e30;

bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

/// The length of the decimal number `text` starts with, or 0. Only digits,
/// one full stop and an exponent, so "nan", "inf" and "0x1F" are not numbers.
qsizetype number_length(QByteArrayView text)
{
    qsizetype at = 0;
    if (at < text.size() && (text[at] == '-' || text[at] == '+'))
        ++at;
    qsizetype digits = 0;
    for (; at < text.size() && is_digit(text[at]); ++at)
        ++digits;
    if (at < text.size() && text[at] == '.')
    {
        ++at;
        for (; at < text.size() && is_digit(text[at]); ++at)
            ++digits;
    }
    if (digits == 0)
        return 0;
    if (at < text.size() && (text[at] == 'e' || text[at] == 'E'))
    {
        qsizetype exponent = at + 1;
        if (exponent < text.size() &&
            (text[exponent] == '-' || text[exponent] == '+'))
            ++exponent;
        if (exponent < text.size() && is_digit(text[exponent]))
        {
            while (exponent < text.size() && is_digit(text[exponent]))
                ++exponent;
            at = exponent;
        }
    }
    return at;
}

/// A number and at most a short unit: "21.5", "40 %", "3.3V", "-7 dBm".
std::optional<double> read_number(QByteArrayView text)
{
    text = text.trimmed();
    const qsizetype length = number_length(text);
    if (length == 0)
        return std::nullopt;
    const QByteArrayView unit = text.sliced(length).trimmed();
    if (unit.size() > kMaxUnit)
        return std::nullopt;
    for (const char c : unit)
    {
        // A digit or a mark after the number is a clock, a version or an
        // address, not a unit. Bytes above ASCII are the degree sign and such.
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (!letter && c != '%' && c != '/' &&
            static_cast<unsigned char>(c) < 0x80)
            return std::nullopt;
    }
    // "0x1F" would read as 0 with the unit "x1F"; the digit above refuses
    // that, and this refuses "0xFF".
    if (!unit.empty() && (unit[0] == 'x' || unit[0] == 'X'))
        return std::nullopt;
    bool ok = false;
    const double value = text.first(length).toDouble(&ok);
    if (!ok || !std::isfinite(value) || std::abs(value) > kMaxMagnitude)
        return std::nullopt;
    return value;
}

/// The name as it is shown: printable characters only, so that text from a
/// device cannot turn a label around or break its line.
QString clean_name(QByteArrayView bytes)
{
    QString name;
    bool letter = false;
    for (const QChar c : QString::fromUtf8(bytes))
    {
        if (!c.isPrint() || c.category() == QChar::Other_Format)
            continue;
        letter = letter || c.isLetter();
        name.append(c);
    }
    // With no letter it is a clock such as 12:30, not a name.
    return letter ? name.simplified().left(kMaxName) : QString();
}

std::optional<plot_value> read_named(QByteArrayView part)
{
    qsizetype mark = part.indexOf(':');
    const qsizetype equals = part.indexOf('=');
    if (mark < 0 || (equals >= 0 && equals < mark))
        mark = equals;
    if (mark <= 0)
        return std::nullopt;
    const auto value = read_number(part.sliced(mark + 1));
    if (!value)
        return std::nullopt;
    QString name = clean_name(part.first(mark));
    if (name.isEmpty())
        return std::nullopt;
    return plot_value{std::move(name), 0, *value};
}

template <typename Split>
std::vector<QByteArrayView> split_at(QByteArrayView line, Split is_split)
{
    std::vector<QByteArrayView> parts;
    qsizetype from = 0;
    for (qsizetype at = 0; at <= line.size(); ++at)
    {
        if (at < line.size() && !is_split(line[at]))
            continue;
        const QByteArrayView part = line.sliced(from, at - from).trimmed();
        if (!part.empty() && parts.size() < kMaxParts)
            parts.push_back(part);
        from = at + 1;
    }
    return parts;
}

std::vector<plot_value> read_parts(const std::vector<QByteArrayView>& parts)
{
    std::vector<plot_value> named;
    std::vector<plot_value> plain;
    for (const QByteArrayView part : parts)
    {
        if (auto value = read_named(part))
            named.push_back(std::move(*value));
        else if (const auto number = read_number(part))
            plain.push_back({{}, static_cast<int>(plain.size()), *number});
    }
    if (!named.empty())
        return named;
    return plain.size() == parts.size() ? plain : std::vector<plot_value>();
}

} // namespace

std::vector<plot_value> parse_plot_line(QByteArrayView line)
{
    line = line.trimmed();
    if (line.empty())
        return {};
    const auto parts = split_at(line, [](char c)
                                { return c == ',' || c == ';' || c == '\t'; });
    std::vector<plot_value> values = read_parts(parts);
    if (parts.size() > 1)
        return values;
    // One part may still be several numbers with spaces between them. A
    // number and its unit, and a name with a space in it, read as one above,
    // so the spaces count only when they give more numbers.
    auto words = split_at(line, [](char c) { return c == ' '; });
    if (words.size() < 2)
        return values;
    // "temp: 21.5 hum: 40": a name keeps the number after its space.
    for (std::size_t at = 0; at + 1 < words.size(); ++at)
    {
        const char last = words[at].back();
        if (last != ':' && last != '=')
            continue;
        words[at] = QByteArrayView(words[at].data(),
                                   words[at + 1].data() + words[at + 1].size());
        words.erase(words.begin() + static_cast<std::ptrdiff_t>(at) + 1);
    }
    std::vector<plot_value> by_word = read_parts(words);
    return by_word.size() > values.size() ? by_word : values;
}

std::vector<std::vector<plot_value>>
plot_line_reader::feed(QByteArrayView bytes)
{
    std::vector<std::vector<plot_value>> lines;
    while (!bytes.empty())
    {
        const auto end = std::find_if(bytes.begin(), bytes.end(), [](char c)
                                      { return c == '\n' || c == '\r'; });
        const qsizetype size = end - bytes.begin();
        if (!skipping_ && line_.size() + size > kMaxLine)
            skip();
        if (!skipping_)
            line_.append(bytes.first(size));
        if (end == bytes.end())
            break;
        if (!skipping_)
        {
            auto values = parse_plot_line(line_);
            if (!values.empty())
                lines.push_back(std::move(values));
        }
        line_.clear();
        skipping_ = false;
        bytes = bytes.sliced(size + 1);
    }
    return lines;
}

void plot_line_reader::skip()
{
    line_.clear();
    skipping_ = true;
}

void plot_data::add(vss::data_direction direction, vss::time_point when,
                    const std::vector<plot_value>& values)
{
    if (values.empty())
        return;
    if (!start_)
        start_ = when;
    // The points of a line stay in time order, which the search relies on.
    newest_ = std::max(newest_,
                       std::chrono::duration<double>(when - *start_).count());
    for (const plot_value& value : values)
    {
        auto found = std::find_if(series_.begin(), series_.end(),
                                  [&](const plot_series& each)
                                  {
                                      return each.direction == direction &&
                                             each.name == value.name &&
                                             each.position == value.position;
                                  });
        if (found == series_.end())
        {
            if (series_.size() >= kMaxSeries)
            {
                overflowed_ = true;
                continue;
            }
            plot_series fresh;
            fresh.name = value.name;
            fresh.position = value.position;
            fresh.direction = direction;
            fresh.lowest = value.value;
            fresh.highest = value.value;
            series_.push_back(std::move(fresh));
            found = series_.end() - 1;
        }
        found->latest = value.value;
        found->lowest = std::min(found->lowest, value.value);
        found->highest = std::max(found->highest, value.value);
        // A quarter over the limit is let build up, so that the points are
        // moved once in thousands and not for every one.
        if (found->points.size() >= kMaxPoints + kMaxPoints / 4)
        {
            found->points.erase(found->points.begin(),
                                found->points.end() -
                                    static_cast<std::ptrdiff_t>(kMaxPoints));
        }
        found->points.push_back({newest_, value.value});
    }
}

void plot_data::set_shown(std::size_t series, bool shown)
{
    if (series < series_.size())
        series_[series].shown = shown;
}

void plot_data::clear()
{
    *this = plot_data();
}

std::optional<std::pair<double, double>> plot_data::span(double from,
                                                         double to) const
{
    std::optional<std::pair<double, double>> result;
    for (const plot_series& each : series_)
    {
        if (!each.shown)
            continue;
        auto point = std::lower_bound(each.points.begin(), each.points.end(),
                                      from, [](const plot_point& p, double at)
                                      { return p.seconds < at; });
        for (; point != each.points.end() && point->seconds <= to; ++point)
        {
            if (!result)
                result = {point->value, point->value};
            result->first = std::min(result->first, point->value);
            result->second = std::max(result->second, point->value);
        }
    }
    return result;
}

const plot_point* nearest_point(const std::vector<plot_point>& points,
                                double seconds)
{
    if (points.empty())
        return nullptr;
    const auto after = std::lower_bound(points.begin(), points.end(), seconds,
                                        [](const plot_point& p, double at)
                                        { return p.seconds < at; });
    if (after == points.begin())
        return &*after;
    if (after == points.end())
        return &points.back();
    const auto before = after - 1;
    return seconds - before->seconds <= after->seconds - seconds ? &*before
                                                                 : &*after;
}

plot_ticks nice_ticks(double low, double high, int wanted)
{
    plot_ticks ticks;
    const double span = high - low;
    if (!(span > 0.0) || !std::isfinite(span) || wanted < 1)
        return ticks;
    const double rough = span / wanted;
    const double power = std::pow(10.0, std::floor(std::log10(rough)));
    const double part = rough / power;
    ticks.step = (part <= 1.0   ? 1.0
                  : part <= 2.0 ? 2.0
                  : part <= 5.0 ? 5.0
                                : 10.0) *
                 power;
    const double first = std::ceil(low / ticks.step);
    for (int index = 0; index <= 2 * wanted + 2; ++index)
    {
        const double value = (first + index) * ticks.step;
        if (value > high)
            break;
        // -0 would be written with its sign.
        ticks.values.push_back(value == 0.0 ? 0.0 : value);
    }
    return ticks;
}

} // namespace vss::gui
