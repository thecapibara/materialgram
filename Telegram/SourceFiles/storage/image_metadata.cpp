/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "storage/image_metadata.h"

namespace Storage {
namespace {

[[nodiscard]] bool IsJpeg(const QByteArray &bytes) {
	return (bytes.size() >= 2)
		&& (uchar(bytes[0]) == 0xFF)
		&& (uchar(bytes[1]) == 0xD8);
}

[[nodiscard]] QByteArray StripJpeg(const QByteArray &bytes) {
	const auto size = int(bytes.size());
	if (size < 4) {
		return bytes;
	}
	auto result = QByteArray();
	result.reserve(size);
	result.append(bytes.constData(), 2);

	auto i = 2;
	while (i + 1 < size) {
		if (uchar(bytes[i]) != 0xFF) {
			// Broken stream, keep the rest as-is.
			result.append(bytes.constData() + i, size - i);
			return result;
		}
		while (i + 1 < size && uchar(bytes[i + 1]) == 0xFF) {
			++i;
		}
		if (i + 1 >= size) {
			break;
		}
		const auto marker = uchar(bytes[i + 1]);
		if (marker == 0xD9 || marker == 0xDA) {
			// EOI or start of scan: copy everything that follows.
			result.append(bytes.constData() + i, size - i);
			return result;
		}
		if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
			// Standalone markers without a length field.
			result.append(bytes.constData() + i, 2);
			i += 2;
			continue;
		}
		if (i + 3 >= size) {
			break;
		}
		const auto length = (int(uchar(bytes[i + 2])) << 8)
			| int(uchar(bytes[i + 3]));
		if (length < 2 || i + 2 + length > size) {
			result.append(bytes.constData() + i, size - i);
			return result;
		}

		// APP1 holds EXIF/XMP (incl. GPS), APP3..APP15 hold assorted
		// metadata (except APP14 Adobe color transform), COM is a comment.
		auto keep = true;
		if (marker == 0xE1) {
			keep = false;
		} else if (marker >= 0xE3 && marker <= 0xEF && marker != 0xEE) {
			keep = false;
		} else if (marker == 0xFE) {
			keep = false;
		}
		if (keep) {
			result.append(bytes.constData() + i, 2 + length);
		}
		i += 2 + length;
	}
	return result;
}

[[nodiscard]] bool IsPng(const QByteArray &bytes) {
	static const char signature[8] = {
		char(0x89), 'P', 'N', 'G', char(0x0D), char(0x0A), char(0x1A), char(0x0A)
	};
	return (bytes.size() >= 8)
		&& (bytes.left(8) == QByteArray(signature, 8));
}

[[nodiscard]] QByteArray StripPng(const QByteArray &bytes) {
	const auto size = int(bytes.size());
	if (size < 8) {
		return bytes;
	}
	auto result = QByteArray();
	result.reserve(size);
	result.append(bytes.constData(), 8);

	auto i = 8;
	while (i + 8 <= size) {
		const auto length = (quint32(uchar(bytes[i])) << 24)
			| (quint32(uchar(bytes[i + 1])) << 16)
			| (quint32(uchar(bytes[i + 2])) << 8)
			| quint32(uchar(bytes[i + 3]));
		const auto type = bytes.mid(i + 4, 4);
		const auto total = qint64(12) + qint64(length);
		if (i + total > size) {
			result.append(bytes.constData() + i, size - i);
			return result;
		}
		const auto drop = (type == "eXIf")
			|| (type == "tEXt")
			|| (type == "zTXt")
			|| (type == "iTXt")
			|| (type == "tIME");
		if (!drop) {
			result.append(bytes.constData() + i, int(total));
		}
		i += int(total);
		if (type == "IEND") {
			break;
		}
	}
	if (i < size) {
		result.append(bytes.constData() + i, size - i);
	}
	return result;
}

} // namespace

QByteArray StripImageMetadata(
		const QByteArray &bytes,
		const QByteArray &format) {
	if (bytes.isEmpty()) {
		return bytes;
	}
	if ((format == u"jpeg"_q) || (format == u"jpg"_q)) {
		return IsJpeg(bytes) ? StripJpeg(bytes) : bytes;
	} else if (format == u"png"_q) {
		return IsPng(bytes) ? StripPng(bytes) : bytes;
	}
	return bytes;
}

} // namespace Storage
