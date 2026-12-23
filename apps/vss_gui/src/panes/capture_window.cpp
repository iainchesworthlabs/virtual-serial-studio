//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "panes/capture_window.hpp"

#include "backend/background_work.hpp"
#include "backend/studio_backend.hpp"
#include "panes/monitor_panel.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"

#include <vss/studio/capture.hpp>

#include <QFileInfo>
#include <QLabel>
#include <QLocale>
#include <QStringList>
#include <QTableView>
#include <QVBoxLayout>

#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <utility>

namespace vss::gui
{

struct CaptureWindow::outcome
{
    std::optional<vss::capture_file> file;
    /// The kind of file is one that is only written.
    bool unsupported = false;
};

CaptureWindow::CaptureWindow(StudioBackend& backend, const QString& path,
                             QWidget* parent)
    : QDialog(parent,
              Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
                  Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint),
      backend_(backend), path_(path)
{
    const QString name = QFileInfo(path).fileName();
    setWindowTitle(tr("%1 - capture").arg(name));
    setAccessibleName(tr("Capture %1").arg(name));
    setProperty("surface", QStringLiteral("panel"));
    polish(this);
    resize(1080, 560);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    const auto add_line = [this, layout]
    {
        auto* label = new QLabel(this);
        // A file name is not markup.
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setContentsMargins(12, 8, 12, 8);
        layout->addWidget(label);
        return label;
    };
    summary_ = add_line();
    summary_->setText(tr("Reading %1...").arg(name));
    message_ = add_line();
    message_->setProperty("muted", true);
    polish(message_);
    message_->hide();
    layout->addStretch(1);

    if (QFileInfo(path).size() > kMaxFileBytes)
    {
        summary_->setText(
            tr("%1 is too big to open. The largest file is %2 MB.")
                .arg(name)
                .arg(kMaxFileBytes / (qint64{1024} * 1024)));
        return;
    }

    auto result = std::make_shared<outcome>();
    work_ = new BackgroundWork(this);
    work_->start(
        [result, path]
        {
            // Not `read_capture_file`: a name in any language has to work on
            // Windows too, and that takes a path and not a narrow string.
            std::ifstream stream(std::filesystem::path(path.toStdU16String()),
                                 std::ios::binary);
            if (!stream)
                return;
            try
            {
                auto read = vss::read_capture(
                    stream, vss::capture_format_for_path(path.toStdString()));
                if (read)
                    result->file = std::move(*read);
                else
                    result->unsupported =
                        read.error() == vss::errc::unsupported;
            }
            catch (const std::exception&)
            {
                // Out of memory: said as a file that could not be read.
                result->file.reset();
            }
        },
        [this, result] { show_result(*result); });
}

void CaptureWindow::show_result(const outcome& result)
{
    const QString name = QFileInfo(path_).fileName();
    if (!result.file)
    {
        summary_->setText(
            result.unsupported
                ? tr("Studio writes .csv captures but does not read them. Open "
                     "a .cap or a .jsonl file.")
                : tr("Could not read %1.").arg(name));
        return;
    }
    const vss::capture_file& file = *result.file;
    qulonglong bytes = 0;
    for (const vss::capture_record& record : file.records)
        bytes += record.data.size();

    const QLocale locale;
    QStringList said;
    said << tr("%1: %2 records, %3 bytes.")
                .arg(name,
                     locale.toString(
                         static_cast<qulonglong>(file.records.size())),
                     locale.toString(bytes));
    if (!file.started && !file.records.empty())
        said << tr("The file does not say when it was made, so the times count "
                   "from its start.");
    if (file.skipped_lines > 0)
        said << tr("Lines that could not be read: %1.")
                    .arg(locale.toString(
                        static_cast<qulonglong>(file.skipped_lines)));
    summary_->setText(said.join(QLatin1Char(' ')));

    panel_ = new MonitorPanel(backend_, this);
    panel_->show_capture(file);
    const auto tell = [this](const QString& text)
    {
        message_->setText(text);
        message_->show();
    };
    connect(panel_, &MonitorPanel::status_message, this, tell);
    connect(panel_, &MonitorPanel::error_message, this, tell);
    auto* rows = qobject_cast<QVBoxLayout*>(layout());
    // Between the summary and the message, in place of the empty space.
    rows->insertWidget(1, panel_, 1);
    delete rows->takeAt(rows->count() - 1);
    panel_->show();
    panel_->table()->setFocus(Qt::OtherFocusReason);
}

QString CaptureWindow::summary() const
{
    return summary_->text();
}

} // namespace vss::gui
