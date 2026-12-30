#pragma once
#include <QString>

namespace yiban {
// Encrypt/decrypt optional API keys using Windows DPAPI (bound to current Windows user).
// Legacy plaintext strings without "dpapi:" prefix pass through unprotectSecret() so upgrades migrate cleanly.
QString protectSecret(const QString& plain);
QString unprotectSecret(const QString& stored);

// Parse a QKeySequence portable string (e.g. "Ctrl+F8") into Win32 RegisterHotKey modifiers + virtual key.
bool parseHotkey(const QString& seq, unsigned& mods, unsigned& vk);
QString formatHotkeyDisplay(const QString& seq);
}
