//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "panes/monitor_highlight.hpp"

#include <QSettings>
#include <QStringList>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace vss::gui
{
namespace
{

constexpr char lower(char value) noexcept
{
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value + 32) : value;
}

/// The bytes of pairs of hex digits, with spaces allowed between the pairs.
std::optional<QByteArray> hex_bytes(const QString& text)
{
    QByteArray digits;
    for (const QChar character : text)
    {
        if (character.isSpace())
        {
            // A space inside a pair would hide a missing digit.
            if (digits.size() % 2 != 0)
                return std::nullopt;
            continue;
        }
        const char digit = lower(character.toLatin1());
        if ((digit < '0' || digit > '9') && (digit < 'a' || digit > 'f'))
            return std::nullopt;
        digits.append(digit);
    }
    if (digits.isEmpty() || digits.size() % 2 != 0)
        return std::nullopt;
    return QByteArray::fromHex(digits);
}

QString colour_key(highlight_colour colour)
{
    switch (colour)
    {
    case highlight_colour::amber:
        return QStringLiteral("amber");
    case highlight_colour::green:
        return QStringLiteral("green");
    case highlight_colour::red:
        return QStringLiteral("red");
    case highlight_colour::violet:
        return QStringLiteral("violet");
    }
    return QStringLiteral("amber");
}

highlight_colour colour_from(const QString& key)
{
    for (const highlight_colour colour :
         {highlight_colour::green, highlight_colour::red,
          highlight_colour::violet})
    {
        if (key == colour_key(colour))
            return colour;
    }
    return highlight_colour::amber;
}

} // namespace

colour_role highlight_role(highlight_colour colour) noexcept
{
    switch (colour)
    {
    case highlight_colour::amber:
        return colour_role::amberSoft;
    case highlight_colour::green:
        return colour_role::okSoft;
    case highlight_colour::red:
        return colour_role::badSoft;
    case highlight_colour::violet:
        return colour_role::violetSoft;
    }
    return colour_role::amberSoft;
}

std::optional<highlight_matcher>
highlight_matcher::make(const highlight_rule& rule)
{
    highlight_matcher made;
    made.rule_ = rule;
    if (rule.hex)
    {
        auto bytes = hex_bytes(rule.pattern);
        if (!bytes)
            return std::nullopt;
        made.bytes_ = std::move(*bytes);
        return made;
    }
    if (rule.pattern.isEmpty())
        return std::nullopt;
    made.bytes_ = rule.pattern.toUtf8();
    std::transform(made.bytes_.begin(), made.bytes_.end(), made.bytes_.begin(),
                   lower);
    return made;
}

bool highlight_matcher::matches(QByteArrayView data) const
{
    if (rule_.hex)
        return data.contains(bytes_);
    return std::search(data.begin(), data.end(), bytes_.begin(), bytes_.end(),
                       [](char in_row, char wanted)
                       { return lower(in_row) == wanted; }) != data.end();
}

bool highlight_matcher::matches(const QString& decoded) const
{
    return !rule_.hex && decoded.contains(rule_.pattern, Qt::CaseInsensitive);
}

std::vector<highlight_rule> load_highlight_rules()
{
    std::vector<highlight_rule> rules;
    // Three texts for each rule: the kind, the colour and the pattern.
    const QStringList saved = QSettings()
                                  .value(QStringLiteral("ui/monitorHighlights"))
                                  .toStringList();
    for (qsizetype at = 0; at + 2 < saved.size(); at += 3)
    {
        if (rules.size() >= static_cast<std::size_t>(kMaxHighlightRules))
            break;
        const highlight_rule rule{saved.at(at + 2),
                                  saved.at(at) == QStringLiteral("hex"),
                                  colour_from(saved.at(at + 1))};
        if (highlight_matcher::make(rule))
            rules.push_back(rule);
    }
    return rules;
}

void save_highlight_rules(const std::vector<highlight_rule>& rules)
{
    QStringList saved;
    for (const highlight_rule& rule : rules)
    {
        saved << (rule.hex ? QStringLiteral("hex") : QStringLiteral("text"))
              << colour_key(rule.colour) << rule.pattern;
    }
    QSettings().setValue(QStringLiteral("ui/monitorHighlights"), saved);
}

} // namespace vss::gui
