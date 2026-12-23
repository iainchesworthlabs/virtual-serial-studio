//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "flows/script_dialog.hpp"

#include "flows/common.hpp"
#include "language/bidi.hpp"
#include "theme/theme.hpp"
#include "widgets/common.hpp"
#include "widgets/controls.hpp"

#include <vss/config/document.hpp>
#include <vss/core/profile.hpp>
#include <vss/studio/responder.hpp>

#include <QFileDialog>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>

namespace vss::gui
{
namespace
{

const char* const example_script = R"({
  "version": 1,
  "rules": [
    {
      "name": "status",
      "match": "02 31",
      "reply": "02 31 41 03",
      "delay_ms": 50
    }
  ]
}
)";

QString indented(const QString& script)
{
    const auto text =
        vss::config::format_port_script(script.toStdString(), true);
    return text ? QString::fromStdString(*text) : script;
}

} // namespace

ScriptDialog::ScriptDialog(StudioBackend& backend, vss::endpoint_id port,
                           QWidget* parent)
    : FlowDialog(tr("Answer with a script"), QString(), parent),
      backend_(backend), port_(port), old_script_(backend.port_script(port)),
      new_script_(old_script_)
{
    const auto view = backend_.port(port);
    set_subtitle_text(
        tr("The script answers what arrives on %1. It is saved in the setup.")
            .arg(view ? view->name : QString()));

    auto* files = new QHBoxLayout();
    files->setSpacing(8);
    auto* open = new QPushButton(tr("Open a script file"), this);
    auto* save = new QPushButton(tr("Save as a script file"), this);
    files->addWidget(open);
    files->addWidget(save);
    files->addStretch(1);
    body_layout()->addLayout(files);

    editor_ = new QPlainTextEdit(this);
    editor_->setObjectName(QStringLiteral("portScriptEditor"));
    editor_->setAccessibleName(tr("Script"));
    keep_left_to_right(editor_);
    editor_->setLineWrapMode(QPlainTextEdit::NoWrap);
    // Tab goes to the next control, so the keyboard can leave the editor.
    editor_->setTabChangesFocus(true);
    editor_->setPlainText(old_script_.isEmpty()
                              ? QString::fromLatin1(example_script)
                              : indented(old_script_));
    editor_row_ = new FormRow(
        tr("Script"), editor_,
        tr("The same text as a script file of vss_cli respond."), this);
    body_layout()->addWidget(editor_row_, 1);
    // The row gives its field the font of a form; a script is read in columns.
    const auto set_font = [this]
    {
        editor_->setFont(Theme::instance().font(text_style::data));
        editor_->setMinimumHeight(QFontMetrics(editor_->font()).lineSpacing() *
                                  14);
    };
    set_font();
    connect(&Theme::instance(), &Theme::theme_changed, this, set_font);

    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("portScriptStatus"));
    status_->setFont(Theme::instance().font(text_style::caption));
    status_->setWordWrap(true);
    status_->setProperty("muted", true);
    polish(status_);
    body_layout()->addWidget(status_);

    if (!old_script_.isEmpty())
    {
        remove_ = add_footer_button(tr("Remove the script"));
        connect(remove_, &QPushButton::clicked, this,
                [this] { give(QString()); });
    }
    auto* cancel = add_footer_button(tr("Cancel"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    auto* apply = add_footer_button(tr("Apply"), QStringLiteral("primary"));
    connect(apply, &QPushButton::clicked, this,
            [this] { give(editor_->toPlainText()); });

    connect(open, &QPushButton::clicked, this,
            [this]
            {
                const QString path = QFileDialog::getOpenFileName(
                    this, tr("Open a script file"), {},
                    tr("Scripts (*.json);;All files (*)"));
                if (!path.isEmpty())
                    static_cast<void>(open_file(path));
            });
    connect(save, &QPushButton::clicked, this,
            [this]
            {
                const QString path = QFileDialog::getSaveFileName(
                    this, tr("Save as a script file"),
                    QStringLiteral("device.json"),
                    tr("Scripts (*.json);;All files (*)"));
                if (!path.isEmpty())
                    static_cast<void>(save_file(path));
            });
    connect(editor_, &QPlainTextEdit::textChanged, this, [this] { check(); });

    check();
    finish_layout(560);
    focus_first(editor_);
}

QString ScriptDialog::status_text() const
{
    return problem_.isEmpty() ? status_->text() : problem_;
}

void ScriptDialog::show_status(const QString& text, bool problem)
{
    problem_ = problem ? text : QString();
    editor_row_->set_error(problem_);
    status_->setText(problem ? QString() : text);
    status_->setVisible(!problem);
}

void ScriptDialog::check()
{
    VSS_PROFILE_ZONE("gui.flows.script.check");
    std::string detail;
    const auto script = vss::parse_responder_script(
        editor_->toPlainText().toStdString(), &detail);
    set_primary_enabled(script.has_value() && backend_.caps().port_scripts);
    if (!script)
    {
        show_status(tr("This script cannot run yet: %1")
                        .arg(QString::fromStdString(detail)),
                    true);
        return;
    }
    QString text = tr("Rules: %1.").arg(script->rules.size());
    if (script->poll)
        text += QLatin1Char(' ') +
                tr("Poll steps: %1.").arg(script->poll->steps.size());
    show_status(text, false);
}

bool ScriptDialog::open_file(const QString& path)
{
    QFile file(path);
    // A script is never larger than this; the rest of a larger file is not
    // read.
    constexpr qint64 limit = qint64{vss::config::max_port_script_size};
    if (!file.open(QIODevice::ReadOnly) || file.size() > limit)
    {
        show_status(tr("Studio could not read %1.").arg(path), true);
        return false;
    }
    editor_->setPlainText(QString::fromUtf8(file.read(limit)));
    return true;
}

bool ScriptDialog::save_file(const QString& path)
{
    QSaveFile file(path);
    const QByteArray text = editor_->toPlainText().toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() ||
        !file.commit())
    {
        show_status(tr("Studio could not write %1.").arg(path), true);
        return false;
    }
    show_status(tr("Saved %1.").arg(path), false);
    return true;
}

void ScriptDialog::give(const QString& script)
{
    VSS_PROFILE_ZONE("gui.flows.script.apply");
    const auto given = backend_.set_port_script(port_, script);
    if (!given)
    {
        show_status(given.error() ==
                            vss::make_error_code(vss::errc::unsupported)
                        ? tr("This fixture echoes what it receives. Turn the "
                             "echo off, then apply the script.")
                        : error_text(given.error()),
                    true);
        return;
    }
    new_script_ = backend_.port_script(port_);
    backend_.refresh();
    accept();
}

} // namespace vss::gui
