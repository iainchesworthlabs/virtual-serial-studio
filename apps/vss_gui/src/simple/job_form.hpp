//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include "backend/background_work.hpp"
#include "backend/studio_backend.hpp"
#include "simple/job_plan.hpp"
#include "simple/setup_kinds.hpp"

#include <QHash>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <cstddef>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QVBoxLayout;

namespace vss::gui
{
class NoteBanner;
class PickCard;
class ResultSentence;
} // namespace vss::gui

namespace vss::gui::simple
{

/// What a setup remembers beyond its ports and links.  The setup file keeps
/// it (`vss::config::job_note`).
struct setup_prefs
{
    QString name;
    bool type_here = false;
    bool show_data = false;
};

/// The ends of a job drawn as two columns joined by lines.
class WireDiagram final : public QWidget
{
    Q_OBJECT

public:
    enum class arrows
    {
        both,
        right,
        line,
        turns
    };

    explicit WireDiagram(QWidget* parent = nullptr);

    void set_ends(const QStringList& left, const QStringList& right,
                  arrows style);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QStringList left_;
    QStringList right_;
    arrows style_ = arrows::both;
};

/// One form for every job: the picture, the ends, the device settings, the
/// options and the result sentence, with Cancel and Create in a header that
/// stays at the top.  With `previous` it changes that setup instead.
class JobForm final : public QWidget
{
    Q_OBJECT

public:
    JobForm(StudioBackend& backend, job kind,
            const std::optional<setup_view>& previous = std::nullopt,
            const setup_prefs& prefs = {}, QWidget* parent = nullptr);

    job kind() const noexcept { return kind_; }
    const job_plan& plan() const noexcept { return plan_; }
    bool editing() const noexcept { return previous_.has_value(); }

    QPushButton* create_button() const noexcept { return create_; }
    QString result_text() const;
    QString blocker() const { return blocker_; }

    /// Test and keyboard hooks.
    void add_program();
    void add_device();
    void remove_end(bool second, int index);
    void set_label(bool second, int index, const QString& label);
    void set_device(int index, const QString& path);
    void set_echo(bool on);
    void set_extras(bool type_here, bool show_data);

    /// Starts building or changing the setup, which can take seconds (Windows
    /// installs each new port), on a worker thread; the form shows that it is
    /// working and `done` follows on success.  False when nothing was started:
    /// the form has a blocker or a build is already running.
    bool submit();
    /// True from `submit()` until the build has finished and been reported.
    bool busy() const noexcept { return work_.busy(); }

Q_SIGNALS:
    void cancelled();
    /// The error offered "Set up Virtual Serial Studio" and it was chosen.
    void driver_setup_requested();
    void done(vss::endpoint_id port,
              const vss::gui::simple::setup_prefs& prefs);

private:
    struct list_spec
    {
        QString heading;
        bool device = false;
        int min = 0;
        int max = 0;
        bool devices_too = false;
    };

    void build();
    void rebuild_ends();
    void build_list(bool second);
    QWidget* program_row(bool second, int index);
    QWidget* device_row(bool second, int index, bool allow_network);
    void update_all();
    void update_diagram();
    void update_result();
    void update_changes();
    void validate();
    void set_busy(bool busy);
    /// Reports a finished build on the GUI thread.
    void finish_submit(const vss::result<vss::endpoint_id>& built,
                       unsigned clashed, bool previous_lost);

    std::optional<list_spec> spec(bool second) const;
    std::vector<end_plan>& list(bool second);
    const std::vector<end_plan>& list(bool second) const;
    end_plan new_program();
    end_plan new_device();
    /// The free COM numbers a row may offer, lowest first, at most `limit`
    /// (and the row's own number when it is free).  Not the numbers of ports
    /// Studio lists, of devices, of other rows, that Windows keeps for a port
    /// that is not listed, or that Windows refused earlier in this form.
    std::vector<unsigned> free_com_numbers(const end_plan* keep,
                                           std::size_t limit = 8) const;
    /// Reads which COM numbers Windows keeps; unknown when it cannot be asked.
    void refresh_reserved();
    /// Gives every new program end a free COM number where it holds none or a
    /// taken one.
    void fix_com_numbers();
    QStringList free_devices() const;
    QString end_name(const end_plan& end) const;
    QStringList end_names(const std::vector<end_plan>& ends) const;
    bool com_numbers_shown() const;

    StudioBackend& backend_;
    job kind_;
    std::optional<setup_view> previous_;
    setup_prefs prefs_;
    job_plan plan_;
    QHash<vss::endpoint_id, QString> original_labels_;
    QString blocker_;
    /// The COM numbers Windows keeps for a port that is not listed, or
    /// nothing when it could not be read.
    std::optional<std::vector<unsigned>> reserved_;
    /// Numbers Windows refused while this form was open.
    std::vector<unsigned> refused_;

    BackgroundWork work_;
    QPushButton* create_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QPushButton* back_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QWidget* busy_row_ = nullptr;
    QLabel* busy_label_ = nullptr;
    QProgressBar* busy_bar_ = nullptr;
    QLabel* blocker_label_ = nullptr;
    WireDiagram* diagram_ = nullptr;
    QWidget* ends_ = nullptr;
    QVBoxLayout* ends_layout_ = nullptr;
    PickCard* answer_type_ = nullptr;
    PickCard* answer_echo_ = nullptr;
    QSpinBox* listen_ = nullptr;
    QComboBox* baud_ = nullptr;
    QWidget* device_fields_ = nullptr;
    QComboBox* data_bits_ = nullptr;
    QComboBox* parity_ = nullptr;
    QComboBox* stop_bits_ = nullptr;
    QComboBox* flow_ = nullptr;
    QLineEdit* name_ = nullptr;
    QCheckBox* type_here_ = nullptr;
    QCheckBox* show_data_ = nullptr;
    NoteBanner* changes_ = nullptr;
    ResultSentence* result_ = nullptr;
    NoteBanner* error_ = nullptr;
};

} // namespace vss::gui::simple
