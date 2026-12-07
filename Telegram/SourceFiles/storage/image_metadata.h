/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QByteArray>

namespace Storage {

// Removes privacy-sensitive metadata (EXIF/XMP/GPS, PNG text chunks)
// without re-encoding the image, so pixels and quality are untouched.
// `format` is a lowercase hint: "jpeg", "jpg" or "png".
// Returns the original bytes when the format is unsupported or parsing fails.
[[nodiscard]] QByteArray StripImageMetadata(
	const QByteArray &bytes,
	const QByteArray &format);

} // namespace Storage
