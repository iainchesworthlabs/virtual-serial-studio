//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_GUI_PANES_SEND_PANEL_HPP
#define VSS_GUI_PANES_SEND_PANEL_HPP

#include "backend/studio_backend.hpp"
#include "panes/send_payload.hpp"

#include <QLineEdit>
#include <QStringList>
#include <QWidget>

#include <memory>

class QCheckBox;
class QComboBox;
class QFile;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTimer;

namespace vss::gui
{

/// The Send dock: text or hex, the line ending, and in Advanced a checksum, a
/// file, a repeat, a break and the saved sends.
class SendPanel final : public QWidget
{
    Q_OBJECT

public:
    explicit SendPanel(StudioBackend& backend, QWidget* parent = nullptr);
    ~SendPanel() override;

    void set_advanced(bool advanced);
    /// The selection moved: new sends follow it unless the target is pinned.
    /// A running repeat never follows; it stays on the port it started on.
    void set_selected_port(vss::endpoint_id id);
    void refresh_ports();
    vss::endpoint_id selected_port() const;

    /// An explicit request from a menu: make `id` the target of new sends
    /// (even when pinned) and put the cursor in the input.
    void send_from(vss::endpoint_id id);
    /// Starts a repeat from `id`, or stops it when it already runs from `id`.
    /// With nothing typed yet it asks for the bytes first.
    void toggle_repeat(vss::endpoint_id id);
    void focus_input();
    /// Stops a running repeat.
    void stop_repeat();
    /// The port a running repeat sends from, or 0.
    vss::endpoint_id repeat_port() const noexcept { return repeat_port_; }
    bool repeating() const noexcept { return repeat_port_ != 0; }
    bool pinned() const;
    void set_pinned(bool pinned);

    // Test hooks; the widgets remain private.
    void set_text(const QString& text) { input_->setText(text); }
    QString text() const;
    void send_now();
    /// Sends a break of the length in the length box, as the Break button does.
    void send_break_now();
    void set_break_length(int length_us);
    int break_length() const;
    /// The Break button is on: a port is chosen and it can show a break.
    bool break_enabled() const;
    /// Why the Break button is off, or empty when it is on.
    QString break_reason() const;
    /// The note about how exact the length is, or empty when there is none.
    QString break_note() const;
    /// "Sending from: modem (COM2)", or the hint when nothing is chosen.
    QString target_text() const;
    /// "Repeating every 1000 ms from modem (COM2)", or empty when idle.
    QString repeat_text() const;
    void set_repeat(bool on, int interval_ms);
    /// What the repeat timer does on each tick.
    void repeat_tick() { send_repeat(); }
    void set_line_ending(line_ending ending);
    void set_checksum(checksum_kind kind);
    /// What would go out with a checksum, or empty when there is none.
    QString preview_text() const;

    /// Sends the bytes of a file from the selected port as they are: no line
    /// ending and no checksum. It goes in pieces, at the pace of the port.
    /// False, with an error message, when it cannot start.
    bool send_file(const QString& path);
    void stop_file();
    bool sending_file() const noexcept { return file_ != nullptr; }
    /// What the file timer does on each tick.
    void file_tick();
    /// "Sending firmware.bin from modem: 12%", or empty when idle.
    QString file_text() const;

Q_SIGNALS:
    void sent(int bytes, const QString& port_name);
    void status_message(const QString& message);
    void error_message(const QString& message);
    /// A repeat started (the port) or stopped (0).
    void repeat_changed(vss::endpoint_id id);

private:
    void build();
    void validate_hex();
    void update_send_enabled();
    void start_repeat();
    void send_repeat();
    void update_target();
    void update_break();
    void update_repeat_status();
    QString port_label(vss::endpoint_id id) const;
    enum class send_outcome
    {
        sent,
        skipped,
        failed
    };
    /// Sends the typed bytes to `id`.
    send_outcome send_to(vss::endpoint_id id);
    void remember_send(const QString& text);
    void update_preview();
    void choose_file();
    void update_file_status();
    void load_saved_sends();
    QByteArray payload(bool& ok) const;

    StudioBackend& backend_;
    QComboBox* ports_ = nullptr;
    QPushButton* send_ = nullptr;
    QLineEdit* input_ = nullptr;
    QCheckBox* hex_ = nullptr;
    QComboBox* ending_ = nullptr;
    QWidget* checksum_row_ = nullptr;
    QComboBox* checksum_ = nullptr;
    QLabel* preview_ = nullptr;
    QCheckBox* repeat_ = nullptr;
    QSpinBox* interval_ = nullptr;
    QComboBox* saved_ = nullptr;
    QLabel* saved_label_ = nullptr;
    QLabel* error_ = nullptr;
    QWidget* break_row_ = nullptr;
    QPushButton* break_ = nullptr;
    QSpinBox* break_length_ = nullptr;
    QLabel* break_note_ = nullptr;
    QLabel* target_ = nullptr;
    QCheckBox* pin_ = nullptr;
    QWidget* repeat_row_ = nullptr;
    QLabel* repeat_status_ = nullptr;
    QPushButton* repeat_stop_ = nullptr;
    QTimer* repeat_timer_ = nullptr;
    /// The port a running repeat is bound to, fixed when it started.
    vss::endpoint_id repeat_port_ = 0;
    QString repeat_name_;
    QPushButton* file_choose_ = nullptr;
    QWidget* file_row_ = nullptr;
    QLabel* file_status_ = nullptr;
    QPushButton* file_stop_ = nullptr;
    QTimer* file_timer_ = nullptr;
    /// The file that is being sent, null when there is none, and the port it
    /// goes out from, fixed when it started.
    std::unique_ptr<QFile> file_;
    vss::endpoint_id file_port_ = 0;
    QString file_port_name_;
    qint64 file_piece_ = 0;
    bool advanced_ = false;
    bool refreshing_ = false;
    QStringList port_signature_;
};

} // namespace vss::gui

#endif // VSS_GUI_PANES_SEND_PANEL_HPP
