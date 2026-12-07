/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "export/output/export_output_result.h"

namespace Export {
namespace Output {

// Packs the finished export `folder` into a single passphrase-encrypted
// file `targetFile` (AES-256-CTR + HMAC-SHA256, PBKDF2 key derivation)
// and removes nothing itself. Returns Success on success.
[[nodiscard]] Result CreateEncryptedBackup(
	const QString &folder,
	const QString &targetFile,
	const QString &passphrase);

} // namespace Output
} // namespace Export
