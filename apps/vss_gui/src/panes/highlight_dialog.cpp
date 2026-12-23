//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "panes/highlight_dialog.hpp"

#include "theme/theme.hpp"
#include "widgets/common.hpp"
#include "widgets/dialogs.hpp"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace vss::gui
{
namespace
{

QComboBox* kind_box(const QWidget* row)
{
    return row->findChild<QComboBox*>(QStringLiteral("highlightKind"));
}

QLineEdit* pattern_box(const QWidget* row)
{
    return row->findChild<QLineEdit*>(QStringLiteral("highlightPattern"));
}

QComboBox* colour_box(const QWidget* row)
{
    return row->findChild<QComboBox*>(QStringLiteral("highlightColour"));
}

highlight_rule rule_of(const QWidget* row)
{
    return {
        pattern_box(row)->text(), kind_box(row)->currentIndex() == 1,
        static_cast<highlight_colour>(colour_box(row)->currentData().toInt())};
}

} // namespace

HighlightDialog::HighlightDialog(const std::vector<highlight_rule>& rules,
                                 QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Highlight rules"));
    setAccessibleName(tr("Highlight rules"));
    setProperty("surface", QStringLiteral("panel"));
    polish(this);
    setMinimumWidth(560);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 24, 24, 0);
    layout->setSpacing(12);
    add_dialog_heading(
        layout, tr("Highlight rules"),
        tr("Colour the rows of the Monitor that hold a text or some bytes. "
           "The first rule that matches a row colours it."),
        this);

    rows_layout_ = new QVBoxLayout();
    rows_layout_->setSpacing(8);
    layout->addLayout(rows_layout_);

    empty_ = new QLabel(tr("There are no rules yet."), this);
    empty_->setProperty("muted", true);
    polish(empty_);
    layout->addWidget(empty_);

    error_ = new QLabel(
        tr("Hex needs pairs of digits, such as 48 65 6C 6C 6F."), this);
    error_->setProperty("role", QStringLiteral("error"));
    error_->setWordWrap(true);
    polish(error_);
    layout->addWidget(error_);

    add_ = make_dialog_button(tr("Add a rule"), "quiet", this);
    layout->addWidget(add_, 0, Qt::AlignLeft);
    layout->addStretch(1);

    QHBoxLayout* footer_layout = nullptr;
    QFrame* footer = make_dialog_footer(this, footer_layout);
    auto* cancel = make_dialog_button(tr("Cancel"), "", footer);
    save_ = make_dialog_button(tr("Save"), "primary", footer);
    save_->setDefault(true);
    footer_layout->addWidget(cancel);
    footer_layout->addWidget(save_);
    layout->addWidget(footer);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(save_, &QPushButton::clicked, this, &QDialog::accept);
    connect(add_, &QPushButton::clicked, this,
            [this]
            {
                add_row({});
                pattern_box(rows_.back())->setFocus(Qt::OtherFocusReason);
            });

    for (const highlight_rule& rule : rules)
        add_row(rule);
    if (rows_.empty())
        add_row({});
    refresh();
}

void HighlightDialog::add_row(const highlight_rule& rule)
{
    if (rows_.size() >= static_cast<std::size_t>(kMaxHighlightRules))
        return;
    auto* row = new QWidget(this);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    auto* kind = new QComboBox(row);
    kind->setObjectName(QStringLiteral("highlightKind"));
    kind->setAccessibleName(tr("Kind of pattern"));
    kind->addItem(tr("Text"));
    kind->addItem(tr("Hex"));
    kind->setCurrentIndex(rule.hex ? 1 : 0);

    auto* pattern = new QLineEdit(rule.pattern, row);
    pattern->setObjectName(QStringLiteral("highlightPattern"));
    pattern->setAccessibleName(tr("Pattern"));
    pattern->setPlaceholderText(tr("What to look for"));
    pattern->setMaxLength(256);

    auto* colour = new QComboBox(row);
    colour->setObjectName(QStringLiteral("highlightColour"));
    colour->setAccessibleName(tr("Colour"));
    colour->addItem(tr("Amber"), static_cast<int>(highlight_colour::amber));
    colour->addItem(tr("Green"), static_cast<int>(highlight_colour::green));
    colour->addItem(tr("Red"), static_cast<int>(highlight_colour::red));
    colour->addItem(tr("Violet"), static_cast<int>(highlight_colour::violet));
    colour->setCurrentIndex(colour->findData(static_cast<int>(rule.colour)));

    auto* remove = make_dialog_button(tr("Remove"), "quiet", row);
    remove->setAccessibleName(tr("Remove this rule"));
    remove->setAutoDefault(false);

    layout->addWidget(kind);
    layout->addWidget(pattern, 1);
    layout->addWidget(colour);
    layout->addWidget(remove);
    rows_layout_->addWidget(row);
    rows_.push_back(row);

    connect(kind, &QComboBox::currentIndexChanged, this,
            [this](int) { refresh(); });
    connect(pattern, &QLineEdit::textChanged, this,
            [this](const QString&) { refresh(); });
    connect(remove, &QPushButton::clicked, this,
            [this, row]
            {
                std::erase(rows_, row);
                row->hide();
                row->deleteLater();
                refresh();
                // The button that had the focus is gone.
                add_->setFocus(Qt::OtherFocusReason);
            });
    refresh();
}

std::vector<highlight_rule> HighlightDialog::rules() const
{
    std::vector<highlight_rule> made;
    for (const QWidget* row : rows_)
    {
        const highlight_rule rule = rule_of(row);
        if (!rule.pattern.trimmed().isEmpty())
            made.push_back(rule);
    }
    return made;
}

bool HighlightDialog::valid() const
{
    const std::vector<highlight_rule> made = rules();
    return std::all_of(made.begin(), made.end(), [](const highlight_rule& rule)
                       { return highlight_matcher::make(rule).has_value(); });
}

void HighlightDialog::refresh()
{
    const bool usable = valid();
    empty_->setVisible(rows_.empty());
    error_->setVisible(!usable);
    save_->setEnabled(usable);
    add_->setEnabled(rows_.size() <
                     static_cast<std::size_t>(kMaxHighlightRules));
}

} // namespace vss::gui
