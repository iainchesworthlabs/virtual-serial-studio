//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include "panes/monitor_highlight.hpp"

#include <QDialog>

#include <vector>

class QLabel;
class QPushButton;
class QVBoxLayout;

namespace vss::gui
{

/// The highlight rules of the Monitor: a row for each rule, with its kind,
/// its pattern and its colour. The first rule that matches a row colours it.
class HighlightDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit HighlightDialog(const std::vector<highlight_rule>& rules,
                             QWidget* parent = nullptr);

    /// The rules as they are in the dialog. Rows with no pattern are left out.
    std::vector<highlight_rule> rules() const;
    /// Whether every pattern can be used.
    bool valid() const;

private:
    void add_row(const highlight_rule& rule);
    void refresh();

    std::vector<QWidget*> rows_;
    QVBoxLayout* rows_layout_ = nullptr;
    QLabel* empty_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* save_ = nullptr;
};

} // namespace vss::gui
