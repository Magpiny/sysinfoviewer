#pragma once

#include <wx/bitmap.h>
#include <wx/icon.h>
#include <wx/iconbndl.h>
#include <wx/string.h>

#include <cstdint>
#include <string>
#include <vector>

namespace sysmon::utils {

[[nodiscard]] std::string Trim(std::string_view input);
[[nodiscard]] std::string ReadFirstLine(const std::string &path);
[[nodiscard]] wxString FormatBytes(std::uint64_t bytes);
[[nodiscard]] wxString FormatBytesFromKiB(long long kib);
[[nodiscard]] wxString FormatRateKB(double kb_per_sec);
[[nodiscard]] wxString FormatUptime(long uptime_seconds);

// Resolves sysmon.svg (preferred on Linux Wayland/X11) or sysmon.png / sysmon.ico
[[nodiscard]] wxString FindAppIconPath();

// Ensures user-level desktop/icon registration for Wayland compositors when running uninstalled
void EnsureWaylandDesktopIcon();

// Loads an image (SVG/PNG/ICO) and clips it cleanly into a circle with anti-aliased alpha
[[nodiscard]] wxBitmap LoadCircularBitmap(const wxString &path, int diameter_px);
[[nodiscard]] wxIcon LoadAppIcon();
[[nodiscard]] wxIconBundle LoadAppIconBundle();

// Resolves the current Linux distro's logo (PNG/SVG) or renders a crisp distro-branded emblem
[[nodiscard]] wxBitmap LoadOsLogoBitmap(const std::string &os_id, const std::string &os_logo_hint,
                                        const std::string &distro_name, int size_px);

// Runs a command synchronously and collects stdout lines
[[nodiscard]] long RunCommand(const wxString &cmd, wxArrayString &stdout_lines);

}  // namespace sysmon::utils
