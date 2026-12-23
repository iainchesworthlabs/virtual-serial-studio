//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_FLOWS_SCRIPT_DIALOG_HPP
#define VSS_GUI_FLOWS_SCRIPT_DIALOG_HPP

#include "backend/studio_backend.hpp"
#include "flows/flow_dialog.hpp"

class QLabel;
class QPlainTextEdit;

namespace vss::gui
{

class FormRow;

/// "Answer with a script": the script of one port, as the text a
/// `vss_cli respond` script file has.  The text is checked as it is typed,
/// and Apply is there only for one that can run.  A port without a script
/// starts from a short example.
class ScriptDialog final : public FlowDialog
{
    Q_OBJECT

public:
    ScriptDialog(StudioBackend& backend, vss::endpoint_id port,
                 QWidget* parent = nullptr);

    QPlainTextEdit* editor() const noexcept { return editor_; }
    /// What the script does, or why it cannot be used.
    QString status_text() const;
    /// Null for a port that has no script.
    QPushButton* remove_button() const noexcept { return remove_; }

    /// Puts the text of a file in the editor.  False, with the reason shown,
    /// when it cannot be read.
    bool open_file(const QString& path);
    bool save_file(const QString& path);

    /// The scripts before and after the dialog, for the undo step.
    const QString& old_script() const noexcept { return old_script_; }
    const QString& new_script() const noexcept { return new_script_; }

private:
    void check();
    void show_status(const QString& text, bool problem);
    void give(const QString& script);

    StudioBackend& backend_;
    vss::endpoint_id port_ = 0;
    QString old_script_;
    QString new_script_;
    QPlainTextEdit* editor_ = nullptr;
    FormRow* editor_row_ = nullptr;
    QString problem_;
    QLabel* status_ = nullptr;
    QPushButton* remove_ = nullptr;
};

} // namespace vss::gui

#endif // VSS_GUI_FLOWS_SCRIPT_DIALOG_HPP
