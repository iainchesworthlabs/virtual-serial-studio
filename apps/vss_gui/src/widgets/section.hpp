//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A part of a pane that can be closed to one line.  The line says what is in
// the part, so that a closed one is still worth reading.
//

#pragma once

#include <QAbstractButton>
#include <QString>
#include <QWidget>

class QVBoxLayout;

namespace vss::gui
{

/// The line of a section: a chevron, the title and what is in the section.
/// The whole line is the button.
class SectionHeader final : public QAbstractButton
{
    Q_OBJECT

public:
    explicit SectionHeader(const QString& title, QWidget* parent = nullptr);

    void set_summary(const QString& summary);
    QString summary() const { return summary_; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void nextCheckState() override;

private:
    void update_names();

    QString summary_;
};

class Section final : public QWidget
{
    Q_OBJECT

public:
    /// The space between the sides of the section and what is in it.
    static constexpr int kSide = 14;

    /// `id` is what the section is remembered by, never shown.
    Section(const QString& id, const QString& title, QWidget* parent = nullptr);

    const QString& id() const noexcept { return id_; }
    void set_summary(const QString& summary);
    QString summary() const { return header_->summary(); }
    void set_expanded(bool expanded);
    bool is_expanded() const { return header_->isChecked(); }
    SectionHeader* header() const noexcept { return header_; }
    /// What is under the line, for the widgets and the layout of the section.
    QWidget* body() const noexcept { return body_; }
    QVBoxLayout* body_layout() const noexcept { return body_layout_; }

Q_SIGNALS:
    /// The person opened or closed it. Not sent for `set_expanded`.
    void expanded_changed(bool expanded);

private:
    QString id_;
    SectionHeader* header_ = nullptr;
    QWidget* body_ = nullptr;
    QVBoxLayout* body_layout_ = nullptr;
};

} // namespace vss::gui
