//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#ifndef VSS_PORTS_SERIAL_ENUMERATION_HPP
#define VSS_PORTS_SERIAL_ENUMERATION_HPP

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vss {

/// One end of a com0com pair, parsed from a PnP instance id.
struct com0com_end
{
    int pair = 0;
    /// `"A"` or `"B"`.
    std::string side;
};

/// `"USB Serial Device (COM13)"` -> `"COM13"`; empty when the description
/// does not end in a COM port name.
std::string parse_com_port_name(std::string_view description);

/// `"COM0COM\\PORT\\CNCA1"` -> pair 1, side `"A"`; `nullopt` otherwise.
std::optional<com0com_end> parse_com0com_instance_id(
    std::string_view instance_id);

/// A serial device present on this machine.
struct serial_device_info
{
    /// `COM3` on Windows, `/dev/ttyUSB0` on POSIX.
    std::string path;
    /// Friendly name, e.g. `com0com - serial port emulator (COM3)`.
    std::string description;
    /// PnP hardware id, when the platform exposes one.
    std::string hardware_id;
    /// Says which device this is, whatever name it has now: the PnP instance
    /// id on Windows, and on Linux what #usb_identity makes.  The same after
    /// the device is unplugged and plugged in again.  An adapter with no
    /// serial number is known by the socket it is in.  Empty when the
    /// platform has none.  It can hold a serial number, so it is not logged.
    std::string identity;
    /// The PnP instance id of the whole USB device, when the serial device is
    /// one interface of it.  Windows gives the serial number only there.
    /// Empty otherwise.  Not logged either.
    std::string parent_identity;
    /// True for ports that do not correspond to a physical UART.
    bool virtual_device = false;
    /// True when the device is one end of a com0com pair.
    bool com0com = false;
    /// com0com pair index (CNCA1 / CNCB1 -> 1), or -1.
    int com0com_pair = -1;
    /// `"A"` or `"B"` for com0com ports.
    std::string com0com_side;
};

/// The identity of the USB adapter behind a serial device, from the files
/// Linux keeps for it.  `directory` is the device's own directory, such as
/// `/sys/class/tty/ttyUSB0/device`; the adapter is found above it.  It holds
/// the vendor, the product and the serial number, or the socket when there is
/// no serial number, and which of the adapter's ports this one is.  Empty for
/// a device that is not on USB, or when the directory is not there.
std::string usb_identity(const std::filesystem::path& directory);

/// A device to know again after it was unplugged.
struct remembered_device
{
    /// The path its port was opened with.
    std::string path;
    /// `serial_device_info::identity`, or empty when there is none.
    std::string identity;
    /// Look for the device under another path too.  False when the path is a
    /// link to the device, which follows it by itself, when another device
    /// had the same identity (some adapters all have one serial number), and
    /// when there is no identity.
    bool may_move = false;
};

/// What to remember of the device at `path`, given the devices now.  `nullopt`
/// when it is not a listed device, or is a virtual one.
std::optional<remembered_device>
remember_device(const std::vector<serial_device_info>& devices,
                const std::string& path);

/// The path the remembered device has now, or `nullopt` when it is not there.
/// A different device at the old path is not it.
std::optional<std::string>
find_device_again(const std::vector<serial_device_info>& devices,
                  const remembered_device& wanted);

/// Enumerates serial devices, sorted by path.
std::vector<serial_device_info> enumerate_serial_devices();

/// Convenience view used by pickers and command completion.
std::vector<std::string> enumerate_serial_port_names();

/// The COM numbers (1 to 255) set in a COM name database bitmap: bit
/// `(n - 1) % 8` of byte `(n - 1) / 8` is number `n`.  Bytes beyond the 32 that
/// cover 1 to 255 are ignored.
std::vector<unsigned>
com_numbers_in_bitmap(const std::vector<unsigned char>& bitmap);

/// The COM numbers Windows will not give to a new port, which is more than the
/// ports it lists: the COM name database (`ComDB`) keeps the number of a port
/// that is unplugged or was removed, and a name can resolve with no device
/// behind it.  Sorted, without duplicates.  `nullopt` where the computer
/// cannot be asked (every platform but Windows, or a database that cannot be
/// read), so a caller never mistakes "unknown" for "all free".
std::optional<std::vector<unsigned>> reserved_com_numbers();

/// What holds a COM number.
enum class com_holder_kind
{
    /// A device that is present: a real port, com0com, a running Studio port.
    present_device,
    /// A Studio port that was removed. Windows keeps its entry and the number;
    /// a new Studio port may take the number (the helper removes the entry).
    studio_port_gone,
    /// A port of something else that is not plugged in. Not Studio's to take.
    other_port_gone,
    /// `\\.\COMn` resolves but no listed device has the name (com0com, a
    /// driver that made the name itself). Taken.
    name_only,
    /// Only the COM name database marks the number; no device has it. A new
    /// Studio port may take the number.
    database_only
};

/// A device of the Ports class, present or not, with its PortName.
struct com_port_entry
{
    unsigned number = 0;
    std::string instance_id;
    std::string description;
    bool present = false;
};

/// One COM number that is in use or kept, and by what.
struct com_number_holder
{
    unsigned number = 0;
    com_holder_kind kind = com_holder_kind::present_device;
    /// The device's PnP instance id; empty for `name_only` and `database_only`.
    std::string instance_id;
    /// Friendly name of the device; empty when there is none.
    std::string description;

    /// True when a new Studio port can be given this number.
    bool reusable_by_studio() const noexcept
    {
        return kind == com_holder_kind::studio_port_gone ||
               kind == com_holder_kind::database_only;
    }
};

/// True for the instance id of a Studio port (`SWD\VSSCOMUM\...` of the
/// user-mode driver, `VSSCOM\PORT\...` of the kernel-mode one). Not case
/// sensitive.
bool is_studio_port_instance_id(std::string_view instance_id);

/// Says what holds each COM number in `database` (the numbers the COM name
/// database marks), `resolving` (the names that resolve) or `entries`.  One
/// row per number, sorted by number.  A present device wins over everything,
/// then a name that resolves, then a port of something else that is gone, then
/// a Studio port that is gone, and last a number only the database marks.
std::vector<com_number_holder>
classify_com_numbers(const std::vector<unsigned>& database,
                     const std::vector<unsigned>& resolving,
                     const std::vector<com_port_entry>& entries);

/// The COM numbers a new Studio port cannot take: a device that is present
/// holds them, the name resolves, or an unplugged device of something else
/// keeps them for when it returns.  A number that only a Studio port that is
/// gone keeps, or that only the COM name database marks with no device, is
/// not here: the helper clears it when a port asks for it.  Sorted, without
/// duplicates.  `nullopt` where `com_number_holders` is.
std::optional<std::vector<unsigned>> unavailable_com_numbers();

/// Which COM numbers are in use or kept, and by what. Use `reusable_by_studio`
/// to tell the numbers a new Studio port may take from the others. `nullopt`
/// where the computer cannot be asked (every platform but Windows, or a
/// database that cannot be read).
std::optional<std::vector<com_number_holder>> com_number_holders();

/// What Windows says about COM numbers, before it is classified: the numbers
/// the COM name database marks, the names that resolve, and every device of
/// the Ports class with its PortName, present or not.  For the debug API,
/// which shows the evidence and not only the verdict.
struct com_number_evidence
{
    std::vector<unsigned> database;
    std::vector<unsigned> resolving;
    std::vector<com_port_entry> entries;
};

/// `nullopt` where the computer cannot be asked (see `com_number_holders`).
std::optional<com_number_evidence> read_com_number_evidence();

/// Removes duplicate and empty entries, keeping the first occurrence.
std::vector<serial_device_info> normalise(std::vector<serial_device_info> devices);

} // namespace vss

#endif // VSS_PORTS_SERIAL_ENUMERATION_HPP
