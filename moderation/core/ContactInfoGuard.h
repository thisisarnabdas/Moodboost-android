// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Types.h"

#include <QString>

#include <optional>

namespace moodboost::chatguard {

/// Anonymous-chat contact-info guard: links, phone numbers, and e-mail
/// addresses must not be exchanged. Runs on raw text before Stage 1 so
/// placeholder normalization cannot hide evasions (spaced dots, spelled
/// digits in English/Bangla/Banglish, hxxp, bare domains, ...).
/// Mirrored by python/contact_info.py; tests/contact_info_cases.json
/// locks the shared behavior down. Qt-only, MSVC/Clang-safe.
class ContactInfoGuard {
public:
    /// Returns a Block result with a contact_* reason, or nullopt.
    /// Policy (no chat lock, sender notice) lives in TorChatBridge.
    [[nodiscard]] static std::optional<ModerationResult> evaluate(const QString& rawText);
};

} // namespace moodboost::chatguard
