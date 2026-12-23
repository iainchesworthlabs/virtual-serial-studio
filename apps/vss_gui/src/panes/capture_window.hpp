//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <QDialog>
#include <QString>

class QLabel;

namespace vss::gui
{

class BackgroundWork;
class MonitorPanel;
class StudioBackend;

/// A capture file in a window of its own, read with the tools of the Monitor.
/// The window does not touch the running setup, and more than one can be open.
/// The file is read on a worker thread.
class CaptureWindow final : public QDialog
{
    Q_OBJECT

public:
    /// A bigger file is refused. Every byte of a file is kept in memory while
    /// its window is open.
    static constexpr qint64 kMaxFileBytes = qint64{256} * 1024 * 1024;

    CaptureWindow(StudioBackend& backend, const QString& path,
                  QWidget* parent = nullptr);

    /// The reader, once the file is read; null before that and after a
    /// failure.
    MonitorPanel* panel() const noexcept { return panel_; }
    /// What the line at the top says about the file.
    QString summary() const;

private:
    struct outcome;
    void show_result(const outcome& result);

    StudioBackend& backend_;
    QString path_;
    QLabel* summary_ = nullptr;
    /// What the last action in the window did, such as an export.
    QLabel* message_ = nullptr;
    MonitorPanel* panel_ = nullptr;
    BackgroundWork* work_ = nullptr;
};

} // namespace vss::gui
