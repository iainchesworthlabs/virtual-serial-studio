//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include "theme/theme.hpp"

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <optional>
#include <vector>

namespace vss::gui
{

/// The colours a highlight rule can have. Each is a soft token of the theme,
/// so the text on it stays readable in both themes.
enum class highlight_colour
{
    amber,
    green,
    red,
    violet
};

/// The background a highlight is painted with.
colour_role highlight_role(highlight_colour colour) noexcept;

/// One rule of the Monitor's highlights: rows that hold `pattern` get
/// `colour`.
struct highlight_rule
{
    /// Text as the user typed it, or pairs of hex digits.
    QString pattern;
    bool hex = false;
    highlight_colour colour = highlight_colour::amber;

    friend bool operator==(const highlight_rule&,
                           const highlight_rule&) = default;
};

/// A rule made ready for matching. Text matches in either case, for the
/// letters A to Z; hex matches the bytes exactly.
class highlight_matcher
{
public:
    /// Nothing when the pattern is empty, or is not pairs of hex digits for a
    /// hex rule.
    static std::optional<highlight_matcher> make(const highlight_rule& rule);

    const highlight_rule& rule() const noexcept { return rule_; }
    /// Whether the bytes of one row hold the pattern. A pattern that is split
    /// over two rows is in neither.
    bool matches(QByteArrayView data) const;
    /// Whether the words of a decoded frame hold it. A hex rule never does.
    bool matches(const QString& decoded) const;

private:
    highlight_rule rule_;
    QByteArray bytes_;
};

/// The most rules that are kept.
inline constexpr int kMaxHighlightRules = 8;

/// The rules the user saved, without any that cannot be read.
std::vector<highlight_rule> load_highlight_rules();
void save_highlight_rules(const std::vector<highlight_rule>& rules);

} // namespace vss::gui
