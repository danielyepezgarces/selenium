// Copyright 2026 The Chromium Authors and Alex313031
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_INSTALLER_MINI_INSTALLER_MINI_INSTALLER_LOCALIZATION_H_
#define CHROME_INSTALLER_MINI_INSTALLER_MINI_INSTALLER_LOCALIZATION_H_

#include <windows.h>

#include <string>
#include <string_view>

namespace mini_installer {

// Returns the resource offset for the best supported Windows UI language.
int GetInstallerLanguageOffset();

// Loads a string from the mini installer's embedded translation resources.
std::wstring GetInstallerLocalizedString(HMODULE module,
                                         int base_message_id,
                                         int language_offset);

// Loads a localized string and replaces each $1 placeholder.
std::wstring FormatInstallerLocalizedString(HMODULE module,
                                            int base_message_id,
                                            int language_offset,
                                            std::wstring_view replacement);

// Shows the localized unsupported-processor error for interactive installs.
void ShowUnsupportedProcessorError(HMODULE module);

}  // namespace mini_installer

#endif  // CHROME_INSTALLER_MINI_INSTALLER_MINI_INSTALLER_LOCALIZATION_H_
